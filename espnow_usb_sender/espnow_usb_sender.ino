/**
 * @file espnow_usb_sender.ino
 * @brief ESP32-S3 USB-Ethernet (CDC-NCM) to ESP-NOW v2.0 DMX512 Broadcast Bridge.
 *
 * Emulates a native USB Ethernet adapter (CDC-NCM + DHCP server at 192.168.7.1/24)
 * so TaktLight on the PC can stream Art-Net v4 (UDP 6454) and/or sACN E1.31 (UDP 5568)
 * directly over USB with zero router latency.
 *
 * Incoming DMX universes are packed 2 per ESP-NOW v2.0 broadcast frame (1036 bytes <= 1470 B),
 * transmitted at 24 Mbps PHY rate (configurable) on a fixed 2.4 GHz RF channel (no Wi-Fi AP/router).
 *
 * Arduino IDE Board Settings (ESP32-S3, ESP32 Core 3.3.3+):
 *   - Board:            ESP32S3 Dev Module (or your ESP32-S3 board)
 *   - USB Mode:         USB-OTG (TinyUSB)
 *   - USB CDC On Boot:  Enabled (for serial debug / live commands)
 *
 * Serial Monitor Commands (115200 baud):
 *   - 'c<1-13>' : Switch ESP-NOW RF channel (e.g. c6)
 *   - 'd'       : Toggle double-send redundancy (OFF/ON)
 *   - 'r0'..'r4': Set PHY rate (r0=6M, r1=12M, r2=24M, r3=36M, r4=54M)
 *   - 's'       : Print current status
 */

#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <lwip/sockets.h>
#include <lwip/netdb.h>
#include <lwip/inet.h>
#include <errno.h>

#include "espnow_dmx_protocol.h"
#include "usb_ncm_netif.h"

// =============================================================================
// Configuration
// =============================================================================
static const IPAddress USB_BRIDGE_IP(192, 168, 7, 1);
static const IPAddress USB_BRIDGE_SUBNET(255, 255, 255, 0);

static constexpr uint16_t ARTNET_PORT = 6454;
static constexpr uint16_t DIAG_PORT = 6455;
static constexpr uint16_t SACN_PORT = 5568;
static constexpr uint16_t SACN_MAX_MULTICAST_UNIVERSES = 16;  // Joins 239.255.0.1 .. 239.255.0.16

static constexpr uint8_t MAX_TRACKED_UNIVERSES = 16;
static constexpr uint32_t FRAME_FLUSH_TIMEOUT_US = 2000;  // 2 ms fallback flush if no ArtSync
static constexpr uint32_t REDUNDANT_GAP_US = 400;         // Time-diversity spacing for double-send

static const uint8_t BROADCAST_MAC[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

// Global USB-NCM instance (constructor registers TinyUSB NCM before USB.begin())
USBNcmNetif usbEth;

// =============================================================================
// Runtime State & Telemetry
// =============================================================================
static uint8_t g_rf_channel = ESPNOW_DMX_DEFAULT_CHANNEL;
static wifi_phy_rate_t g_phy_rate = WIFI_PHY_RATE_12M;
static bool g_double_send = true;
static uint16_t g_frame_id = 0;

struct UniverseSlot {
  bool used = false;
  bool dirty = false;
  uint16_t universe = 0;  // 0-based
  uint8_t dmx[ESPNOW_DMX_UNIVERSE_SIZE] = {};
};

static UniverseSlot g_slots[MAX_TRACKED_UNIVERSES];
static bool g_has_dirty = false;
static uint32_t g_last_rx_us = 0;

static int g_artnet_sock = -1;
static int g_sacn_sock = -1;
static int g_diag_sock = -1;

// Telemetry counters (cumulative totals for UDP diag + 1-second deltas for Serial)
static uint32_t g_total_artnet_rx = 0;
static uint32_t g_total_sacn_rx = 0;
static uint32_t g_total_artsync_rx = 0;
static uint32_t g_total_espnow_tx = 0;
static uint32_t g_total_espnow_err = 0;
static volatile uint32_t g_total_espnow_cb_ok = 0;
static volatile uint32_t g_total_espnow_cb_fail = 0;

// Telemetry counters (printed every 1 second when Serial Monitor is attached)
static uint32_t g_stat_artnet_rx = 0;
static uint32_t g_stat_sacn_rx = 0;
static uint32_t g_stat_artsync_rx = 0;
static uint32_t g_stat_espnow_tx = 0;
static uint32_t g_stat_espnow_err = 0;
static volatile uint32_t g_stat_espnow_cb_ok = 0;
static volatile uint32_t g_stat_espnow_cb_fail = 0;
static uint32_t g_last_stat_ms = 0;

static inline bool serialReady() {
  return Serial && (Serial.availableForWrite() >= 64);
}

static void onEspNowSend(const esp_now_send_info_t* tx_info, esp_now_send_status_t status) {
  (void)tx_info;
  if (status == ESP_NOW_SEND_SUCCESS) {
    g_stat_espnow_cb_ok++;
    g_total_espnow_cb_ok++;
  } else {
    g_stat_espnow_cb_fail++;
    g_total_espnow_cb_fail++;
  }
}

// =============================================================================
// ESP-NOW Radio Setup (No Wi-Fi AP/Router Connection)
// =============================================================================
static const char* phyRateName(wifi_phy_rate_t rate) {
  switch (rate) {
    case WIFI_PHY_RATE_6M:  return "6 Mbps";
    case WIFI_PHY_RATE_12M: return "12 Mbps";
    case WIFI_PHY_RATE_24M: return "24 Mbps";
    case WIFI_PHY_RATE_36M: return "36 Mbps";
    case WIFI_PHY_RATE_54M: return "54 Mbps";
    default: return "Custom";
  }
}

static bool applyEspNowRate(wifi_phy_rate_t rate) {
  esp_now_rate_config_t rate_cfg = {};
  rate_cfg.phymode = WIFI_PHY_MODE_11G;
  rate_cfg.rate = rate;
  rate_cfg.ersu = false;
  rate_cfg.dcm = false;
  esp_err_t err = esp_now_set_peer_rate_config(BROADCAST_MAC, &rate_cfg);
  if (err == ESP_OK) {
    g_phy_rate = rate;
    return true;
  }
  Serial.printf("[ESP-NOW] Rate config failed: 0x%X\n", err);
  return false;
}

static bool setRfChannel(uint8_t ch) {
  if (ch < ESPNOW_DMX_MIN_CHANNEL || ch > ESPNOW_DMX_MAX_CHANNEL) {
    return false;
  }
  esp_err_t err = esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE);
  if (err != ESP_OK) {
    Serial.printf("[ESP-NOW] Channel %u failed: 0x%X\n", ch, err);
    return false;
  }
  g_rf_channel = ch;
  return true;
}

static bool initEspNowSender() {
  WiFi.persistent(false);
  WiFi.setAutoReconnect(false);
  WiFi.mode(WIFI_STA);
  uint32_t wait_start = millis();
  while (!WiFi.STA.started() && (millis() - wait_start) < 2000) {
    delay(10);
  }
  WiFi.disconnect(false, false);
  esp_wifi_set_ps(WIFI_PS_NONE);
  esp_wifi_set_protocol(WIFI_IF_STA, WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G | WIFI_PROTOCOL_11N);
  WiFi.setChannel(g_rf_channel);

  if (!setRfChannel(g_rf_channel)) {
    return false;
  }

  if (esp_now_init() != ESP_OK) {
    if (serialReady()) Serial.println("[ESP-NOW] esp_now_init() failed");
    return false;
  }

  esp_now_register_send_cb(onEspNowSend);

  esp_now_peer_info_t peer = {};
  memcpy(peer.peer_addr, BROADCAST_MAC, 6);
  peer.channel = 0;  // Follow current radio channel
  peer.ifidx = WIFI_IF_STA;
  peer.encrypt = false;

  if (esp_now_add_peer(&peer) != ESP_OK) {
    if (serialReady()) Serial.println("[ESP-NOW] Failed to add broadcast peer");
    return false;
  }

  applyEspNowRate(g_phy_rate);

  uint32_t ver = 0;
  esp_now_get_version(&ver);
  if (serialReady()) {
    Serial.printf("[ESP-NOW] Ready (v%lu.0, Ch %u, %s, DoubleSend=%s)\n",
                  (unsigned long)ver, g_rf_channel, phyRateName(g_phy_rate),
                  g_double_send ? "ON" : "OFF");
  }
  return true;
}

// =============================================================================
// Universe Buffer & Packed ESP-NOW v2.0 Transmission
// =============================================================================
static void updateUniverseData(uint16_t universe, const uint8_t* data, uint16_t len) {
  int slot_idx = -1;
  int free_idx = -1;

  for (int i = 0; i < MAX_TRACKED_UNIVERSES; i++) {
    if (g_slots[i].used && g_slots[i].universe == universe) {
      slot_idx = i;
      break;
    }
    if (!g_slots[i].used && free_idx < 0) {
      free_idx = i;
    }
  }

  if (slot_idx < 0) {
    if (free_idx < 0) {
      return;  // Max tracked universes reached
    }
    slot_idx = free_idx;
    g_slots[slot_idx].used = true;
    g_slots[slot_idx].universe = universe;
  }

  uint16_t copy_len = (len > ESPNOW_DMX_UNIVERSE_SIZE) ? ESPNOW_DMX_UNIVERSE_SIZE : len;
  memcpy(g_slots[slot_idx].dmx, data, copy_len);
  if (copy_len < ESPNOW_DMX_UNIVERSE_SIZE) {
    memset(g_slots[slot_idx].dmx + copy_len, 0, ESPNOW_DMX_UNIVERSE_SIZE - copy_len);
  }

  g_slots[slot_idx].dirty = true;
  g_has_dirty = true;
  g_last_rx_us = micros();
}

static void sendEspNowPacket(const espnow_dmx_packet_t& pkt) {
  size_t tx_len = espnow_dmx_packet_size(pkt.hdr.slot_count);
  esp_err_t err = esp_now_send(BROADCAST_MAC, reinterpret_cast<const uint8_t*>(&pkt), tx_len);
  if (err == ESP_OK) {
    g_stat_espnow_tx++;
    g_total_espnow_tx++;
  } else {
    g_stat_espnow_err++;
    g_total_espnow_err++;
  }
}

static void flushDirtyUniverses() {
  if (!g_has_dirty) {
    return;
  }

  // Collect dirty slot indices
  int dirty_indices[MAX_TRACKED_UNIVERSES];
  int dirty_count = 0;
  for (int i = 0; i < MAX_TRACKED_UNIVERSES; i++) {
    if (g_slots[i].used && g_slots[i].dirty) {
      dirty_indices[dirty_count++] = i;
      g_slots[i].dirty = false;
    }
  }
  g_has_dirty = false;

  if (dirty_count == 0) {
    return;
  }

  g_frame_id++;
  uint8_t passes = g_double_send ? 2 : 1;

  for (uint8_t pass = 0; pass < passes; pass++) {
    if (pass > 0) {
      delayMicroseconds(REDUNDANT_GAP_US);
    }
    for (int idx = 0; idx < dirty_count; idx += ESPNOW_DMX_MAX_SLOTS) {
      espnow_dmx_packet_t pkt = {};
      pkt.hdr.magic[0] = ESPNOW_DMX_MAGIC_0;
      pkt.hdr.magic[1] = ESPNOW_DMX_MAGIC_1;
      pkt.hdr.version = ESPNOW_DMX_PROTO_VERSION;
      pkt.hdr.frame_id = g_frame_id;
      pkt.hdr.reserved = 0;

      uint8_t count = (dirty_count - idx >= ESPNOW_DMX_MAX_SLOTS) ? ESPNOW_DMX_MAX_SLOTS : (dirty_count - idx);
      pkt.hdr.slot_count = count;

      bool is_last_pkt = (idx + count >= dirty_count);
      uint8_t flags = 0;
      if (is_last_pkt) flags |= ESPNOW_DMX_FLAG_SYNC;
      if (pass > 0) flags |= ESPNOW_DMX_FLAG_REDUNDANT;
      pkt.hdr.flags = flags;

      for (uint8_t s = 0; s < count; s++) {
        const UniverseSlot& slot = g_slots[dirty_indices[idx + s]];
        pkt.hdr.universe[s] = slot.universe;
        memcpy(pkt.data[s], slot.dmx, ESPNOW_DMX_UNIVERSE_SIZE);
      }

      sendEspNowPacket(pkt);
    }
  }
}

// =============================================================================
// Art-Net v4 (UDP 6454) & sACN E1.31 (UDP 5568) Parsers
// =============================================================================
static void sendArtPollReply(const sockaddr_in& dest) {
  uint8_t reply[239] = {};
  memcpy(reply + 0, "Art-Net\0", 8);
  reply[8] = 0x00;  // OpOutput / OpPollReply = 0x2100 LE
  reply[9] = 0x21;

  IPAddress ip = usbEth.localIP();
  reply[10] = ip[0];
  reply[11] = ip[1];
  reply[12] = ip[2];
  reply[13] = ip[3];

  reply[14] = ARTNET_PORT & 0xFF;
  reply[15] = (ARTNET_PORT >> 8) & 0xFF;

  reply[16] = 0x01;  // VersInfoH
  reply[17] = 0x00;  // VersInfoL
  reply[18] = 0x00;  // NetSwitch
  reply[19] = 0x00;  // SubSwitch
  reply[20] = 0xFF;  // OemHi
  reply[21] = 0xFF;  // OemLo
  reply[22] = 0x00;  // UbeaVersion
  reply[23] = 0xD0;  // Status1 (normal, RDM disabled)
  reply[24] = 'A';   // EstaManLo
  reply[25] = 'G';   // EstaManHi

  strncpy(reinterpret_cast<char*>(reply + 26), "TaktLight ESPNOW", 17);
  strncpy(reinterpret_cast<char*>(reply + 44), "TaktLight USB-ETH to ESP-NOW v2.0 Bridge", 63);
  strncpy(reinterpret_cast<char*>(reply + 108), "#0001 [0000] ESP-NOW v2.0 OK", 63);

  reply[172] = 0x00;  // NumPortsHi
  reply[173] = 0x04;  // NumPortsLo (4 ports per ArtPollReply standard)
  reply[174] = 0x80;  // PortTypes[0]: Output DMX512
  reply[175] = 0x80;
  reply[176] = 0x80;
  reply[177] = 0x80;
  reply[182] = 0x80;  // GoodOutput[0]: Data transmitted
  reply[183] = 0x80;
  reply[184] = 0x80;
  reply[185] = 0x80;
  reply[190] = 0x00;  // SwOut[0..3] = universes 0..3
  reply[191] = 0x01;
  reply[192] = 0x02;
  reply[193] = 0x03;

  const uint8_t* mac = usbEth.macAddress();
  memcpy(reply + 201, mac, 6);

  reply[207] = ip[0];  // BindIp
  reply[208] = ip[1];
  reply[209] = ip[2];
  reply[210] = ip[3];
  reply[211] = 1;      // BindIndex

  sockaddr_in target = dest;
  target.sin_port = htons(ARTNET_PORT);
  sendto(g_artnet_sock, reply, sizeof(reply), 0, reinterpret_cast<const sockaddr*>(&target), sizeof(target));
}

static void handleArtNetPacket(const uint8_t* buf, int len, const sockaddr_in& src) {
  if (len < 12 || memcmp(buf, "Art-Net\0", 8) != 0) {
    return;
  }

  uint16_t opcode = (uint16_t)buf[8] | ((uint16_t)buf[9] << 8);

  if (opcode == 0x5000 && len >= 18) {
    // ArtDmx
    uint16_t universe = (uint16_t)buf[14] | ((uint16_t)(buf[15] & 0x7F) << 8);
    uint16_t dmx_len = ((uint16_t)buf[16] << 8) | (uint16_t)buf[17];
    if (dmx_len > 0 && (18 + dmx_len) <= len) {
      updateUniverseData(universe, buf + 18, dmx_len);
      g_stat_artnet_rx++;
      g_total_artnet_rx++;
    }
  } else if (opcode == 0x5200) {
    // ArtSync: flush all pending universes immediately as one synchronized burst
    g_stat_artsync_rx++;
    g_total_artsync_rx++;
    flushDirtyUniverses();
  } else if (opcode == 0x2000) {
    // ArtPoll
    sendArtPollReply(src);
  }
}

static void handleSacnPacket(const uint8_t* buf, int len) {
  // Minimum E1.31 data packet: 126-byte header + at least 1 DMX channel
  if (len < 127) {
    return;
  }
  // Check ACN Packet Identifier "ASC-E1.17\0\0\0" at offset 4..15
  static const uint8_t ACN_ID[12] = {'A', 'S', 'C', '-', 'E', '1', '.', '1', '7', 0, 0, 0};
  if (memcmp(buf + 4, ACN_ID, 12) != 0) {
    return;
  }
  // Root Vector == VECTOR_ROOT_E131_DATA (0x00000004)
  if (buf[18] != 0x00 || buf[19] != 0x00 || buf[20] != 0x00 || buf[21] != 0x04) {
    return;
  }
  // Framing Vector == VECTOR_E131_DATA_PACKET (0x00000002)
  if (buf[40] != 0x00 || buf[41] != 0x00 || buf[42] != 0x00 || buf[43] != 0x02) {
    return;
  }
  // DMX Start Code at byte 125 must be 0x00
  if (buf[125] != 0x00) {
    return;
  }

  uint16_t sacn_universe = ((uint16_t)buf[113] << 8) | (uint16_t)buf[114];
  if (sacn_universe == 0) {
    return;
  }

  // Property value count (includes start code) at bytes 123..124
  uint16_t prop_count = ((uint16_t)buf[123] << 8) | (uint16_t)buf[124];
  if (prop_count < 2) {
    return;
  }
  uint16_t dmx_len = prop_count - 1;
  if ((126 + dmx_len) > len) {
    dmx_len = (uint16_t)(len - 126);
  }

  // Map sACN 1-based universe to 0-based internal universe
  updateUniverseData(sacn_universe - 1, buf + 126, dmx_len);
  g_stat_sacn_rx++;
  g_total_sacn_rx++;
}

// =============================================================================
// UDP Socket Initialization (Non-blocking lwIP sockets)
// =============================================================================
static int createUdpSocket(uint16_t port, bool join_sacn_multicast) {
  int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
  if (sock < 0) {
    Serial.printf("[UDP] Failed to create socket for port %u\n", port);
    return -1;
  }

  int opt = 1;
  setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
  setsockopt(sock, SOL_SOCKET, SO_BROADCAST, &opt, sizeof(opt));

  int rcvbuf = 16384;
  setsockopt(sock, SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof(rcvbuf));

  sockaddr_in addr = {};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(port);
  addr.sin_addr.s_addr = htonl(INADDR_ANY);

  if (bind(sock, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) < 0) {
    Serial.printf("[UDP] Bind failed on port %u (errno=%d)\n", port, errno);
    close(sock);
    return -1;
  }

  int flags = fcntl(sock, F_GETFL, 0);
  fcntl(sock, F_SETFL, flags | O_NONBLOCK);

  if (join_sacn_multicast) {
    for (uint16_t u = 1; u <= SACN_MAX_MULTICAST_UNIVERSES; u++) {
      ip_mreq mreq = {};
      IPAddress mcast(239, 255, (u >> 8) & 0xFF, u & 0xFF);
      mreq.imr_multiaddr.s_addr = (uint32_t)mcast;
      mreq.imr_interface.s_addr = (uint32_t)USB_BRIDGE_IP;
      setsockopt(sock, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mreq, sizeof(mreq));
    }
  }

  return sock;
}

// =============================================================================
// Serial Debug Commands
// =============================================================================
static void handleSerialCommands() {
  if (!Serial.available()) {
    return;
  }
  String line = Serial.readStringUntil('\n');
  line.trim();
  if (line.length() == 0) {
    return;
  }

  char cmd = line.charAt(0);
  if (cmd == 'c' || cmd == 'C') {
    int ch = line.substring(1).toInt();
    if (setRfChannel((uint8_t)ch)) {
      Serial.printf("[CMD] RF channel -> %u\n", g_rf_channel);
    }
  } else if (cmd == 'd' || cmd == 'D') {
    g_double_send = !g_double_send;
    Serial.printf("[CMD] Double-send redundancy -> %s\n", g_double_send ? "ON" : "OFF");
  } else if (cmd == 'r' || cmd == 'R') {
    int sel = line.substring(1).toInt();
    wifi_phy_rate_t rate = WIFI_PHY_RATE_12M;
    if (sel == 0) rate = WIFI_PHY_RATE_6M;
    else if (sel == 1) rate = WIFI_PHY_RATE_12M;
    else if (sel == 2) rate = WIFI_PHY_RATE_24M;
    else if (sel == 3) rate = WIFI_PHY_RATE_36M;
    else if (sel == 4) rate = WIFI_PHY_RATE_54M;
    if (applyEspNowRate(rate) && serialReady()) {
      Serial.printf("[CMD] PHY rate -> %s\n", phyRateName(g_phy_rate));
    }
  } else if (cmd == 's' || cmd == 'S') {
    if (serialReady()) {
      Serial.printf("[STATUS] USB-ETH=%s (%s) | Ch=%u | Rate=%s | DoubleSend=%s\n",
                    usbEth.isLinkUp() ? "UP" : "DOWN",
                    usbEth.localIP().toString().c_str(),
                    g_rf_channel, phyRateName(g_phy_rate),
                    g_double_send ? "ON" : "OFF");
    }
  }
}

// =============================================================================
// Arduino setup() & loop()
// =============================================================================
void setup() {
  Serial.begin(115200);
  delay(300);

  Serial.println("\n=== TaktLight USB-Ethernet -> ESP-NOW v2.0 Bridge ===");

  if (!usbEth.begin(USB_BRIDGE_IP, USB_BRIDGE_SUBNET)) {
    Serial.println("[USB-ETH] Init FAILED!");
  } else {
    Serial.printf("[USB-ETH] Ready at %s (DHCP server active for PC)\n",
                  usbEth.localIP().toString().c_str());
  }

  initEspNowSender();

  g_artnet_sock = createUdpSocket(ARTNET_PORT, false);
  g_sacn_sock = createUdpSocket(SACN_PORT, true);
  g_diag_sock = createUdpSocket(DIAG_PORT, false);
  if (serialReady()) {
    Serial.printf("[UDP] Listening: Art-Net :%u (fd=%d), sACN :%u (fd=%d), Diag :%u (fd=%d)\n",
                  ARTNET_PORT, g_artnet_sock, SACN_PORT, g_sacn_sock, DIAG_PORT, g_diag_sock);
  }

  g_last_stat_ms = millis();
}

void loop() {
  static uint8_t rx_buf[1024];
  sockaddr_in src_addr = {};
  socklen_t src_len = sizeof(src_addr);

  // Drain all pending Art-Net packets
  if (g_artnet_sock >= 0) {
    for (int i = 0; i < 16; i++) {
      src_len = sizeof(src_addr);
      int n = recvfrom(g_artnet_sock, rx_buf, sizeof(rx_buf), 0,
                       reinterpret_cast<sockaddr*>(&src_addr), &src_len);
      if (n <= 0) break;
      handleArtNetPacket(rx_buf, n, src_addr);
    }
  }

  // Drain all pending sACN packets
  if (g_sacn_sock >= 0) {
    for (int i = 0; i < 16; i++) {
      src_len = sizeof(src_addr);
      int n = recvfrom(g_sacn_sock, rx_buf, sizeof(rx_buf), 0,
                       reinterpret_cast<sockaddr*>(&src_addr), &src_len);
      if (n <= 0) break;
      handleSacnPacket(rx_buf, n);
    }
  }

  // Fallback flush if sender does not send ArtSync (e.g. sACN or single-universe Art-Net)
  if (g_has_dirty && (micros() - g_last_rx_us) >= FRAME_FLUSH_TIMEOUT_US) {
    flushDirtyUniverses();
  }

  // UDP diagnostic & live config endpoint on port 6455
  if (g_diag_sock >= 0) {
    src_len = sizeof(src_addr);
    int n = recvfrom(g_diag_sock, rx_buf, sizeof(rx_buf) - 1, 0,
                     reinterpret_cast<sockaddr*>(&src_addr), &src_len);
    if (n > 0) {
      rx_buf[n] = '\0';
      char cmd = (char)rx_buf[0];
      if (cmd == 'c' || cmd == 'C') {
        setRfChannel((uint8_t)atoi(reinterpret_cast<const char*>(rx_buf + 1)));
      } else if (cmd == 'd' || cmd == 'D') {
        g_double_send = !g_double_send;
      } else if (cmd == 'r' || cmd == 'R') {
        int sel = atoi(reinterpret_cast<const char*>(rx_buf + 1));
        if (sel == 0) applyEspNowRate(WIFI_PHY_RATE_6M);
        else if (sel == 1) applyEspNowRate(WIFI_PHY_RATE_12M);
        else if (sel == 2) applyEspNowRate(WIFI_PHY_RATE_24M);
        else if (sel == 3) applyEspNowRate(WIFI_PHY_RATE_36M);
        else if (sel == 4) applyEspNowRate(WIFI_PHY_RATE_54M);
      }
      uint8_t hw_ch = 0;
      wifi_second_chan_t hw_sec = WIFI_SECOND_CHAN_NONE;
      esp_wifi_get_channel(&hw_ch, &hw_sec);
      char resp[208];
      int rlen = snprintf(resp, sizeof(resp),
                          "Ch=%u(hw=%u) Rate=%s Dbl=%s | ArtDmx=%lu ArtSync=%lu sACN=%lu | Tx=%lu Err=%lu CbOk=%lu CbFail=%lu\n",
                          g_rf_channel, hw_ch, phyRateName(g_phy_rate), g_double_send ? "ON" : "OFF",
                          (unsigned long)g_total_artnet_rx, (unsigned long)g_total_artsync_rx,
                          (unsigned long)g_total_sacn_rx, (unsigned long)g_total_espnow_tx,
                          (unsigned long)g_total_espnow_err, (unsigned long)g_total_espnow_cb_ok,
                          (unsigned long)g_total_espnow_cb_fail);
      sendto(g_diag_sock, resp, rlen, 0, reinterpret_cast<const sockaddr*>(&src_addr), src_len);
    }
  }

  handleSerialCommands();

  // 1 Hz telemetry (non-blocking: skipped if no Serial Monitor is open)
  uint32_t now_ms = millis();
  if ((now_ms - g_last_stat_ms) >= 1000) {
    g_last_stat_ms = now_ms;
    if (g_stat_artnet_rx || g_stat_sacn_rx || g_stat_espnow_tx || g_stat_espnow_err) {
      if (serialReady()) {
        Serial.printf("[1s] ArtDmx:%lu ArtSync:%lu sACN:%lu -> Tx:%lu Err:%lu CbOk:%lu CbFail:%lu\n",
                      (unsigned long)g_stat_artnet_rx,
                      (unsigned long)g_stat_artsync_rx,
                      (unsigned long)g_stat_sacn_rx,
                      (unsigned long)g_stat_espnow_tx,
                      (unsigned long)g_stat_espnow_err,
                      (unsigned long)g_stat_espnow_cb_ok,
                      (unsigned long)g_stat_espnow_cb_fail);
      }
      g_stat_artnet_rx = 0;
      g_stat_sacn_rx = 0;
      g_stat_artsync_rx = 0;
      g_stat_espnow_tx = 0;
      g_stat_espnow_err = 0;
      g_stat_espnow_cb_ok = 0;
      g_stat_espnow_cb_fail = 0;
    }
  }

  // Only sleep 1 ms when stream has been idle > 5 ms; otherwise yield immediately
  if (!g_has_dirty && (micros() - g_last_rx_us) > 5000) {
    vTaskDelay(1);
  } else {
    taskYIELD();
  }
}
