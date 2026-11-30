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
#define ESPNOW_RX_TIMEOUT_MS 1000

/**
 * @brief Receiver connection state machine for the ESP-NOW submenu.
 */
enum {
  ESPNOW_IDLE,      /**< Radio disabled; not on ESP-NOW submenu. */
  ESPNOW_WAITING,   /**< Radio listening; awaiting packets for configured universe(s). */
  ESPNOW_RECEIVING  /**< Actively receiving packets for configured universe(s). */
};

/**
 * @brief Selectable parameters inside the ESP-NOW submenu.
 */
enum {
  ESPNOW_SEL_UNIVERSE,   /**< Adjusting starting universe (0-99). */
  ESPNOW_SEL_CHANNEL,    /**< Adjusting starting DMX channel (1-512). */
  ESPNOW_SEL_RF_CHANNEL, /**< Adjusting 2.4 GHz RF channel (1-13). */
  ESPNOW_SEL_LAST        /**< Sentinel for wrap-around. */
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
  uint8_t current_fsm = ESPNOW_IDLE;
  volatile uint8_t number_dots = 1;
  bool active = false;

  // Main-loop read buffers (consumed by output_espnow)
  uint8_t data_current_universe[ESPNOW_UNIVERSE_SIZE] = {};
  uint8_t data_next_universe[ESPNOW_UNIVERSE_SIZE] = {};

  // Staging buffers written from ESP-NOW RX callback under spinlock
  uint8_t rx_current_universe[ESPNOW_UNIVERSE_SIZE] = {};
  uint8_t rx_next_universe[ESPNOW_UNIVERSE_SIZE] = {};
  uint16_t rx_curr_frame_id = 0;
  uint16_t rx_next_frame_id = 0;
  uint16_t last_complete_frame_id = 0;
  bool rx_curr_valid = false;
  bool rx_next_valid = false;
  bool has_complete_frame = false;
  bool rx_has_current = false;
  bool rx_has_next = false;
  bool rx_frame_ready = false;
  bool has_rx = false;
  uint32_t last_rx_ms = 0;

  static rlc_espnow* s_instance;
  static portMUX_TYPE s_mux;
  static void on_espnow_recv(const esp_now_recv_info_t* recv_info, const uint8_t* data, int data_len);

  void handle_rx_packet(const uint8_t* data, int data_len);

 public:
  /** @brief Constructor for rlc_espnow. */
  rlc_espnow();

  /** @brief Destructor for rlc_espnow. */
  ~rlc_espnow();

  /** @brief Initializes receiver state and ensures radio is off. */
  void init();

  /** @brief Starts Wi-Fi STA radio in ESP-NOW receive mode on the configured RF channel. */
  bool begin_espnow();

  /** @brief Unregisters ESP-NOW callback and shuts down the Wi-Fi radio. */
  void stop_espnow();

  /** @brief Resets RX staging buffers and signal status. */
  void reset_rx_state();

  /** @brief Returns true if ESP-NOW reception is currently active. */
  bool is_active() const { return active; }

  /** @brief Loads persisted universe, channel, and RF channel settings from NVS. */
  void load_settings();

  /** @brief Saves current universe, channel, and RF channel settings to NVS. */
  void save_settings();

  /** @brief Clears persisted ESP-NOW NVS namespace (called during factory reset). */
  static void clear_settings();

  /** @brief Cycles selected editable parameter inside the ESP-NOW submenu. */
  void next_selection();

  /** @brief Adjusts starting universe relatively. */
  void add_universe(int value);

  /** @brief Adjusts starting DMX channel relatively. */
  void add_channel(int value);

  /** @brief Adjusts 2.4 GHz RF channel relatively and retunes radio if active. */
  void add_rf_channel(int value);

  /** @brief Increments waiting icon animation frame (1..3, wrapping to 1). */
  void add_dot();

  /**
   * @brief Copies newly staged DMX frame into main buffers if ready.
   * @return True if a fresh frame was copied and LEDs should be updated.
   */
  bool consume_frame();

  /**
   * @brief Returns true if a valid packet matching this fixture's universe(s) arrived within timeout_ms.
   * @param[in] timeout_ms Maximum age in milliseconds to consider the stream active.
   */
  bool is_receiving(uint32_t timeout_ms = ESPNOW_RX_TIMEOUT_MS) const;

  /* GETTERS */
  uint16_t get_start_universe() const { return current_universe; }
  uint16_t get_end_universe() const { return last_used_universe; }
  uint16_t get_start_channel() const { return channel_start; }
  uint16_t get_end_channel() const { return last_channel; }
  uint16_t get_used_channel() const { return used_channel; }
  uint16_t get_section_number() const { return number_segments; }
  uint8_t get_rf_channel() const { return rf_channel; }
  uint8_t get_current_sel() const { return current_sel; }
  uint8_t get_current_fsm() const { return current_fsm; }
  uint8_t get_number_dots() const { return number_dots; }
  uint8_t* get_current_data() { return data_current_universe; }
  uint8_t* get_next_data() { return data_next_universe; }

  /* SETTERS */
  void set_number_segments(uint16_t _segments, uint8_t dimmer_mode, uint8_t white_mode);
  void set_start_universe(uint16_t val);
  void set_start_channel(uint16_t channel);
  void set_rf_channel(uint8_t ch);
  void set_current_fsm(uint8_t val);
  void set_dots(uint8_t _dots);
};

#endif  // RLC_ESPNOW_H
