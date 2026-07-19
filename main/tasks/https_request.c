/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_sntp.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "global_function.h"
#include "global_state.h"
#include "nvs.h"
#include "nvs_config.h"
#include "nvs_flash.h"
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

#include "lwip/dns.h"
#include "lwip/err.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"
#include "lwip/sys.h"

#include "esp_tls.h"
#include "sdkconfig.h"

#include "https_request.h"
#include "time_sync.h"

#include <stdio.h>
#include <stdlib.h>

#include "esp_attr.h"
#include "esp_sleep.h"

#include "esp_netif_sntp.h"
#include "lwip/ip_addr.h"

#include "cJSON.h"
/* Constants that aren't configurable in menuconfig */

#define SERVER_URL_MAX_SZ 256
#define TIME_PERIOD (86400000000ULL)

static const char * TAG = "BitDsk_Http";

// OpenWeatherMap JSON解析：提取天气、图标、温度、昼夜
void cJSON_parse_tianqi_owm(char * text, BitDskStructTianqi * module)
{
    cJSON * root = cJSON_Parse(text);
    if (root == NULL) {
        ESP_LOGE(TAG, "JSON Parse Error");
        return;
    }

    // 1. 解析天气描述与代码
    cJSON * weather_array = cJSON_GetObjectItem(root, "weather");
    if (cJSON_IsArray(weather_array)) {
        cJSON * weather_item = cJSON_GetArrayItem(weather_array, 0);

        // 天气描述 (如: Clear)
        cJSON * json_main = cJSON_GetObjectItem(weather_item, "main");
        if (cJSON_IsString(json_main)) {
            memset(module->tianqitext, 0, 60);
            strncpy(module->tianqitext, json_main->valuestring, 59);
        }

        // 天气图标与昼夜判断 (根据 icon 字段的 'd' 或 'n' 后缀)
        cJSON * json_icon = cJSON_GetObjectItem(weather_item, "icon");
        if (cJSON_IsString(json_icon)) {
            module->isdaytime = (strstr(json_icon->valuestring, "d") != NULL);
            ESP_LOGI(TAG, "Is DayTime: %s", module->isdaytime ? "Yes" : "No");
        }

        // 天气代码 (OWM 的 ID，如 800 代表晴天)
        cJSON * json_id = cJSON_GetObjectItem(weather_item, "id");
        if (cJSON_IsNumber(json_id)) {
            int raw_id = json_id->valueint;

            if (raw_id == 800 && !module->isdaytime) {
                module->tianqicode = 8000; // 存为 8000 匹配月亮
            } else {
                module->tianqicode = raw_id; // 其余直接存原始 ID (如 801, 500)
            }
            ESP_LOGI(TAG, "Parsed TianqiCode: %d", module->tianqicode);
        }
    }

    // 2. 解析温度 (OWM 默认返回的是数值)
    cJSON * main_obj = cJSON_GetObjectItem(root, "main");
    if (main_obj) {
        cJSON * json_temp = cJSON_GetObjectItem(main_obj, "temp");
        if (cJSON_IsNumber(json_temp)) {
            memset(module->tianqiwendu, 0, 20);
            snprintf(module->tianqiwendu, 20, "%.1f", json_temp->valuedouble);
        }
    }

    cJSON_Delete(root);
    ESP_LOGI(TAG, "OWM Weather Update: %s, %s°C", module->tianqitext, module->tianqiwendu);
}

// tianqi init
void https_tianqi_init(BitDskStructTianqi * module)
{
    char * xinzhimiyao = nvs_config_get_string(NVS_CONFIG_XZ_MIYAO, "x");

    module->tianqi_api_miyao = malloc(60);
    memset(module->tianqi_api_miyao, 0, 60);
    strcpy(module->tianqi_api_miyao, xinzhimiyao);

    free(xinzhimiyao);
    xinzhimiyao = NULL;

    char * chengshi = nvs_config_get_string(NVS_CONFIG_CHENGSHI, "");

    module->mycity = malloc(60);
    memset(module->mycity, 0, 60);
    strcpy(module->mycity, chengshi);
    free(chengshi);
    chengshi = NULL;

    module->wendudanwei = nvs_config_get_u16(NVS_CONFIG_TEMUNIT, 0);

    module->isdaytime = true;
}

void BitDsk_https_task(void * pvParameters)
{
    BitDskGlobalState * GLOBAL_STATE = (BitDskGlobalState *) pvParameters;
    BitDskStructTianqi * Tianqimodule = &GLOBAL_STATE->Tianqi_MODULE;

    ESP_LOGI(TAG, "HTTPS Weather Task Started. City: %s", Tianqimodule->mycity);

    // 检查 Key 是否为空
    if (Tianqimodule->tianqi_api_miyao == NULL || strlen(Tianqimodule->tianqi_api_miyao) < 10) {
        ESP_LOGE(TAG, "Weather API Key is empty or invalid! Task exiting...");
        vTaskDelete(NULL);
        return;
    }

    const int update_interval = 900;

    while (1) {
        char * myurl = malloc(256);
        char * myheard = malloc(512);
        char * buf = malloc(128);
        char * result_json = malloc(2048);
        char * result_json_json = NULL;

        // 根据单位设置参数
        char unit_str[10];
        strcpy(unit_str, (Tianqimodule->wendudanwei == 2) ? "imperial" : "metric");

        // 城市+拼接
        // 1. 定义临时缓冲区
        char encoded_city[64];
        char * start = Tianqimodule->mycity;

        // --- Trim 左侧空格 ---
        while (*start == ' ')
            start++;

        // --- Trim 右侧空格 ---
        char * end = start + strlen(start) - 1;
        while (end > start && (*end == ' ' || *end == '\n' || *end == '\r')) {
            end--;
        }
        // 此时 [start ... end] 之间就是纯净的内容

        // 2. 开始编码（将空格换成 %20 或 +）
        char * src = start;
        char * dst = encoded_city;

        while (src <= end && (dst - encoded_city < 63)) {
            if (*src == ' ') {
                if (dst - encoded_city > 60)
                    break;
                *dst++ = '%';
                *dst++ = '2';
                *dst++ = '0';
            } else {
                *dst++ = *src;
            }
            src++;
        }
        *dst = '\0';

        // 3. 拼接 URL
        snprintf(myurl, 256, "https://api.openweathermap.org/data/2.5/weather?q=%s&appid=%s&units=%s", encoded_city,
                 Tianqimodule->tianqi_api_miyao, unit_str);

        // 拼接结束

        ESP_LOGI(TAG, "Requesting URL: %s", myurl); // 调试：检查 URL 拼接是否正确

        snprintf(myheard, 512,
                 "GET %s HTTP/1.1\r\nHost: api.openweathermap.org\r\nUser-Agent: esp-idf/1.0 esp32\r\nConnection: close\r\n\r\n",
                 myurl);

        memset(result_json, 0, 2048);
        esp_tls_cfg_t cfg = {};
        esp_tls_t * tls = esp_tls_init();
        int conn_ret = -1;
        if (tls) {
            conn_ret = esp_tls_conn_http_new_sync(myurl, &cfg, tls);
        }

        if (tls != NULL && conn_ret == 1) {
            ESP_LOGI(TAG, "SSL Connection Success. Sending Request...");
            size_t written_bytes = 0;
            int ret;

            do {
                ret = esp_tls_conn_write(tls, myheard + written_bytes, strlen(myheard) - written_bytes);
                if (ret >= 0)
                    written_bytes += ret;
                else if (ret != ESP_TLS_ERR_SSL_WANT_READ && ret != ESP_TLS_ERR_SSL_WANT_WRITE) {
                    ESP_LOGE(TAG, "TLS write error: %d", ret);
                    goto network_err;
                }
            } while (written_bytes < strlen(myheard));

            // 读取响应
            ESP_LOGI(TAG, "Reading Response...");
            do {
                ret = esp_tls_conn_read(tls, (char *) buf, 127);
                if (ret > 0) {
                    buf[ret] = '\0';
                    strcat(result_json, buf);
                } else if (ret == 0 || (ret != ESP_TLS_ERR_SSL_WANT_READ && ret != ESP_TLS_ERR_SSL_WANT_WRITE)) {
                    break;
                }
            } while (1);

            ESP_LOGI(TAG, "Received HTTP Response, length: %d", strlen(result_json));

            result_json_json = strstr(result_json, "{\"coord\"");
            if (result_json_json) {
                ESP_LOGI(TAG, "JSON Found. Parsing...");
                cJSON_parse_tianqi_owm(result_json_json, Tianqimodule);
                ESP_LOGI(TAG, "Parsed: %s, %s degrees", Tianqimodule->tianqitext, Tianqimodule->tianqiwendu);
            } else {
                ESP_LOGW(TAG, "JSON start tag not found. Raw response: %s", result_json);
            }
        } else {
            ESP_LOGE(TAG, "Failed to establish SSL connection to OWM. Check WiFi or URL.");
        }

    network_err:
        if (tls)
            esp_tls_conn_destroy(tls);
        free(myurl);
        free(myheard);
        free(buf);
        free(result_json);

        ESP_LOGI(TAG, "Weather Task sleeping for %d seconds...", update_interval);
        for (int i = 0; i < update_interval; i++) {
            vTaskDelay(1000 / portTICK_PERIOD_MS);
            if (GLOBAL_STATE->is_firmware_update) {
                ESP_LOGW(TAG, "OTA detected, stopping weather task.");
                vTaskDelete(NULL);
            }
        }
    }
}

static void esp_initialize_sntp(BitDskStructTianqi * module)
{
    ESP_LOGI(TAG, "Initializing SNTP");
    if (module->ntpserver) {
        esp_sntp_config_t config = ESP_NETIF_SNTP_DEFAULT_CONFIG(module->ntpserver);
        esp_netif_sntp_init(&config);
        if (esp_netif_sntp_sync_wait(pdMS_TO_TICKS(10000)) != ESP_OK) {
            printf("Failed to update system time within 10s timeout");
        }
    }
}
void BitDsk_clock_install(void * pvParameters)
{

    BitDskGlobalState * GLOBAL_STATE = (BitDskGlobalState *) pvParameters;
    BitDskStructTianqi * Tianqimodule = &GLOBAL_STATE->Tianqi_MODULE;

    esp_initialize_sntp(Tianqimodule);

    // 判断为空或者x
    if (Tianqimodule->shiqu == NULL) {
        return;
    }
    if (strcmp(Tianqimodule->shiqu, "x") == 0) {
        return;
    }
    if (strcmp(Tianqimodule->shiqu, "") == 0) {
        return;
    }

    if (Tianqimodule->ntpserver == NULL) {
        return;
    }
    if (strcmp(Tianqimodule->ntpserver, "x") == 0) {
        return;
    }
    if (strcmp(Tianqimodule->ntpserver, "") == 0) {
        return;
    }

    time_t now = 0;

    time(&now);
    setenv("TZ", Tianqimodule->shiqu, 1);
    tzset();
}
