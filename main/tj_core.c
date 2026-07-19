/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#include "tj_core.h"
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
static const char * TAG = "BitDsk_TjCore";

#define MAX_CORES 2048      // 小核心总数上限（根据硬件规格调整）
#define MAX_LARGE_CORES 128 // 大核心总数上限（7位core_id范围0-127）

// 全局统计状态
static CoreIdentifier active_cores[MAX_CORES]; // 记录所有活跃小核心
static int active_count = 0;                   // 当前活跃小核心总数

static uint8_t active_large_core_ids[MAX_LARGE_CORES]; // 记录所有活跃大核心ID
static int active_large_count = 0;                     // 当前活跃大核心总数

static uint16_t reverse_uint16(uint16_t num)
{
    return (num >> 8) | (num << 8);
}

static uint32_t reverse_uint32(uint32_t val)
{
    return ((val >> 24) & 0xff) |      // Move byte 3 to byte 0
           ((val << 8) & 0xff0000) |   // Move byte 1 to byte 2
           ((val >> 8) & 0xff00) |     // Move byte 2 to byte 1
           ((val << 24) & 0xff000000); // Move byte 0 to byte 3
}

// --- 核心统计逻辑修改 ---
void set_core_num(char * asic_xinpian, uint8_t asic_result_job_id, uint32_t asic_result_nonce)
{}
int get_active_small_core_count()
{
    return active_count;
}

int get_active_large_core_count()
{
    return active_large_count;
}

void clear_core_stats()
{
    active_count = 0;
    active_large_count = 0;
}
