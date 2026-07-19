/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#ifndef TEMP_H
#define TEMP_H
#include "driver/gpio.h"
#include "esp_err.h"

float read_tmp1075_temperature();
void i2c_scan();
void alert_gpio_init();
#endif
