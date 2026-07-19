/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#include "background_processor.h"
#include "esp_log.h"
#include "esp_task_wdt.h"
#include "ets_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "global_state.h"
#include "nvs_config.h"
#include "resource_manager.h"
#include "system.h"
#include "work_queue.h"
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

static const char * TAG = "Bitdsk_BgProcessor";
static const double truediffone = 26959535291011309493156476344723991336010898738574164086137773096960.0;

__attribute__((aligned(32))) uint32_t temp_result[8];
// 后台处理任务
void BitDsk_bg_processor_task(void * pvParameters)
{

    BitDskGlobalState * global_state = (BitDskGlobalState *) pvParameters;
    char * nvs_user = nvs_config_get_string(NVS_CONFIG_STRATUM_USER, "x");

    int len = strlen(nvs_user);
    // 1. 分配空间（建议多加 1-3 字节以确保 4 字节对齐安全）
    char * local_user;
    local_user = malloc(len + 1);
    memset(local_user, 0, len + 1);
    memcpy(local_user, nvs_user, len);

    if (nvs_user)
        free(nvs_user);

    while (1) {

        // ----------================
        // ----------================
        __asm__ __volatile__("memw" ::: "memory");
        for (int i = 0; i < 6; i++) {
            volatile bitdsk_hash_slot_t * slot = &g_bitdsk_miner_state.slots[i];

            // 检查该插槽是否有刚算好的 Nonce
            if (atomic_load(&slot->ready)) {
                uint32_t finn = slot->final_hash[7];
                if (!((finn & 0x0000FFFF) || ((finn >> 20) & 0xF))) {
                    for (int j = 0; j < 7; j++) {
                        temp_result[j] = slot->final_hash[j];
                    }
                    temp_result[7] = finn;

                    if (temp_result[0] != 0) {

                        temp_result[0] = __builtin_bswap32(temp_result[0]);
                        temp_result[1] = __builtin_bswap32(temp_result[1]);
                        temp_result[2] = __builtin_bswap32(temp_result[2]);
                        temp_result[3] = __builtin_bswap32(temp_result[3]);
                        temp_result[4] = __builtin_bswap32(temp_result[4]);
                        temp_result[5] = __builtin_bswap32(temp_result[5]);
                        temp_result[6] = __builtin_bswap32(temp_result[6]);
                        temp_result[7] = __builtin_bswap32(temp_result[7]);

                        double s64 = le256todouble_scheme2(temp_result);

                        double nonce_difficulty = s64 ? (truediffone / s64) : 0.0000;

                        if (nonce_difficulty >= global_state->stratum_difficulty) {
                            // 通过 ID 直接从内存池获取关联的 Job 数据
                            uint8_t job_id = slot->job_pool_id;
                            volatile job_slot_t * slot_ptr = res_get_job_by_id(job_id); // 获取包装槽位

                            volatile bm_job * job = &slot_ptr->job_data; // 访问内部数据

                            int hahaerr = STRATUM_V1_submit_share2(global_state->sock,
                                                                   local_user, // <--- 补回了你强调的 user 参数
                                                                   job->jobid, job->extranonce2, job->ntime,
                                                                   __builtin_bswap32(slot->current_nonce), job->version);

                            if (hahaerr == -1) {
                                ets_log_queue("MI: Submit Share ERROR\n");
                            } else {
                                ets_log_queue("MI: Submit %.4f of %.4f\n", nonce_difficulty, global_state->stratum_difficulty);
                            }

                            SYSTEM_check_for_best_diff(global_state, nonce_difficulty);
                            global_state->valid_nonce_found = true;
                        }

                        // --- 5. 统计 ---
                        if (nonce_difficulty >= 0.0016) {
                            SYSTEM_notify_found_nonce(global_state, 0.0016);
                        }

                    } else {
                        printf("--- HASH: ");
                        for (int j = 0; j < 8; j++) {
                            printf("[%d] RAW: 0x%08lX", j, temp_result[j]);
                        }
                        printf("------------------------\n");
                    }
                }

                res_job_dec_ref(slot->job_pool_id);

                // 重置 Slot 标志位，让 ASIC Task 循环利用
                atomic_store(&slot->ready, false);
                atomic_store(&slot->available, true);
            }
        }
        vTaskDelay(1);

        // ----------================
        // ----------================
    }
    if (local_user)
        free(local_user);
    vTaskDelete(NULL);
}
