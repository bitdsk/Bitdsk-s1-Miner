/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#ifndef BACKGROUND_PROCESSOR_H
#define BACKGROUND_PROCESSOR_H

#include <stdbool.h>
#include <stdint.h>

typedef struct
{
    uint8_t job_pool_id;    // <--- 关联 ID
    uint32_t current_nonce; // <--- 结果 Nonce
    uint32_t final_hash[8]; // <--- 结果 Hash
} hash_work_item_t;

void BitDsk_bg_processor_task(void * pvParameters);
hash_work_item_t * get_work_item();
hash_work_item_t * get_work_item_atomic();
#endif // BACKGROUND_PROCESSOR_H
