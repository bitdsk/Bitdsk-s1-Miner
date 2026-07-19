/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#include "system.h"
#include "global_function.h"

#include "esp_log.h"
#include <time.h>

#include "connect.h"
#include "nvs_config.h"

#include "custom.h"
#include "lvgl/demos/lv_demos.h"
#include "lvgl/lvgl.h"
#include "oled.h"
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "driver/i2c.h"
#include "esp_app_desc.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "lwip/inet.h"

#include <float.h>
#include <inttypes.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/time.h>

#include "custom.h"
#include "gui_guider.h"

#include "fan.h"
#include "temp.h"

static const char * TAG = "BitDsk_System";

lv_ui guider_ui;

static SemaphoreHandle_t lvgl_mux = NULL;

static void _suffix_string(double val, char * buf, size_t bufsiz, int sigdigits);

char accept_suffix_str[DIFF_STRING_SIZE];
char reject_suffix_str[DIFF_STRING_SIZE];

#define LVGL_TASK_MAX_DELAY_MS 500
#define LVGL_TASK_MIN_DELAY_MS 1

#define I2C_MASTER_SCL_IO 32 /*!< GPIO number used for I2C master clock */
#define I2C_MASTER_SDA_IO 33 /*!< GPIO number used for I2C master data  */
#define I2C_MASTER_NUM                                                                                                             \
    0 /*!< I2C master i2c port number, the number of i2c peripheral interfaces available will depend on the chip */
#define I2C_MASTER_FREQ_HZ 400000   /*!< I2C master clock frequency */
#define I2C_MASTER_TX_BUF_DISABLE 0 /*!< I2C master doesn't need buffer */
#define I2C_MASTER_RX_BUF_DISABLE 0 /*!< I2C master doesn't need buffer */
#define I2C_MASTER_TIMEOUT_MS 1000

#define ICON_FLASH 0xf0e7              // f0e7: 闪电
#define ICON_BOLT_LIGHTNING 0xe0b7     // e0b7: 闪电
#define ICON_CLOUD 0xf0c2              // f0c2: 云朵
#define ICON_CLOUD_LIGHTNING 0xf76c    // f76c: 云闪电
#define ICON_RAIN_CLOUD 0xf73b         // f73b: 雨雪
#define ICON_CLOUD_MOON 0xf6c3         // f6c3: 云月亮
#define ICON_CLOUD_MOON_RAIN 0xf73c    // f73c: 云月雨
#define ICON_CLOUD_RAIN_MIX 0xf73d     // f73d: 云雨
#define ICON_CLOUD_HEAVY_RAIN 0xf740   // f740: 云雨较大
#define ICON_SHOWERS 0xe4e4            // e4e4: 云阵雨
#define ICON_CLOUD_SUN 0xf6c4          // f6c4: 云太阳
#define ICON_CLOUD_SUN_RAIN 0xf743     // f743: 云太阳雨
#define ICON_HOUSE_TSUNAMI 0xe515      // e515: 房屋海啸
#define ICON_HURRICANE 0xf751          // f751: 飓风
#define ICON_ICICLE 0xf7ad             // f7ad: 冰柱
#define ICON_SHOOTING_STAR 0xf753      // f753: 流星
#define ICON_MOON_SIMPLE 0xf186        // f186: 月亮
#define ICON_THUNDERSTORM 0xf75a       // f75a: 闪电云风暴
#define ICON_RAINBOW 0xf75b            // f75b: 彩虹
#define ICON_SMOKE 0xf75f              // f75f: 烟雾
#define ICON_SNOWFLAKE_2 0xf2dc        // f2dc: 雪花
#define ICON_SUN_SIMPLE 0xf185         // f185: 太阳
#define ICON_PLANT_SUN_WITHER 0xe57a   // e57a: 植物阳光枯萎
#define ICON_TEMP_DOWN 0xe03f          // e03f: 温度向下箭头
#define ICON_TEMP_UP 0xe040            // e040: 温度向上箭头
#define ICON_TEMP_EMPTY 0xf2cb         // f2cb: 温度空
#define ICON_TEMP_FULL 0xf2c7          // f2c7: 温度满
#define ICON_TEMP_HALF 0xf2c9          // f2c9: 温度一半
#define ICON_TEMP_HIGH 0xf769          // f769: 高温
#define ICON_TEMP_LOW 0xf76b           // f76b: 低温
#define ICON_TEMP_QUARTER 0xf2ca       // f2ca: 温度季度
#define ICON_TEMP_THREE_QUARTER 0xf2c8 // f2c8: 温度四分之三
#define ICON_TORNADO_SIMPLE 0xf76f     // f76f: 龙卷风
#define ICON_UMBRELLA 0xf0e9           // f0e9: 伞   ---
#define ICON_VOLCANO 0xf770            // f770: 火山
#define ICON_WATER 0xf773              // f773: 水
#define ICON_WIND_SIMPLE 0xf72e        // f72e: 风

// 心知天气返回代码和天气对应数组  v3
typedef struct
{
    int code;
    const char * chinese_name;
    const char * english_name;
    const uint32_t icon_macro; // 对应的 UTF-8 图标字符串
} weather_code_map_t;
const weather_code_map_t WEATHER_CODE_MAP[] = {

    // --- 晴天与云 ---
    {800, "晴天", "Clear", ICON_SUN_SIMPLE},             // 默认白天晴
    {8000, "晴朗夜晚", "Clear Night", ICON_MOON_SIMPLE}, // 特殊处理：如果是晚上800，我们解析时给它存8000

    {801, "少云", "Few Clouds", ICON_CLOUD_SUN},
    {802, "多云", "Scattered Clouds", ICON_CLOUD},
    {803, "碎云", "Broken Clouds", ICON_CLOUD},
    {804, "阴", "Overcast Clouds", ICON_CLOUD},

    // --- 雷雨 (2xx) ---
    {200, "雷阵雨", "Thunderstorm", ICON_BOLT_LIGHTNING},
    {211, "雷雨", "Thunderstorm", ICON_THUNDERSTORM},
    {232, "强雷雨", "Heavy Thunderstorm", ICON_CLOUD_LIGHTNING},

    // --- 雨 (5xx) ---
    {500, "小雨", "Light Rain", ICON_CLOUD_RAIN_MIX},
    {501, "中雨", "Moderate Rain", ICON_CLOUD_HEAVY_RAIN},
    {502, "大雨", "Heavy Rain", ICON_CLOUD_HEAVY_RAIN},
    {511, "冻雨", "Freezing Rain", ICON_ICICLE},
    {521, "阵雨", "Shower Rain", ICON_SHOWERS},

    // --- 雪 (6xx) ---
    {600, "小雪", "Light Snow", ICON_SNOWFLAKE_2},
    {601, "中雪", "Snow", ICON_SNOWFLAKE_2},
    {611, "雨夹雪", "Sleet", ICON_RAIN_CLOUD},

    // --- 大气/其他 (7xx) ---
    {701, "雾", "Mist", ICON_SMOKE},
    {741, "大雾", "Fog", ICON_SMOKE},
    {781, "龙卷风", "Tornado", ICON_TORNADO_SIMPLE},

    // --- 兜底 ---
    {99, "未知", "Unknown", ICON_HOUSE_TSUNAMI}

};
// 数组元素的总数量
#define WEATHER_CODE_COUNT (sizeof(WEATHER_CODE_MAP) / sizeof(WEATHER_CODE_MAP[0]))

void init_weather_icon_style(void)
{

    return;
}

static bool lvgl_lock(int timeout_ms)
{
    assert(lvgl_mux && "lock bsp_display_start must be called first");

    const TickType_t timeout_ticks = (timeout_ms == -1) ? portMAX_DELAY : pdMS_TO_TICKS(timeout_ms);
    return xSemaphoreTake(lvgl_mux, timeout_ticks) == pdTRUE;
}

static void lvgl_unlock(void)
{
    assert(lvgl_mux && "ublock bsp_display_start must be called first");
    xSemaphoreGive(lvgl_mux);
}

void system_init(BitDskGlobalState * GLOBAL_STATE)
{
    BitDskSystemModule * module = &GLOBAL_STATE->SYSTEM_MODULE;
    module->duration_start = 0;
    module->historical_hashrate_rolling_index = 0;
    module->historical_hashrate_init = 0;
    module->current_hashrate = 0;
    module->screen_page = 0;
    module->shares_accepted = 0;
    module->shares_rejected = 0;
    module->best_nonce_diff = 0;
    module->start_time = esp_timer_get_time();
    module->lastClockSync = 0;
    module->FOUND_BLOCK = 0;
    module->startup_done = false;

    module->minning_notify_receive_num = 0;

    memset(module->oled_buf, 0, 20);
    memset(module->oled_bufs, 0, 60);

    /// it init
    // temp gpio10 for ALERT_PIN

    // screen init
    module->lvgl_init_done = false;
    module->lvgl_task_done = false;
    module->lvgl_shuaxin = false;
    module->qiehuanpingmu = false;

    // set the best diff string to 0
    _suffix_string(0, module->best_share_string, DIFF_STRING_SIZE, 0);

    // set the wifi_status to blank
    memset(module->wifi_status, 0, 20);

    init_weather_icon_style();
}

int minning_notify_receive_num_caches = 0;
static void _update_ledd(BitDskGlobalState * GLOBAL_STATE)
{
    BitDskSystemModule * module = &GLOBAL_STATE->SYSTEM_MODULE;
    if (!module->lvgl_shuaxin && !module->qiehuanpingmu) {
        module->lvgl_shuaxin = true;
        minning_notify_receive_num_caches = module->minning_notify_receive_num;
        switch (minning_notify_receive_num_caches) {
        case 0:
            break;
        case 1:
            break;
        case 2:
            break;
        case 3:
            break;
        case 4:
            break;
        case 5:
            break;
        default:
            break;
        }
        module->lvgl_shuaxin = false;
    }
}
static void _update_accepted_rejected(BitDskGlobalState * GLOBAL_STATE)
{
    BitDskSystemModule * module = &GLOBAL_STATE->SYSTEM_MODULE;
    if (!module->lvgl_shuaxin && !module->qiehuanpingmu) {
        module->lvgl_shuaxin = true;
        _suffix_string((uint64_t) module->shares_accepted, accept_suffix_str, DIFF_STRING_SIZE, 0);
        _suffix_string((uint64_t) module->shares_rejected, reject_suffix_str, DIFF_STRING_SIZE, 0);

        memset(module->oled_buf, 0, 20);
        snprintf(module->oled_buf, 20, "%s/%s", accept_suffix_str, reject_suffix_str);
        lv_label_set_text(guider_ui.screen_label_17, module->oled_buf);

        module->lvgl_shuaxin = false;
    }
}

static void _update_best_diff(BitDskGlobalState * GLOBAL_STATE)
{
    BitDskSystemModule * module = &GLOBAL_STATE->SYSTEM_MODULE;
    if (!module->lvgl_shuaxin && !module->qiehuanpingmu) {
        module->lvgl_shuaxin = true;
        memset(module->oled_buf, 0, 20);
        snprintf(module->oled_buf, 20, "%s", module->best_share_string);
        lv_label_set_text(guider_ui.screen_label_15, module->oled_buf);
        module->lvgl_shuaxin = false;
    }
}

static void _update_my_hash(BitDskGlobalState * GLOBAL_STATE)
{
    BitDskSystemModule * module = &GLOBAL_STATE->SYSTEM_MODULE;
    if (!module->lvgl_shuaxin && !module->qiehuanpingmu) {
        module->lvgl_shuaxin = true;
        if (module->current_hashrate <= 0.0) {
            lv_label_set_text(guider_ui.screen_label_2, "Connecting");
            lv_label_set_text(guider_ui.screen_label_29, "Connecting");
            lv_label_set_text(guider_ui.screen_label_59, "Connecting");
            lv_label_set_text(guider_ui.screen_label_69, "Connecting");
        } else {
            memset(module->oled_buf, 0, 20);
            // current_hashrate 本身就是 KHash/s（见哈希率计算与 HTTP 接口换算逻辑）
            // 这里直接显示即可，避免重复放大 1,000,000 倍
            snprintf(module->oled_buf, 20, "%.1f K", module->current_hashrate);
            lv_label_set_text(guider_ui.screen_label_2, module->oled_buf);
            lv_label_set_text(guider_ui.screen_label_29, module->oled_buf);
            lv_label_set_text(guider_ui.screen_label_59, module->oled_buf);
            lv_label_set_text(guider_ui.screen_label_69, module->oled_buf);
        }
        module->lvgl_shuaxin = false;
    }
}

static void _update_net_diff(BitDskGlobalState * GLOBAL_STATE)
{
    BitDskSystemModule * module = &GLOBAL_STATE->SYSTEM_MODULE;

    if (!module->lvgl_shuaxin && !module->qiehuanpingmu) {
        module->lvgl_shuaxin = true;
        memset(module->oled_buf, 0, 20);
        snprintf(module->oled_buf, 20, "%s", module->Network_Difficulty_suffix_str);
        lv_label_set_text(guider_ui.screen_label_6, module->oled_buf);
        module->lvgl_shuaxin = false;
    }
}

static void _update_price(BitDskGlobalState * GLOBAL_STATE)
{

    if (GLOBAL_STATE->price_lock == NULL) {
        return;
    }

    BitDskSystemModule * module = &GLOBAL_STATE->SYSTEM_MODULE;

    lv_obj_t * price_labels[] = {
        guider_ui.screen_label_36, // 币种 1
        guider_ui.screen_label_40, // 币种 2
        guider_ui.screen_label_41, // 币种 3
        guider_ui.screen_label_44, // 币种 4
        guider_ui.screen_label_45  // 币种 5
    };

    if (!module->lvgl_shuaxin && !module->qiehuanpingmu) {
        module->lvgl_shuaxin = true;

        char buf[64];
        if (xSemaphoreTake(GLOBAL_STATE->price_lock, pdMS_TO_TICKS(10)) == pdTRUE) {
            for (int i = 0; i < 5; i++) {
                if (price_labels[i] == NULL)
                    continue;

                double current = GLOBAL_STATE->current_prices[i];
                double last = GLOBAL_STATE->last_prices[i];

                // 1. 设置颜色
                if (current >= last) {
                    lv_obj_set_style_text_color(price_labels[i], lv_palette_main(LV_PALETTE_GREEN), 0);

                    lv_obj_set_style_text_color(guider_ui.screen_label_71, lv_palette_main(LV_PALETTE_GREEN), 0);
                } else {
                    lv_obj_set_style_text_color(price_labels[i], lv_palette_main(LV_PALETTE_RED), 0);

                    lv_obj_set_style_text_color(guider_ui.screen_label_71, lv_palette_main(LV_PALETTE_RED), 0);
                }

                // 2. 动态精度逻辑
                const char * symbol = (current >= last) ? LV_SYMBOL_UP : LV_SYMBOL_DOWN;

                if (current >= 1.0) {
                    snprintf(buf, sizeof(buf), "$%.2f %s", current, symbol);
                } else if (current >= 0.0001) {
                    snprintf(buf, sizeof(buf), "$%.4f %s", current, symbol);
                } else {
                    snprintf(buf, sizeof(buf), "$%.8lf %s", current, symbol);
                }

                // 3. 安全设置文本
                lv_label_set_text(price_labels[i], buf);

                //
                if (i == 0) {
                    lv_label_set_text(guider_ui.screen_label_71, buf);
                }
            }
            xSemaphoreGive(GLOBAL_STATE->price_lock);
        }

        module->lvgl_shuaxin = false;
    }
}

static void _update_my_foundblock(BitDskGlobalState * GLOBAL_STATE)
{
    BitDskSystemModule * module = &GLOBAL_STATE->SYSTEM_MODULE;
    if (!module->lvgl_shuaxin && !module->qiehuanpingmu) {
        module->lvgl_shuaxin = true;
        memset(module->oled_buf, 0, 20);
        snprintf(module->oled_buf, 20, "%ld", module->FOUND_BLOCK);
        lv_label_set_text(guider_ui.screen_label_68, module->oled_buf);
        module->lvgl_shuaxin = false;
    }
}

static void _update_my_uptime(BitDskGlobalState * GLOBAL_STATE)
{
    BitDskSystemModule * module = &GLOBAL_STATE->SYSTEM_MODULE;
    if (!module->lvgl_shuaxin && !module->qiehuanpingmu) {
        module->lvgl_shuaxin = true;
        // Calculate the uptime in seconds
        double uptime_in_seconds = (esp_timer_get_time() - module->start_time) / 1000000;
        int uptime_in_days = uptime_in_seconds / (3600 * 24);
        int remaining_seconds = (int) uptime_in_seconds % (3600 * 24);
        int uptime_in_hours = remaining_seconds / 3600;
        remaining_seconds %= 3600;
        int uptime_in_minutes = remaining_seconds / 60;

        memset(module->oled_buf, 0, 20);
        snprintf(module->oled_buf, 20, "%dD %iH %iM", uptime_in_days, uptime_in_hours, uptime_in_minutes);

        lv_label_set_text(guider_ui.screen_label_11, module->oled_buf);
        module->lvgl_shuaxin = false;
    }
}

static void _update_my_wifi_ip(BitDskGlobalState * GLOBAL_STATE)
{
    BitDskSystemModule * module = &GLOBAL_STATE->SYSTEM_MODULE;
    // ip
    memset(module->oled_buf, 0, 20);
    snprintf(module->oled_buf, 20, "%s", GLOBAL_STATE->board_ip);
    lv_label_set_text(guider_ui.screen_label_7, module->oled_buf);
}

static void _update_my_pool_address(BitDskGlobalState * GLOBAL_STATE)
{
    BitDskSystemModule * module = &GLOBAL_STATE->SYSTEM_MODULE;
    memset(module->oled_buf, 0, 20);
    snprintf(module->oled_buf, 20, "%s", GLOBAL_STATE->my_pool_address);
    lv_label_set_text(guider_ui.screen_label_8, module->oled_buf);
}

static void _update_wendu(BitDskGlobalState * GLOBAL_STATE)
{
    BitDskSystemModule * module = &GLOBAL_STATE->SYSTEM_MODULE;
    BitDskStructTianqi * tianqimoudle = &GLOBAL_STATE->Tianqi_MODULE;
    if (!module->lvgl_shuaxin && !module->qiehuanpingmu) {
        module->lvgl_shuaxin = true;

        char * chacrrr = malloc(32);
        memset(chacrrr, 0, 32);
        strcpy(chacrrr, tianqimoudle->tianqiwendu);
        if (tianqimoudle->wendudanwei == 2) {
            strcat(chacrrr, "°F");
        } else {
            strcat(chacrrr, "°C");
        }

        lv_label_set_text(guider_ui.screen_label_26, chacrrr);

        free(chacrrr);
        chacrrr = NULL;

        module->lvgl_shuaxin = false;
    }
}

static void _update_tianqi_text(BitDskGlobalState * GLOBAL_STATE)
{
    BitDskSystemModule * module = &GLOBAL_STATE->SYSTEM_MODULE;
    BitDskStructTianqi * tianqimoudle = &GLOBAL_STATE->Tianqi_MODULE;
    if (!module->lvgl_shuaxin && !module->qiehuanpingmu) {
        module->lvgl_shuaxin = true;
        lv_label_set_text(guider_ui.screen_label_23, tianqimoudle->tianqitext);
        module->lvgl_shuaxin = false;
    }
}

static char * unicode_to_utf8_safe(uint32_t unicode, char * buf)
{
    // Font Awesome 图标通常在 U+0800 到 U+FFFF 范围内 (3字节 UTF-8)

    if (unicode <= 0x7F) { // 1 字节
        buf[0] = (char) unicode;
        buf[1] = '\0';
    } else if (unicode <= 0x7FF) { // 2 字节
        buf[0] = 0xC0 | (char) (unicode >> 6);
        buf[1] = 0x80 | (char) (unicode & 0x3F);
        buf[2] = '\0';
    } else if (unicode <= 0xFFFF) { // 3 字节 (绝大部分 Font Awesome 图标在此)
        buf[0] = 0xE0 | (char) (unicode >> 12);
        buf[1] = 0x80 | (char) ((unicode >> 6) & 0x3F);
        buf[2] = 0x80 | (char) (unicode & 0x3F);
        buf[3] = '\0';
    } else if (unicode <= 0x10FFFF) { // 4 字节
        buf[0] = 0xF0 | (char) (unicode >> 18);
        buf[1] = 0x80 | (char) ((unicode >> 12) & 0x3F);
        buf[2] = 0x80 | (char) ((unicode >> 6) & 0x3F);
        buf[3] = 0x80 | (char) (unicode & 0x3F);
        buf[4] = '\0';
    } else {
        buf[0] = '?'; // 无效字符
        buf[1] = '\0';
    }
    return buf;
}

static void _update_tianqi(BitDskGlobalState * GLOBAL_STATE)
{
    BitDskSystemModule * module = &GLOBAL_STATE->SYSTEM_MODULE;
    BitDskStructTianqi * tianqimoudle = &GLOBAL_STATE->Tianqi_MODULE;

    if (tianqimoudle->tianqi_api_miyao == NULL || strlen(tianqimoudle->tianqi_api_miyao) < 10) {
        return;
    }

    if (!module->lvgl_shuaxin && !module->qiehuanpingmu) {
        module->lvgl_shuaxin = true;

        if (tianqimoudle->tianqicode != tianqimoudle->pre_tianqicode) {

            bool found = false;
            for (size_t i = 0; i < WEATHER_CODE_COUNT; i++) {
                if (WEATHER_CODE_MAP[i].code == tianqimoudle->tianqicode) {

                    static char icon_buffer[5];
                    uint32_t icon_code = WEATHER_CODE_MAP[i].icon_macro; // 例如：使用 0xF0E7
                    unicode_to_utf8_safe(icon_code, icon_buffer);
                    lv_label_set_text(guider_ui.screen_label_weather_icon, icon_buffer);

                    found = true;
                    break; // 找到后立即跳出循环
                }
            }
            if (!found) {
                ESP_LOGE(TAG, "UI Update Failed: No icon defined for code %d", tianqimoudle->tianqicode);
            } else {
                tianqimoudle->pre_tianqicode = tianqimoudle->tianqicode;
            }
        }

        module->lvgl_shuaxin = false;
    }
}

static void _update_shizhong(BitDskGlobalState * GLOBAL_STATE)
{
    BitDskSystemModule * module = &GLOBAL_STATE->SYSTEM_MODULE;
    BitDskStructTianqi * tianqimoudle = &GLOBAL_STATE->Tianqi_MODULE;
    if (!module->lvgl_shuaxin && !module->qiehuanpingmu) {
        module->lvgl_shuaxin = true;

        // 初始化
        int nian = 0;
        int yue = 0;
        int ri = 0;
        int xingqi = 0;
        int xiaoshi = 0;
        int fenzhong = 0;
        // 获取本地时间
        time_t now = 0;
        struct tm timeinfo = {0};
        int retry = 0;
        //
        time(&now);
        if (tianqimoudle == NULL || tianqimoudle->shiqu == NULL) {
            ESP_LOGE("TAG", "Invalid pointer!");
            return; // 或处理错误
        }
        setenv("TZ", tianqimoudle->shiqu, 1);

        localtime_r(&now, &timeinfo);
        if (timeinfo.tm_year < (2019 - 1900)) {
            ESP_LOGD(TAG, "Waiting for system time to be set... (%d)", ++retry);
            vTaskDelay(100 / portTICK_PERIOD_MS);
        } else {
            nian = timeinfo.tm_year + 1900;
            yue = timeinfo.tm_mon + 1;
            ri = timeinfo.tm_mday;

            xiaoshi = timeinfo.tm_hour;
            fenzhong = timeinfo.tm_min;

            xingqi = timeinfo.tm_wday;
            vTaskDelay(1000 / portTICK_PERIOD_MS);
        }

        memset(module->oled_bufs, 0, 60);
        if (xiaoshi < 10 && fenzhong < 10) {
            snprintf(module->oled_bufs, 60, "0%d:0%d", xiaoshi, fenzhong);
        } else if (xiaoshi < 10 && fenzhong > 10) {
            snprintf(module->oled_bufs, 60, "0%d:%d", xiaoshi, fenzhong);
        } else if (xiaoshi > 10 && fenzhong < 10) {
            snprintf(module->oled_bufs, 60, "%d:0%d", xiaoshi, fenzhong);
        } else {
            snprintf(module->oled_bufs, 60, "%d:%d", xiaoshi, fenzhong);
        }

        lv_label_set_text(guider_ui.screen_label_22, module->oled_bufs);

        switch (xingqi) {
        case 0:
            lv_label_set_text(guider_ui.screen_label_31, "Sunday");
            break;
        case 1:
            lv_label_set_text(guider_ui.screen_label_31, "Monday");
            break;
        case 2:
            lv_label_set_text(guider_ui.screen_label_31, "Tuesday");
            break;
        case 3:
            lv_label_set_text(guider_ui.screen_label_31, "Wednesday");
            break;
        case 4:
            lv_label_set_text(guider_ui.screen_label_31, "Thursday");
            break;
        case 5:
            lv_label_set_text(guider_ui.screen_label_31, "Friday");
            break;
        case 6:
            lv_label_set_text(guider_ui.screen_label_31, "Saturday");
            break;
        case 7:
            lv_label_set_text(guider_ui.screen_label_31, "Sunday");
            break;
        default:
            lv_label_set_text(guider_ui.screen_label_31, "N/A");
            break;
        }

        memset(module->oled_bufs, 0, 60);
        if (yue < 10 && ri < 10) {
            snprintf(module->oled_bufs, 60, "%d.0%d.0%d", nian, yue, ri);
        } else if (yue >= 10 && ri < 10) {
            snprintf(module->oled_bufs, 60, "%d.%d.0%d", nian, yue, ri);
        } else if (yue < 10 && ri >= 10) {
            snprintf(module->oled_bufs, 60, "%d.0%d.%d", nian, yue, ri);
        } else {
            snprintf(module->oled_bufs, 60, "%d.%d.%d", nian, yue, ri);
        }

        lv_label_set_text(guider_ui.screen_label_32, module->oled_bufs);

        module->lvgl_shuaxin = false;
    }
}

void system_update_hash_task(void * pvParameters)
{
    BitDskGlobalState * GLOBAL_STATE = (BitDskGlobalState *) pvParameters;
    BitDskSystemModule * module = &GLOBAL_STATE->SYSTEM_MODULE;

    module->duration_start = esp_timer_get_time();

    while (1) {
        uint64_t current_time = esp_timer_get_time();

        // --- 核心改动：没数据时，冻结启动时间 ---
        if (module->sum_hashrate <= 0) {
            module->duration_start = current_time; // 还没中奖，时间起点跟着当前走
            module->current_hashrate = 0;
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue; // 跳过本次计算
        }

        double duration = (double) (current_time - module->duration_start) / 1000000.0;

        if (duration >= 1.0) {
            double rolling_rate = (module->sum_hashrate * 4294967296.0) / (duration * 1000.0);

            // 启动加速逻辑：前 10 秒直接显示真实值，不平滑
            if (duration < 10.0) {
                module->current_hashrate = rolling_rate;
            } else {
                // 10 秒后开启丝滑滤波
                module->current_hashrate = (module->current_hashrate * 0.9) + (rolling_rate * 0.1);
            }

            module->pingjun_hashrate = module->current_hashrate;

            // 动态窗口（保持数据新鲜）
            if (duration > 30.0) {
                double reduction_factor = (duration - 1.0) / duration;
                module->sum_hashrate *= reduction_factor;
                module->duration_start = current_time - (uint64_t) ((duration - 1.0) * 1000000.0);
            }
        }

        vTaskDelay(pdMS_TO_TICKS(1000));
    }
    vTaskDelete(NULL);
}
// 价格k线图

lv_chart_series_t * ser_high_low;   // 影线系列
lv_chart_series_t * ser_open_close; // K线体系列
static lv_coord_t high_low_data[KLINE_HISTORY_LENGTH];
static lv_coord_t open_close_data[KLINE_HISTORY_LENGTH];

// 初始化图表（在 setup_scr_xxx 中调用一次）
void init_kline_chart_series()
{
    lv_obj_t * chart = guider_ui.screen_chart_1;
    if (!chart)
        return;

    // 设置图表类型为折线
    lv_chart_set_type(chart, LV_CHART_TYPE_LINE);
    lv_chart_set_point_count(chart, KLINE_HISTORY_LENGTH);

    // 设置刷新模式：环形
    lv_chart_set_update_mode(chart, LV_CHART_UPDATE_MODE_SHIFT);

    // 绑定数据系列
    ser_open_close = lv_chart_add_series(chart, lv_palette_main(LV_PALETTE_ORANGE), LV_CHART_AXIS_PRIMARY_Y);
    lv_chart_set_ext_y_array(chart, ser_open_close, open_close_data);

    // --- 让 Y 轴显示数值 ---
    // 注意：LVGL 的原生 Chart 侧边文字显示需要配置 tick
    // 倒数第二个参数传 false，表示不绘制图表自带的标签文字
    lv_chart_set_axis_tick(chart, LV_CHART_AXIS_PRIMARY_Y, 10, 5, 6, 2, false, 40);
}
// 定时器回调函数：负责读取缓存并刷新图表
void update_kline_chart_task(lv_timer_t * timer)
{
    BitDskGlobalState * GLOBAL_STATE = (BitDskGlobalState *) timer->user_data;
    lv_obj_t * chart = guider_ui.screen_chart_1;

    // 价格标签数组
    lv_obj_t * lbl_y[] = {guider_ui.screen_label_p6, guider_ui.screen_label_p5, guider_ui.screen_label_p4,
                          guider_ui.screen_label_p3, guider_ui.screen_label_p2, guider_ui.screen_label_p1};

    if (!chart || !GLOBAL_STATE || !GLOBAL_STATE->kline_cache_lock)
        return;

    // 网络重启期间停止刷新，防止干扰
    if (GLOBAL_STATE->restart_wifi_and_socket)
        return;

    if (xSemaphoreTake(GLOBAL_STATE->kline_cache_lock, pdMS_TO_TICKS(20))) {
        double v_min = DBL_MAX, v_max = -DBL_MAX;
        bool has_data = false;

        // 1. 寻找当前窗口的最值
        for (int i = 0; i < KLINE_HISTORY_LENGTH; i++) {
            double c = GLOBAL_STATE->kline_history[i].close;
            if (c > 1000.0) {
                if (c < v_min)
                    v_min = c;
                if (c > v_max)
                    v_max = c;
                has_data = true;
            }
        }

        if (has_data) {
            double diff = v_max - v_min;
            if (diff < 5.0)
                diff = 10.0;
            double view_max = v_max + (diff * 0.15);
            double view_min = v_min - (diff * 0.15);
            double view_step = (view_max - view_min) / 5.0;

            lv_chart_set_range(chart, LV_CHART_AXIS_PRIMARY_Y, 0, 1000);

            // 2. 【核心修复】同时对两个数组赋值
            for (int i = 0; i < KLINE_HISTORY_LENGTH; i++) {
                int idx = (GLOBAL_STATE->head_index + i + 1) % KLINE_HISTORY_LENGTH;
                double val = GLOBAL_STATE->kline_history[idx].close;

                if (val > 1000.0) {
                    lv_coord_t mapped_val = (lv_coord_t) ((val - view_min) / (view_max - view_min) * 1000.0);
                    open_close_data[i] = mapped_val; // 橙色线
                    high_low_data[i] = mapped_val;   // 黑色线：强制设为一样，黑线就会重合消失
                } else {
                    // 解决左侧直线：没数据的地方设为 NONE
                    open_close_data[i] = LV_CHART_POINT_NONE;
                    high_low_data[i] = LV_CHART_POINT_NONE;
                }
            }
            lv_chart_refresh(chart);

            // 3. 【标签修复】解决滚动太快和显示不全
            char buf[32];
            for (int i = 0; i < 6; i++) {
                if (lbl_y[i]) {
                    double p = view_max - (i * view_step);

                    // 强制取消滚动模式，改为裁剪
                    lv_label_set_long_mode(lbl_y[i], LV_LABEL_LONG_CLIP);
                    // 自动设置宽度，确保数字能显示全
                    lv_obj_set_width(lbl_y[i], LV_SIZE_CONTENT);

                    // 使用 snprintf 格式化，避开可能存在的浮点支持问题
                    snprintf(buf, sizeof(buf), "%.1f", p);
                    lv_label_set_text(lbl_y[i], buf);
                }
            }
        }
        xSemaphoreGive(GLOBAL_STATE->kline_cache_lock);
    }
}
// 启动定时器（在 app_main 中调用一次）
void start_kline_update_timer(BitDskGlobalState * GLOBAL_STATE)
{
    // 假设每 1 秒刷新一次 LVGL 图表，以跟上 WebSocket 的推送频率
    lv_timer_create(update_kline_chart_task, 1000, GLOBAL_STATE);
}
// 价格k线图结束

static void show_ap_information(BitDskGlobalState * GLOBAL_STATE)
{
    BitDskSystemModule * module = &GLOBAL_STATE->SYSTEM_MODULE;
    char * buffs;
    buffs = malloc(80);
    memset(buffs, 0, 80);

    if (strcmp(module->wifi_status, "") == 0) {
        snprintf(buffs, 80, "Wifi: %s", module->ssid);
    } else {
        snprintf(buffs, 80, "Wifi: %s %s", module->ssid, module->wifi_status);
    }
    lv_label_set_text(guider_ui.screen_label_21, buffs);

    char * ap_ssid = malloc(13);
    generate_ssid(ap_ssid);
    snprintf(buffs, 80, "Connect AP:%s", ap_ssid);
    lv_label_set_text(guider_ui.screen_label_20, buffs);

    if (ap_ssid) {
        free(ap_ssid);
        ap_ssid = NULL;
    }

    if (buffs) {
        free(buffs);
        buffs = NULL;
    }
}

// 更新价格图表
void SYSTEM_load_and_refresh_chart(BitDskGlobalState * GLOBAL_STATE)
{}

static double _calculate_network_difficulty(uint32_t nBits)
{
    uint32_t mantissa = nBits & 0x007fffff;                       // Extract the mantissa from nBits
    uint8_t exponent = (nBits >> 24) & 0xff;                      // Extract the exponent from nBits
    double target = (double) mantissa * pow(256, (exponent - 3)); // Calculate the target value
    return (pow(2, 208) * 65535) / target;                        // Calculate the difficulty
}

void SYSTEM_check_for_best_diff(BitDskGlobalState * GLOBAL_STATE, double diff)
{
    BitDskSystemModule * module = &GLOBAL_STATE->SYSTEM_MODULE;

    // 更新最佳nonce难度
    if (diff > module->best_nonce_diff) {
        module->best_nonce_diff = diff;
        _suffix_string(diff, module->best_share_string, DIFF_STRING_SIZE, 3);
    }

    // 检查是否找到区块（使用浮点比较）
    if (diff > module->Network_Difficulty) {
        module->FOUND_BLOCK++;
        ESP_LOGI(TAG, "FOUND BLOCK! %.2f > %.2f", diff, module->Network_Difficulty);
    }
}

void SYSTEM_update_net_diff(BitDskGlobalState * GLOBAL_STATE, uint32_t nbits)
{
    BitDskSystemModule * module = &GLOBAL_STATE->SYSTEM_MODULE;

    // 仅在nbits变化时更新网络难度
    if (module->last_nbits == nbits)
        return;

    double network_diff = _calculate_network_difficulty(nbits);
    module->Network_Difficulty = network_diff;
    module->last_nbits = nbits; // 缓存当前nbits

    // 更新网络难度字符串表示
    _suffix_string(network_diff, module->Network_Difficulty_suffix_str, DIFF_STRING_SIZE, 0);
    printf("SystemS: Network diff updated: %f\r\n", network_diff);
}

/* Convert a uint64_t value into a truncated string for displaying with its
 * associated suitable for Mega, Giga etc. Buf array needs to be long enough */
static void _suffix_string(double val, char * buf, size_t bufsiz, int sigdigits)
{
    const double dkilo = 1000.0;
    const uint64_t kilo = 1000ull;
    const uint64_t mega = 1000000ull;
    const uint64_t giga = 1000000000ull;
    const uint64_t tera = 1000000000000ull;
    const uint64_t peta = 1000000000000000ull;
    const uint64_t exa = 1000000000000000000ull;
    char suffix[2] = "";
    bool decimal = true;
    double dval;

    // 如果值小于1，直接显示两位小数，不带单位
    if (val < 1.0) {
        if (sigdigits) {
            if (sigdigits == 4) {
                snprintf(buf, bufsiz, "%.4f", val);
            } else if (sigdigits == 3) {
                snprintf(buf, bufsiz, "%.3f", val);
            } else if (sigdigits == 2) {
                snprintf(buf, bufsiz, "%.2f", val);
            } else if (sigdigits == 1) {
                snprintf(buf, bufsiz, "%.1f", val);
            } else {
                snprintf(buf, bufsiz, "%.0f", val);
            }
        } else {
            snprintf(buf, bufsiz, "%.0f", val);
        }
        return;
    }

    // 原有的大数值处理逻辑保持不变
    if (val >= exa) {
        val /= peta;
        dval = (double) val / dkilo;
        strcpy(suffix, "E");
    } else if (val >= peta) {
        val /= tera;
        dval = (double) val / dkilo;
        strcpy(suffix, "P");
    } else if (val >= tera) {
        val /= giga;
        dval = (double) val / dkilo;
        strcpy(suffix, "T");
    } else if (val >= giga) {
        val /= mega;
        dval = (double) val / dkilo;
        strcpy(suffix, "G");
    } else if (val >= mega) {
        val /= kilo;
        dval = (double) val / dkilo;
        strcpy(suffix, "M");
    } else if (val >= kilo) {
        dval = (double) val / dkilo;
        strcpy(suffix, "k");
    } else {
        dval = val;
        decimal = false;
    }

    // 原有的格式化逻辑保持不变
    if (!sigdigits) {
        if (decimal) {
            if (dval > 999) {
                snprintf(buf, bufsiz, "%.0f%s", dval, suffix);
            } else if (dval > 9) {
                snprintf(buf, bufsiz, "%.1f%s", dval, suffix);
            } else if (dval > 0) {
                snprintf(buf, bufsiz, "%.2f%s", dval, suffix);
            } else {
                snprintf(buf, bufsiz, "%.3f%s", dval, suffix);
            }
        } else {
            snprintf(buf, bufsiz, "%d%s", (unsigned int) dval, suffix);
        }
    } else {
        int ndigits = sigdigits - 1 - (dval > 0.0 ? floor(log10(dval)) : 0);
        snprintf(buf, bufsiz, "%*.*f%s", sigdigits + 1, ndigits, dval, suffix);
    }
}

void system_lvgl_int(BitDskGlobalState * GLOBAL_STATE)
{
    BitDskSystemModule * module = &GLOBAL_STATE->SYSTEM_MODULE;
    st7789_driver_hw_init();

    lvgl_mux = xSemaphoreCreateMutex();
    assert(lvgl_mux);
    module->lvgl_init_done = true;
    ESP_LOGI(TAG, "lvgl_init done");
}

void BitDsk_lvgl_task(void * pvParameters)
{
    BitDskGlobalState * GLOBAL_STATE = (BitDskGlobalState *) pvParameters;
    BitDskSystemModule * module = &GLOBAL_STATE->SYSTEM_MODULE;

    while (!module->lvgl_init_done) {
        vTaskDelay(100 / portTICK_PERIOD_MS);
    }

    setup_ui(&guider_ui);

    lv_obj_clear_flag(guider_ui.screen_cont_0, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(guider_ui.screen_cont_price, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(guider_ui.screen_cont_1, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(guider_ui.screen_cont_3, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(guider_ui.screen_cont_4, LV_OBJ_FLAG_HIDDEN);

    // 容器默认是不可点击的，不设置此标志点击空白区域无效。
    lv_obj_add_flag(guider_ui.screen_cont_price, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(guider_ui.screen_cont_1, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(guider_ui.screen_cont_3, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(guider_ui.screen_cont_4, LV_OBJ_FLAG_CLICKABLE);

    // 设置价格标签可以点击
    lv_obj_add_flag(guider_ui.screen_label_36, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(guider_ui.screen_label_40, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(guider_ui.screen_label_41, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(guider_ui.screen_label_44, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(guider_ui.screen_label_45, LV_OBJ_FLAG_CLICKABLE);

    module->lvgl_task_done = true;
    ESP_LOGI(TAG, "lvgl_task done");

    // 2. 注册所有事件：调用 events_init
    // (将 screen_switch_event_handler 绑定到 screen 对象上)
    custom_events_init(&guider_ui);

    uint32_t task_delay_ms = LVGL_TASK_MAX_DELAY_MS;
    while (1) {
        if (!module->lvgl_shuaxin) {

            module->lvgl_shuaxin = true;
            /* Lock the mutex due to the LVGL APIs are not thread-safe */
            if (lvgl_lock(-1)) {
                task_delay_ms = lv_timer_handler();
                /* Release the mutex */
                lvgl_unlock();
            }
            if (task_delay_ms > LVGL_TASK_MAX_DELAY_MS) {
                task_delay_ms = LVGL_TASK_MAX_DELAY_MS;
            } else if (task_delay_ms < LVGL_TASK_MIN_DELAY_MS) {
                task_delay_ms = LVGL_TASK_MIN_DELAY_MS;
            }
            module->lvgl_shuaxin = false;
        }

        vTaskDelay(pdMS_TO_TICKS(task_delay_ms));
    }
}

void BitDsk_screen_switch_task(void * pvParameters)
{
    BitDskGlobalState * GLOBAL_STATE = (BitDskGlobalState *) pvParameters;
    BitDskSystemModule * module = &GLOBAL_STATE->SYSTEM_MODULE;
    while (!module->lvgl_init_done || !module->lvgl_task_done) {
        vTaskDelay(100 / portTICK_PERIOD_MS);
    }
    while (!module->startup_done && module->lvgl_init_done && module->lvgl_task_done) {
        vTaskDelay(3000 / portTICK_PERIOD_MS);
    }

    int fenping = nvs_config_get_u16(NVS_CONFIG_FENPING, 0);

    if (fenping == 1) {
        lv_obj_clear_flag(guider_ui.screen_cont_1, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(guider_ui.screen_cont_3, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(guider_ui.screen_cont_4, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(guider_ui.screen_cont_price, LV_OBJ_FLAG_HIDDEN);
    } else if (fenping == 2) {
        lv_obj_clear_flag(guider_ui.screen_cont_3, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(guider_ui.screen_cont_1, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(guider_ui.screen_cont_4, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(guider_ui.screen_cont_price, LV_OBJ_FLAG_HIDDEN);
    } else if (fenping == 3) {
        lv_obj_clear_flag(guider_ui.screen_cont_price, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(guider_ui.screen_cont_4, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(guider_ui.screen_cont_1, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(guider_ui.screen_cont_3, LV_OBJ_FLAG_HIDDEN);

    } else if (fenping == 4) {
        lv_obj_clear_flag(guider_ui.screen_cont_4, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(guider_ui.screen_cont_1, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(guider_ui.screen_cont_3, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(guider_ui.screen_cont_price, LV_OBJ_FLAG_HIDDEN);
    }

    int mycoinopen = nvs_config_get_u16(NVS_CONFIG_MYCOINOPEN, 0);
    while (1) {
        if (fenping == 0) {
            while (module->lvgl_shuaxin) {
                vTaskDelay(100 / portTICK_PERIOD_MS);
            }
            // 1
            if (!module->lvgl_shuaxin && !module->qiehuanpingmu) {
                module->qiehuanpingmu = true;
                lv_obj_clear_flag(guider_ui.screen_cont_1, LV_OBJ_FLAG_HIDDEN);
                lv_obj_add_flag(guider_ui.screen_cont_3, LV_OBJ_FLAG_HIDDEN);
                lv_obj_add_flag(guider_ui.screen_cont_4, LV_OBJ_FLAG_HIDDEN);
                lv_obj_add_flag(guider_ui.screen_cont_price, LV_OBJ_FLAG_HIDDEN);
                module->qiehuanpingmu = false;
            }
            vTaskDelay(10000 / portTICK_PERIOD_MS);
            while (module->lvgl_shuaxin) {
                vTaskDelay(100 / portTICK_PERIOD_MS);
            }
            // 3
            if (!module->lvgl_shuaxin && !module->qiehuanpingmu) {
                module->qiehuanpingmu = true;
                lv_obj_clear_flag(guider_ui.screen_cont_3, LV_OBJ_FLAG_HIDDEN);
                lv_obj_add_flag(guider_ui.screen_cont_1, LV_OBJ_FLAG_HIDDEN);
                lv_obj_add_flag(guider_ui.screen_cont_4, LV_OBJ_FLAG_HIDDEN);
                lv_obj_add_flag(guider_ui.screen_cont_price, LV_OBJ_FLAG_HIDDEN);
                module->qiehuanpingmu = false;
            }

            if (mycoinopen == 1) {
                // price
                vTaskDelay(10000 / portTICK_PERIOD_MS);
                while (module->lvgl_shuaxin) {
                    vTaskDelay(100 / portTICK_PERIOD_MS);
                }
                if (!module->lvgl_shuaxin && !module->qiehuanpingmu) {
                    module->qiehuanpingmu = true;
                    lv_obj_clear_flag(guider_ui.screen_cont_price, LV_OBJ_FLAG_HIDDEN);
                    lv_obj_add_flag(guider_ui.screen_cont_4, LV_OBJ_FLAG_HIDDEN);
                    lv_obj_add_flag(guider_ui.screen_cont_1, LV_OBJ_FLAG_HIDDEN);
                    lv_obj_add_flag(guider_ui.screen_cont_3, LV_OBJ_FLAG_HIDDEN);
                    module->qiehuanpingmu = false;
                }

                // 4
                vTaskDelay(10000 / portTICK_PERIOD_MS);
                while (module->lvgl_shuaxin) {
                    vTaskDelay(100 / portTICK_PERIOD_MS);
                }
                if (!module->lvgl_shuaxin && !module->qiehuanpingmu) {
                    module->qiehuanpingmu = true;
                    lv_obj_clear_flag(guider_ui.screen_cont_4, LV_OBJ_FLAG_HIDDEN);
                    lv_obj_add_flag(guider_ui.screen_cont_1, LV_OBJ_FLAG_HIDDEN);
                    lv_obj_add_flag(guider_ui.screen_cont_3, LV_OBJ_FLAG_HIDDEN);
                    lv_obj_add_flag(guider_ui.screen_cont_price, LV_OBJ_FLAG_HIDDEN);
                    module->qiehuanpingmu = false;
                }
            }
        } else {
            break;
        }

        vTaskDelay(10000 / portTICK_PERIOD_MS);
    }
    vTaskDelete(NULL);
}

void STSTEM_lvgl_img_hidden()
{}

void BitDsk_system_task(void * pvParameters)
{
    BitDskGlobalState * GLOBAL_STATE = (BitDskGlobalState *) pvParameters;
    BitDskSystemModule * module = &GLOBAL_STATE->SYSTEM_MODULE;
    BitDskStructTianqi * tianqimoudle = &GLOBAL_STATE->Tianqi_MODULE;

    ESP_LOGI(TAG, "ready sys task");

    while (!module->lvgl_init_done || !module->lvgl_task_done) {
        vTaskDelay(100 / portTICK_PERIOD_MS);
    }

    ESP_LOGI(TAG, "ready lvgl_init_done");

    while (!module->startup_done && module->lvgl_init_done && module->lvgl_task_done) {
        ESP_LOGI(TAG, "Waiting wifi connection...");
        show_ap_information(GLOBAL_STATE);
        vTaskDelay(3000 / portTICK_PERIOD_MS);
    }

    ESP_LOGI(TAG, "startup_done");
    vTaskDelay(1000 / portTICK_PERIOD_MS);

    // 隐藏ing
    STSTEM_lvgl_img_hidden();
    // 打开99号图片

    tianqimoudle->pre_tianqicode = 99;
    // 隐藏界面
    lv_obj_clear_flag(guider_ui.screen_cont_1, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(guider_ui.screen_cont_0, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(guider_ui.screen_cont_price, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(guider_ui.screen_cont_3, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(guider_ui.screen_cont_4, LV_OBJ_FLAG_HIDDEN);

    // 价格界面写入币种
    char * mycoinnamecache1 = nvs_config_get_string(NVS_CONFIG_COINNAME1, "");
    memset(module->oled_buf, 0, 20);
    snprintf(module->oled_buf, 20, "%s", mycoinnamecache1);
    lv_label_set_text(guider_ui.screen_label_35, module->oled_buf);

    lv_label_set_text(guider_ui.screen_label_67, module->oled_buf);
    free(mycoinnamecache1);
    mycoinnamecache1 = NULL;

    char * mycoinnamecache2 = nvs_config_get_string(NVS_CONFIG_COINNAME2, "");
    memset(module->oled_buf, 0, 20);
    snprintf(module->oled_buf, 20, "%s", mycoinnamecache2);
    lv_label_set_text(guider_ui.screen_label_39, module->oled_buf);
    free(mycoinnamecache2);
    mycoinnamecache2 = NULL;

    char * mycoinnamecache3 = nvs_config_get_string(NVS_CONFIG_COINNAME3, "");
    memset(module->oled_buf, 0, 20);
    snprintf(module->oled_buf, 20, "%s", mycoinnamecache3);
    lv_label_set_text(guider_ui.screen_label_42, module->oled_buf);
    free(mycoinnamecache3);
    mycoinnamecache3 = NULL;

    char * mycoinnamecache4 = nvs_config_get_string(NVS_CONFIG_COINNAME4, "");
    memset(module->oled_buf, 0, 20);
    snprintf(module->oled_buf, 20, "%s", mycoinnamecache4);
    lv_label_set_text(guider_ui.screen_label_43, module->oled_buf);
    free(mycoinnamecache4);
    mycoinnamecache4 = NULL;

    char * mycoinnamecache5 = nvs_config_get_string(NVS_CONFIG_COINNAME5, "");
    memset(module->oled_buf, 0, 20);
    snprintf(module->oled_buf, 20, "%s", mycoinnamecache5);
    lv_label_set_text(guider_ui.screen_label_46, module->oled_buf);
    free(mycoinnamecache5);
    mycoinnamecache5 = NULL;
    //

    _update_my_wifi_ip(GLOBAL_STATE);
    _update_my_pool_address(GLOBAL_STATE);

    // 城市显示
    memset(module->oled_buf, 0, 20);
    char * chengshi2 = nvs_config_get_string(NVS_CONFIG_CHENGSHI, "@N/A");

    if (chengshi2 != NULL) {
        char * comma_pos = strchr(chengshi2, ','); // 查找第一个逗号
        if (comma_pos != NULL) {
            *comma_pos = '\0'; // 如果找到了，就在逗号位置强行结束字符串
        }
    }
    // --------------------

    snprintf(module->oled_buf, 20, "@%s", chengshi2);
    lv_label_set_text(guider_ui.screen_label_33, module->oled_buf);

    free(chengshi2);
    chengshi2 = NULL;

    init_kline_chart_series();
    int mycoinopen2 = nvs_config_get_u16(NVS_CONFIG_MYCOINOPEN, 0);
    if (mycoinopen2 == 1) {
        start_kline_update_timer(GLOBAL_STATE);
    }

    ESP_LOGI(TAG, "start system task");

    while (1) {
        // 彩屏

        _update_best_diff(GLOBAL_STATE);
        vTaskDelay(200 / portTICK_PERIOD_MS);
        _update_my_hash(GLOBAL_STATE);
        vTaskDelay(200 / portTICK_PERIOD_MS);
        _update_my_foundblock(GLOBAL_STATE);
        vTaskDelay(200 / portTICK_PERIOD_MS);
        _update_my_uptime(GLOBAL_STATE);
        vTaskDelay(200 / portTICK_PERIOD_MS);
        _update_accepted_rejected(GLOBAL_STATE);
        vTaskDelay(200 / portTICK_PERIOD_MS);
        _update_my_wifi_ip(GLOBAL_STATE);
        vTaskDelay(200 / portTICK_PERIOD_MS);
        _update_net_diff(GLOBAL_STATE);
        vTaskDelay(200 / portTICK_PERIOD_MS);
        _update_ledd(GLOBAL_STATE);
        vTaskDelay(200 / portTICK_PERIOD_MS);

        _update_tianqi(GLOBAL_STATE);
        vTaskDelay(200 / portTICK_PERIOD_MS);
        _update_tianqi_text(GLOBAL_STATE);
        vTaskDelay(200 / portTICK_PERIOD_MS);
        _update_wendu(GLOBAL_STATE);
        vTaskDelay(200 / portTICK_PERIOD_MS);
        _update_shizhong(GLOBAL_STATE);
        vTaskDelay(200 / portTICK_PERIOD_MS);
        _update_price(GLOBAL_STATE);
        vTaskDelay(200 / portTICK_PERIOD_MS);

        vTaskDelay(3000 / portTICK_PERIOD_MS);
        vTaskDelay(1);
    }
    vTaskDelete(NULL);
}

void SYSTEM_notify_accepted_share(BitDskGlobalState * GLOBAL_STATE)
{
    BitDskSystemModule * module = &GLOBAL_STATE->SYSTEM_MODULE;
    module->shares_accepted++;
}

void SYSTEM_notify_rejected_share(BitDskGlobalState * GLOBAL_STATE)
{
    BitDskSystemModule * module = &GLOBAL_STATE->SYSTEM_MODULE;
    module->shares_rejected++;
}

void SYSTEM_notify_new_ntime(BitDskGlobalState * GLOBAL_STATE, uint32_t ntime)
{
    BitDskSystemModule * module = &GLOBAL_STATE->SYSTEM_MODULE;
    // Hourly clock sync
    if (module->lastClockSync + (60 * 60) > ntime) {
        return;
    }
    ESP_LOGI(TAG, "Syncing clock");
    module->lastClockSync = ntime;
    struct timeval tv;
    tv.tv_sec = ntime;
    tv.tv_usec = 0;
    settimeofday(&tv, NULL);
}

// 优化
void SYSTEM_notify_found_nonce(BitDskGlobalState * GLOBAL_STATE, double pool_diff)
{
    BitDskSystemModule * module = &GLOBAL_STATE->SYSTEM_MODULE;
    uint64_t current_time = esp_timer_get_time();

    double old_value = 0.0;
    if (module->is_history_full) {
        old_value = module->historical_hashrate[module->historical_hashrate_rolling_index];
    }

    // 写入新数据到当前索引
    module->historical_hashrate[module->historical_hashrate_rolling_index] = pool_diff;
    module->historical_hashrate_time_stamps[module->historical_hashrate_rolling_index] = current_time;

    // 更新运行总和
    if (!module->is_history_full) {
        module->sum_hashrate += pool_diff;
        module->historical_hashrate_init++;
        if (module->historical_hashrate_init >= HISTORY_LENGTH) {
            module->is_history_full = true;
        }
    } else {
        module->sum_hashrate += (pool_diff - old_value);
    }

    // 更新滚动索引（指向下一个位置）
    module->historical_hashrate_rolling_index = (module->historical_hashrate_rolling_index + 1) % HISTORY_LENGTH;

    // 确定时间窗口的起始点
    if (!module->is_history_full) {
        // 未填满时，起始点为第一个元素或0
        module->duration_start = (module->historical_hashrate_init == 0) ? 0 : module->historical_hashrate_time_stamps[0];
    } else {
        // 填满后，起始点为当前滚动索引的位置（即最早的数据）
        module->duration_start = module->historical_hashrate_time_stamps[module->historical_hashrate_rolling_index];
    }

    // 计算时间差（秒）并处理除数接近0的情况
    double duration = (double) (current_time - module->duration_start) / 1000000.0;
    if (duration < 1e-9)
        duration = 1e-9; // 避免除以0

    // 计算当前哈希率
    double rolling_rate = (module->sum_hashrate * 4294967296.0) / (duration * 1000.0);

    // 平滑处理（仅在历史填满后应用）
    if (module->is_history_full) {
        module->current_hashrate = (module->current_hashrate * 6.0 + rolling_rate * 4.0) * 0.1;
    } else {
        module->current_hashrate = rolling_rate;
    }

    // 更新平均哈希率
    module->pingjun_hashrate = rolling_rate;
}

/**
 * @brief i2c master initialization
 */
void i2c_master_init(void)
{
    int i2c_master_port = I2C_MASTER_NUM;

    // 重新初始化 I2C
    i2c_config_t conf = {
        .mode = I2C_MODE_MASTER,
        .sda_io_num = I2C_MASTER_SDA_IO,
        .scl_io_num = I2C_MASTER_SCL_IO,
        .sda_pullup_en = GPIO_PULLUP_ENABLE,
        .scl_pullup_en = GPIO_PULLUP_ENABLE,
        .master.clk_speed = I2C_MASTER_FREQ_HZ,
    };

    ESP_ERROR_CHECK(i2c_param_config(i2c_master_port, &conf));

    ESP_ERROR_CHECK(i2c_driver_install(i2c_master_port, conf.mode, I2C_MASTER_RX_BUF_DISABLE, I2C_MASTER_TX_BUF_DISABLE, 0));
}

/**
 * @brief i2c master delete
 */
esp_err_t i2c_master_delete(void)
{
    return i2c_driver_delete(I2C_MASTER_NUM);
}
