/**
 * @file rlc_espnow.cpp
 * @brief Implementation of ESP-NOW v2.0 wireless DMX512 broadcast receiver for RLC_V3.
 */

#include "rlc_espnow.h"

#include <Preferences.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <string.h>

static const char* ESPNOW_NVS_NAMESPACE = "rlc_espnow";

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
  if (prefs.begin(ESPNOW_NVS_NAMESPACE, true)) {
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
  if (prefs.begin(ESPNOW_NVS_NAMESPACE, false)) {
    prefs.putUShort("uni", current_universe);
    prefs.putUShort("ch", channel_start);
    prefs.putUChar("rf", rf_channel);
    prefs.end();
  }
}

void rlc_espnow::clear_settings() {
  Preferences prefs;
  if (prefs.begin(ESPNOW_NVS_NAMESPACE, false)) {
    prefs.clear();
    prefs.end();
  }
}

void rlc_espnow::reset_rx_state() {
  portENTER_CRITICAL(&s_mux);
  rx_curr_frame_id = 0;
  rx_next_frame_id = 0;
  last_complete_frame_id = 0;
  rx_curr_valid = false;
  rx_next_valid = false;
  has_complete_frame = false;
  rx_has_current = false;
  rx_has_next = false;
  rx_frame_ready = false;
  has_rx = false;
  last_rx_ms = 0;
  portEXIT_CRITICAL(&s_mux);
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

  esp_err_t err = esp_now_init();
  if (err != ESP_OK) {
    DEBUG_PRINTF("ESP-NOW init failed: 0x%X\n", err);
    return false;
  }

  reset_rx_state();

  err = esp_now_register_recv_cb(on_espnow_recv);
  if (err != ESP_OK) {
    esp_now_deinit();
    DEBUG_PRINTF("ESP-NOW recv cb registration failed: 0x%X\n", err);
    return false;
  }

  active = true;
  current_fsm = ESPNOW_WAITING;
  number_dots = 1;
  DEBUG_PRINTF("ESP-NOW listening on RF Ch %u (U:%u C:%u)\n", rf_channel, current_universe, channel_start);
  return true;
}

void rlc_espnow::stop_espnow() {
  if (active) {
    esp_now_unregister_recv_cb();
    esp_now_deinit();
    active = false;
  }
  reset_rx_state();
  current_fsm = ESPNOW_IDLE;
  number_dots = 1;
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

  portENTER_CRITICAL(&s_mux);

  // Deduplicate redundant retransmissions only after all required universes for this frame_id arrived
  if ((hdr->flags & ESPNOW_DMX_FLAG_REDUNDANT) && has_complete_frame && hdr->frame_id == last_complete_frame_id) {
    portEXIT_CRITICAL(&s_mux);
    return;
  }

  uint16_t target_curr = current_universe;
  uint16_t target_next = current_universe + 1;
  bool spans_next = (last_used_universe > current_universe);

  bool matched_any = false;
  for (uint8_t s = 0; s < hdr->slot_count; s++) {
    uint16_t u = hdr->universe[s];
    const uint8_t* slot_data = payload + ((size_t)s * ESPNOW_DMX_UNIVERSE_SIZE);

    if (u == target_curr) {
      memcpy(rx_current_universe, slot_data, ESPNOW_UNIVERSE_SIZE);
      rx_curr_frame_id = hdr->frame_id;
      rx_curr_valid = true;
      rx_has_current = true;
      matched_any = true;
    } else if (spans_next && u == target_next) {
      memcpy(rx_next_universe, slot_data, ESPNOW_UNIVERSE_SIZE);
      rx_next_frame_id = hdr->frame_id;
      rx_next_valid = true;
      rx_has_next = true;
      matched_any = true;
    }
  }

  if (matched_any) {
    has_rx = true;
    last_rx_ms = millis();
  }

  // Mark frame complete only when every universe required by this fixture has been received for frame_id
  bool frame_complete = false;
  if (!spans_next) {
    frame_complete = matched_any && rx_curr_valid && (rx_curr_frame_id == hdr->frame_id);
  } else {
    frame_complete = matched_any && rx_curr_valid && rx_next_valid &&
                     (rx_curr_frame_id == hdr->frame_id) &&
                     (rx_next_frame_id == hdr->frame_id);
  }

  if (frame_complete) {
    rx_frame_ready = true;
    last_complete_frame_id = hdr->frame_id;
    has_complete_frame = true;
  } else if ((hdr->flags & ESPNOW_DMX_FLAG_SYNC) && (rx_has_current || rx_has_next)) {
    // Partial multi-universe burst on SYNC: still output what arrived, without blocking redundant pass recovery
    rx_frame_ready = true;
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
  if (!active) {
    return false;
  }
  bool rx_seen = false;
  uint32_t rx_ts = 0;
  portENTER_CRITICAL(&s_mux);
  rx_seen = has_rx;
  rx_ts = last_rx_ms;
  portEXIT_CRITICAL(&s_mux);

  if (!rx_seen) {
    return false;
  }
  return (millis() - rx_ts) <= timeout_ms;
}

void rlc_espnow::next_selection() {
  current_sel++;
  if (current_sel >= ESPNOW_SEL_LAST) {
    current_sel = ESPNOW_SEL_UNIVERSE;
  }
}

void rlc_espnow::add_universe(int value) {
  uint16_t prev_universe = current_universe;
  uint16_t next_u = current_universe;
  int temp = (int)current_universe + value;
  if (temp < 0) {
    next_u = 0;
  } else if (temp > ESPNOW_LAST_UNIVERSE) {
    next_u = ESPNOW_LAST_UNIVERSE;
  } else {
    next_u = (uint16_t)temp;
  }

  uint16_t next_last_u = (channel_start + used_channel - 1 > ESPNOW_LAST_DMX_ADDRESS) ? (next_u + 1) : next_u;

  portENTER_CRITICAL(&s_mux);
  current_universe = next_u;
  last_used_universe = next_last_u;
  portEXIT_CRITICAL(&s_mux);

  if (active && next_u != prev_universe) {
    reset_rx_state();
  }
}

void rlc_espnow::add_channel(int value) {
  uint16_t next_ch = channel_start;
  int temp = (int)channel_start + value;
  if (temp < ESPNOW_FIRST_DMX_ADDRESS) {
    next_ch = ESPNOW_LAST_DMX_ADDRESS;
  } else if (temp > ESPNOW_LAST_DMX_ADDRESS) {
    next_ch = ESPNOW_FIRST_DMX_ADDRESS;
  } else {
    next_ch = (uint16_t)temp;
  }

  uint16_t next_last_u;
  uint16_t next_last_c;
  if (next_ch + used_channel - 1 > ESPNOW_LAST_DMX_ADDRESS) {
    next_last_u = current_universe + 1;
    next_last_c = next_ch + used_channel - 1 - ESPNOW_LAST_DMX_ADDRESS;
  } else {
    next_last_u = current_universe;
    next_last_c = next_ch + used_channel - 1;
  }

  portENTER_CRITICAL(&s_mux);
  channel_start = next_ch;
  last_used_universe = next_last_u;
  last_channel = next_last_c;
  portEXIT_CRITICAL(&s_mux);
}

void rlc_espnow::add_rf_channel(int value) {
  uint8_t prev_rf = rf_channel;
  int temp = (int)rf_channel + value;
  if (temp < ESPNOW_DMX_MIN_CHANNEL) {
    rf_channel = ESPNOW_DMX_MAX_CHANNEL;
  } else if (temp > ESPNOW_DMX_MAX_CHANNEL) {
    rf_channel = ESPNOW_DMX_MIN_CHANNEL;
  } else {
    rf_channel = (uint8_t)temp;
  }

  if (active && rf_channel != prev_rf) {
    reset_rx_state();
    esp_wifi_set_channel(rf_channel, WIFI_SECOND_CHAN_NONE);
  }
}

void rlc_espnow::add_dot() {
  number_dots++;
  if (number_dots > 3) {
    number_dots = 1;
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
  uint8_t prev_rf = rf_channel;
  rf_channel = ch;
  if (active && rf_channel != prev_rf) {
    reset_rx_state();
    esp_wifi_set_channel(rf_channel, WIFI_SECOND_CHAN_NONE);
  }
}

void rlc_espnow::set_current_fsm(uint8_t val) {
  current_fsm = val;
}

void rlc_espnow::set_dots(uint8_t _dots) {
  number_dots = _dots;
}
