/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#include "driver/i2c.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_config.h"
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "temp.h"
static const char * TAG = "BitDsk_Temp";

#define TMP1075_ADDR 0x48 // TMP1075 I2C 地址 // A2=GND, A1=GND, A0=GND
#define I2C_MASTER_PORT 0
// ALERT 引脚
#define ALERT_PIN GPIO_NUM_10

float read_tmp1075_temperature()
{
    uint8_t reg_addr = 0x00; // 温度寄存器地址
    uint8_t data[2] = {0};

    // 写入寄存器地址
    esp_err_t ret = i2c_master_write_to_device(I2C_MASTER_PORT, // I2C 端口号（如 I2C_NUM_0）
                                               TMP1075_ADDR,    // 传感器地址 0x48
                                               &reg_addr, 1,    // 发送寄存器地址
                                               1000 / portTICK_PERIOD_MS);
    if (ret != ESP_OK)
        return -273.15;

    // 读取数据
    ret = i2c_master_read_from_device(I2C_MASTER_PORT, TMP1075_ADDR, data, 2, 1000 / portTICK_PERIOD_MS);
    if (ret != ESP_OK)
        return -273.15;

    // 数据解析（同上）
    int16_t raw = (data[0] << 4) | (data[1] >> 4);
    if (raw & 0x800)
        raw |= 0xF000;
    return raw * 0.0625;
}

void i2c_scan()
{
    ESP_LOGW(TAG, "Scanning I2C bus start...");
    for (uint8_t addr = 0x08; addr < 0x77; addr++) {
        i2c_cmd_handle_t cmd = i2c_cmd_link_create();
        i2c_master_start(cmd);
        i2c_master_write_byte(cmd, (addr << 1) | I2C_MASTER_WRITE, true);
        i2c_master_stop(cmd);
        esp_err_t ret = i2c_master_cmd_begin(I2C_MASTER_PORT, cmd, 50 / portTICK_PERIOD_MS);
        i2c_cmd_link_delete(cmd);
        if (ret == ESP_OK) {
            ESP_LOGW(TAG, "Device found at: 0x%02X", addr);
        } else if (ret == ESP_ERR_TIMEOUT) {
        } else {
            ESP_LOGW(TAG, "address 0x%02X error: %s", addr, esp_err_to_name(ret));
        }
    }
    ESP_LOGW(TAG, "Scanning I2C bus End...");
}

void alert_gpio_init()
{
    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << ALERT_PIN),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&io_conf);
}
