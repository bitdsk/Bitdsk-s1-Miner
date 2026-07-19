/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#include "resource_manager.h"
#include "esp_attr.h"
#include "esp_log.h"
#include <string.h>

// 放在 DRAM 保证总线访问最快
static DRAM_ATTR __attribute__((aligned(64))) job_slot_t g_job_pool[JOB_POOL_SIZE];

// 信号量：代表当前空闲的 Job 坑位数量
static SemaphoreHandle_t g_available_sem;

void res_manager_init(void)
{
    // 信号量初始值为池子总大小
    g_available_sem = xSemaphoreCreateCounting(JOB_POOL_SIZE, JOB_POOL_SIZE);

    for (int i = 0; i < JOB_POOL_SIZE; i++) {
        g_job_pool[i].slot_id = i;
        atomic_init(&g_job_pool[i].ref_count, 0); // 初始计数为 0
        memset(&g_job_pool[i].job_data, 0, sizeof(bm_job));
    }
}

// 得到一个空slot
job_slot_t * IRAM_ATTR res_acquire_job_slot(TickType_t timeout)
{

    // 仅通过信号量控制上限
    if (xSemaphoreTake(g_available_sem, timeout) == pdTRUE) {
        for (int i = 0; i < JOB_POOL_SIZE; i++) {

            // 内存屏障确保读取最新引用计数

            // 只要是 0 就认为是空闲，直接返回指针
            if (atomic_load(&g_job_pool[i].ref_count) == 0) {

                return &g_job_pool[i];
            }
        }
        // 若信号量拿到但没找到 0（极端情况），归还信号量
        xSemaphoreGive(g_available_sem);
    }
    return NULL;
}
void res_publish_job(job_slot_t * slot)
{
    // 高效化修改：去掉所有遍历。
    // 此时 ref_count 已经是 1，代表“生产者已写入且待计算”。
}
// 执行+ 1 操作
void res_job_inc_ref(uint8_t slot_id)
{
    if (slot_id < JOB_POOL_SIZE) {
        atomic_fetch_add(&g_job_pool[slot_id].ref_count, 1);
    }
}
// 执行减 1 操作
void res_job_dec_ref(uint8_t slot_id)
{
    if (slot_id >= JOB_POOL_SIZE)
        return;

    int current = atomic_load(&g_job_pool[slot_id].ref_count);

    // 防御性判断：如果已经是 0 了，绝对不再减
    if (current <= 0) {
        atomic_store(&g_job_pool[slot_id].ref_count, 0); // 强制归零，防止已经是负数
        return;
    }

    // 执行减 1 操作
    int prev = atomic_fetch_sub(&g_job_pool[slot_id].ref_count, 1);

    // 如果减完之后发现之前是 1（现在变 0 了），归还信号量
    if (prev == 1) {
        xSemaphoreGive(g_available_sem);
    } else if (prev <= 0) {
        atomic_store(&g_job_pool[slot_id].ref_count, 0);
    }
}
// 根据 id得到data
job_slot_t * IRAM_ATTR res_get_job_by_id(uint8_t slot_id)
{
    if (slot_id < JOB_POOL_SIZE) {
        return &g_job_pool[slot_id];
    }
    return NULL;
}

/**
 * @brief 安全地回收所有未处理的任务（用于矿池下发 Clean Jobs 时）
 * 遍历 JOB_POOL_SIZE 个槽位，如果发现引用计数 > 0，则执行减 1 操作。
 */
void res_job_pool_clear_all_references(void)
{
    for (int i = 0; i < JOB_POOL_SIZE; i++) {

        // 原子读取引用计数
        int count = atomic_load(&g_job_pool[i].ref_count);

        if (count > 0) {
            // 如果 ASIC 正在计算这个槽位

            if (atomic_load(&g_job_pool[i].is_calculating) == false) {
                res_job_dec_ref(i);
            }
        }
    }
}
// 宣告：我在用这个槽位，谁也别想彻底毁掉它
void res_job_mark_calculating(uint8_t slot_id, bool state)
{
    if (slot_id < JOB_POOL_SIZE) {
        atomic_store(&g_job_pool[slot_id].is_calculating, state);
    }
}

bool res_job_is_still_valid(uint8_t slot_id)
{
    if (slot_id >= JOB_POOL_SIZE)
        return false;
    return (atomic_load(&g_job_pool[slot_id].ref_count) > 0);
}
