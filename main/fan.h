/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#ifndef fan_H
#define fan_H

#include <stdint.h>
#include "driver/gpio.h"
#include "esp_err.h"
void fan_pcnt_init();
int64_t get_fan_rpm();
void clear_jishuqi();
void fan_pwm_init();
void set_fan_speed(uint16_t percent);
uint16_t get_need_fan_speed(uint16_t now_percent, float now_temp);
#endif
