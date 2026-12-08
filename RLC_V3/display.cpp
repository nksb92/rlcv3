/**
 * @file display.cpp
 * @brief Implementation of OLED display rendering functions.
 */

#include "display.h"

#include <stdint.h>
#include <sys/_stdint.h>

#include "bitmaps.h"
#include "config.h"
#include "display_manager.h"

uint8_t offset = 5;
uint8_t offset_y = 26;
#if NUM_PIXEL > 1
uint8_t MENU_ORDER[] = {LEFT_END_MENU, HSV_MENU, RGB_MENU, CCT_MENU, DMX_MENU, ARTNET_REC_MENU, ESPNOW_MENU, GRAD_MENU, SETTINGS_MENU, RIGHT_END_MENU};
#else
uint8_t MENU_ORDER[] = {LEFT_END_MENU, HSV_MENU, RGB_MENU, CCT_MENU, DMX_MENU, ARTNET_REC_MENU, ESPNOW_MENU, SETTINGS_MENU, RIGHT_END_MENU};
#endif
uint8_t last_menu_index = sizeof(MENU_ORDER) / sizeof(MENU_ORDER[0]);
uint8_t current_frame = 0;
int x_scroll = 0;
int min_x = 0;

void init_display(Adafruit_SSD1306& dp) {
  dp.begin(SSD1306_SWITCHCAPVCC, SCREEN_ADDRESS);
  dp.setRotation(ROTATION_180);
  dp.clearDisplay();
  dp.setTextSize(1);
  dp.setTextColor(WHITE);
  dp.setFont(&FreeMonoBold9pt7b);
  dp.display();
  dp.setTextWrap(false);
  x_scroll = SCREEN_WIDTH / 3;
}

void hsv_display_update(Adafruit_SSD1306& dp, C_HSV out_val) {
  uint8_t hue = out_val.get_hue();
  uint8_t sat = out_val.get_sat();
  uint8_t val = out_val.get_val();
  uint8_t current_state = out_val.get_current();
  uint8_t spacing = 43;

  dp.setTextColor(WHITE);
  dp.clearDisplay();
  dp.drawBitmap(X_Y_MATRIX_SUB_MENU[NMBR_HSV_PAGE][x],
                X_Y_MATRIX_SUB_MENU[NMBR_HSV_PAGE][y],
                BITMAP_SUB_MENU_ARRAY[NMBR_HSV_PAGE],
                W_H_MATRIX_SUB_MENU[NMBR_HSV_PAGE][WIDTH],
                W_H_MATRIX_SUB_MENU[NMBR_HSV_PAGE][HEIGHT],
                1);
  dp.drawBitmap(X_Y_MATRIX_SUB_MENU[NMBR_SELECTION_BAR_SUB][x] + spacing * current_state,
                X_Y_MATRIX_SUB_MENU[NMBR_SELECTION_BAR_SUB][y],
                BITMAP_SUB_MENU_ARRAY[NMBR_SELECTION_BAR_SUB],
                W_H_MATRIX_SUB_MENU[NMBR_SELECTION_BAR_SUB][WIDTH],
                W_H_MATRIX_SUB_MENU[NMBR_SELECTION_BAR_SUB][HEIGHT],
                1);
  dp.setCursor(offset, offset_y);
  dp.print(hue);
  dp.setCursor(spacing + offset, offset_y);
  dp.print(sat);
  dp.setCursor(2 * spacing + offset, offset_y);
  dp.print(val);
  dp.display();
}

void rgb_display_update(Adafruit_SSD1306& dp, C_RGB rgb_val) {
  uint8_t red = rgb_val.get_red();
  uint8_t green = rgb_val.get_green();
  uint8_t blue = rgb_val.get_blue();
  uint8_t current_state = rgb_val.get_current();
  uint8_t spacing = 43;

  dp.setTextColor(WHITE);
  dp.clearDisplay();
  dp.drawBitmap(X_Y_MATRIX_SUB_MENU[NMBR_RGB_PAGE][x],
                X_Y_MATRIX_SUB_MENU[NMBR_RGB_PAGE][y],
                BITMAP_SUB_MENU_ARRAY[NMBR_RGB_PAGE],
                W_H_MATRIX_SUB_MENU[NMBR_RGB_PAGE][WIDTH],
                W_H_MATRIX_SUB_MENU[NMBR_RGB_PAGE][HEIGHT],
                1);
  dp.drawBitmap(X_Y_MATRIX_SUB_MENU[NMBR_SELECTION_BAR_SUB][x] + spacing * current_state,
                X_Y_MATRIX_SUB_MENU[NMBR_SELECTION_BAR_SUB][y],
                BITMAP_SUB_MENU_ARRAY[NMBR_SELECTION_BAR_SUB],
                W_H_MATRIX_SUB_MENU[NMBR_SELECTION_BAR_SUB][WIDTH],
                W_H_MATRIX_SUB_MENU[NMBR_SELECTION_BAR_SUB][HEIGHT],
                1);
  dp.setCursor(offset, offset_y);
  dp.print(red);
  dp.setCursor(spacing + offset, offset_y);
  dp.print(green);
  dp.setCursor(2 * spacing + offset, offset_y);
  dp.print(blue);
  dp.display();
}

void cct_display_update(Adafruit_SSD1306& dp, c_cct cct_val) {
  uint16_t kelvin = cct_val.get_kelvin();
  uint8_t brightness = cct_val.get_brightness();
  uint8_t current_state = cct_val.get_current();
  uint8_t spacing = 64;

  dp.setTextColor(WHITE);
  dp.clearDisplay();
  dp.drawBitmap(X_Y_MATRIX_SUB_MENU[NMBR_CCT_PAGE][x],
                X_Y_MATRIX_SUB_MENU[NMBR_CCT_PAGE][y],
                BITMAP_SUB_MENU_ARRAY[NMBR_CCT_PAGE],
                W_H_MATRIX_SUB_MENU[NMBR_CCT_PAGE][WIDTH],
                W_H_MATRIX_SUB_MENU[NMBR_CCT_PAGE][HEIGHT],
                1);
  if (current_state == CCT_KELVIN) {
    dp.drawBitmap(X_Y_MATRIX_SUB_MENU[NMBR_SELECTION_BAR_CCT][x],
                  X_Y_MATRIX_SUB_MENU[NMBR_SELECTION_BAR_CCT][y],
                  BITMAP_SUB_MENU_ARRAY[NMBR_SELECTION_BAR_CCT],
                  W_H_MATRIX_SUB_MENU[NMBR_SELECTION_BAR_CCT][WIDTH],
                  W_H_MATRIX_SUB_MENU[NMBR_SELECTION_BAR_CCT][HEIGHT],
                  1);
  } else {
    dp.drawBitmap(X_Y_MATRIX_SUB_MENU[NMBR_SELECTION_BAR_SUB][x] + spacing * current_state,
                  X_Y_MATRIX_SUB_MENU[NMBR_SELECTION_BAR_SUB][y],
                  BITMAP_SUB_MENU_ARRAY[NMBR_SELECTION_BAR_SUB],
                  W_H_MATRIX_SUB_MENU[NMBR_SELECTION_BAR_SUB][WIDTH],
                  W_H_MATRIX_SUB_MENU[NMBR_SELECTION_BAR_SUB][HEIGHT],
                  1);
  }
  dp.setCursor(offset, offset_y);
  dp.print(kelvin);
  dp.setCursor(spacing + offset, offset_y);
  dp.print(brightness);
  dp.display();
}

void dmx_display_update(Adafruit_SSD1306& dp, rgb_dmx& dmx_val) {
  uint16_t start = dmx_val.get_start();
  uint16_t used = dmx_val.get_used_nbr();
  int16_t x1, y1;
  uint16_t w, h;
  String buf = String(start);
  buf = String(buf + "-");
  buf = String(buf + (start + used - 1));

  dp.clearDisplay();
  dp.setTextColor(WHITE);
  dp.drawBitmap(X_Y_MATRIX_SUB_MENU[NMBR_DMX_PAGE][x],
                X_Y_MATRIX_SUB_MENU[NMBR_DMX_PAGE][y],
                BITMAP_SUB_MENU_ARRAY[NMBR_DMX_PAGE],
                W_H_MATRIX_SUB_MENU[NMBR_DMX_PAGE][WIDTH],
                W_H_MATRIX_SUB_MENU[NMBR_DMX_PAGE][HEIGHT],
                1);

  // display the start and end address centered
  dp.getTextBounds(buf, x, y, &x1, &y1, &w, &h);  // calc width of new string
  dp.setCursor((x - w / 2) + (128 / 2), 28);
  dp.print(buf);
  dp.display();
}

void settings_display_update(Adafruit_SSD1306& dp, segments seg, uint8_t setting_index, uint8_t current_deepness, uint8_t reset_confirm, uint8_t ota_confirm) {
  uint16_t number_seg = seg.get_num_seg();
  dp.clearDisplay();
  dp.setTextColor(WHITE);

  dp.drawBitmap(X_Y_MATRIX_SUB_MENU[NMBR_COLON][x],
                X_Y_MATRIX_SUB_MENU[NMBR_COLON][y],
                BITMAP_SUB_MENU_ARRAY[NMBR_COLON],
                W_H_MATRIX_SUB_MENU[NMBR_COLON][WIDTH],
                W_H_MATRIX_SUB_MENU[NMBR_COLON][HEIGHT],
                1);

  switch (setting_index) {
    case SEGMENTS:
      dp.drawBitmap(X_Y_MATRIX_SETTINGS[NMBR_SEGMENTS_OPTION][x],
                    X_Y_MATRIX_SETTINGS[NMBR_SEGMENTS_OPTION][y],
                    BITMAP_SETTINGS_ARRAY[NMBR_SEGMENTS_OPTION],
                    W_H_MATRIX_SETTINGS[NMBR_SEGMENTS_OPTION][WIDTH],
                    W_H_MATRIX_SETTINGS[NMBR_SEGMENTS_OPTION][HEIGHT],
                    1);
      dp.setCursor(82, 15);
      dp.print(number_seg);
      break;

    case FIRMWARE:
      dp.drawBitmap(X_Y_MATRIX_SETTINGS[NMBR_FIRMWARE_OPTION][x],
                    X_Y_MATRIX_SETTINGS[NMBR_FIRMWARE_OPTION][y],
                    BITMAP_SETTINGS_ARRAY[NMBR_FIRMWARE_OPTION],
                    W_H_MATRIX_SETTINGS[NMBR_FIRMWARE_OPTION][WIDTH],
                    W_H_MATRIX_SETTINGS[NMBR_FIRMWARE_OPTION][HEIGHT],
                    1);
      dp.setFont(&FreeSans7pt7b);
      dp.setCursor(82, 15);
      dp.print(RLCV3_FIRMWARE_VERSION);
      dp.setFont(&FreeMonoBold9pt7b);
      break;
    case DIMMER_OPTION:
      dp.setCursor(5, 15);
      dp.print("DIMMER");
      dp.setFont(&FreeSans7pt7b);
      dp.setCursor(82, 15);
      if (seg.get_dimmer_mode() == DIMMER_RGB) dp.print("D-RGB");
      else if (seg.get_dimmer_mode() == RGB_DIMMER) dp.print("RGB-D");
      else dp.print("RGB");
      dp.setFont(&FreeMonoBold9pt7b);
      break;

    case WHITE_OPTION:
      dp.drawBitmap(X_Y_MATRIX_SETTINGS[NMBR_WHITEMODE_OPTION][x],
                    X_Y_MATRIX_SETTINGS[NMBR_WHITEMODE_OPTION][y],
                    BITMAP_SETTINGS_ARRAY[NMBR_WHITEMODE_OPTION],
                    W_H_MATRIX_SETTINGS[NMBR_WHITEMODE_OPTION][WIDTH],
                    W_H_MATRIX_SETTINGS[NMBR_WHITEMODE_OPTION][HEIGHT],
                    1);
      dp.setFont(&FreeSans7pt7b);
      dp.setCursor(82, 15);
      if (seg.get_white_mode() == WHITE_DISABLE) dp.print("OFF");
      else if (seg.get_white_mode() == WHITE_ONE_CH) dp.print("1CH");
      else dp.print("2CH");
      dp.setFont(&FreeMonoBold9pt7b);
      break;

    case VALUE_MODE_OPTION:
      dp.drawBitmap(X_Y_MATRIX_SETTINGS[NMBR_VALUE_MODE_OPTION][x],
                    X_Y_MATRIX_SETTINGS[NMBR_VALUE_MODE_OPTION][y],
                    BITMAP_SETTINGS_ARRAY[NMBR_VALUE_MODE_OPTION],
                    W_H_MATRIX_SETTINGS[NMBR_VALUE_MODE_OPTION][WIDTH],
                    W_H_MATRIX_SETTINGS[NMBR_VALUE_MODE_OPTION][HEIGHT],
                    1);
      dp.setFont(&FreeSans7pt7b);
      dp.setCursor(82, 15);
      if (seg.get_value_mode() == VALUE_PERCENTAGE) dp.print("PRCT");
      else dp.print("8-Bit");
      dp.setFont(&FreeMonoBold9pt7b);
      break;

    case RESET_OPTION:
      dp.drawBitmap(X_Y_MATRIX_SETTINGS[NMBR_RESET_OPTION][x],
                    X_Y_MATRIX_SETTINGS[NMBR_RESET_OPTION][y],
                    BITMAP_SETTINGS_ARRAY[NMBR_RESET_OPTION],
                    W_H_MATRIX_SETTINGS[NMBR_RESET_OPTION][WIDTH],
                    W_H_MATRIX_SETTINGS[NMBR_RESET_OPTION][HEIGHT],
                    1);
      if (current_deepness == VALUE_SELECTION) {
        dp.setCursor(82, 15);
        if (reset_confirm == 1) dp.print("YES");
        else dp.print("NO");
      }
      break;

    case OTA_OPTION:
      dp.setCursor(5, 15);
      dp.print("OTA");
      if (current_deepness == VALUE_SELECTION) {
        dp.setCursor(82, 15);
        if (ota_confirm == 1) dp.print("YES");
        else dp.print("NO");
      }
      break;

    default:
      break;
  }

  switch (current_deepness) {
    case ITEM_SELECTION:
      draw_circle_menu_orientation(dp, LAST_SETTING, 28, setting_index);
      break;
    case VALUE_SELECTION:
      dp.fillRect(81, 21, 47, 2, WHITE);
      // draw lines around values
      break;
    default:
      break;
  }

  // dp.setCursor(62, 28);
  // dp.print(number_seg);
  dp.display();
}

void display_ota_status(Adafruit_SSD1306& dp, const rlc_ota& ota) {
  dp.clearDisplay();
  dp.stopscroll();
  dp.setTextColor(WHITE);
  dp.setFont(nullptr);
  dp.setTextSize(1);

  switch (ota.get_state()) {
    case OTA_ACTIVE:
      dp.setCursor(0, 0);
      dp.print(ota.is_failsafe() ? "OTA FAILSAFE" : "OTA UPDATE");
      dp.setCursor(0, 11);
      dp.print(ota.get_ssid());
      dp.setCursor(0, 22);
      dp.print("http://");
      dp.print(ota.get_ip());
      break;

    case OTA_UPLOADING: {
      dp.setCursor(0, 2);
      if (ota.get_upload_total() > 0) {
        dp.print("UPDATING ");
        dp.print(ota.get_progress());
        dp.print("%");
      } else {
        dp.print("UPDATING ");
        dp.print((unsigned long)(ota.get_bytes_written() / 1024));
        dp.print("KB");
      }
      dp.drawRect(4, 16, 120, 12, WHITE);
      uint16_t fill_w = (uint16_t)((116UL * ota.get_progress()) / 100UL);
      if (fill_w > 0) {
        dp.fillRect(6, 18, fill_w, 8, WHITE);
      }
      break;
    }

    case OTA_SUCCESS:
      dp.setCursor(0, 4);
      dp.print("OTA COMPLETE");
      dp.setCursor(0, 18);
      dp.print("Rebooting...");
      break;

    case OTA_ERROR:
      dp.setCursor(0, 0);
      dp.print("OTA FAILED");
      dp.setCursor(0, 11);
      dp.print(ota.get_error());
      dp.setCursor(0, 22);
      dp.print(ota.is_failsafe() ? "Retry or Powercycle" : "Retry or Hold Exit");
      break;

    default:
      break;
  }

  dp.setFont(&FreeMonoBold9pt7b);
  dp.display();
}

void grad_display_update(Adafruit_SSD1306& dp, C_GRAD grad_val) {
  uint8_t setting_index = grad_val.get_item();
  uint8_t current_deepness = grad_val.get_deepness();

  dp.clearDisplay();
  dp.setTextColor(WHITE);

  dp.drawBitmap(X_Y_MATRIX_SUB_MENU[NMBR_COLON][x],
                X_Y_MATRIX_SUB_MENU[NMBR_COLON][y],
                BITMAP_SUB_MENU_ARRAY[NMBR_COLON],
                W_H_MATRIX_SUB_MENU[NMBR_COLON][WIDTH],
                W_H_MATRIX_SUB_MENU[NMBR_COLON][HEIGHT],
                1);

  dp.setCursor(25, 15);
  switch (setting_index) {
    case GRAD_START_HUE:
      dp.print("HUE1");
      dp.setCursor(82, 15);
      dp.print(grad_val.get_start_hue());
      break;
    case GRAD_START_SAT:
      dp.print("SAT1");
      dp.setCursor(82, 15);
      dp.print(grad_val.get_start_sat());
      break;
    case GRAD_START_VAL:
      dp.print("VAL1");
      dp.setCursor(82, 15);
      dp.print(grad_val.get_start_val());
      break;
    case GRAD_END_HUE:
      dp.print("HUE2");
      dp.setCursor(82, 15);
      dp.print(grad_val.get_end_hue());
      break;
    case GRAD_END_SAT:
      dp.print("SAT2");
      dp.setCursor(82, 15);
      dp.print(grad_val.get_end_sat());
      break;
    case GRAD_END_VAL:
      dp.print("VAL2");
      dp.setCursor(82, 15);
      dp.print(grad_val.get_end_val());
      break;
    case GRAD_DIMMER:
      dp.print("DIMM");
      dp.setCursor(82, 15);
      dp.print(grad_val.get_dimmer());
      break;
  }

  switch (current_deepness) {
    case GRAD_ITEM_SELECTION:
      draw_circle_menu_orientation(dp, GRAD_LAST, 28, setting_index);
      break;
    case GRAD_VALUE_SELECTION:
      dp.fillRect(81, 21, 47, 2, WHITE);
      break;
  }

  dp.display();
}

void display_saved_status(Adafruit_SSD1306& dp) {
  dp.setTextColor(WHITE);
  dp.clearDisplay();
  dp.drawBitmap(X_Y_MATRIX_SUB_MENU[NMBR_SAVED_SCREEN][x],
                X_Y_MATRIX_SUB_MENU[NMBR_SAVED_SCREEN][y],
                BITMAP_SUB_MENU_ARRAY[NMBR_SAVED_SCREEN],
                W_H_MATRIX_SUB_MENU[NMBR_SAVED_SCREEN][WIDTH],
                W_H_MATRIX_SUB_MENU[NMBR_SAVED_SCREEN][HEIGHT],
                1);
  dp.display();
}

void display_startup(Adafruit_SSD1306& dp) {
  int16_t x1, y1;
  uint16_t w, h;
  String buf = String("RLCV3");
  dp.setTextColor(WHITE);
  dp.clearDisplay();
  dp.getTextBounds(buf, 0, 0, &x1, &y1, &w, &h);  // calc width of new string
  dp.setCursor(20, (h / 2) + (32 / 2));
  dp.print(buf);
  dp.drawBitmap(128 - 32 - 20, 0, LIGHTBULB_FRAMES[current_frame], 32, 32, 1);
  dp.display();
  current_frame = (current_frame + 1) % STARTUP_ANIMATION_COUNT;
}

// index 0-4
void display_menu(Adafruit_SSD1306& dp, uint8_t index) {
  // entry zero is the left arrow for indicating left end of menu
  index++;
  int previos = 0;
  int next = 0;
  previos = index - 1;
  if (previos < 0)
    previos = last_menu_index - 1;
  next = index + 1;
  if (next >= last_menu_index)
    next = 0;

  dp.clearDisplay();

  draw_circle_menu_orientation(dp, MENU_LAST_PAGE, 28, index - 1);
  // dp.drawBitmap(2, 30, BITMAP_SCROLLBAR, 123, 1, 1);
  dp.drawBitmap(44, 1, BITMAP_MAIN_MENU_SEL, 40, 23, 1);
  // dp.drawBitmap(6 + previos * 24, 29, BITMAP_SCROLLBAR_HANDLE, 7, 3, 1);

  dp.drawBitmap(X_Y_MATRIX_MAIN_MENU[MENU_ORDER[previos]][x] - 42,
                X_Y_MATRIX_MAIN_MENU[MENU_ORDER[previos]][y],
                BITMAP_MAIN_MENU_ARRAY[MENU_ORDER[previos]],
                W_H_MATRIX_MAIN_MENU[MENU_ORDER[previos]][WIDTH],
                W_H_MATRIX_MAIN_MENU[MENU_ORDER[previos]][HEIGHT],
                1);
  dp.drawBitmap(X_Y_MATRIX_MAIN_MENU[MENU_ORDER[index]][x],
                X_Y_MATRIX_MAIN_MENU[MENU_ORDER[index]][y],
                BITMAP_MAIN_MENU_ARRAY[MENU_ORDER[index]],
                W_H_MATRIX_MAIN_MENU[MENU_ORDER[index]][WIDTH],
                W_H_MATRIX_MAIN_MENU[MENU_ORDER[index]][HEIGHT],
                1);
  dp.drawBitmap(X_Y_MATRIX_MAIN_MENU[MENU_ORDER[next]][x] + 42,
                X_Y_MATRIX_MAIN_MENU[MENU_ORDER[next]][y],
                BITMAP_MAIN_MENU_ARRAY[MENU_ORDER[next]],
                W_H_MATRIX_MAIN_MENU[MENU_ORDER[next]][WIDTH],
                W_H_MATRIX_MAIN_MENU[MENU_ORDER[next]][HEIGHT],
                1);

  dp.display();
}

void display_artnet_rec(Adafruit_SSD1306& dp, rlc_artnet& artnet_var, uint8_t menu_index) {
  uint16_t start_channel = artnet_var.get_start_channel();
  uint16_t end_channel = artnet_var.get_end_channel();
  uint16_t start_universe = artnet_var.get_start_universe();
  uint16_t end_universe = artnet_var.get_end_universe();
  uint8_t mode = artnet_var.get_current_sel();
  uint8_t dots = artnet_var.get_number_dots();
  uint8_t w_start = 48;
  int16_t x1, y1;
  uint16_t w, h;
  uint8_t offset_uni = 8;
  uint8_t offset_chan = 8;

  dp.clearDisplay();
  dp.setTextColor(WHITE);
  dp.stopscroll();

  if (mode != IP_ADDRESS) {
    switch (dots) {
      case 1:
        dp.drawBitmap(X_Y_MATRIX_ICONS[WIFI_SYMBOL_1][x],
                      X_Y_MATRIX_ICONS[WIFI_SYMBOL_1][y],
                      BITMAP_ICONS_ARRAY[WIFI_SYMBOL_1],
                      W_H_MATRIX_ICONS[WIFI_SYMBOL_1][WIDTH],
                      W_H_MATRIX_ICONS[WIFI_SYMBOL_1][HEIGHT],
                      1);
        break;
      case 2:
        dp.drawBitmap(X_Y_MATRIX_ICONS[WIFI_SYMBOL_2][x],
                      X_Y_MATRIX_ICONS[WIFI_SYMBOL_2][y],
                      BITMAP_ICONS_ARRAY[WIFI_SYMBOL_2],
                      W_H_MATRIX_ICONS[WIFI_SYMBOL_2][WIDTH],
                      W_H_MATRIX_ICONS[WIFI_SYMBOL_2][HEIGHT],
                      1);
        break;
      case 3:
        dp.drawBitmap(X_Y_MATRIX_ICONS[WIFI_SYMBOL_3][x],
                      X_Y_MATRIX_ICONS[WIFI_SYMBOL_3][y],
                      BITMAP_ICONS_ARRAY[WIFI_SYMBOL_3],
                      W_H_MATRIX_ICONS[WIFI_SYMBOL_3][WIDTH],
                      W_H_MATRIX_ICONS[WIFI_SYMBOL_3][HEIGHT],
                      1);
        break;
      default:
        dp.drawBitmap(X_Y_MATRIX_ICONS[WIFI_SYMBOL_3][x],
                      X_Y_MATRIX_ICONS[WIFI_SYMBOL_3][y],
                      BITMAP_ICONS_ARRAY[WIFI_SYMBOL_3],
                      W_H_MATRIX_ICONS[WIFI_SYMBOL_3][WIDTH],
                      W_H_MATRIX_ICONS[WIFI_SYMBOL_3][HEIGHT],
                      1);
        break;
    }

    dp.drawBitmap(X_Y_MATRIX_SUB_MENU[NMBR_ARTNET_REC_PAGE][x],
                  X_Y_MATRIX_SUB_MENU[NMBR_ARTNET_REC_PAGE][y],
                  BITMAP_SUB_MENU_ARRAY[NMBR_ARTNET_REC_PAGE],
                  W_H_MATRIX_SUB_MENU[NMBR_ARTNET_REC_PAGE][WIDTH],
                  W_H_MATRIX_SUB_MENU[NMBR_ARTNET_REC_PAGE][HEIGHT],
                  1);

    String buf_uni = String("U:");
    String buf_address = String("C:");

    switch (mode) {
      case UNIVERSE:
        dp.setCursor(2, 28);
        dp.print(buf_uni);
        dp.setCursor(23, 28);
        buf_uni = String(start_universe) + String("-") + String(end_universe);
        dp.print(buf_uni);
        break;

      case CHANNEL:
        dp.setCursor(2, 28);
        dp.print(buf_address);
        dp.setCursor(23, 28);
        buf_address = String(start_channel) + String("-") + String(end_channel);
        dp.print(buf_address);
        break;
    }
  } else {
    String ip = String("IP:");
    if (artnet_var.get_wifi_status()) {
      ip = String(ip + artnet_var.get_wifi_local_ip());
    } else {
      ip = String(ip + "Not Connected");
    }
    min_x = -12 * ip.length() + SCREEN_WIDTH / 2;
    dp.setCursor(x_scroll, 20);
    dp.print(ip);
  }
  dp.display();
}

void scroll() {
  x_scroll -= 5;
  if (x_scroll < min_x) {
    x_scroll = SCREEN_WIDTH / 3;
  }
}

void display_connecting_artnet(Adafruit_SSD1306& dp, rlc_artnet& artnet_var) {
  uint8_t dots = artnet_var.get_number_dots();
  int16_t x1, y1;
  uint16_t w, h;
  dp.clearDisplay();
  dp.setTextColor(WHITE);

  dp.drawBitmap(X_Y_MATRIX_SUB_MENU[NMBR_ARTNET_REC_PAGE][x],
                X_Y_MATRIX_SUB_MENU[NMBR_ARTNET_REC_PAGE][y],
                BITMAP_SUB_MENU_ARRAY[NMBR_ARTNET_REC_PAGE],
                W_H_MATRIX_SUB_MENU[NMBR_ARTNET_REC_PAGE][WIDTH],
                W_H_MATRIX_SUB_MENU[NMBR_ARTNET_REC_PAGE][HEIGHT],
                1);

  String buf = String("");
  for (int i = 1; i <= dots; i++) {
    buf = String(buf + ".");
  }

  dp.getTextBounds(buf, x, y, &x1, &y1, &w, &h);  // calc width of new string
  dp.setCursor((x - w / 2) + (128 / 2), 28);
  dp.print(buf);

  dp.display();
}

void display_espnow_rec(Adafruit_SSD1306& dp, rlc_espnow& espnow_var) {
  uint16_t start_u = espnow_var.get_start_universe();
  uint16_t end_u = espnow_var.get_end_universe();
  uint16_t start_c = espnow_var.get_start_channel();
  uint16_t end_c = espnow_var.get_end_channel();
  uint8_t rf_ch = espnow_var.get_rf_channel();
  uint8_t sel = espnow_var.get_current_sel();
  uint8_t dots = espnow_var.get_number_dots();

  dp.clearDisplay();
  dp.setTextColor(WHITE);
  dp.setFont(&FreeMonoBold9pt7b);
  dp.stopscroll();

  switch (dots) {
    case 1:
      dp.drawBitmap(X_Y_MATRIX_ICONS[WIFI_SYMBOL_1][x],
                    X_Y_MATRIX_ICONS[WIFI_SYMBOL_1][y],
                    BITMAP_ICONS_ARRAY[WIFI_SYMBOL_1],
                    W_H_MATRIX_ICONS[WIFI_SYMBOL_1][WIDTH],
                    W_H_MATRIX_ICONS[WIFI_SYMBOL_1][HEIGHT],
                    1);
      break;
    case 2:
      dp.drawBitmap(X_Y_MATRIX_ICONS[WIFI_SYMBOL_2][x],
                    X_Y_MATRIX_ICONS[WIFI_SYMBOL_2][y],
                    BITMAP_ICONS_ARRAY[WIFI_SYMBOL_2],
                    W_H_MATRIX_ICONS[WIFI_SYMBOL_2][WIDTH],
                    W_H_MATRIX_ICONS[WIFI_SYMBOL_2][HEIGHT],
                    1);
      break;
    case 3:
    default:
      dp.drawBitmap(X_Y_MATRIX_ICONS[WIFI_SYMBOL_3][x],
                    X_Y_MATRIX_ICONS[WIFI_SYMBOL_3][y],
                    BITMAP_ICONS_ARRAY[WIFI_SYMBOL_3],
                    W_H_MATRIX_ICONS[WIFI_SYMBOL_3][WIDTH],
                    W_H_MATRIX_ICONS[WIFI_SYMBOL_3][HEIGHT],
                    1);
      break;
  }

  dp.drawBitmap(X_Y_MATRIX_SUB_MENU[NMBR_ESPNOW_PAGE][x],
                X_Y_MATRIX_SUB_MENU[NMBR_ESPNOW_PAGE][y],
                BITMAP_SUB_MENU_ARRAY[NMBR_ESPNOW_PAGE],
                W_H_MATRIX_SUB_MENU[NMBR_ESPNOW_PAGE][WIDTH],
                W_H_MATRIX_SUB_MENU[NMBR_ESPNOW_PAGE][HEIGHT],
                1);

  switch (sel) {
    case ESPNOW_SEL_UNIVERSE: {
      dp.setCursor(2, 28);
      dp.print("U:");
      dp.setCursor(23, 28);
      String buf_uni = String(start_u) + String("-") + String(end_u);
      dp.print(buf_uni);
      break;
    }

    case ESPNOW_SEL_CHANNEL: {
      dp.setCursor(2, 28);
      dp.print("C:");
      dp.setCursor(23, 28);
      String buf_chan = String(start_c) + String("-") + String(end_c);
      dp.print(buf_chan);
      break;
    }

    case ESPNOW_SEL_RF_CHANNEL: {
      dp.setCursor(2, 28);
      dp.print("RF:");
      dp.setCursor(35, 28);
      dp.print(rf_ch);
      break;
    }
  }

  dp.display();
}

void draw_circle_menu_orientation(Adafruit_SSD1306& dp, uint8_t n, uint8_t y_position, uint8_t menu_pos) {
  uint16_t center_position = SCREEN_WIDTH / 2;
  uint8_t gap_size = 5;
  uint8_t radius = 2;
  uint8_t diameter = 2 * radius;
  uint16_t start_x_pos = center_position - ((n * radius) + ((float)(n / 2) * gap_size)) + 1;
  // alternative
  // uint16_t start_x_pos = center_position - (((diameter * n) + ((n-1)*gap_size)) / 2) + 1;

  for (uint8_t i = 0; i < n; i++) {
    // void drawCircle(uint16_t x0, uint16_t y0, uint16_t r, uint16_t color);
    if (i == menu_pos) {
      dp.fillCircle(start_x_pos, y_position, radius, WHITE);
    } else {
      dp.drawCircle(start_x_pos, y_position, radius, WHITE);
    }
    start_x_pos += diameter + gap_size;
  }
}