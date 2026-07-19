/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#ifndef RESOURCE_MANAGER_H
#define RESOURCE_MANAGER_H

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "global_state.h" // 确保能访问 bm_job 结构体
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

// 定义池子大小。如果内存允许，建议设为 12 或 16 以应对高频 Job 切换
#define JOB_POOL_SIZE 8

// 管理器槽位：包装了 bm_job
typedef struct
{
    // 1. 将 bm_job 放在最前面，确保它的起始地址就是 slot 的起始地址
    // 之前bm_job 是 144 字节 (16 * 9)，这已经是对齐的
    bm_job job_data; // 偏移 0, 长度 144

    // 2. 状态成员
    atomic_int ref_count;       // 偏移 144
    atomic_bool is_calculating; // 偏移 148
    uint8_t slot_id;            // 偏移 149

    // 150 - 255: 填充区 (Padding)
    // 144 + 4 + 1 + 1 = 150 字节。
    // 为了对齐到 64 字节边界的倍数，下一个安全点是 256 (64 * 4)。
    // 256 - 150 = 106 字节填充。
    uint8_t _padding_total[106];

} __attribute__((aligned(64))) job_slot_t;
// 初始化资源池
void res_manager_init(void);

job_slot_t * IRAM_ATTR res_acquire_job_slot(TickType_t timeout);

// 【生产者调用】发布任务：在新逻辑下，只需确保引用计数为 1（由 acquire 完成）
void res_publish_job(job_slot_t * slot);

// 【消费者调用】增加引用：当发现 Nonce 时调用，确保 Background 处理完前 Job 不被释放
void res_job_inc_ref(uint8_t slot_id);

// 【消费者调用】减少引用：ASIC 算完或 Background 提交完后调用
void res_job_dec_ref(uint8_t slot_id);

// 【通用获取】根据 ID 获取指针
job_slot_t * IRAM_ATTR res_get_job_by_id(uint8_t slot_id);

void res_job_pool_clear_all_references(void);

void res_job_mark_calculating(uint8_t slot_id, bool state);
bool res_job_is_still_valid(uint8_t slot_id);

#endif
