/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#ifndef GLOBAL_STATE_H_
#define GLOBAL_STATE_H_


#include <stdbool.h>
#include <stdint.h>
#include "job_task.h"
#include "common.h"
#include "driver/gpio.h"
#include "esp_websocket_client.h"
#include "freertos/semphr.h"
#include "https_request.h"
#include "serial.h"
#include "stratum_api.h"
#include "work_queue.h"
#include <pthread.h> // 添加这个以解决 pthread_mutex_t 问题
#include <stdatomic.h>
#include <sys/time.h> // 添加这个以解决 time_t 问题
//
#define HISTORY_LENGTH 30
#define DIFF_STRING_SIZE 10

#define LED_TX_PIN GPIO_NUM_12 // 定义LED TX引脚
#define LED_RX_PIN GPIO_NUM_11 // 定义LED RX引脚

#define MAX_ACTIVE_JOBS 128

// 结构体，用于存放一个 Share 的所有必需数据
typedef struct
{
    // 0 - 3: 基础状态
    volatile uint32_t current_nonce; // 偏移 0 (汇编可以直接写回这里)
    volatile uint8_t job_pool_id;    // 偏移 4
    uint8_t _reserved[3];            // 偏移 5 (填充，保持后面 8 字节对齐)

    // 8 - 39: 计算结果 (32字节)
    volatile uint32_t final_hash[8]; // 偏移 8

    // 40 - 47: 原子状态 (用 uint32 模拟 atomic 以保证跨核可见性)
    atomic_bool ready;     // 偏移 40
    atomic_bool available; // 偏移 41

    // 42 - 63: 填充区 (Padding)
    // 必须填充到 64 字节，确保 sizeof(bitdsk_hash_slot_t) == 64
    uint8_t _padding[22];
} __attribute__((aligned(64))) bitdsk_hash_slot_t;

// 全局共享状态：管理两个插槽
typedef struct
{
    // 将索引放在最前面，并填充到 64 字节
    // 这样 slots[0] 就会从偏移 64 开始，绝对不会和 index 共用 Cache Line
    atomic_int current_slot_index; // 偏移 0
    uint8_t _index_padding[60];    // 填充 60 字节，保护 index 独占缓存行

    bitdsk_hash_slot_t slots[6]; // 偏移 64 开始，每个 slot 占 64 字节

} __attribute__((aligned(64))) bitdsk_miner_state_t;

extern bitdsk_miner_state_t g_bitdsk_miner_state;

// 定义一个结构体来存储 K 线数据
typedef struct
{
    uint64_t timestamp_ms; // K线开始时间 (毫秒)
    double open;           // 开盘价 (Open)
    double high;           // 最高价 (High)
    double low;            // 最低价 (Low)
    double close;          // 收盘价 (Close)
    bool is_closed;        // K线是否闭合 (用于判断是否是最终数据)
} bitdsk_kline_data_t;

typedef struct
{

    // wifi
    char * ssid;
    char wifi_status[20];

    //
    bool startup_done;
    // lvgl
    bool lvgl_init_done;
    bool lvgl_task_done;
    bool lvgl_shuaxin;
    bool qiehuanpingmu;
    //

    // historical_hashrate
    double historical_hashrate[HISTORY_LENGTH];
    double historical_hashrate_time_stamps[HISTORY_LENGTH];
    int historical_hashrate_rolling_index;
    int historical_hashrate_init;
    int64_t duration_start;
    double current_hashrate;
    double pingjun_hashrate;
    double sum_hashrate;  // 新增：维护运行总和
    bool is_history_full; // 新增：标记历史是否填满
    uint32_t share_count; // 新增：只用整数计数，不占总线，不需浮点

    int64_t start_time;
    uint64_t shares_accepted;
    uint64_t shares_rejected;
    //
    int screen_page;
    char oled_buf[20];
    char oled_bufs[60];
    double best_nonce_diff;
    char best_share_string[DIFF_STRING_SIZE];
    uint32_t FOUND_BLOCK;
    uint32_t lastClockSync;
    double Network_Difficulty;
    char Network_Difficulty_suffix_str[DIFF_STRING_SIZE];
    int minning_notify_receive_num;

    uint32_t last_nbits; // 缓存当前nbits

} BitDskSystemModule;

typedef struct
{
    bool open_dtpv;
    bool start_tjshare;
    float dongtai_frequency_value;
    uint32_t shangciyifangxiang;
    uint64_t shangyici_shares_num;
    uint64_t Last_shares_num;
} BitDskStructFrequency;

typedef struct
{
    void (*init_fn)(uint64_t, uint16_t);
    task_result * (*receive_result_fn)(void * GLOBAL_STATE);
    int (*set_max_baud_fn)(void);
    void (*set_difficulty_mask_fn)(int);
    void (*send_work_fn)(void * GLOBAL_STATE, bm_job * next_bm_job);
    void (*set_version_mask)(uint32_t);
} BitDskAsicFunctions;

typedef struct
{
    uint64_t last_nonce_count;    // 前一个时间窗口的nonce数量
    uint64_t current_nonce_count; // 当前时间窗口的nonce数量
    double current_interval_ms;   // 当前任务间隔（毫秒）
    time_t window_start_time;     // 当前窗口的起始时间戳
    bool isstart;                 // 是否已经开始统计
    int shangciyifangxiang;       // 记录上一次方向
} BitDskDynamicAdjuster;

// 定义屏幕类型枚举
typedef enum
{
    LCD_TYPE_ST7789 = 0,
    LCD_TYPE_ILI9341 = 1
} lcd_type_t;
// 定义全局变量，使用 DRAM_ATTR 确保它在数据段，且初始化为未知
extern lcd_type_t g_screen_model;

// 定义一个全局状态中的 K 线缓存
#define KLINE_HISTORY_LENGTH 20 // 假设图表需要显示最近 20 根 K 线

typedef struct
{
    int pool_auth_id;            // 存储STRATUM_V1_authenticate 发送给矿池的id  ，验证成功之后 重置为-1   验证失败是-2
    volatile bool is_authorized; // true验证成功，   false验证失败
    volatile bool exit_on_auth;  // 判断是否需要验证  true 是    false 跳出验证读取

    SemaphoreHandle_t price_lock;                     // 价格锁 (已存在)
    SemaphoreHandle_t kline_cache_lock;               // K 线缓存专用锁
    bitdsk_kline_data_t kline_history[KLINE_HISTORY_LENGTH]; // 历史 K 线数组
    int head_index;                                   // 指向最新一根 K 线在数组中的位置

    // 2. 5个币种的当前价格 (Index 0 也是 BTC 的最新价)
    double current_prices[5];

    // 2. 存储 5 个币种的上一次价格 (用于 UI 判断红绿颜色)
    double last_prices[5];

    // 4. 币种名称
    char * symbol_names[5];

    bool is_ap_mode;      // 0:sta   1:ap or ap+sta   是否是ap模式
    int wifi_last_error;  // WiFi最后错误代码
    int wifi_retry_count; // 重试次数
    bool wifi_connected;  // 连接状态

    volatile bool is_need_send_work;
    SemaphoreHandle_t need_send_work_xMutex;

    // function
    BitDskAsicFunctions ASIC_functions;

    bool is_firmware_update;

    BitDskSystemModule SYSTEM_MODULE;
    BitDskAsicTaskModule ASIC_TASK_MODULE;
    BitDskStructFrequency Struct_Frequency;
    BitDskStructTianqi Tianqi_MODULE;

    // lock
    pthread_mutex_t valid_jobs_lock;
    volatile bool restart_wifi_and_socket;

    // temp and fanspeed
    double boardtemp;
    // 当前风扇转速rpm
    int64_t fanspeedrpm;
    // 是否开启动态风扇控制
    bool isdtfanspeed;
    // 当前风扇转速百分比
    uint16_t fanspeedbfb;

    // work
    // from STRATUM_V1_subscribe
    char * extranonce1;
    // from STRATUM_V1_subscribe
    int extranonce2_size;

    atomic_bool abandon_work;
    atomic_bool abandon_work_hw;
    atomic_bool abandon_work_s;

    atomic_bool get_new_need_brk_hw;
    atomic_bool get_new_need_brk_s;

    atomic_bool start_creat_new_job;

    volatile bool valid_nonce_found; // 全局标志，找到nonce时设为true
    SemaphoreHandle_t submit_mutex;  // 提交互斥锁

    volatile uint64_t total_nonces_processed; // 总处理的nonce数
    SemaphoreHandle_t stats_mutex;            // 统计互斥锁
    int64_t mining_start_time;                // 挖矿开始时间
    SemaphoreHandle_t sha_hardware_mutex;

    uint8_t * valid_jobs;

    //
    uint32_t version_mask;
    bool new_stratum_version_rolling_msg;
    //
    int64_t last_mining_notify_time;
    int64_t last_submit_time;
    int64_t last_submit_xintiao;

    // queue
    work_queue stratum_queue;
    work_queue ASIC_jobs_queue;
    work_queue g_hash_queue;
    // sock0
    int sock;

    // base peizhi
    char * board_ip;
    char * board_gw;
    char * my_pool_address;
    int staticipopen;
    char * staticip;
    char * staticnetmask;
    char * staticopengw;
    int watchdogtime;
    int wifi_rssi; // 添加信号强度字段
    // teshu
    char * miyao;

    // peizhi
    char * boardversion;

    // asic_job_frequency_ms
    double asic_job_frequency_ms; // 原始频率（毫秒）
    TickType_t asic_job_ticks;    // 预计算的 Tick 数
    BitDskDynamicAdjuster dynamic_freq_ms;

    double stratum_difficulty;
    uint32_t stratum_difficulty_l; // 扩大1000000的stratum_difficulty  用于 快读过滤
    double ASIC_difficulty;

    uint16_t screen_type;
    //
    int receive_line_fail_num;

    // chongliancishu
    uint64_t chongliancishu;

    // 互斥锁
    // i2c
    SemaphoreHandle_t i2c_mutex;

    TaskHandle_t ASIC_TASK_Handle;
    TaskHandle_t CREAT_JOB_Handle;

    TaskHandle_t MainHW_task_handle;

    esp_websocket_client_handle_t ws_client_handle; // ws价格socket句柄

} BitDskGlobalState;

#endif /* GLOBAL_STATE_H_ */
