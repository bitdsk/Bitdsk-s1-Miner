/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#ifndef TJCORE_H
#define TJCORE_H

#include <stdint.h>
// 定义核心状态结构
typedef struct
{
    uint8_t core_id;
    uint8_t small_core_id;
} CoreIdentifier;

int get_active_small_core_count();
int get_active_large_core_count();
void clear_core_stats();
#endif
