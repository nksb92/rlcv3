/**
 * @file fan_control.cpp
 * @brief Implementation of cooling fan control.
 */

#include "fan_control.h"
#include "segments.h"
#include "c_cct.h"
#include "c_grad.h"

#define STEP_UP 5    // Ramp Up Time:   255 * 150 ms / 5 = 7,65 s
#define STEP_DOWN 1  // Ramp Down Time: 255 * 150 ms / 1 = 38,25 s

extern segments seg;

fan_control::fan_control() {
}

fan_control::~fan_control() {
}

void fan_control::init_fan() {
  pinMode(PWM_PIN, OUTPUT);
  analogWriteFrequency(PWM_PIN, PWM_FAN_FREQ);

  set_speed(FAN_MIN_SPEED);
}

void fan_control::set_speed(uint8_t _speed) {
  // check FAN_MIN_SPEED and FAN_ZERO_RPM mode
  // if target speed is smaller (or equal) than FAN_MIN_SPEED and FAN_ZERO_RPM is true
  // set fan to off
  if (_speed <= FAN_MIN_SPEED) {
    if (FAN_ZERO_RPM) {
      _speed = 0;
    } else {
      _speed = FAN_MIN_SPEED;
    }
  }

  analogWrite(PWM_PIN, _speed);
}

void fan_control::set_target_speed(uint8_t _target) {
  target_speed = _target;
}

void fan_control::update() {
  if (current_speed < target_speed) {
    if (target_speed - current_speed < STEP_UP) {
      current_speed = target_speed;
    } else {
      current_speed += STEP_UP;
    }
    set_speed(current_speed);
  }

  if (current_speed > target_speed) {
    if (current_speed - target_speed < STEP_DOWN) {
      current_speed = target_speed;
    } else {
      current_speed -= STEP_DOWN;
    }
    set_speed(current_speed);
  }
}

void fan_control::calc_hsv_speed(C_HSV color) {
  uint8_t hue = 0;
  uint8_t sat = 0;
  uint8_t val = 0;

  hue = color.get_hue();

  if (seg.get_value_mode() == VALUE_PERCENTAGE) {
    sat = map(color.get_sat(), 0, 100, 0, 255);
    val = map(color.get_val(), 0, 100, 0, 255);
  } else {
    sat = color.get_sat();
    val = color.get_val();
  }
  CHSV temp_hsv(hue, sat, val);
  CRGB temp_rgb;
  hsv2rgb_rainbow(temp_hsv, temp_rgb);
  calc_rgb_speed(temp_rgb);
}

void fan_control::calc_rgb_speed(CRGB color) {
  uint16_t sum = 0;
  sum += color.r + color.g + color.b;

  evaluate_sum(sum);
}

void fan_control::calc_cct_speed(c_cct color) {
  uint8_t brightness = color.get_brightness();
  if (seg.get_value_mode() == VALUE_PERCENTAGE) {
    brightness = map(brightness, 0, 100, 0, 255);
  }
  
  // Scale to 0-765 range to match RGB scaling
  // Since CCT mode only drives white LEDs (equivalent to 1 or 2 channels),
  // we scale by 3 to represent full thermal load at 100% brightness.
  uint16_t sum = (uint16_t)brightness * 3;
  evaluate_sum(sum);
}

void fan_control::calc_grad_speed(C_GRAD grad) {
  uint8_t ss = grad.get_start_sat();
  uint8_t sv = grad.get_start_val();
  uint8_t es = grad.get_end_sat();
  uint8_t ev = grad.get_end_val();
  uint8_t dimmer = grad.get_dimmer();

  if (seg.get_value_mode() == VALUE_PERCENTAGE) {
    ss = map(ss, 0, 100, 0, 255);
    sv = map(sv, 0, 100, 0, 255);
    es = map(es, 0, 100, 0, 255);
    ev = map(ev, 0, 100, 0, 255);
    dimmer = map(dimmer, 0, 100, 0, 255);
  }

  CRGB start_rgb, end_rgb;
  hsv2rgb_rainbow(CHSV(grad.get_start_hue(), ss, sv), start_rgb);
  hsv2rgb_rainbow(CHSV(grad.get_end_hue(), es, ev), end_rgb);
  start_rgb.nscale8_video(dimmer);
  end_rgb.nscale8_video(dimmer);

  uint16_t start_sum = (uint16_t)start_rgb.r + start_rgb.g + start_rgb.b;
  uint16_t end_sum = (uint16_t)end_rgb.r + end_rgb.g + end_rgb.b;
  evaluate_sum(start_sum > end_sum ? start_sum : end_sum);
}

void fan_control::evaluate_sum(uint16_t _sum) {
  if (_sum > 765) {
    _sum = 765;
  }

  // set fan target to values between 0 and FAN_MAX_SPEED
  // FAN_MIN_SPEED is not used to check for FAN_ZERO_RPM mode
  // in function set_speed()
  uint8_t fan_speed = map(_sum, 0, 765, FAN_MIN_SPEED, FAN_MAX_SPEED);

  set_target_speed(fan_speed);
}
