/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#include "cyd_backlight.h"
#include "driver/ledc.h"
#include "esp_err.h"

// CYD 常规引脚定义
#define CYD_BACKLIGHT_GPIO 21
#define CYD_LEDC_TIMER LEDC_TIMER_0
#define CYD_LEDC_MODE LEDC_LOW_SPEED_MODE
#define CYD_LEDC_CHANNEL LEDC_CHANNEL_0
#define CYD_LEDC_RESOLUTION LEDC_TIMER_8_BIT // 8位分辨率 (0-255)
#define CYD_LEDC_FREQ_HZ 5000                // 5kHz 频率，避开人眼闪烁感

void cyd_backlight_init(void)
{
    // 1. 配置定时器
    ledc_timer_config_t ledc_timer = {.speed_mode = CYD_LEDC_MODE,
                                      .duty_resolution = CYD_LEDC_RESOLUTION,
                                      .timer_num = CYD_LEDC_TIMER,
                                      .freq_hz = CYD_LEDC_FREQ_HZ,
                                      .clk_cfg = LEDC_AUTO_CLK};
    ESP_ERROR_CHECK(ledc_timer_config(&ledc_timer));

    // 2. 配置通道
    ledc_channel_config_t ledc_channel = {.speed_mode = CYD_LEDC_MODE,
                                          .channel = CYD_LEDC_CHANNEL,
                                          .timer_sel = CYD_LEDC_TIMER,
                                          .intr_type = LEDC_INTR_DISABLE, // 无需中断
                                          .gpio_num = CYD_BACKLIGHT_GPIO,
                                          .duty = 128, // 初始启动亮度 50%
                                          .hpoint = 0};
    ESP_ERROR_CHECK(ledc_channel_config(&ledc_channel));
}

/**
 * @brief 设置屏幕亮度 (按百分比)
 * @param percentage 亮度百分比 (0-100)
 */
void cyd_backlight_set(uint8_t percentage)
{
    // 自动限幅：确保输入不会超过 100
    if (percentage > 100) {
        percentage = 100;
    }

    // 将 0-100 映射到 0-255
    // 使用 uint32 计算防止溢出：(百分比 * 255) / 100
    uint32_t duty = (percentage * 255) / 100;

    // 更新硬件占空比
    ESP_ERROR_CHECK(ledc_set_duty(CYD_LEDC_MODE, CYD_LEDC_CHANNEL, duty));
    ESP_ERROR_CHECK(ledc_update_duty(CYD_LEDC_MODE, CYD_LEDC_CHANNEL));
}
