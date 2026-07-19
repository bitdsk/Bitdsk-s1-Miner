/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#ifndef CYD_BACKLIGHT_H
#define CYD_BACKLIGHT_H

#include <stdint.h>

/**
 * @brief 初始化 CYD 背光控制 (GPIO 21)
 */
void cyd_backlight_init(void);

/**
 * @brief 设置屏幕亮度
 * @param brightness 亮度值 (0-255)，0 为熄灭，255 为最亮
 */
void cyd_backlight_set(uint8_t percentage);

#endif
