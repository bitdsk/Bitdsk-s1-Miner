/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/pcnt.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>

#include "fan.h"

// 风扇转速读取参数
#define FAN_TACH_GPIO GPIO_NUM_11
#define PCNT_HIGH_LIMIT 10000 // 防止溢出
#define PCNT_LOW_LIMIT -10000

// PWM配置参数
#define FAN_PWM_GPIO 12 // PWM信号输出引脚
#define FAN_PWM_CHANNEL LEDC_CHANNEL_0
#define FAN_PWM_TIMER LEDC_TIMER_0
#define FAN_PWM_RESOLUTION LEDC_TIMER_8_BIT // 8位分辨率（0~255）
#define FAN_PWM_FREQ 25000                  // 25kHz（标准风扇PWM频率）

void fan_pcnt_init()
{
    pcnt_config_t pcnt_config = {
        .pulse_gpio_num = FAN_TACH_GPIO,
        .ctrl_gpio_num = PCNT_PIN_NOT_USED,
        .lctrl_mode = PCNT_MODE_KEEP, // 上升沿无动作
        .hctrl_mode = PCNT_MODE_KEEP,
        .pos_mode = PCNT_COUNT_INC,                // 上升沿计数
        .neg_mode = PCNT_CHANNEL_EDGE_ACTION_HOLD, // 下降沿不计数
        .counter_h_lim = PCNT_HIGH_LIMIT,
        .counter_l_lim = PCNT_LOW_LIMIT,
        .unit = PCNT_UNIT_0, // 使用 PCNT 单元0
        .channel = PCNT_CHANNEL_0,
    };
    pcnt_unit_config(&pcnt_config);
    pcnt_set_filter_value(PCNT_UNIT_0, 500); // 滤波
    pcnt_filter_enable(PCNT_UNIT_0);
    pcnt_counter_pause(PCNT_UNIT_0);  // 暂停计数器
    pcnt_counter_clear(PCNT_UNIT_0);  // 清零计数器
    pcnt_counter_resume(PCNT_UNIT_0); // 启动计数器
}

int64_t get_fan_rpm()
{
    int16_t pulse_count = 0;
    pcnt_get_counter_value(PCNT_UNIT_0, &pulse_count);
    pcnt_counter_clear(PCNT_UNIT_0); // 读取后清零计数器

    // 计算公式：RPM = (脉冲数 / 每转脉冲数) * 60 / 采样时间（秒）
    const int pulses_per_rev = 2;   // 根据风扇规格调整
    const float sample_time = 30.2; // 采样时间30秒  因为 watchdog读取一次大概是30.2秒
    int64_t rpm = (pulse_count / pulses_per_rev) * 60 / sample_time;
    return rpm;
}

void clear_jishuqi()
{}

// 初始化PWM
void fan_pwm_init()
{
    // 1. 配置定时器
    ledc_timer_config_t timer_config = {.speed_mode = LEDC_LOW_SPEED_MODE,
                                        .duty_resolution = FAN_PWM_RESOLUTION,
                                        .timer_num = FAN_PWM_TIMER,
                                        .freq_hz = FAN_PWM_FREQ,
                                        .clk_cfg = LEDC_AUTO_CLK};
    ESP_ERROR_CHECK(ledc_timer_config(&timer_config));

    // 2. 配置通道
    ledc_channel_config_t channel_config = {.speed_mode = LEDC_LOW_SPEED_MODE,
                                            .channel = FAN_PWM_CHANNEL,
                                            .timer_sel = FAN_PWM_TIMER,
                                            .intr_type = LEDC_INTR_DISABLE,
                                            .gpio_num = FAN_PWM_GPIO,
                                            .duty = 0,
                                            .hpoint = 0};
    ESP_ERROR_CHECK(ledc_channel_config(&channel_config));
}

// 设置风扇转速（0~100%）
void set_fan_speed(uint16_t percent)
{
    if (percent > 100)
        percent = 100;
    uint32_t duty = (percent * (1 << FAN_PWM_RESOLUTION)) / 100;
    ESP_ERROR_CHECK(ledc_set_duty(LEDC_LOW_SPEED_MODE, FAN_PWM_CHANNEL, duty));
    ESP_ERROR_CHECK(ledc_update_duty(LEDC_LOW_SPEED_MODE, FAN_PWM_CHANNEL));
}

uint16_t get_need_fan_speed(uint16_t now_percent, float now_temp)
{

    if (now_temp > 65) {
        return 100;
    } else {
        uint16_t now_ret = (uint16_t) 100 / 65 * now_temp;
        if (now_ret < 35) {
            now_ret = 35;
        } else if (now_ret > 100) {
            now_ret = 100;
        }
        return now_ret;
    }
    return 100;
}
