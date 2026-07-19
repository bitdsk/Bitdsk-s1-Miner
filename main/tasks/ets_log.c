/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#include "ets_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

// 引入真正的底层输出函数
#include "rom/uart.h"

#include "esp_task_wdt.h" // 必须包含这个头文件

//  如何使用？
// 在main.c 初始化处：

static char log_buffer[LOG_BUF_SIZE];
static volatile uint32_t head = 0;
static volatile uint32_t tail = 0;

static void log_flush_task(void * pv)
{
    while (1) {
        int count = 0;
        while (head != tail && count < 128) {
            // 使用 uart_tx_one_char 代替 ets_write_char
            // 0 代表第一个串口 (UART0)，即通常的 USB 调试口
            uart_tx_one_char(log_buffer[head]);
            head = (head + 1) % LOG_BUF_SIZE;

            count++;
        }
        // 适当缩短延迟，让日志输出更及时
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

void ets_log_init(void)
{
    xTaskCreatePinnedToCore(log_flush_task, "BitDsk_LogFlush", 2048, NULL, 0, NULL, 0);
}

void ets_log_queue(const char * fmt, ...)
{
    char temp[128];
    va_list args;
    va_start(args, fmt);
    int len = vsnprintf(temp, sizeof(temp), fmt, args);
    va_end(args);

    if (len <= 0)
        return;

    for (int i = 0; i < len; i++) {
        uint32_t next_tail = (tail + 1) % LOG_BUF_SIZE;
        if (next_tail == head)
            break;
        log_buffer[tail] = temp[i];
        tail = next_tail;
    }
}
