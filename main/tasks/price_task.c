/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#include "price_task.h"
#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_log.h"
#include "esp_tls.h"
#include "esp_transport_ssl.h"
#include "esp_transport_tcp.h"
#include "esp_transport_ws.h"
#include "esp_websocket_client.h"
#include "global_state.h"
#include "nvs_config.h"
#include <ctype.h> // 必须包含这个头文件用于小写转换
static const char * TAG = "BitDsk_Price";

extern const uint8_t binance_root_ca_pem_start[] asm("_binary_binance_root_ca_pem_start");
extern const uint8_t binance_root_ca_pem_end[] asm("_binary_binance_root_ca_pem_end");

// 辅助函数：将字符串转为小写并过滤掉空格/换行
static void clean_symbol_name(char * str)
{
    if (!str)
        return;
    char *src = str, *dst = str;
    while (*src) {
        if (!isspace((unsigned char) *src)) {
            *dst = tolower((unsigned char) *src); // 转小写
            dst++;
        }
        src++;
    }
    *dst = '\0';
}
// WebSocket 事件回调
static void websocket_event_handler(void * handler_args, esp_event_base_t base, int32_t event_id, void * event_data)
{
    BitDskGlobalState * GLOBAL_STATE = (BitDskGlobalState *) handler_args;

    if (GLOBAL_STATE->restart_wifi_and_socket) {
        return;
    }

    esp_websocket_event_data_t * data = (esp_websocket_event_data_t *) event_data;

    switch (event_id) {
    case WEBSOCKET_EVENT_DATA:
        if (data->op_code == 0x01 && data->data_len > 0) {
            char * json_str = (char *) malloc(data->data_len + 1);
            if (json_str == NULL)
                return;
            memcpy(json_str, data->data_ptr, data->data_len);
            json_str[data->data_len] = '\0';

            cJSON * root = cJSON_Parse(json_str);
            if (root) {
                cJSON * stream = cJSON_GetObjectItem(root, "stream");
                cJSON * raw_data = cJSON_GetObjectItem(root, "data");

                if (stream && raw_data) {
                    const char * stream_name = stream->valuestring;

                    for (int i = 0; i < 5; i++) {
                        if (GLOBAL_STATE->symbol_names[i] && strstr(stream_name, GLOBAL_STATE->symbol_names[i])) {

                            // --- 币种 0 特殊处理：更新 K 线结构体数组 ---
                            if (i == 0 && strstr(stream_name, "@kline")) {
                                cJSON * k = cJSON_GetObjectItem(raw_data, "k");
                                if (k) {
                                    double close_p = atof(cJSON_GetObjectItem(k, "c")->valuestring);
                                    bool is_kline_closed = cJSON_GetObjectItem(k, "x")->valueint;

                                    // 1. 获取价格锁，更新用于数字显示的当前价
                                    if (xSemaphoreTake(GLOBAL_STATE->price_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
                                        GLOBAL_STATE->last_prices[0] = GLOBAL_STATE->current_prices[0];
                                        GLOBAL_STATE->current_prices[0] = (double) close_p;
                                        xSemaphoreGive(GLOBAL_STATE->price_lock);
                                    }

                                    // 2. 获取 K 线缓存锁，更新 kline_history 数组 (用于画图)
                                    if (xSemaphoreTake(GLOBAL_STATE->kline_cache_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
                                        // 如果这一分钟结束了，移动滚动索引
                                        if (is_kline_closed) {
                                            GLOBAL_STATE->head_index = (GLOBAL_STATE->head_index + 1) % KLINE_HISTORY_LENGTH;
                                        }
                                        // 存入原始价格，system.c 会自动进行归一化计算
                                        GLOBAL_STATE->kline_history[GLOBAL_STATE->head_index].close = close_p;
                                        xSemaphoreGive(GLOBAL_STATE->kline_cache_lock);
                                    }
                                }
                            }
                            // --- 其余币种处理：更新 miniTicker 价格 ---
                            else if (strstr(stream_name, "@miniTicker")) {
                                double p = atof(cJSON_GetObjectItem(raw_data, "c")->valuestring);
                                if (xSemaphoreTake(GLOBAL_STATE->price_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
                                    GLOBAL_STATE->last_prices[i] = GLOBAL_STATE->current_prices[i];
                                    GLOBAL_STATE->current_prices[i] = p;
                                    xSemaphoreGive(GLOBAL_STATE->price_lock);
                                }
                            }
                            break;
                        }
                    }
                }
                cJSON_Delete(root);
            }
            free(json_str);
        }
        break;

    case WEBSOCKET_EVENT_CONNECTED:
        ESP_LOGI(TAG, "Starting to receive chart...");
        break;

    case WEBSOCKET_EVENT_ERROR:
        ESP_LOGE(TAG, "WebSocket ERROR 6");
        break;
    }
}

// 启动函数
void start_price_task(BitDskGlobalState * GLOBAL_STATE)
{
    // wss://ws-api.testnet.binance.vision/ws-api/v3/stream?streams=
    // wss://stream.binance.com:9443/stream?streams=
    // wss://stream.testnet.binance.vision/ws/stream?streams=
    char uri_buffer[1024] = "wss://stream.testnet.binance.vision/stream?streams=";
    bool first_added = false;

    // 定义 NVS Key 数组方便循环读取
    const char * nvs_keys[] = {NVS_CONFIG_COINNAME1, NVS_CONFIG_COINNAME2, NVS_CONFIG_COINNAME3, NVS_CONFIG_COINNAME4,
                               NVS_CONFIG_COINNAME5};

    // 1. 从 NVS 读取币种并过滤 "x"
    for (int i = 0; i < 5; i++) {
        char * coin = nvs_config_get_string(nvs_keys[i], "x");
        clean_symbol_name(coin); // 转小写、去空格

        if (coin != NULL && strcmp(coin, "x") != 0 && strlen(coin) > 0) {

            // --- 核心修复：强制生成正确的 symbol 名称 ---
            char final_name[32];
            char * p_usdt = strstr(coin, "usdt");
            if (p_usdt)
                *p_usdt = '\0';
            snprintf(final_name, sizeof(final_name), "%susdt", coin);

            // 保存到全局变量
            if (GLOBAL_STATE->symbol_names[i])
                free(GLOBAL_STATE->symbol_names[i]);
            GLOBAL_STATE->symbol_names[i] = strdup(final_name);

            // --- 核心修复：在这里直接拼接 URI ---
            char stream_item[64];
            if (i == 0) {
                // 第一个币种：btc@kline_1m -> 修正后：btcusdt@kline_1m
                snprintf(stream_item, sizeof(stream_item), "%s@kline_1m", final_name);
            } else {
                // 后续币种：eth@miniTicker -> 修正后：ethusdt@miniTicker
                snprintf(stream_item, sizeof(stream_item), "%s@miniTicker", final_name);
            }

            // 拼接到总 URI
            if (first_added)
                strcat(uri_buffer, "/");
            strcat(uri_buffer, stream_item);
            first_added = true;

            ESP_LOGI(TAG, "Currencies already loaded[%d]: %s", i, final_name);
            free(coin); // 释放 NVS 临时内存
        } else {
            GLOBAL_STATE->symbol_names[i] = NULL;
            if (coin)
                free(coin);
        }
    }

    if (!first_added) {
        ESP_LOGE(TAG, "Without a valid currency configuration, the task was canceled.");
        return;
    }

    // 1. 初始化锁
    GLOBAL_STATE->price_lock = xSemaphoreCreateMutex();
    GLOBAL_STATE->kline_cache_lock = xSemaphoreCreateMutex(); // 初始化 K 线缓存锁

    // 根据 menuconfig 自动选择 TLS 证书策略：
    // 1) 开启 CONFIG_ESP_TLS_SKIP_SERVER_CERT_VERIFY：完全跳过服务端证书校验（仅调试建议）
    // 2) 否则若开启证书包：使用系统证书包，避免维护单独 PEM
    // 3) 再否则：回退到项目内置 Binance 证书
    const char * server_cert_pem = NULL;
    esp_err_t (*crt_bundle_attach_fn)(void * conf) = NULL;

#if CONFIG_ESP_TLS_SKIP_SERVER_CERT_VERIFY
    ESP_LOGW(TAG, "TLS server cert verify is disabled (CONFIG_ESP_TLS_SKIP_SERVER_CERT_VERIFY=1)");
#elif CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
    crt_bundle_attach_fn = esp_crt_bundle_attach;
    ESP_LOGI(TAG, "Using ESP x509 certificate bundle for Binance TLS verification");
#else
    server_cert_pem = (const char *) binance_root_ca_pem_start;
    ESP_LOGW(TAG, "Certificate bundle is disabled, fallback to embedded Binance PEM");
#endif

    esp_websocket_client_config_t websocket_cfg = {
        .uri = uri_buffer,   // 示例地址
        .task_stack = 8192,  // 给 WebSocket 任务分配的栈空间
        .buffer_size = 4096, // 默认 1024 字节不够，增加到 4K
        .network_timeout_ms = 30000,  // 网络操作超时
        .reconnect_timeout_ms = 5000, // 重连间隔 5s

        .cert_pem = server_cert_pem,
        .crt_bundle_attach = crt_bundle_attach_fn,
        .skip_cert_common_name_check = true,

        .keep_alive_enable = true,
    };

    GLOBAL_STATE->ws_client_handle = esp_websocket_client_init(&websocket_cfg);

    // 3. 注册回调，把 GLOBAL_STATE 传进去
    esp_websocket_register_events(GLOBAL_STATE->ws_client_handle, WEBSOCKET_EVENT_ANY, websocket_event_handler,
                                  (void *) GLOBAL_STATE);

    // 4. 启动 (这也是一个独立的 Task，不会阻塞矿池代码)
    esp_websocket_client_start(GLOBAL_STATE->ws_client_handle);
}
