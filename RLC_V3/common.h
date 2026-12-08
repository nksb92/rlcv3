/**
 * @file common.h
 * @brief Common header file including all major configurations and dependencies.
 */

#ifndef COMMON_H
#define COMMON_H

#include <Arduino.h>

#define FASTLED_RMT_BUILTIN 0
#define FASTLED_ESP32_I2S 1
#include <FastLED.h>

#include "c_hsv.h"
#include "c_rgb.h"
#include "config.h"
#include "menu_structure.h"
#include "rlc_artnet.h"
#include "rlc_espnow.h"
#include "rlc_ota.h"
#include "settings_menu.h"
#include "std_defines.h"

#endif