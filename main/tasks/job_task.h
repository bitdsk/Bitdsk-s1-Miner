/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#ifndef ASIC_TASK_H_
#define ASIC_TASK_H_
#include <stddef.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "mining.h"

typedef struct
{
    bm_job ** active_jobs;
    SemaphoreHandle_t semaphore;
} BitDskAsicTaskModule;
typedef struct
{
    // 0 - 63 (64字节)
    uint32_t midstate[16];

    // 64 - 83 (20字节)
    volatile uint32_t start_nonce; // 64
    uint32_t end_nonce;            // 68
    uint32_t merkle_root;          // 72
    uint32_t ntime;                // 76
    uint32_t target;               // 80

    // 84 - 103 (20字节)
    uint32_t hw_buf_addr;    // 84
    uint32_t reg_start_addr; // 88
    uint32_t reg_cont_addr;  // 92
    uint32_t reg_load_addr;  // 96
    uint32_t reg_busy_addr;  // 100

    // 104 - 127 (24字节): 填充至 128 字节对齐
    uint32_t _reserved[6]; // 填充到 128 字节边界
} __attribute__((packed, aligned(32))) mining_ctx_t;

// 与 asic_lib.S 中硬编码偏移保持严格一致，防止后续改动破坏汇编逻辑
_Static_assert(sizeof(mining_ctx_t) == 128, "mining_ctx_t size must stay 128 bytes");
_Static_assert(offsetof(mining_ctx_t, start_nonce) == 64, "mining_ctx_t.start_nonce offset mismatch");
_Static_assert(offsetof(mining_ctx_t, merkle_root) == 72, "mining_ctx_t.merkle_root offset mismatch");
_Static_assert(offsetof(mining_ctx_t, ntime) == 76, "mining_ctx_t.ntime offset mismatch");
_Static_assert(offsetof(mining_ctx_t, target) == 80, "mining_ctx_t.target offset mismatch");
_Static_assert(offsetof(mining_ctx_t, hw_buf_addr) == 84, "mining_ctx_t.hw_buf_addr offset mismatch");
_Static_assert(offsetof(mining_ctx_t, reg_start_addr) == 88, "mining_ctx_t.reg_start_addr offset mismatch");
_Static_assert(offsetof(mining_ctx_t, reg_cont_addr) == 92, "mining_ctx_t.reg_cont_addr offset mismatch");
_Static_assert(offsetof(mining_ctx_t, reg_load_addr) == 96, "mining_ctx_t.reg_load_addr offset mismatch");
_Static_assert(offsetof(mining_ctx_t, reg_busy_addr) == 100, "mining_ctx_t.reg_busy_addr offset mismatch");

void BitDsk_ASIC_task(void * pvParameters);
void basic_sha256_test();
void complete_mining_test();
void inster_queue_nonce_task(void * pvParameters);
#endif
