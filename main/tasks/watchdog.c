/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#include "watchdog.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "global_function.h"

#include "math.h"
#include "mining.h"
#include "nvs_config.h"
#include "serial.h"
#include <string.h>

#include "esp_timer.h"
#include <time.h>

#include "connect.h"
#include "esp_wifi.h"
#include "stratum_task.h"

#include "esp_clk_tree.h" // 包含获取频率的 API
#include "esp_system.h"
#include "fan.h"
#include "hal/cpu_hal.h"
#include "temp.h"
#include "tj_core.h"

#include "esp_private/esp_clk.h" // 注意：这是私有头文件

#include "ets_log.h"

#define clamp(value, min, max) ((value) < (min)) ? (min) : ((value) > (max)) ? (max) : (value)

static const char * TAG = "BitDsk_Watchdog";
int64_t nouptime_in_sec = 0;
int64_t nouptime_in_min = 0;
int notify_time_in_seconds = 0;


void send_xintiaobao(void * pvParameters)
{
    BitDskGlobalState * GLOBAL_STATE = (BitDskGlobalState *) pvParameters;
    while (1) {

        if (GLOBAL_STATE->restart_wifi_and_socket == false) {
            /// auth
            char * stratum_user = nvs_config_get_string(NVS_CONFIG_STRATUM_USER, "");
            char * stratum_pass = nvs_config_get_string(NVS_CONFIG_STRATUM_PASS, "");
            STRATUM_V1_authenticate(GLOBAL_STATE->sock, stratum_user, stratum_pass);

            free(stratum_user);
            stratum_user = NULL;
            free(stratum_pass);
            stratum_pass = NULL;
        }
        vTaskDelay(3000);
    }

    vTaskDelete(NULL);
}
void watchdog(void * pvParameters)
{
    BitDskGlobalState * GLOBAL_STATE = (BitDskGlobalState *) pvParameters;

    // watchdog
    if (GLOBAL_STATE->watchdogtime > 0) {

        nouptime_in_sec = (int64_t) ((esp_timer_get_time() - GLOBAL_STATE->last_submit_time) / 1000000);

        nouptime_in_min = nouptime_in_sec / 60;
        ESP_LOGW(TAG, "NoShare: %d(min), SetTime: %d(min)", (int) nouptime_in_min, (int) GLOBAL_STATE->watchdogtime);
        if (nouptime_in_min > 0 && nouptime_in_min >= GLOBAL_STATE->watchdogtime) {
            ESP_LOGE(TAG, "watchdogtime is overtime relink POOL...");
            nouptime_in_min = 0;
            restart_wifi_(GLOBAL_STATE);
            return;
        }
    }

    // last_mining_notify_time
    if (GLOBAL_STATE->last_mining_notify_time != 0) {
        notify_time_in_seconds = (int) ((esp_timer_get_time() - GLOBAL_STATE->last_mining_notify_time) / 1000000);

        if (notify_time_in_seconds >= 3600) {
            ESP_LOGE(TAG, "Wifi is down,relink... Please check wifi....");
            GLOBAL_STATE->last_mining_notify_time = 0;

            //
            restart_wifi_(GLOBAL_STATE);
            return;
        }
    }
    // wifi
    if (!is_wifi_connected()) {
        ESP_LOGE(TAG, "Wifi down,relink.");
        restart_wifi_(GLOBAL_STATE);
        return;
    }
}
void check_fragmentation(void)
{
    size_t total_free = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    size_t largest_block = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);

    printf("总空闲内存: %d bytes\n", total_free);
    printf("最大连续空闲块: %d bytes\n", largest_block);

    // 计算碎片化率
    float fragmentation = 0.0;
    if (total_free > 0) {
        fragmentation = (1.0 - (float) largest_block / total_free) * 100.0;
    }

    printf("碎片化率: %.2f%%\n", fragmentation);

    // 设定阈值
    if (fragmentation > 50.0) {
        printf("⚠️  严重碎片化警告！\n");
    }

    // 检查是否可能分配失败
    size_t needed = 1024; // 假设需要1KB
    if (largest_block < needed) {
        printf("❌ 无法分配 %d 字节的连续内存！\n", needed);
    }
}

void dump_memory_info(void)
{
    printf("=== 内存堆状态 ===\n");

    // 获取并打印每个堆的统计信息
    multi_heap_info_t info;

    // 内部RAM堆
    heap_caps_get_info(&info, MALLOC_CAP_INTERNAL);
    printf("内部RAM堆:\n");
    printf("  空闲: %d 字节\n", info.total_free_bytes);
    printf("  最大空闲块: %d 字节\n", info.largest_free_block);
    printf("  已分配块数: %d\n", info.allocated_blocks);
    printf("  空闲块数: %d\n", info.free_blocks);

    // 外部PSRAM堆
    if (heap_caps_get_free_size(MALLOC_CAP_SPIRAM) > 0) {
        heap_caps_get_info(&info, MALLOC_CAP_SPIRAM);
        printf("\n外部PSRAM堆:\n");
        printf("  空闲: %d 字节\n", info.total_free_bytes);
        printf("  最大空闲块: %d 字节\n", info.largest_free_block);
    }

    // 所有堆的总和
    printf("\n总计:\n");
    printf("  总空闲内存: %ld 字节\n", esp_get_free_heap_size());
    printf("  历史最小空闲: %ld 字节\n", esp_get_minimum_free_heap_size());
}

void BitDsk_watchdog_task(void * pvParameters)
{

    BitDskGlobalState * GLOBAL_STATE = (BitDskGlobalState *) pvParameters;

    while (1) {

        if (GLOBAL_STATE->restart_wifi_and_socket == false) {
            ets_log_queue("WatD: [M] Hea: %ld, INT: %d\n", (long) esp_get_free_heap_size(),
                          (int) heap_caps_get_free_size(MALLOC_CAP_INTERNAL));

            ets_log_queue("WatD: Rel: %llu\n", (unsigned long long) GLOBAL_STATE->chongliancishu);

            // 在 sdkconfig 中开启：
            // Component config -> FreeRTOS -> Kernel -> configGENERATE_RUN_TIME_STATS  比较吃cpu
            // Component config -> FreeRTOS -> Kernel -> configUSE_STATS_FORMATTING_FUNCTIONS

            watchdog(GLOBAL_STATE);
        }

        vTaskDelay(60000 / portTICK_PERIOD_MS);

        // 如果发现 Drift 很大：可以尝试在 sdkconfig 中检查 CONFIG_ESP32_WIFI_AMPDU_TX_ENABLED 等参数，或者减少日志打印频率。

        if (GLOBAL_STATE->is_firmware_update == true) {
            break;
        }
    }

    vTaskDelete(NULL);
}
// 初始化
void init_adjuster(void * pvParameters)
{
    BitDskGlobalState * GLOBAL_STATE = (BitDskGlobalState *) pvParameters;
    BitDskDynamicAdjuster * adj = &GLOBAL_STATE->dynamic_freq_ms;

    adj->last_nonce_count = 0;
    adj->current_nonce_count = 0;
    adj->current_interval_ms = GLOBAL_STATE->asic_job_frequency_ms;
    ;                                              // 初始值可设为理论计算值
    adj->window_start_time = esp_timer_get_time(); // 实现获取时间的函数
    adj->isstart = true;
}
//  周期性统计与调整
void update_interval(void * pvParameters)
{
    BitDskGlobalState * GLOBAL_STATE = (BitDskGlobalState *) pvParameters;
    BitDskDynamicAdjuster * adj = &GLOBAL_STATE->dynamic_freq_ms;
    time_t now = esp_timer_get_time();

    ESP_LOGW(TAG, "Nonce Num:%lld,New Nonce Num:%lld,Dynamic ms:%.2f", adj->last_nonce_count, adj->current_nonce_count,
             GLOBAL_STATE->asic_job_frequency_ms);

    // 噪声容忍 ±2%的nonce变化视为无意义
    double change_ratio = (double) adj->current_nonce_count / (double) adj->last_nonce_count;
    if (fabs(change_ratio - 1.0) < 0.02) {
        adj->current_nonce_count = 0;
        adj->window_start_time = now;
        return;
    }
    double new_interval_ms = adj->current_interval_ms;
    // 检查是否到达时间窗口（例如1分钟）
    if (adj->shangciyifangxiang == 0 && adj->current_nonce_count > adj->last_nonce_count) {
        // Nonce增加：加速发送（减小间隔）
        new_interval_ms *= 0.99; // 按比例调整（如减少5%）
        adj->shangciyifangxiang = 1;
    } else if (adj->shangciyifangxiang == 0 && adj->current_nonce_count <= adj->last_nonce_count) {
        // Nonce减少：减速发送（增大间隔）
        new_interval_ms *= 1.01; // 按比例调整（如增加5%）
        adj->shangciyifangxiang = -1;
    } else if (adj->shangciyifangxiang == 1 && adj->current_nonce_count > adj->last_nonce_count) {
        // Nonce增加：加速发送（减小间隔）
        new_interval_ms *= 0.99; // 按比例调整（如减少5%）
        adj->shangciyifangxiang = 1;
    } else if (adj->shangciyifangxiang == 1 && adj->current_nonce_count < adj->last_nonce_count) {
        // Nonce减少：减速发送（增大间隔）
        new_interval_ms *= 1.01; // 按比例调整（如增加5%）
        adj->shangciyifangxiang = -1;
    } else if (adj->shangciyifangxiang == -1 && adj->current_nonce_count > adj->last_nonce_count) {
        // Nonce减少：减速发送（增大间隔）
        new_interval_ms *= 1.01; // 按比例调整（如增加5%）
        adj->shangciyifangxiang = -1;
    } else if (adj->shangciyifangxiang == -1 && adj->current_nonce_count < adj->last_nonce_count) {
        // Nonce增加：加速发送（减小间隔）
        new_interval_ms *= 0.99; // 按比例调整（如减少5%）
        adj->shangciyifangxiang = 1;
    }

    adj->current_interval_ms = 0.2 * new_interval_ms + 0.8 * adj->current_interval_ms;

    // 更新状态，重置计数器
    adj->last_nonce_count = adj->current_nonce_count;
    adj->current_nonce_count = 0;
    adj->window_start_time = now;
    GLOBAL_STATE->asic_job_frequency_ms = adj->current_interval_ms;
    GLOBAL_STATE->asic_job_ticks = pdMS_TO_TICKS(GLOBAL_STATE->asic_job_frequency_ms);
}
// 每次收到Nonce时更新计数器
void on_nonce_received(void * pvParameters, uint32_t nonces)
{
    BitDskGlobalState * GLOBAL_STATE = (BitDskGlobalState *) pvParameters;
    BitDskDynamicAdjuster * adj = &GLOBAL_STATE->dynamic_freq_ms;
    adj->current_nonce_count += nonces;
}
