/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#include "esp_log.h"
#include "esp_system.h"
#include "global_function.h"
#include "global_state.h"
#include "mining.h"
#include "string.h"
#include "work_queue.h"
#include <limits.h>

#include "esp_task_wdt.h" // 确保包含头文件
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "resource_manager.h"
#include <esp_sntp.h>
#include <stdatomic.h>
#include <sys/time.h>

static const char * TAG = "BitDsk_CreatJob";

// 在文件顶部定义一个简单的限流宏，防止打印过快
static uint32_t last_print_time = 0;
#define LOG_LIMIT(interval, format, ...)                                                                                           \
    {                                                                                                                              \
        uint32_t now = esp_log_timestamp();                                                                                        \
        if (now - last_print_time >= interval) {                                                                                   \
            printf(DRAM_STR("[%s] " format "\n"), TAG, ##__VA_ARGS__);                                                             \
            last_print_time = now;                                                                                                 \
        }                                                                                                                          \
    }

void IRAM_ATTR BitDsk_create_jobs_task(void * pvParameters)
{
    esp_task_wdt_add(NULL); // 注册任务到 TWDT
    BitDskGlobalState * GLOBAL_STATE = (BitDskGlobalState *) pvParameters;

    // 初始化active_jobs valid_jobs

    /// 预留局部缓冲区存放 extranonce1 副本，避免循环内读全局 SRAM
    char local_e1[32] = {0};

    // 【增加】定义静态变量，用于跨消息对比 nTime
    static uint32_t last_ntime_val = 0;
    // 【增加】将 e2_num 定义在循环外，实现“跨 JobID 接力”
    uint32_t e2_num = 100;

    bool ls_is_need_sendwork = false;
    while (1) {
        esp_task_wdt_reset();
        if (GLOBAL_STATE->stratum_queue.count < 1) {

            vTaskDelay(5); // 适当增加延迟，减少 CPU 空转a
            esp_task_wdt_reset();
            continue;
        }

        res_job_pool_clear_all_references();

        struct_mining_notify * mining_notification = NULL;

        while (GLOBAL_STATE->stratum_queue.count > 0) {
            esp_task_wdt_reset();

            struct_mining_notify * current = (struct_mining_notify *) queue_dequeue(&GLOBAL_STATE->stratum_queue);
            // 只要有新消息，就尝试中断当前的 ASIC 计算，抢占时间
            atomic_store(&GLOBAL_STATE->get_new_need_brk_hw, true);

            // 如果服务器要求丢弃之前的工作（clean_jobs = true）
            if ((atomic_load(&GLOBAL_STATE->abandon_work)) && (GLOBAL_STATE->ASIC_jobs_queue.count > 0)) {
                atomic_store(&GLOBAL_STATE->abandon_work_hw, true);
                ASIC_jobs_queue_clear_n(&GLOBAL_STATE->ASIC_jobs_queue);
            }
            // 释放之前保留的消息（如果有）
            if (mining_notification != NULL) {
                STRATUM_V1_free_mining_notify(mining_notification);
            }
            // 保留当前消息
            mining_notification = current;
        }

        atomic_store(&GLOBAL_STATE->abandon_work, false);
        atomic_store(&GLOBAL_STATE->abandon_work_hw, false);

        if (mining_notification == NULL) {
            vTaskDelay(2);
            esp_task_wdt_reset();
            continue;
        }
        // ######### 核心修改逻辑 (修正版) ##########

        uint32_t current_ntime_val = mining_notification->ntime;

        // 判断逻辑保持不变
        if (current_ntime_val > last_ntime_val) {
            // 只有时间真的增加了（出新块或跨秒），才重置
            e2_num = 100;
            last_ntime_val = current_ntime_val;
        } else {
            if (e2_num > 0xFFFFFFF0)
                e2_num = 100;
        }

        // ######### 核心修改逻辑 END ##########

        uint32_t local_v_mask = GLOBAL_STATE->version_mask;
        uint32_t local_e2_size = GLOBAL_STATE->extranonce2_size;
        strncpy(local_e1, GLOBAL_STATE->extranonce1, sizeof(local_e1) - 1);
        local_e1[sizeof(local_e1) - 1] = '\0';

        while ((atomic_load(&GLOBAL_STATE->abandon_work) == false) && GLOBAL_STATE->stratum_queue.count == 0 && e2_num < UINT_MAX &&
               GLOBAL_STATE->restart_wifi_and_socket == false) {
            esp_task_wdt_reset(); // 显式喂狗
            if (GLOBAL_STATE->ASIC_jobs_queue.count >= QUEUE_SIZE || GLOBAL_STATE->ASIC_jobs_queue.count >= JOB_POOL_SIZE) {
                vTaskDelay(3);
                esp_task_wdt_reset();
                continue;
            }

            // --- 4. 构建任务 ---
            // 根据extranonce2_size计算extranonce2  , extranonce2_auto_num 每一轮+1
            char * e2_str = extranonce_2_generate(e2_num, local_e2_size);
            if (!e2_str) {
                free(e2_str);
                break;
            }

            // 计算 coinbase =  coinb1 + extranonce1 + extranonce2 + coinb2
            char * coinbase_tx =
                construct_coinbase_tx(mining_notification->coinbase_1, mining_notification->coinbase_2, local_e1, e2_str);
            if (!coinbase_tx) {
                free(e2_str);
                free(coinbase_tx);
                break;
            }
            char * merkle_root =
                calculate_merkle_root_hash_static(coinbase_tx, mining_notification->merkle_branches,
                                                  mining_notification->n_merkle_branches // 编译器提示你应该用这个名字
                );

            if (merkle_root && strlen(merkle_root) == 64) {

                job_slot_t * slot = res_acquire_job_slot(pdMS_TO_TICKS(10)); // 自动阻塞等待空位，解决死锁
                if (slot) {
                    // 每次使用前，确确实实地清空 slot 数据，防止残留
                    memset(&slot->job_data, 0, sizeof(bm_job));
                    res_job_inc_ref(slot->slot_id);

                    bm_job * target = &slot->job_data;

                    // 直接填充内存池数据
                    *target = construct_bm_job(mining_notification, merkle_root, local_v_mask);

                    strncpy(target->extranonce2, e2_str, sizeof(target->extranonce2) - 1);
                    target->extranonce2[sizeof(target->extranonce2) - 1] = '\0';

                    strncpy(target->jobid, mining_notification->job_id, sizeof(target->jobid) - 1);
                    target->jobid[sizeof(target->jobid) - 1] = '\0';

                    // 将 ID 存入队列，不再存指针
                    queue_enqueue(&GLOBAL_STATE->ASIC_jobs_queue, (void *) (uintptr_t) slot->slot_id);
                } else {
                    ESP_LOGI("CHECK", "JOBS_COUNT: %d", GLOBAL_STATE->ASIC_jobs_queue.count);
                    ESP_LOGE("CHECK", "EE");
                }
            } else {
                // g_job_status[slot] = 0; // 失败回退
                // 4. 如果申请不到 Slot，打印警告
                LOG_LIMIT(1000, "WARNING: No free slot available! Pool might be locked.");
            }

            if (coinbase_tx)
                free(coinbase_tx);
            if (e2_str)
                free(e2_str);

            e2_num++;

            esp_task_wdt_reset();
        }
        // #########制造任务 end##########

        if (mining_notification)
            STRATUM_V1_free_mining_notify(mining_notification);

        if (GLOBAL_STATE->is_firmware_update == true) {
            break;
        }
        esp_task_wdt_reset();
    }
    esp_task_wdt_delete(NULL); // 移除注册
    vTaskDelete(NULL);
}
