/**
 * @file rlc_espnow.cpp
 * @brief Implementation of ESP-NOW v2.0 wireless DMX512 broadcast receiver for RLC_V3.
 */

#include "rlc_espnow.h"

#include <Preferences.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <string.h>

rlc_espnow* rlc_espnow::s_instance = nullptr;
portMUX_TYPE rlc_espnow::s_mux = portMUX_INITIALIZER_UNLOCKED;

rlc_espnow::rlc_espnow() {
  s_instance = this;
}

rlc_espnow::~rlc_espnow() {
  if (s_instance == this) {
    s_instance = nullptr;
  }
}

void rlc_espnow::init() {
  s_instance = this;
  add_universe(0);
  add_channel(0);
  stop_espnow();
}

void rlc_espnow::load_settings() {
  Preferences prefs;
  if (prefs.begin("rlc_espnow", true)) {
    uint16_t u = prefs.getUShort("uni", 0);
    uint16_t c = prefs.getUShort("ch", 1);
    uint8_t rf = prefs.getUChar("rf", ESPNOW_DMX_DEFAULT_CHANNEL);
    prefs.end();

    set_start_universe(u);
    set_start_channel(c);
    set_rf_channel(rf);
  }
}

void rlc_espnow::save_settings() {
  Preferences prefs;
  if (prefs.begin("rlc_espnow", false)) {
    prefs.putUShort("uni", current_universe);
    prefs.putUShort("ch", channel_start);
    prefs.putUChar("rf", rf_channel);
    prefs.end();
  }
}

bool rlc_espnow::begin_espnow() {
  if (active) {
    return true;
  }

  // Radio-only STA mode matching Espressif Arduino Core 3.3.3 Broadcast Slave sequence
  WiFi.persistent(false);
  WiFi.setAutoReconnect(false);
  WiFi.mode(WIFI_STA);
  WiFi.setChannel(rf_channel);
  uint32_t wait_start = millis();
  while (!WiFi.STA.started() && (millis() - wait_start) < 2000) {
    delay(10);
  }
  esp_wifi_set_ps(WIFI_PS_NONE);
  esp_wifi_set_protocol(WIFI_IF_STA, WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G | WIFI_PROTOCOL_11N);
  esp_wifi_set_channel(rf_channel, WIFI_SECOND_CHAN_NONE);

  last_init_err = esp_now_init();
  if (last_init_err != ESP_OK) {
    DEBUG_PRINTF("ESP-NOW init failed: 0x%X\n", last_init_err);
    return false;
  }

  portENTER_CRITICAL(&s_mux);
  rx_has_current = false;
  rx_has_next = false;
  rx_frame_ready = false;
  last_applied_frame_id = 0xFFFF;
  portEXIT_CRITICAL(&s_mux);

  last_init_err = esp_now_register_recv_cb(on_espnow_recv);
  if (last_init_err != ESP_OK) {
    esp_now_deinit();
    DEBUG_PRINTF("ESP-NOW recv cb registration failed: 0x%X\n", last_init_err);
    return false;
  }

  active = true;
  DEBUG_PRINTF("ESP-NOW listening on RF Ch %u (hw=%u, U:%u C:%u)\n",
               rf_channel, get_hw_rf_channel(), current_universe, channel_start);
  return true;
}

uint8_t rlc_espnow::get_hw_rf_channel() const {
  if (!active) {
    return 0;
  }
  uint8_t primary = 0;
  wifi_second_chan_t secondary = WIFI_SECOND_CHAN_NONE;
  if (esp_wifi_get_channel(&primary, &secondary) == ESP_OK) {
    return primary;
  }
  return 0;
}

void rlc_espnow::stop_espnow() {
  if (active) {
    esp_now_unregister_recv_cb();
    esp_now_deinit();
    active = false;
  }
  WiFi.disconnect(false, false);
  WiFi.mode(WIFI_OFF);
}

void rlc_espnow::on_espnow_recv(const esp_now_recv_info_t* recv_info, const uint8_t* data, int data_len) {
  (void)recv_info;
  if (s_instance != nullptr) {
    s_instance->handle_rx_packet(data, data_len);
  }
}

void rlc_espnow::handle_rx_packet(const uint8_t* data, int data_len) {
  raw_cb_count++;
  last_raw_len = data_len;
  if (data == nullptr || data_len < (int)sizeof(espnow_dmx_header_t)) {
    return;
  }

  const espnow_dmx_header_t* hdr = reinterpret_cast<const espnow_dmx_header_t*>(data);
  if (hdr->magic[0] != ESPNOW_DMX_MAGIC_0 ||
      hdr->magic[1] != ESPNOW_DMX_MAGIC_1 ||
      hdr->version != ESPNOW_DMX_PROTO_VERSION) {
    return;
  }

  if (hdr->slot_count == 0 || hdr->slot_count > ESPNOW_DMX_MAX_SLOTS) {
    return;
  }

  if ((size_t)data_len < espnow_dmx_packet_size(hdr->slot_count)) {
    return;
  }

  const uint8_t* payload = data + sizeof(espnow_dmx_header_t);
  uint16_t target_curr = current_universe;
  uint16_t target_next = current_universe + 1;
  bool spans_next = (last_used_universe > current_universe);

  portENTER_CRITICAL(&s_mux);
  rx_packet_count++;
  last_rx_ms = millis();

  // Deduplicate redundant retransmissions of a frame we already latched
  if (hdr->frame_id == last_applied_frame_id && (hdr->flags & ESPNOW_DMX_FLAG_REDUNDANT)) {
    portEXIT_CRITICAL(&s_mux);
    return;
  }

  bool matched_any = false;
  for (uint8_t s = 0; s < hdr->slot_count; s++) {
    uint16_t u = hdr->universe[s];
    const uint8_t* slot_data = payload + ((size_t)s * ESPNOW_DMX_UNIVERSE_SIZE);

    if (u == target_curr) {
      memcpy(rx_current_universe, slot_data, ESPNOW_UNIVERSE_SIZE);
      rx_has_current = true;
      matched_any = true;
    } else if (spans_next && u == target_next) {
      memcpy(rx_next_universe, slot_data, ESPNOW_UNIVERSE_SIZE);
      rx_has_next = true;
      matched_any = true;
    }
  }

  // Trigger LED latch on SYNC flag (or immediately once all needed universes arrived)
  if ((hdr->flags & ESPNOW_DMX_FLAG_SYNC) && (rx_has_current || rx_has_next)) {
    rx_frame_ready = true;
    last_applied_frame_id = hdr->frame_id;
  } else if (matched_any && !spans_next && rx_has_current) {
    rx_frame_ready = true;
    last_applied_frame_id = hdr->frame_id;
  }
  portEXIT_CRITICAL(&s_mux);
}

bool rlc_espnow::consume_frame() {
  bool ready = false;
  portENTER_CRITICAL(&s_mux);
  if (rx_frame_ready) {
    if (rx_has_current) {
      memcpy(data_current_universe, rx_current_universe, ESPNOW_UNIVERSE_SIZE);
      rx_has_current = false;
    }
    if (rx_has_next) {
      memcpy(data_next_universe, rx_next_universe, ESPNOW_UNIVERSE_SIZE);
      rx_has_next = false;
    }
    rx_frame_ready = false;
    ready = true;
  }
  portEXIT_CRITICAL(&s_mux);
  return ready;
}

bool rlc_espnow::is_receiving(uint32_t timeout_ms) const {
  if (!active || rx_packet_count == 0) {
    return false;
  }
  return (millis() - last_rx_ms) <= timeout_ms;
}

void rlc_espnow::next_selection() {
  current_sel++;
  if (current_sel >= ESPNOW_SEL_LAST) {
    current_sel = ESPNOW_SEL_UNIVERSE;
  }
}

void rlc_espnow::add_universe(int value) {
  int temp = (int)current_universe + value;
  if (temp < 0) {
    current_universe = 0;
  } else if (temp > ESPNOW_LAST_UNIVERSE) {
    current_universe = ESPNOW_LAST_UNIVERSE;
  } else {
    current_universe = (uint16_t)temp;
  }

  if (channel_start + used_channel - 1 > ESPNOW_LAST_DMX_ADDRESS) {
    last_used_universe = current_universe + 1;
  } else {
    last_used_universe = current_universe;
  }
}

void rlc_espnow::add_channel(int value) {
  int temp = (int)channel_start + value;
  if (temp < ESPNOW_FIRST_DMX_ADDRESS) {
    channel_start = ESPNOW_LAST_DMX_ADDRESS;
  } else if (temp > ESPNOW_LAST_DMX_ADDRESS) {
    channel_start = ESPNOW_FIRST_DMX_ADDRESS;
  } else {
    channel_start = (uint16_t)temp;
  }

  if (channel_start + used_channel - 1 > ESPNOW_LAST_DMX_ADDRESS) {
    last_used_universe = current_universe + 1;
    last_channel = channel_start + used_channel - 1 - ESPNOW_LAST_DMX_ADDRESS;
  } else {
    last_used_universe = current_universe;
    last_channel = channel_start + used_channel - 1;
  }
}

void rlc_espnow::add_rf_channel(int value) {
  int temp = (int)rf_channel + value;
  if (temp < ESPNOW_DMX_MIN_CHANNEL) {
    rf_channel = ESPNOW_DMX_MAX_CHANNEL;
  } else if (temp > ESPNOW_DMX_MAX_CHANNEL) {
    rf_channel = ESPNOW_DMX_MIN_CHANNEL;
  } else {
    rf_channel = (uint8_t)temp;
  }

  if (active) {
    esp_wifi_set_channel(rf_channel, WIFI_SECOND_CHAN_NONE);
  }
}

void rlc_espnow::set_number_segments(uint16_t _segments, uint8_t dimmer_mode, uint8_t white_mode) {
  number_segments = _segments;
  uint8_t channels_per_seg = 3;
#if LED_COLOR_TYPE == LED_COLOR_TYPE_RGBW
  if (white_mode == 1) channels_per_seg = 4;
#elif LED_COLOR_TYPE == LED_COLOR_TYPE_RGBCCT
  if (white_mode == 1) channels_per_seg = 4;
  else if (white_mode == 2) channels_per_seg = 5;
#endif

  used_channel = number_segments * channels_per_seg + (dimmer_mode == 2 ? 0 : 1);
  add_channel(0);
  add_universe(0);
}

void rlc_espnow::set_start_universe(uint16_t val) {
  current_universe = 0;
  add_universe((int)val);
}

void rlc_espnow::set_start_channel(uint16_t channel) {
  channel_start = 0;
  add_channel((int)channel);
}

void rlc_espnow::set_rf_channel(uint8_t ch) {
  if (ch < ESPNOW_DMX_MIN_CHANNEL || ch > ESPNOW_DMX_MAX_CHANNEL) {
    ch = ESPNOW_DMX_DEFAULT_CHANNEL;
  }
  rf_channel = ch;
  if (active) {
    esp_wifi_set_channel(rf_channel, WIFI_SECOND_CHAN_NONE);
  }
}
