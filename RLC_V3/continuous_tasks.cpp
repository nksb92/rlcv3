/**
 * @file continuous_tasks.cpp
 * @brief Implementation of continuous polling tasks.
 */

#include "continuous_tasks.h"

#include "common.h"
#include "display_manager.h"
#include "dmx.h"
#include "event_manager.h"
#include "leds.h"
#include "std_defines.h"

#ifdef FAN_USAGE
#include "fan_control.h"
#endif

extern rgb_dmx dmx_val;
extern menu_structure main_sw;
extern rlc_artnet artnet_var;
extern rlc_espnow espnow_var;
extern segments seg;
extern bool artnet_data;

#ifdef FAN_USAGE
extern fan_control fan;
#endif

void handle_continuous_tasks() {
  uint8_t current_deepness = main_sw.get_deepness();
  uint8_t main_state = main_sw.get_current();

  if (current_deepness != SUB_MENU) {
    return;
  }

  switch (main_state) {
    case DMX_PAGE:
      dmx_val.handle_dmx();
      if (dmx_val.get_rec_status()) {
        uint16_t last_rgb_sum = set_pixel(
            dmx_val.get_start(),
            dmx_val.get_used_nbr(),
            seg.get_num_seg(),
            seg.get_dimmer_mode(),
            seg.get_white_mode(),
            dmx_val.get_universe());
#ifdef FAN_USAGE
        fan.evaluate_sum(last_rgb_sum);
#endif
        dmx_val.set_rec_status(false);
      }
      break;

    case ARTNET_PAGE:
      switch (artnet_var.get_current_fsm()) {
        case CONNECTING:
          if (artnet_var.get_wifi_status()) {
            event_manager.post(EVT_WIFI_CONNECTED);
          }
          break;

        case ARTNET_CONNECTED:
          if (!artnet_var.get_wifi_status()) {
            event_manager.post(EVT_WIFI_DISCONNECTED);
            break;
          }

          artnet_var.artnet_parse();
          if (artnet_data) {
            uint16_t last_rgb_sum = output_artnet(artnet_var, seg.get_dimmer_mode(), seg.get_white_mode());
#ifdef FAN_USAGE
            fan.evaluate_sum(last_rgb_sum);
#endif
            artnet_data = false;
          }
          break;

        default:
          break;
      }
      break;

    case ESPNOW_PAGE: {
      static bool last_rx_state = false;
      static uint32_t last_ui_refresh_ms = 0;
      if (espnow_var.consume_frame()) {
        uint16_t last_rgb_sum = output_espnow(espnow_var, seg.get_dimmer_mode(), seg.get_white_mode());
#ifdef FAN_USAGE
        fan.evaluate_sum(last_rgb_sum);
#endif
      }
      bool curr_rx_state = espnow_var.is_receiving();
      uint32_t now_ms = millis();
      if (curr_rx_state != last_rx_state || (now_ms - last_ui_refresh_ms) >= 500) {
        last_rx_state = curr_rx_state;
        last_ui_refresh_ms = now_ms;
        if (!get_standby_status() && !get_saved_screen_state()) {
          display_show_submenu();
        }
      }
      break;
    }

    default:
      break;
  }
}
