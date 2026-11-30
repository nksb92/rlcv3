/**
 * @file ncm_device_win11.c
 * @brief Windows 11 UsbNcm.sys-compatible override for TinyUSB's CDC-NCM driver.
 *
 * Fixes two issues vs. precompiled ESP32 Arduino Core 3.3.3 TinyUSB NCM:
 *   1. Reports wNdbInDivisor=4 and wNdbOutDivisor=4 (required by Windows 11
 *      UsbNcm.sys 10.0.26100+; divisor=1 fails with Code 10 / 0xC0000483).
 *   2. Sends CONNECTION_SPEED_CHANGE before NETWORK_CONNECTION(1) so Windows
 *      reports 12 Mbps link speed instead of 0 bps, and uses double-buffered
 *      RX NTBs so the USB OUT endpoint is re-armed immediately on arrival.
 */

#include "tusb_option.h"

#if CFG_TUD_ENABLED && CFG_TUD_NCM

#include <string.h>
#include "device/usbd.h"
#include "device/usbd_pvt.h"
#include "class/net/net_device.h"
#include "class/net/ncm.h"

#define NCM_IN_DIVISOR   4u
#define NCM_OUT_DIVISOR  4u
#define NCM_ALIGN4(x)    (((x) + 3u) & ~3u)
#define NCM_RX_BUF_COUNT 2u

static const ntb_parameters_t ntb_parameters = {
    .wLength                 = sizeof(ntb_parameters_t),
    .bmNtbFormatsSupported   = 0x0001,  // 16-bit NTB
    .dwNtbInMaxSize          = CFG_TUD_NCM_IN_NTB_MAX_SIZE,
    .wNdbInDivisor           = NCM_IN_DIVISOR,
    .wNdbInPayloadRemainder  = 0,
    .wNdbInAlignment         = 4,
    .wReserved               = 0,
    .dwNtbOutMaxSize         = CFG_TUD_NCM_OUT_NTB_MAX_SIZE,
    .wNdbOutDivisor          = NCM_OUT_DIVISOR,
    .wNdbOutPayloadRemainder = 0,
    .wNdbOutAlignment        = 4,
    .wNtbOutMaxDatagrams     = CFG_TUD_NCM_OUT_MAX_DATAGRAMS_PER_NTB,
};

typedef enum {
  NOTIFY_NONE = 0,
  NOTIFY_SPEED_CHANGE,
  NOTIFY_CONN_STATUS,
} ncm_notify_state_t;

typedef struct {
  uint8_t rhport;
  uint8_t itf_num;
  uint8_t itf_data_alt;
  uint8_t ep_notif;
  uint8_t ep_in;
  uint8_t ep_out;

  bool link_up;
  ncm_notify_state_t notify_state;

  uint16_t max_datagram_size;
  uint32_t ntb_in_max_size;
  uint16_t xmit_seq;
  bool xmit_busy;

  // Double-buffered RX state
  uint8_t rx_usb_idx;       // Buffer currently owned by USB OUT DMA
  bool rx_usb_busy;
  bool rx_processing;
  uint8_t rx_proc_idx;      // Buffer currently being parsed/delivered
  uint16_t rx_proc_len;
  uint16_t rx_ndp_offset;
  uint16_t rx_dg_index;
} ncm_state_t;

static ncm_state_t s_ncm;

CFG_TUD_MEM_SECTION CFG_TUD_MEM_ALIGN static xmit_ntb_t s_xmit_ntb;
CFG_TUD_MEM_SECTION CFG_TUD_MEM_ALIGN static recv_ntb_t s_recv_ntb[NCM_RX_BUF_COUNT];
CFG_TUD_MEM_SECTION CFG_TUD_MEM_ALIGN static ncm_notify_t s_notify_buf;

static void send_notification(void) {
  if (s_ncm.ep_notif == 0 || usbd_edpt_busy(s_ncm.rhport, s_ncm.ep_notif)) {
    return;
  }

  if (s_ncm.notify_state == NOTIFY_SPEED_CHANGE) {
    memset(&s_notify_buf, 0, sizeof(s_notify_buf));
    s_notify_buf.header.bmRequestType = 0xA1;
    s_notify_buf.header.bRequest = 0x2A;  // CONNECTION_SPEED_CHANGE
    s_notify_buf.header.wValue = 0;
    s_notify_buf.header.wIndex = s_ncm.itf_num;
    s_notify_buf.header.wLength = 8;
    uint32_t speed = (tud_speed_get() == TUSB_SPEED_HIGH) ? 480000000u : 12000000u;
    s_notify_buf.downlink = speed;
    s_notify_buf.uplink = speed;
    s_ncm.notify_state = NOTIFY_CONN_STATUS;
    usbd_edpt_xfer(s_ncm.rhport, s_ncm.ep_notif, (uint8_t*)&s_notify_buf, sizeof(ncm_notify_t));
  } else if (s_ncm.notify_state == NOTIFY_CONN_STATUS) {
    memset(&s_notify_buf, 0, sizeof(s_notify_buf));
    s_notify_buf.header.bmRequestType = 0xA1;
    s_notify_buf.header.bRequest = 0x00;  // NETWORK_CONNECTION
    s_notify_buf.header.wValue = s_ncm.link_up ? 1 : 0;
    s_notify_buf.header.wIndex = s_ncm.itf_num;
    s_notify_buf.header.wLength = 0;
    s_ncm.notify_state = NOTIFY_NONE;
    usbd_edpt_xfer(s_ncm.rhport, s_ncm.ep_notif, (uint8_t*)&s_notify_buf, sizeof(tusb_control_request_t));
  }
}

static void arm_recv(void) {
  if (s_ncm.ep_out == 0 || s_ncm.itf_data_alt != 1 || s_ncm.rx_usb_busy) {
    return;
  }
  // Pick a buffer not currently being processed
  uint8_t next_idx = s_ncm.rx_processing ? (uint8_t)(s_ncm.rx_proc_idx ^ 1u) : s_ncm.rx_usb_idx;
  if (!usbd_edpt_busy(s_ncm.rhport, s_ncm.ep_out)) {
    s_ncm.rx_usb_idx = next_idx;
    s_ncm.rx_usb_busy = true;
    usbd_edpt_xfer(s_ncm.rhport, s_ncm.ep_out, s_recv_ntb[next_idx].data, sizeof(s_recv_ntb[0].data));
  }
}

static void dispatch_next_rx_datagram(void) {
  while (s_ncm.rx_processing) {
    const uint8_t* base = s_recv_ntb[s_ncm.rx_proc_idx].data;
    if (s_ncm.rx_ndp_offset == 0 ||
        (size_t)s_ncm.rx_ndp_offset + sizeof(ndp16_t) > s_ncm.rx_proc_len) {
      s_ncm.rx_processing = false;
      arm_recv();
      return;
    }

    const ndp16_t* ndp = (const ndp16_t*)(base + s_ncm.rx_ndp_offset);
    if ((ndp->dwSignature != NDP16_SIGNATURE_NCM0 && ndp->dwSignature != NDP16_SIGNATURE_NCM1) ||
        ndp->wLength < sizeof(ndp16_t) + sizeof(ndp16_datagram_t)) {
      s_ncm.rx_processing = false;
      arm_recv();
      return;
    }

    uint16_t max_entries = (ndp->wLength - sizeof(ndp16_t)) / sizeof(ndp16_datagram_t);
    const ndp16_datagram_t* dgs = (const ndp16_datagram_t*)((const uint8_t*)ndp + sizeof(ndp16_t));

    if (s_ncm.rx_dg_index >= max_entries) {
      if (ndp->wNextNdpIndex != 0 && ndp->wNextNdpIndex != s_ncm.rx_ndp_offset) {
        s_ncm.rx_ndp_offset = ndp->wNextNdpIndex;
        s_ncm.rx_dg_index = 0;
        continue;
      }
      s_ncm.rx_processing = false;
      arm_recv();
      return;
    }

    ndp16_datagram_t dg = dgs[s_ncm.rx_dg_index++];
    if (dg.wDatagramIndex == 0 || dg.wDatagramLength == 0) {
      if (ndp->wNextNdpIndex != 0 && ndp->wNextNdpIndex != s_ncm.rx_ndp_offset) {
        s_ncm.rx_ndp_offset = ndp->wNextNdpIndex;
        s_ncm.rx_dg_index = 0;
        continue;
      }
      s_ncm.rx_processing = false;
      arm_recv();
      return;
    }

    if ((uint32_t)dg.wDatagramIndex + (uint32_t)dg.wDatagramLength <= s_ncm.rx_proc_len) {
      tud_network_recv_cb(base + dg.wDatagramIndex, dg.wDatagramLength);
      return;
    }
  }
}

// -----------------------------------------------------------------------------
// Public TinyUSB Network Application API
// -----------------------------------------------------------------------------
void tud_network_recv_renew(void) {
  if (s_ncm.rx_processing) {
    dispatch_next_rx_datagram();
  } else {
    arm_recv();
  }
}

bool tud_network_can_xmit(uint16_t size) {
  if (s_ncm.ep_in == 0 || s_ncm.itf_data_alt != 1 || s_ncm.xmit_busy) {
    return false;
  }
  uint16_t hdr_len = (uint16_t)NCM_ALIGN4(sizeof(nth16_t) + sizeof(ndp16_t) + 2u * sizeof(ndp16_datagram_t));
  if ((uint32_t)hdr_len + (uint32_t)size > s_ncm.ntb_in_max_size) {
    return false;
  }
  return !usbd_edpt_busy(s_ncm.rhport, s_ncm.ep_in);
}

void tud_network_xmit(void* ref, uint16_t arg) {
  if (!tud_network_can_xmit(arg)) {
    return;
  }

  const uint16_t ndp_offset = (uint16_t)NCM_ALIGN4(sizeof(nth16_t));
  const uint16_t ndp_len = (uint16_t)(sizeof(ndp16_t) + 2u * sizeof(ndp16_datagram_t));
  const uint16_t dg_offset = (uint16_t)NCM_ALIGN4(ndp_offset + ndp_len);

  uint16_t frame_len = tud_network_xmit_cb(s_xmit_ntb.data + dg_offset, ref, arg);
  if (frame_len == 0) {
    return;
  }

  uint16_t block_len = dg_offset + frame_len;
  if (block_len > s_ncm.ntb_in_max_size) {
    return;
  }

  memset(s_xmit_ntb.data, 0, dg_offset);

  nth16_t* nth = (nth16_t*)s_xmit_ntb.data;
  nth->dwSignature   = NTH16_SIGNATURE;
  nth->wHeaderLength = sizeof(nth16_t);
  nth->wSequence     = s_ncm.xmit_seq++;
  nth->wBlockLength  = block_len;
  nth->wNdpIndex     = ndp_offset;

  ndp16_t* ndp = (ndp16_t*)(s_xmit_ntb.data + ndp_offset);
  ndp->dwSignature   = NDP16_SIGNATURE_NCM0;
  ndp->wLength       = ndp_len;
  ndp->wNextNdpIndex = 0;

  ndp16_datagram_t* dg = (ndp16_datagram_t*)((uint8_t*)ndp + sizeof(ndp16_t));
  dg[0].wDatagramIndex  = dg_offset;
  dg[0].wDatagramLength = frame_len;
  dg[1].wDatagramIndex  = 0;
  dg[1].wDatagramLength = 0;

  s_ncm.xmit_busy = true;
  usbd_edpt_xfer(s_ncm.rhport, s_ncm.ep_in, s_xmit_ntb.data, block_len);
}

void tud_network_link_state(uint8_t rhport, bool is_up) {
  (void)rhport;
  s_ncm.link_up = is_up;
  s_ncm.notify_state = is_up ? NOTIFY_SPEED_CHANGE : NOTIFY_CONN_STATUS;
  send_notification();
}

// -----------------------------------------------------------------------------
// TinyUSB USBD Class Driver Callbacks
// -----------------------------------------------------------------------------
void netd_init(void) {
  memset(&s_ncm, 0, sizeof(s_ncm));
  s_ncm.max_datagram_size = CFG_TUD_NET_MTU;
  s_ncm.ntb_in_max_size = CFG_TUD_NCM_IN_NTB_MAX_SIZE;
  s_ncm.link_up = true;
}

bool netd_deinit(void) {
  return true;
}

void netd_reset(uint8_t rhport) {
  (void)rhport;
  netd_init();
}

uint16_t netd_open(uint8_t rhport, tusb_desc_interface_t const* itf_desc, uint16_t max_len) {
  if (itf_desc->bInterfaceClass != TUSB_CLASS_CDC ||
      itf_desc->bInterfaceSubClass != CDC_COMM_SUBCLASS_NETWORK_CONTROL_MODEL) {
    return 0;
  }

  uint16_t drv_len = sizeof(tusb_desc_interface_t);
  uint8_t const* p_desc = tu_desc_next(itf_desc);
  uint8_t const* p_end = ((uint8_t const*)itf_desc) + max_len;

  s_ncm.rhport = rhport;
  s_ncm.itf_num = itf_desc->bInterfaceNumber;
  s_ncm.itf_data_alt = 0;

  while (p_desc < p_end && tu_desc_type(p_desc) != TUSB_DESC_INTERFACE) {
    if (tu_desc_type(p_desc) == TUSB_DESC_ENDPOINT) {
      tusb_desc_endpoint_t const* ep = (tusb_desc_endpoint_t const*)p_desc;
      if (usbd_edpt_open(rhport, ep)) {
        s_ncm.ep_notif = ep->bEndpointAddress;
      }
    }
    drv_len += tu_desc_len(p_desc);
    p_desc = tu_desc_next(p_desc);
  }

  if (p_desc < p_end && tu_desc_type(p_desc) == TUSB_DESC_INTERFACE) {
    tusb_desc_interface_t const* data_itf0 = (tusb_desc_interface_t const*)p_desc;
    if (data_itf0->bInterfaceClass == TUSB_CLASS_CDC_DATA) {
      drv_len += tu_desc_len(p_desc);
      p_desc = tu_desc_next(p_desc);
    }
  }

  if (p_desc < p_end && tu_desc_type(p_desc) == TUSB_DESC_INTERFACE) {
    tusb_desc_interface_t const* data_itf1 = (tusb_desc_interface_t const*)p_desc;
    if (data_itf1->bInterfaceClass == TUSB_CLASS_CDC_DATA && data_itf1->bAlternateSetting == 1) {
      drv_len += tu_desc_len(p_desc);
      p_desc = tu_desc_next(p_desc);

      if (usbd_open_edpt_pair(rhport, p_desc, 2, TUSB_XFER_BULK, &s_ncm.ep_out, &s_ncm.ep_in)) {
        drv_len += 2u * sizeof(tusb_desc_endpoint_t);
      }
    }
  }

  return drv_len;
}

bool netd_control_xfer_cb(uint8_t rhport, uint8_t stage, tusb_control_request_t const* request) {
  if (stage != CONTROL_STAGE_SETUP) {
    return true;
  }

  if (request->bmRequestType_bit.type == TUSB_REQ_TYPE_STANDARD) {
    if (request->bRequest == TUSB_REQ_SET_INTERFACE && request->wIndex == (uint16_t)(s_ncm.itf_num + 1)) {
      s_ncm.itf_data_alt = (uint8_t)request->wValue;
      if (s_ncm.itf_data_alt == 1) {
        s_ncm.xmit_busy = false;
        s_ncm.rx_usb_busy = false;
        s_ncm.rx_processing = false;
        s_ncm.link_up = true;
        tud_network_init_cb();
        s_ncm.notify_state = NOTIFY_SPEED_CHANGE;
        send_notification();
        arm_recv();
      }
      return tud_control_status(rhport, request);
    }
    if (request->bRequest == TUSB_REQ_GET_INTERFACE && request->wIndex == (uint16_t)(s_ncm.itf_num + 1)) {
      return tud_control_xfer(rhport, request, &s_ncm.itf_data_alt, 1);
    }
    return false;
  }

  if (request->bmRequestType_bit.type == TUSB_REQ_TYPE_CLASS) {
    switch (request->bRequest) {
      case NCM_GET_NTB_PARAMETERS:
        return tud_control_xfer(rhport, request, (void*)(uintptr_t)&ntb_parameters, sizeof(ntb_parameters));

      case NCM_GET_NTB_INPUT_SIZE:
        return tud_control_xfer(rhport, request, &s_ncm.ntb_in_max_size, sizeof(s_ncm.ntb_in_max_size));

      case NCM_SET_NTB_INPUT_SIZE: {
        static uint32_t new_size = CFG_TUD_NCM_IN_NTB_MAX_SIZE;
        if (request->wLength == sizeof(uint32_t)) {
          tud_control_xfer(rhport, request, &new_size, sizeof(new_size));
          if (new_size >= 2048 && new_size <= CFG_TUD_NCM_IN_NTB_MAX_SIZE) {
            s_ncm.ntb_in_max_size = new_size;
          }
          return true;
        }
        return tud_control_status(rhport, request);
      }

      case NCM_GET_NTB_FORMAT: {
        static uint16_t fmt = 0;  // 0 = NTB-16
        return tud_control_xfer(rhport, request, &fmt, sizeof(fmt));
      }

      case NCM_SET_NTB_FORMAT:
        return tud_control_status(rhport, request);

      case NCM_GET_MAX_DATAGRAM_SIZE:
        return tud_control_xfer(rhport, request, &s_ncm.max_datagram_size, sizeof(s_ncm.max_datagram_size));

      case NCM_SET_MAX_DATAGRAM_SIZE:
        return tud_control_status(rhport, request);

      case NCM_GET_CRC_MODE: {
        static uint16_t crc_mode = 0;  // 0 = no CRC
        return tud_control_xfer(rhport, request, &crc_mode, sizeof(crc_mode));
      }

      case NCM_SET_CRC_MODE:
      case NCM_SET_ETHERNET_PACKET_FILTER:
      case NCM_SET_ETHERNET_MULTICAST_FILTERS:
        return tud_control_status(rhport, request);

      default:
        return false;
    }
  }

  return false;
}

bool netd_xfer_cb(uint8_t rhport, uint8_t ep_addr, xfer_result_t result, uint32_t xferred_bytes) {
  (void)rhport;

  if (ep_addr == s_ncm.ep_notif) {
    if (s_ncm.notify_state != NOTIFY_NONE) {
      send_notification();
    }
    return true;
  }

  if (ep_addr == s_ncm.ep_in) {
    s_ncm.xmit_busy = false;
    return true;
  }

  if (ep_addr == s_ncm.ep_out) {
    uint8_t completed_idx = s_ncm.rx_usb_idx;
    s_ncm.rx_usb_busy = false;

    if (result == XFER_RESULT_SUCCESS && xferred_bytes >= sizeof(nth16_t)) {
      const nth16_t* nth = &s_recv_ntb[completed_idx].nth;
      if (nth->dwSignature == NTH16_SIGNATURE &&
          nth->wHeaderLength == sizeof(nth16_t) &&
          nth->wNdpIndex != 0 &&
          nth->wNdpIndex < xferred_bytes) {
        s_ncm.rx_proc_idx = completed_idx;
        s_ncm.rx_proc_len = (uint16_t)xferred_bytes;
        s_ncm.rx_ndp_offset = nth->wNdpIndex;
        s_ncm.rx_dg_index = 0;
        s_ncm.rx_processing = true;

        // Immediately re-arm USB OUT on the alternate buffer before parsing
        arm_recv();
        dispatch_next_rx_datagram();
        return true;
      }
    }
    arm_recv();
    return true;
  }

  return true;
}

#endif  // CFG_TUD_ENABLED && CFG_TUD_NCM
