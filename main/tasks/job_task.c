/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#include "esp_log.h"
#include "global_state.h"
#include "serial.h"
#include "work_queue.h"
#include "background_processor.h"
#include "driver/i2c.h"
#include "driver/temperature_sensor.h"
#include "esp_crypto_lock.h"
#include "esp_err.h"
#include "esp_intr_alloc.h"
#include "esp_private/esp_crypto_lock_internal.h"
#include "esp_private/periph_ctrl.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "hal/sha_hal.h"
#include "hal/sha_ll.h"
#include "mbedtls/sha256.h"
#include "mysha256.h"
#include "resource_manager.h"
#include "soc/dport_reg.h"
#include "soc/hwcrypto_reg.h"
#include "soc/interrupts.h" // 包含 ETS_RSA_INTR_SOURCE
#include "soc/periph_defs.h"
#include "soc/reg_base.h" // 包含 DR_REG_RSA_BASE
#include "soc/soc.h"
#include "system.h"
#include "utils.h"
#include <stdatomic.h>
#include <stdint.h>
#include <string.h>
#include "esp_pm.h"
#include "esp_wifi.h"

#include "esp_private/esp_crypto_lock_internal.h"
static const char * TAG = "BitDsk_AsicTask";

// ----------------------------------------------------------------------
// 零开销的寄存器访问宏 (绕过 DPORT 同步)
// ----------------------------------------------------------------------

// 将地址转换为 volatile uint32_t 指针
#define PERI_REG_PTR(addr) ((volatile uint32_t *) (addr))

// 1. 零开销写操作：直接通过指针写入，不带任何宏附加的同步
#define REG_WRITE_RAW(addr, val) (*PERI_REG_PTR(addr) = (val))

// 2. 零开销读操作：直接通过指针读取
#define REG_READ_RAW(addr) (*PERI_REG_PTR(addr))

// 3. 零开销设置位掩码
#define REG_SET_MASK_RAW(addr, mask) (*PERI_REG_PTR(addr) |= (mask))

// 4. 零开销清除位掩码
#define REG_CLEAR_MASK_RAW(addr, mask) (*PERI_REG_PTR(addr) &= (~(mask)))

// 1. 声明外部汇编函数
extern void job_run_loop(void * ctx, uint32_t end_nonce);
// 用来切换next  slot
// 索引 0 -> 值 1
// 索引 1 -> 值 2
// 索引 2 -> 值 0
static const int NEXT_SLOT_LOOKUP[] = {1, 2, 3, 4, 5, 0};

// 2^13 = 8192 次 Nonce 检查一次  // 2^16 = 65536 次 Nonce 检查一次
#define ABANDON_CHECK_FREQUENCY_SHIFT 16

// 掩码：8192 - 1 = 8191 (0x1FFF)
// 检查 Nonce 的低 13 位是否全部为 0
#define ABANDON_CHECK_MASK ((1U << ABANDON_CHECK_FREQUENCY_SHIFT) - 1U)
// ----------------------------------------------------------------------

#define FINAL_RESULT_0 SHA_TEXT_BASE
#define FINAL_RESULT_1 SHA_TEXT_BASE + 4
#define FINAL_RESULT_2 SHA_TEXT_BASE + 8
#define FINAL_RESULT_3 SHA_TEXT_BASE + 12
#define FINAL_RESULT_4 SHA_TEXT_BASE + 16
#define FINAL_RESULT_5 SHA_TEXT_BASE + 20
#define FINAL_RESULT_6 SHA_TEXT_BASE + 24
#define FINAL_RESULT_7 SHA_TEXT_BASE + 28

// SHA 寄存器定义
#define SHA_256_BUSY_REG ((DR_REG_SHA_BASE) + 0x9c)
#define SHA_256_START_REG ((DR_REG_SHA_BASE) + 0x90)
#define SHA_256_CONTINUE_REG ((DR_REG_SHA_BASE) + 0x94)
#define SHA_256_LOAD_REG ((DR_REG_SHA_BASE) + 0x98)

uint32_t * const sha256_start_reg_u = (uint32_t *) SHA_256_START_REG;
uint32_t * const sha256_continue_reg_u = (uint32_t *) SHA_256_CONTINUE_REG;
uint32_t * const sha256_load_reg_u = (uint32_t *) SHA_256_LOAD_REG;
volatile uint32_t * const sha256_busy_addr = (volatile uint32_t *) SHA_256_BUSY_REG;

// ----------------------------------------------------------------------
static inline bool wait_sha_busy_optimized(void)
{
    uint32_t addr = SHA_256_BUSY_REG;
    uint32_t busy;

    __asm__ volatile(" memw                   \n\t"
                     " l32i a8, %[addr], 0    \n\t" 
                     " mov %[busy], a8        \n\t" 
                     : [busy] "=r"(busy)           
                     : [addr] "r"(addr)             
                     : "a8", "memory"               
    );

    return (busy != 0);
}

// ========== SHA引擎辅助函数声明 ==========
static inline bool check_condition(uint32_t fin)
{
    uint32_t result;

    __asm__ volatile(" memw                   \n\t"
                     "// 检查(fin & 0x0000FFFF) || ((fin >> 20) & 0xF)\n\t"
                     "extui  a8, %1, 0, 16        \n\t" 
                     "bnez   a8, 1f               \n\t"
                     "extui  a8, %1, 20, 4        \n\t" 
                     "bnez   a8, 1f               \n\t"
                     "movi   %0, 1                \n\t" 
                     "j      2f                   \n\t" 
                     "1:                          \n\t"
                     "movi   %0, 0                \n\t" 
                     "2:                          \n\t"
                     : "=r"(result)
                     : "r"(fin)
                     : "a8");

    return result;
}

static mining_ctx_t ctx __attribute__((aligned(32)));
void IRAM_ATTR BitDsk_ASIC_task(void * pvParameters)
{

    esp_task_wdt_add(NULL);

    // 设置WiFi日志级别为ERROR，以屏蔽电源模式切换的日志
    esp_log_level_set("wifi", ESP_LOG_ERROR);

    BitDskGlobalState * global_state = (BitDskGlobalState *) pvParameters;

    volatile uint32_t * const reg_addr_buf = (volatile uint32_t *) SHA_TEXT_BASE;

    DPORT_SET_PERI_REG_MASK(DPORT_PERI_RST_EN_REG, DPORT_PERI_EN_SHA);
    DPORT_CLEAR_PERI_REG_MASK(DPORT_PERI_RST_EN_REG, DPORT_PERI_EN_SHA);
    DPORT_CLEAR_PERI_REG_MASK(DPORT_PERI_RST_EN_REG, DPORT_PERI_EN_SECUREBOOT);
    // 获取硬件资源
    DPORT_SET_PERI_REG_MASK(DPORT_PERI_CLK_EN_REG, DPORT_PERI_EN_SHA);

    // 使用 volatile 确保每次都从内存抓取最新状态（应对跨核修改）
    volatile int * const p_queue_count = (volatile int *) &global_state->ASIC_jobs_queue.count;
    volatile bool * const p_restart = (volatile bool *) &global_state->restart_wifi_and_socket;
    ctx.hw_buf_addr = (uint32_t) reg_addr_buf;
    ctx.reg_start_addr = (uint32_t) sha256_start_reg_u;
    ctx.reg_cont_addr = (uint32_t) sha256_continue_reg_u;
    ctx.reg_load_addr = (uint32_t) sha256_load_reg_u;
    ctx.reg_busy_addr = (uint32_t) sha256_busy_addr;
    while (1) {

        if (*p_queue_count > 0 && !(*p_restart)) {
            __asm__ __volatile__("memw" ::: "memory");

            esp_task_wdt_reset();

            // 从队列取出 Job 指针
            uint8_t local_job_id = (uint8_t) (uintptr_t) queue_dequeue(&global_state->ASIC_jobs_queue);
            res_job_mark_calculating(local_job_id, true); // 宣告：我在用这个槽位，谁也别想彻底毁掉它
            volatile job_slot_t * slot = res_get_job_by_id(local_job_id);

            volatile bm_job * next_bm_job = &slot->job_data;

            // 复制变量
            ctx.start_nonce = next_bm_job->starting_nonce;
            ctx.end_nonce = next_bm_job->end_nonce;
            // bm_job_ntime_swap32
            ctx.ntime = next_bm_job->ntime_swap32;
            // bm_job_target_swap32
            ctx.target = next_bm_job->target_swp32;
            // bm_job_merkle_root28_32
            ctx.merkle_root = next_bm_job->merkle_root28_32;

            volatile uint32_t * src = next_bm_job->midstate_data_ca_32_swapped;
            for (int i = 0; i < 16; i++) {
                ctx.midstate[i] = src[i]; // 这样编译器会严格执行 16 次内存读取
            }

            esp_wifi_set_ps(WIFI_PS_NONE);

            while (ctx.start_nonce < ctx.end_nonce) {

                job_run_loop(&ctx, ctx.end_nonce);

                // 1. 保护 Job 数据不被覆盖  此处是多重加1 整个循环已经加了1
                res_job_inc_ref(local_job_id);

                // 2. 切换插槽索引（使用全局变量）
                g_bitdsk_miner_state.current_slot_index = NEXT_SLOT_LOOKUP[g_bitdsk_miner_state.current_slot_index];

                // 3. 拿到新的插槽指针
                bitdsk_hash_slot_t * current_slot = &g_bitdsk_miner_state.slots[g_bitdsk_miner_state.current_slot_index];

                // 4. 等待该插槽空闲（确保后台已经处理完之前的任务）
                while (!atomic_load(&current_slot->available)) {
                    ESP_LOGE("WAR", "[ %d ]current slot full", g_bitdsk_miner_state.current_slot_index);
                    vTaskDelay(1);

                    esp_task_wdt_reset();
                }

                // 5. 【核心修改】填入关联 ID 和 Nonce
                current_slot->job_pool_id = local_job_id;
                current_slot->current_nonce = ctx.start_nonce;
                DPORT_INTERRUPT_DISABLE();
                current_slot->final_hash[0] = REG_READ_RAW(FINAL_RESULT_0);
                current_slot->final_hash[1] = REG_READ_RAW(FINAL_RESULT_1);
                current_slot->final_hash[2] = REG_READ_RAW(FINAL_RESULT_2);
                current_slot->final_hash[3] = REG_READ_RAW(FINAL_RESULT_3);
                current_slot->final_hash[4] = REG_READ_RAW(FINAL_RESULT_4);
                current_slot->final_hash[5] = REG_READ_RAW(FINAL_RESULT_5);
                current_slot->final_hash[6] = REG_READ_RAW(FINAL_RESULT_6);
                current_slot->final_hash[7] = REG_READ_RAW(FINAL_RESULT_7);
                DPORT_INTERRUPT_RESTORE();

                atomic_store(&current_slot->ready, true);
                atomic_store(&current_slot->available, false);
            }

            // 这个job保护期结束 减1
            res_job_dec_ref(local_job_id);
            res_job_mark_calculating(local_job_id, false); // 算完了，

            esp_task_wdt_reset();

            esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
            esp_rom_delay_us(50);

        } else {

            if ((*p_restart)) {
                break; // WiFi断开了 跳出让任务结束
            }

            esp_task_wdt_reset();
        }
    }

    DPORT_CLEAR_PERI_REG_MASK(DPORT_PERI_CLK_EN_REG, DPORT_PERI_EN_SHA);

    ESP_LOGI(TAG, "ASIC task exiting");
    esp_task_wdt_delete(NULL);
    // 2. 清除句柄
    global_state->MainHW_task_handle = NULL; // 告诉外部：我已经要走了
    vTaskDelete(NULL);
}
