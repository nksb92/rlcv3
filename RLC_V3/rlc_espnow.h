/**
 * @file rlc_espnow.h
 * @brief ESP-NOW v2.0 wireless DMX512 broadcast receiver for RLC_V3.
 */

#ifndef RLC_ESPNOW_H
#define RLC_ESPNOW_H

#include <Arduino.h>
#include <esp_now.h>

#include "config.h"
#include "espnow_dmx_protocol.h"

#define ESPNOW_UNIVERSE_SIZE 512
#define ESPNOW_FIRST_DMX_ADDRESS 1
#define ESPNOW_LAST_DMX_ADDRESS 512
#define ESPNOW_LAST_UNIVERSE 99

/**
 * @brief Selectable parameters inside the ESP-NOW submenu.
 */
enum {
  ESPNOW_SEL_UNIVERSE,
  ESPNOW_SEL_CHANNEL,
  ESPNOW_SEL_RF_CHANNEL,
  ESPNOW_SEL_LAST
};

/**
 * @class rlc_espnow
 * @brief Manages ESP-NOW v2.0 reception, RF channel tuning, and DMX universe buffering.
 */
class rlc_espnow {
 private:
  uint16_t current_universe = 0;
  uint16_t last_used_universe = 0;
  uint16_t channel_start = 1;
  uint16_t last_channel = 1;
  uint16_t used_channel = 4;
  uint16_t number_segments = 1;
  uint8_t rf_channel = ESPNOW_DMX_DEFAULT_CHANNEL;
  uint8_t current_sel = ESPNOW_SEL_UNIVERSE;
  bool active = false;

  // Main-loop read buffers (consumed by output_espnow)
  uint8_t data_current_universe[ESPNOW_UNIVERSE_SIZE] = {};
  uint8_t data_next_universe[ESPNOW_UNIVERSE_SIZE] = {};

  // Staging buffers written from ESP-NOW RX callback under spinlock
  uint8_t rx_current_universe[ESPNOW_UNIVERSE_SIZE] = {};
  uint8_t rx_next_universe[ESPNOW_UNIVERSE_SIZE] = {};
  uint16_t last_applied_frame_id = 0xFFFF;
  bool rx_has_current = false;
  bool rx_has_next = false;
  bool rx_frame_ready = false;
  uint32_t rx_packet_count = 0;
  uint32_t raw_cb_count = 0;
  int last_raw_len = 0;
  esp_err_t last_init_err = ESP_OK;
  uint32_t last_rx_ms = 0;

  static rlc_espnow* s_instance;
  static portMUX_TYPE s_mux;
  static void on_espnow_recv(const esp_now_recv_info_t* recv_info, const uint8_t* data, int data_len);

  void handle_rx_packet(const uint8_t* data, int data_len);

 public:
  rlc_espnow();
  ~rlc_espnow();

  void init();
  bool begin_espnow();
  void stop_espnow();
  bool is_active() const { return active; }

  void load_settings();
  void save_settings();

  void next_selection();
  void add_universe(int value);
  void add_channel(int value);
  void add_rf_channel(int value);

  /**
   * @brief Copies newly staged DMX frame into main buffers if ready.
   * @return true if a fresh frame was copied and LEDs should be updated.
   */
  bool consume_frame();

  /** @brief Returns true if a valid ESP-NOW DMX packet arrived within timeout_ms. */
  bool is_receiving(uint32_t timeout_ms = 1000) const;

  /* GETTERS */
  uint16_t get_start_universe() const { return current_universe; }
  uint16_t get_end_universe() const { return last_used_universe; }
  uint16_t get_start_channel() const { return channel_start; }
  uint16_t get_end_channel() const { return last_channel; }
  uint16_t get_used_channel() const { return used_channel; }
  uint16_t get_section_number() const { return number_segments; }
  uint8_t get_rf_channel() const { return rf_channel; }
  uint8_t get_current_sel() const { return current_sel; }
  uint32_t get_rx_packet_count() const { return rx_packet_count; }
  uint32_t get_raw_cb_count() const { return raw_cb_count; }
  int get_last_raw_len() const { return last_raw_len; }
  esp_err_t get_last_init_err() const { return last_init_err; }
  uint8_t get_hw_rf_channel() const;
  uint8_t* get_current_data() { return data_current_universe; }
  uint8_t* get_next_data() { return data_next_universe; }

  /* SETTERS */
  void set_number_segments(uint16_t _segments, uint8_t dimmer_mode, uint8_t white_mode);
  void set_start_universe(uint16_t val);
  void set_start_channel(uint16_t channel);
  void set_rf_channel(uint8_t ch);
};

#endif  // RLC_ESPNOW_H
