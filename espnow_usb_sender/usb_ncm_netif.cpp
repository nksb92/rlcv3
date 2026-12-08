/**
 * @file usb_ncm_netif.cpp
 * @brief Implementation of TinyUSB CDC-NCM <-> esp_netif + lwIP DHCP server bridge.
 */

#include "usb_ncm_netif.h"

#if !SOC_USB_OTG_SUPPORTED
#error "USBNcmNetif requires an ESP32-S2 or ESP32-S3 with USB-OTG support."
#endif

#if !CONFIG_TINYUSB_NCM_ENABLED
#error "TinyUSB NCM is not enabled in this ESP32 Arduino core build."
#endif

#include <string.h>
#include "USB.h"
#include "esp32-hal-tinyusb.h"
#include "class/net/net_device.h"
#include "esp_event.h"
#include "esp_mac.h"
#include "esp_netif_net_stack.h"
#include "dhcpserver/dhcpserver.h"
#include "dhcpserver/dhcpserver_options.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

// TinyUSB NCM expects this global 6-byte MAC address symbol (host-side MAC in descriptor)
extern "C" uint8_t tud_network_mac_address[6] = {0x02, 0x52, 0x4C, 0x43, 0x00, 0x02};

// Device-side MAC address used by lwIP / esp_netif
static uint8_t s_device_mac[6] = {0x02, 0x52, 0x4C, 0x43, 0x00, 0x01};
static char s_mac_str[13] = "02524C430002";

static esp_netif_t* s_usb_netif = nullptr;
static volatile bool s_ncm_link_up = false;
static SemaphoreHandle_t s_tx_mutex = nullptr;

// Descriptor callback invoked by esp32-hal-tinyusb during USB.begin()
static uint16_t load_ncm_descriptor(uint8_t* dst, uint8_t* itf) {
  uint8_t str_desc_idx = tinyusb_add_string_descriptor("TaktLight USB-ETH");
  uint8_t str_mac_idx = tinyusb_add_string_descriptor(s_mac_str);

  uint8_t ep_notif = tinyusb_get_free_in_endpoint();
  uint8_t ep_in = tinyusb_get_free_in_endpoint();
  uint8_t ep_out = tinyusb_get_free_out_endpoint();

  if (ep_notif == 0 || ep_in == 0 || ep_out == 0) {
    return 0;
  }

  uint8_t descriptor[TUD_CDC_NCM_DESC_LEN] = {
      TUD_CDC_NCM_DESCRIPTOR(
          *itf,
          str_desc_idx,
          str_mac_idx,
          (uint8_t)(0x80 | ep_notif),
          16,
          ep_out,
          (uint8_t)(0x80 | ep_in),
          CFG_TUD_NET_ENDPOINT_SIZE,
          CFG_TUD_NET_MTU)
  };

  *itf += 2;
  memcpy(dst, descriptor, TUD_CDC_NCM_DESC_LEN);
  return TUD_CDC_NCM_DESC_LEN;
}

// -----------------------------------------------------------------------------
// TinyUSB Network Callbacks (called from TinyUSB task context)
// -----------------------------------------------------------------------------
extern "C" void tud_network_init_cb(void) {
  s_ncm_link_up = true;
}

extern "C" bool tud_network_recv_cb(const uint8_t* src, uint16_t size) {
  if (s_usb_netif != nullptr && src != nullptr && size > 0) {
    // Allocate a copy for esp_netif_receive (lwIP will free via rx_free callback)
    void* buf = malloc(size);
    if (buf != nullptr) {
      memcpy(buf, src, size);
      esp_netif_receive(s_usb_netif, buf, size, nullptr);
    }
  }
  tud_network_recv_renew();
  return true;
}

extern "C" uint16_t tud_network_xmit_cb(uint8_t* dst, void* ref, uint16_t arg) {
  if (dst == nullptr || ref == nullptr || arg == 0) {
    return 0;
  }
  memcpy(dst, ref, arg);
  return arg;
}

// -----------------------------------------------------------------------------
// esp_netif Custom I/O Driver Glue (lwIP <-> TinyUSB NCM)
// -----------------------------------------------------------------------------
struct usb_ncm_driver_t {
  esp_netif_driver_base_t base;
};

static usb_ncm_driver_t s_driver;

static void usb_ncm_free_rx_buffer(void* h, void* buffer) {
  (void)h;
  free(buffer);
}

static uint8_t s_tx_scratch[CFG_TUD_NET_MTU];

// ESP-IDF's precompiled dhcpserver.c unconditionally appends DHCP Option 6 (DNS
// Server = server IP) in its fallback branch even when OFFER_DNS is disabled
// (IDFGH-18413). Advertising a non-routing DNS server on a USB Ethernet adapter
// causes Windows to stall DNS lookups against 192.168.7.1. Strip Option 3
// (Router) and Option 6 (DNS Server) from outgoing DHCP replies and recompute
// the IPv4 UDP checksum.
static bool sanitize_dhcp_reply(const uint8_t* src, size_t len, uint8_t* dst) {
  // Minimum Ethernet (14) + IPv4 (20) + UDP (8) + BOOTP/DHCP magic (240)
  if (len < 282 || len > CFG_TUD_NET_MTU) {
    return false;
  }
  // EtherType == IPv4 (0x0800)
  if (src[12] != 0x08 || src[13] != 0x00) {
    return false;
  }
  const uint8_t* ip = src + 14;
  if ((ip[0] >> 4) != 4 || ip[9] != 17) {
    return false;
  }
  const size_t ihl = (size_t)(ip[0] & 0x0F) * 4u;
  const size_t ip_total_len = ((size_t)ip[2] << 8) | ip[3];
  if (ihl < 20 || (14u + ip_total_len) > len || ip_total_len < (ihl + 8u + 240u)) {
    return false;
  }
  const uint8_t* udp = ip + ihl;
  const uint16_t src_port = ((uint16_t)udp[0] << 8) | udp[1];
  const uint16_t dst_port = ((uint16_t)udp[2] << 8) | udp[3];
  const size_t udp_len = ((size_t)udp[4] << 8) | udp[5];
  if (src_port != 67 || dst_port != 68 || udp_len < (8u + 240u) || (ihl + udp_len) > ip_total_len) {
    return false;
  }
  const uint8_t* dhcp = udp + 8;
  // BOOTREPLY (2) + RFC 2132 magic cookie 99.130.83.99
  if (dhcp[0] != 2 || dhcp[236] != 0x63 || dhcp[237] != 0x82 || dhcp[238] != 0x53 || dhcp[239] != 0x63) {
    return false;
  }

  memcpy(dst, src, len);
  uint8_t* d_ip = dst + 14;
  uint8_t* d_udp = d_ip + ihl;
  uint8_t* opts = d_udp + 8 + 240;
  const size_t opts_len = udp_len - 8u - 240u;

  size_t rd = 0;
  size_t wr = 0;
  bool stripped = false;
  while (rd < opts_len) {
    uint8_t code = opts[rd];
    if (code == 0xFF) {  // END
      opts[wr++] = 0xFF;
      break;
    }
    if (code == 0x00) {  // PAD
      opts[wr++] = 0x00;
      rd++;
      continue;
    }
    if ((rd + 1u) >= opts_len) {
      break;
    }
    uint8_t olen = opts[rd + 1u];
    if ((rd + 2u + olen) > opts_len) {
      break;
    }
    if (code == 3 || code == 6) {  // Option 3: Router, Option 6: DNS Server
      stripped = true;
      rd += 2u + olen;
    } else {
      if (wr != rd) {
        memmove(opts + wr, opts + rd, 2u + olen);
      }
      wr += 2u + olen;
      rd += 2u + olen;
    }
  }

  if (!stripped) {
    return false;
  }
  if (wr < opts_len) {
    memset(opts + wr, 0, opts_len - wr);
  }

  // Recompute IPv4 UDP checksum (IPv4 header length & checksum are unchanged)
  d_udp[6] = 0;
  d_udp[7] = 0;
  uint32_t sum = 0;
  for (size_t i = 12; i < 20; i += 2) {
    sum += ((uint32_t)d_ip[i] << 8) | d_ip[i + 1];
  }
  sum += 17u;  // IPPROTO_UDP
  sum += (uint32_t)udp_len;
  for (size_t i = 0; (i + 1u) < udp_len; i += 2) {
    sum += ((uint32_t)d_udp[i] << 8) | d_udp[i + 1];
  }
  if (udp_len & 1u) {
    sum += (uint32_t)d_udp[udp_len - 1u] << 8;
  }
  while (sum >> 16) {
    sum = (sum & 0xFFFFu) + (sum >> 16);
  }
  uint16_t csum = (uint16_t)(~sum & 0xFFFFu);
  if (csum == 0) {
    csum = 0xFFFFu;
  }
  d_udp[6] = (uint8_t)(csum >> 8);
  d_udp[7] = (uint8_t)(csum & 0xFF);
  return true;
}

static esp_err_t usb_ncm_transmit(void* h, void* buffer, size_t len) {
  (void)h;
  if (!tud_mounted() || buffer == nullptr || len == 0 || len > CFG_TUD_NET_MTU) {
    return ESP_OK;
  }

  if (s_tx_mutex && xSemaphoreTake(s_tx_mutex, pdMS_TO_TICKS(10)) != pdTRUE) {
    return ESP_ERR_TIMEOUT;
  }

  void* tx_buf = buffer;
  if (sanitize_dhcp_reply(reinterpret_cast<const uint8_t*>(buffer), len, s_tx_scratch)) {
    tx_buf = s_tx_scratch;
  }

  // Wait briefly for TinyUSB TX buffer readiness
  uint32_t wait_start = millis();
  while (!tud_network_can_xmit(len)) {
    if (!tud_mounted() || (millis() - wait_start) > 10) {
      if (s_tx_mutex) xSemaphoreGive(s_tx_mutex);
      return ESP_OK;
    }
    vTaskDelay(1);
  }

  tud_network_xmit(tx_buf, (uint16_t)len);

  if (s_tx_mutex) {
    xSemaphoreGive(s_tx_mutex);
  }
  return ESP_OK;
}

static esp_err_t usb_ncm_post_attach(esp_netif_t* esp_netif, void* args) {
  usb_ncm_driver_t* drv = (usb_ncm_driver_t*)args;
  drv->base.netif = esp_netif;

  const esp_netif_driver_ifconfig_t driver_ifconfig = {
      .handle = drv,
      .transmit = usb_ncm_transmit,
      .transmit_wrap = nullptr,
      .driver_free_rx_buffer = usb_ncm_free_rx_buffer,
  };

  return esp_netif_set_driver_config(esp_netif, &driver_ifconfig);
}

// -----------------------------------------------------------------------------
// USBNcmNetif Class Implementation
// -----------------------------------------------------------------------------
USBNcmNetif::USBNcmNetif() {
  // Derive deterministic locally-administered MAC addresses from chip base MAC
  uint8_t base_mac[6] = {};
  if (esp_efuse_mac_get_default(base_mac) == ESP_OK) {
    memcpy(s_device_mac, base_mac, 6);
    s_device_mac[0] = (s_device_mac[0] | 0x02) & 0xFE;  // Locally administered, unicast
    memcpy(tud_network_mac_address, s_device_mac, 6);
    tud_network_mac_address[5] ^= 0x01;  // Distinct host-side MAC for USB NCM descriptor
  }

  snprintf(s_mac_str, sizeof(s_mac_str), "%02X%02X%02X%02X%02X%02X",
           tud_network_mac_address[0], tud_network_mac_address[1], tud_network_mac_address[2],
           tud_network_mac_address[3], tud_network_mac_address[4], tud_network_mac_address[5]);

  // Register NCM as custom TinyUSB interface BEFORE app_main() calls USB.begin()
  tinyusb_enable_interface(USB_INTERFACE_CUSTOM, TUD_CDC_NCM_DESC_LEN, load_ncm_descriptor);
}

bool USBNcmNetif::begin(IPAddress local_ip, IPAddress subnet) {
  _local_ip = local_ip;
  _subnet = subnet;

  if (s_tx_mutex == nullptr) {
    s_tx_mutex = xSemaphoreCreateMutex();
  }

  // Ensure TinyUSB is started (no-op if already started by ARDUINO_USB_ON_BOOT)
  USB.productName("TaktLight ESP-NOW Bridge");
  USB.manufacturerName("Another German Engineer");
  USB.begin();

  // Initialize TCP/IP stack & default event loop (safe if already initialized)
  esp_err_t err = esp_netif_init();
  if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
    return false;
  }
  err = esp_event_loop_create_default();
  if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
    return false;
  }

  // Configure static IPv4 + DHCP server on the USB-NCM Ethernet netif
  // Leave gw = 0.0.0.0 so neither lwIP nor DHCP advertises this USB link as a gateway.
  esp_netif_ip_info_t ip_info = {};
  ip_info.ip.addr = (uint32_t)local_ip;
  ip_info.gw.addr = 0;
  ip_info.netmask.addr = (uint32_t)subnet;

  esp_netif_inherent_config_t base_cfg = ESP_NETIF_INHERENT_DEFAULT_ETH();
  base_cfg.flags = (esp_netif_flags_t)(ESP_NETIF_DHCP_SERVER | ESP_NETIF_FLAG_AUTOUP);
  base_cfg.ip_info = &ip_info;
  base_cfg.get_ip_event = 0;
  base_cfg.lost_ip_event = 0;
  base_cfg.if_key = "USB_NCM";
  base_cfg.if_desc = "usb_ncm";
  base_cfg.route_prio = 60;

  esp_netif_config_t netif_cfg = {
      .base = &base_cfg,
      .driver = nullptr,
      .stack = ESP_NETIF_NETSTACK_DEFAULT_ETH,
  };

  _netif = esp_netif_new(&netif_cfg);
  if (_netif == nullptr) {
    return false;
  }
  s_usb_netif = _netif;

  esp_netif_set_mac(_netif, s_device_mac);

  s_driver.base.post_attach = usb_ncm_post_attach;
  if (esp_netif_attach(_netif, &s_driver) != ESP_OK) {
    return false;
  }

  // Configure DHCP lease range (e.g. 192.168.7.2 .. 192.168.7.10)
  esp_netif_dhcps_stop(_netif);
  esp_netif_set_ip_info(_netif, &ip_info);

  dhcps_lease_t lease = {};
  lease.enable = true;
  lease.start_ip.addr = (uint32_t)IPAddress(local_ip[0], local_ip[1], local_ip[2], 2);
  lease.end_ip.addr = (uint32_t)IPAddress(local_ip[0], local_ip[1], local_ip[2], 10);
  esp_netif_dhcps_option(_netif, ESP_NETIF_OP_SET, ESP_NETIF_REQUESTED_IP_ADDRESS, &lease, sizeof(lease));

  // Do not advertise default router/DNS so Windows keeps normal internet routing intact
  uint8_t offer_router = 0;
  esp_netif_dhcps_option(_netif, ESP_NETIF_OP_SET, ESP_NETIF_ROUTER_SOLICITATION_ADDRESS, &offer_router, sizeof(offer_router));

  // Bring interface up & start DHCP server
  esp_netif_action_start(_netif, nullptr, 0, nullptr);
  esp_netif_action_connected(_netif, nullptr, 0, nullptr);
  esp_netif_dhcps_start(_netif);

  if (tud_mounted()) {
    tud_network_link_state(0, true);
  }

  return true;
}

bool USBNcmNetif::isLinkUp() const {
  return s_ncm_link_up && tud_mounted();
}

const uint8_t* USBNcmNetif::macAddress() const {
  return s_device_mac;
}
