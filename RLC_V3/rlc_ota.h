/**
 * @file rlc_ota.h
 * @brief WiFi Access Point HTTP OTA firmware updater for RLC_V3.
 */

#ifndef RLC_OTA_H
#define RLC_OTA_H

#include <Arduino.h>
#include <stdint.h>

class WebServer;

/**
 * @enum ota_state_t
 * @brief Operational states of the OTA update server.
 */
typedef enum {
  OTA_IDLE = 0,   /**< OTA server inactive; WiFi AP disabled. */
  OTA_ACTIVE,     /**< SoftAP and HTTP server active, waiting for upload. */
  OTA_UPLOADING,  /**< Receiving and flashing firmware image. */
  OTA_SUCCESS,    /**< Flash verified; awaiting deferred reboot. */
  OTA_ERROR       /**< Last upload failed; AP remains active for retry. */
} ota_state_t;

/**
 * @class rlc_ota
 * @brief Manages standalone SoftAP WiFi and HTTP multipart firmware updates.
 */
class rlc_ota {
 public:
  typedef void (*display_cb_t)(const rlc_ota& ota);

 private:
  WebServer* server = nullptr;
  display_cb_t display_cb = nullptr;
  ota_state_t state = OTA_IDLE;
  bool failsafe_mode = false;
  bool upload_started = false;
  bool upload_error = false;
  size_t upload_total = 0;
  size_t bytes_written = 0;
  size_t last_reported_bytes = 0;
  uint8_t progress_percent = 0;
  uint8_t last_reported_progress = 255;
  uint32_t reboot_scheduled_ms = 0;
  char ap_ssid[32] = {};
  char ap_ip[20] = "192.168.4.1";
  char error_msg[48] = {};

  void handle_root();
  void handle_update_done();
  void handle_update_upload();
  void set_error(const char* msg);
  void notify_display();

 public:
  rlc_ota();
  ~rlc_ota();

  /**
   * @brief Registers a callback invoked on state or progress changes for OLED updates.
   * @param[in] cb Callback function pointer.
   */
  void set_display_callback(display_cb_t cb);

  /**
   * @brief Starts the SoftAP and HTTP OTA server.
   * @param[in] failsafe True when launched from early-boot failsafe recovery.
   * @return True on success, false if SoftAP initialization failed.
   */
  bool begin(bool failsafe = false);

  /**
   * @brief Stops the HTTP server and turns off the WiFi SoftAP.
   */
  void stop();

  /**
   * @brief Non-blocking poll routine; call continuously from the main loop while active.
   */
  void handle();

  bool is_active() const;
  bool is_busy() const;
  bool is_failsafe() const;
  ota_state_t get_state() const;
  uint8_t get_progress() const;
  size_t get_bytes_written() const;
  size_t get_upload_total() const;
  const char* get_ssid() const;
  const char* get_ip() const;
  const char* get_error() const;
};

#endif  // RLC_OTA_H
