/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#include "stratum_task.h"
#include "connect.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "global_function.h"
#include "global_state.h"
#include "lwip/dns.h"
#include "nvs_config.h"
#include "work_queue.h"
#include <esp_sntp.h>
#include <time.h>

#include "ets_log.h"
#include "system.h"
static const char * TAG = "BitDsk_Stratum";
static ip_addr_t ip_Addr;
static bool bDNSFound = false;

void dns_found_cb(const char * name, const ip_addr_t * ipaddr, void * callback_arg)
{

    if (ipaddr != NULL) {
        ip_Addr = *ipaddr;
        bDNSFound = true;
    } else {

        bDNSFound = false;
    }
}

bool is_wifi_connected()
{
    wifi_ap_record_t ap_info;
    if (esp_wifi_sta_get_ap_info(&ap_info) == ESP_OK) {
        return true;
    } else {
        return false;
    }
}

int addr_family = 0;
int ip_protocol = 0;
struct sockaddr_in dest_addr;
char host_ip[20];

void connect_socket(void * pvParameters)
{
    BitDskGlobalState * GLOBAL_STATE = (BitDskGlobalState *) pvParameters;
    char * stratum_url = nvs_config_get_string(NVS_CONFIG_STRATUM_URL, "");
    uint16_t stratum_port = nvs_config_get_u16(NVS_CONFIG_STRATUM_PORT, 3333);
    // init socket
    addr_family = AF_INET;
    ip_protocol = IPPROTO_IP;

    GLOBAL_STATE->sock = socket(addr_family, SOCK_STREAM, ip_protocol);
    if (GLOBAL_STATE->sock < 0) {
        ESP_LOGE(TAG, "Unable to create socket: errno %d", errno);
        return;
    }

    /* 设置请求超时 */

    /// 接收超时
    struct timeval timeout;
    timeout.tv_sec = 10;
    timeout.tv_usec = 0;
    if (setsockopt(GLOBAL_STATE->sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) < 0) {
        ESP_LOGE(TAG, "... failed to set socket receiving timeout");
    } else {
        ESP_LOGI(TAG, "... success to set socket receiving timeout");
    }
    /// 发送超时
    struct timeval timeout2;
    timeout2.tv_sec = 10;
    timeout2.tv_usec = 0;
    if (setsockopt(GLOBAL_STATE->sock, SOL_SOCKET, SO_SNDTIMEO, &timeout2, sizeof(timeout2)) < 0) {
        ESP_LOGE(TAG, "... failed to set socket sendding timeout");
    } else {
        ESP_LOGI(TAG, "... success to set socket sendding timeout");
    }
    // keeplive
    int bConditionalAccept = 1;
    if (setsockopt(GLOBAL_STATE->sock, SOL_SOCKET, SO_KEEPALIVE, &bConditionalAccept, sizeof(bConditionalAccept)) < 0) {
        ESP_LOGE(TAG, "... failed to set socket keeplive");
    } else {
        ESP_LOGI(TAG, "... success to set socket keeplive");
    }

    ESP_LOGI(TAG, "Socket created, connecting to %s:%d", host_ip, stratum_port);
    dest_addr.sin_addr.s_addr = inet_addr(host_ip);
    dest_addr.sin_family = AF_INET;
    dest_addr.sin_port = htons(stratum_port);
    // connect
    int err = connect(GLOBAL_STATE->sock, (struct sockaddr *) &dest_addr, sizeof(struct sockaddr_in));
    if (err != 0) {
        ESP_LOGE(TAG, "Socket unable to connect to %s:%d (errno %d)", stratum_url, stratum_port, errno);
        free(stratum_url);
        stratum_url = NULL;
        // close the socket
        shutdown(GLOBAL_STATE->sock, SHUT_RDWR);
        close(GLOBAL_STATE->sock);
        GLOBAL_STATE->sock = -1;
        vTaskDelay(5000 / portTICK_PERIOD_MS);
        connect_socket(GLOBAL_STATE);
    } else {
        free(stratum_url);
        stratum_url = NULL;
        ESP_LOGI(TAG, "Socket connect success,so sendding...");
    }
}
void restart_wifi_(void * pvParameters)
{
    BitDskGlobalState * GLOBAL_STATE = (BitDskGlobalState *) pvParameters;

    if (GLOBAL_STATE->restart_wifi_and_socket == false) {
        GLOBAL_STATE->restart_wifi_and_socket = true;

        // 1. 【安全停止ws】
        if (GLOBAL_STATE->ws_client_handle != NULL) {
            ESP_LOGW(TAG, "Stopping Price WebSocket before WiFi reset...");
            esp_websocket_client_stop(GLOBAL_STATE->ws_client_handle);
        }

        ESP_LOGW(TAG, "Test the wifi is connected correctly.");
        while (1) {
            if (!is_wifi_connected()) {
                ESP_LOGI(TAG, "WiFi disconnected, attempting to reconnect...");
                esp_wifi_connect();
                if (GLOBAL_STATE->sock != -1) {
                    shutdown(GLOBAL_STATE->sock, SHUT_RDWR);
                    close(GLOBAL_STATE->sock);
                    GLOBAL_STATE->sock = -1;
                }
            } else {
                break;
            }
            vTaskDelay(10000 / portTICK_PERIOD_MS);
        }

        if (GLOBAL_STATE->sock != -1) {
            ESP_LOGW(TAG, "Shutdown sockt");
            shutdown(GLOBAL_STATE->sock, SHUT_RDWR);
            close(GLOBAL_STATE->sock);
        }
        // 连接socket
        ESP_LOGW(TAG, "Connect sockt");
        connect_socket(GLOBAL_STATE);

        //
        STRATUM_V1_reset_uid();
        cleanup_stratum_buffer();

        int jieguo = STRATUM_V1_subscribe(GLOBAL_STATE->sock, &GLOBAL_STATE->extranonce1, &GLOBAL_STATE->extranonce2_size,
                                          GLOBAL_STATE->boardversion);
        while (jieguo != 1) {
            ESP_LOGI(TAG, "Submit subscribe fail...\n");

            shutdown(GLOBAL_STATE->sock, SHUT_RDWR);
            close(GLOBAL_STATE->sock);
            GLOBAL_STATE->sock = -1;
            vTaskDelay(3000 / portTICK_PERIOD_MS);
            connect_socket(GLOBAL_STATE);
            vTaskDelay(5000 / portTICK_PERIOD_MS);
            jieguo = STRATUM_V1_subscribe(GLOBAL_STATE->sock, &GLOBAL_STATE->extranonce1, &GLOBAL_STATE->extranonce2_size,
                                          GLOBAL_STATE->boardversion);
        }

        STRATUM_V1_configure_version_rolling(GLOBAL_STATE->sock, &GLOBAL_STATE->version_mask);

        char * stratum_user = nvs_config_get_string(NVS_CONFIG_STRATUM_USER, "");
        char * stratum_pass = nvs_config_get_string(NVS_CONFIG_STRATUM_PASS, "");
        GLOBAL_STATE->pool_auth_id = STRATUM_V1_authenticate(GLOBAL_STATE->sock, stratum_user, stratum_pass);
        free(stratum_user);
        stratum_user = NULL;
        free(stratum_pass);
        stratum_pass = NULL;

        // ===========验证 STRATUM_V1_authenticate返回
        GLOBAL_STATE->exit_on_auth = true;
        GLOBAL_STATE->is_authorized = false; // 初始为未验证

        int retry_count = 0;
        while (!GLOBAL_STATE->is_authorized && GLOBAL_STATE->pool_auth_id != -2 && retry_count < 20) {

            // 驱动消息泵：它会读取 -> 解析 -> 调用 stratum_task_c
            get_main_socket_jsonstr(GLOBAL_STATE);

            // 如果验证没成功，稍等一下再读下一条
            if (!GLOBAL_STATE->is_authorized) {
                vTaskDelay(pdMS_TO_TICKS(100));
            }
            retry_count++;
        }
        GLOBAL_STATE->exit_on_auth = false;
        if (GLOBAL_STATE->is_authorized) {
            ESP_LOGI("Stratum", "Ready to mine, already got jobs/diff during auth wait.");
        } else {
            ESP_LOGE("Stratum", "Pool Auth failed or timed out.");
            return;
        }
        //=============== 验证结束

        STRATUM_V1_suggest_difficulty(GLOBAL_STATE->sock, GLOBAL_STATE->stratum_difficulty);

        // 清除所有任务
        //  ASIC_jobs_queue 的清理交给 creat job

        while (GLOBAL_STATE->stratum_queue.count > 0) {
            struct_mining_notify * mining_notification = (struct_mining_notify *) queue_dequeue(&GLOBAL_STATE->stratum_queue);
            STRATUM_V1_free_mining_notify(mining_notification);
            mining_notification = NULL;
        }

        atomic_store(&GLOBAL_STATE->abandon_work, true);

        snprintf(GLOBAL_STATE->SYSTEM_MODULE.wifi_status, 20, "connected");

        if (GLOBAL_STATE->chongliancishu >= 5000) {
            GLOBAL_STATE->chongliancishu = 0;
        } else {
            GLOBAL_STATE->chongliancishu = GLOBAL_STATE->chongliancishu + 1;
        }

        GLOBAL_STATE->restart_wifi_and_socket = false;
        GLOBAL_STATE->receive_line_fail_num = 0;

        // 重启main HW任务
        vTaskDelay(pdMS_TO_TICKS(1000));
        // 在创建新任务之前重置统计分子分母
        BitDskSystemModule * module = &GLOBAL_STATE->SYSTEM_MODULE;

        // 1. 检查任务句柄是否为 NULL (防止重复创建)
        // 等待任务结束
        while (GLOBAL_STATE->MainHW_task_handle != NULL) {
            vTaskDelay(1000);
        }
        vTaskDelay(1000); // 有可能卡在刚炸的瞬间
        if (GLOBAL_STATE->MainHW_task_handle == NULL) {

            // 2. 重新创建任务
            BaseType_t ret = xTaskCreatePinnedToCore(BitDsk_ASIC_task, "BitDsk_AsicTask", 8192, (void *) GLOBAL_STATE, 7,
                                                     &GLOBAL_STATE->MainHW_task_handle, 1);

            if (ret != pdPASS) {
                ESP_LOGE(TAG, "Restar HW Fail");
            } else {
                ESP_LOGI(TAG, "Restart HW SUcc");
            }
        } else {
        }

        // 重启价格ws
        //  2. 【安全恢复】
        if (GLOBAL_STATE->ws_client_handle != NULL) {
            ESP_LOGI(TAG, "Restarting Price WebSocket...");
            esp_websocket_client_start(GLOBAL_STATE->ws_client_handle);
        }
        module->is_history_full = false;      // 让它重新开始填数组
        module->historical_hashrate_init = 0; // 计数清零
        module->sum_hashrate = 0;             // 总和清零（非常重要，否则分子会偏大）
    }
}

void BitDsk_socket_task(void * pvParameters)
{
    BitDskGlobalState * GLOBAL_STATE = (BitDskGlobalState *) pvParameters;

    char * stratum_url = nvs_config_get_string(NVS_CONFIG_STRATUM_URL, "");
    uint16_t stratum_port = nvs_config_get_u16(NVS_CONFIG_STRATUM_PORT, 3333);

    // 等待wifi连接
    while (1) {
        if (!is_wifi_connected()) {
            ESP_LOGI(TAG, "WiFi disconnected, attempting to reconnect...");
        } else {
            break;
        }
        vTaskDelay(10000 / portTICK_PERIOD_MS);
    }
    // 根据dns得到池子的ip
    ESP_LOGI(TAG, "Get IP for URL: %s\n", stratum_url);
    if (inet_pton(AF_INET, stratum_url, &ip_Addr) == 1) {
        bDNSFound = true;
    } else {
        IP_ADDR4(&ip_Addr, 0, 0, 0, 0);
        while (!bDNSFound) {
            ESP_LOGE(TAG, "DNS lookup for URL: %s\n", stratum_url);
            dns_gethostbyname(stratum_url, &ip_Addr, dns_found_cb, NULL);
            vTaskDelay(5000 / portTICK_PERIOD_MS);
        }
    }
    snprintf(host_ip, sizeof(host_ip), "%d.%d.%d.%d", ip4_addr1(&ip_Addr.u_addr.ip4), ip4_addr2(&ip_Addr.u_addr.ip4),
             ip4_addr3(&ip_Addr.u_addr.ip4), ip4_addr4(&ip_Addr.u_addr.ip4));
    // make IP address string from ip_Addr

    ESP_LOGI(TAG, "Connecting to: stratum+tcp://%s:%d (%s)\n", stratum_url, stratum_port, host_ip);

    free(stratum_url);
    stratum_url = NULL;
    // 连接socket
    connect_socket(GLOBAL_STATE);

    //
    STRATUM_V1_reset_uid();
    cleanup_stratum_buffer();

    // send mining.subscribe  get extranonce1  extranonce2_size
    int jieguo = STRATUM_V1_subscribe(GLOBAL_STATE->sock, &GLOBAL_STATE->extranonce1, &GLOBAL_STATE->extranonce2_size,
                                      GLOBAL_STATE->boardversion);

    while (jieguo != 1) {
        ESP_LOGI(TAG, "Submit subscribe fail...\n");

        shutdown(GLOBAL_STATE->sock, SHUT_RDWR);
        close(GLOBAL_STATE->sock);
        GLOBAL_STATE->sock = -1;
        vTaskDelay(3000 / portTICK_PERIOD_MS);
        connect_socket(GLOBAL_STATE);
        vTaskDelay(5000 / portTICK_PERIOD_MS);
        jieguo = STRATUM_V1_subscribe(GLOBAL_STATE->sock, &GLOBAL_STATE->extranonce1, &GLOBAL_STATE->extranonce2_size,
                                      GLOBAL_STATE->boardversion);
    }

    STRATUM_V1_configure_version_rolling(GLOBAL_STATE->sock, &GLOBAL_STATE->version_mask);

    /// auth
    char * stratum_user = nvs_config_get_string(NVS_CONFIG_STRATUM_USER, "");
    char * stratum_pass = nvs_config_get_string(NVS_CONFIG_STRATUM_PASS, "");
    GLOBAL_STATE->pool_auth_id = STRATUM_V1_authenticate(GLOBAL_STATE->sock, stratum_user, stratum_pass);
    free(stratum_user);
    stratum_user = NULL;
    free(stratum_pass);
    stratum_pass = NULL;

    // ===========验证 STRATUM_V1_authenticate返回
    GLOBAL_STATE->exit_on_auth = true;
    GLOBAL_STATE->is_authorized = false; // 初始为未验证

    int retry_count = 0;
    while (!GLOBAL_STATE->is_authorized && GLOBAL_STATE->pool_auth_id != -2 && retry_count < 20) {

        // 驱动消息泵：它会读取 -> 解析 -> 调用 stratum_task_c
        get_main_socket_jsonstr(GLOBAL_STATE);

        // 如果验证没成功，稍等一下再读下一条
        if (!GLOBAL_STATE->is_authorized) {
            vTaskDelay(pdMS_TO_TICKS(100));
        }
        retry_count++;
    }
    GLOBAL_STATE->exit_on_auth = false;
    if (GLOBAL_STATE->is_authorized) {
        ESP_LOGI("Stratum", "Ready to mine, already got jobs/diff during auth wait.");
    } else {

        while (1) {
            ESP_LOGE("Stratum", "Pool Auth failed or timed out.");
            vTaskDelay(pdMS_TO_TICKS(5000));
        }
    }
    //=============== 验证结束

    STRATUM_V1_suggest_difficulty(GLOBAL_STATE->sock, GLOBAL_STATE->ASIC_difficulty);

    // 主循环
    while (1) {
        // 判断wifi是否正常
        if (GLOBAL_STATE->sock == -1) {
            ESP_LOGE(TAG, "socket is down restart wifi...");
            restart_wifi_(GLOBAL_STATE);
            vTaskDelay(5000 / portTICK_PERIOD_MS);
            continue;
        }
        // 获取新返回数据
        int new_fanhui = get_main_socket_jsonstr(GLOBAL_STATE);
        if (new_fanhui == 0) {

            ESP_LOGE(TAG, "receive pool result is overtime restart wifi...");
            restart_wifi_(GLOBAL_STATE);
            vTaskDelay(5000 / portTICK_PERIOD_MS);
            continue;
        }

        vTaskDelay(1);
        if (GLOBAL_STATE->is_firmware_update == true) {
            break;
        }
    }

    if (GLOBAL_STATE->sock != -1) {
        ESP_LOGE(TAG, "Shutting down socket...");
        shutdown(GLOBAL_STATE->sock, 0);
        close(GLOBAL_STATE->sock);
    }
    vTaskDelete(NULL);
}

static struct_StratumMsg stratum_api_v1_message = {};
void stratum_task_c(void * pvParameters, char * line)
{
    BitDskGlobalState * GLOBAL_STATE = (BitDskGlobalState *) pvParameters;

    jiexi_jsonstr_parse(&stratum_api_v1_message, line);
    line = NULL;

    if (stratum_api_v1_message.method == MINING_NOTIFY) {
        ets_log_queue("Stratum: New Notify\n");

        if (stratum_api_v1_message.mining_notification->should_abandon_work) {
            atomic_store(&GLOBAL_STATE->abandon_work, true);
        } else {
        }

        stratum_api_v1_message.mining_notification->difficulty = GLOBAL_STATE->stratum_difficulty;
        queue_enqueue(&GLOBAL_STATE->stratum_queue, stratum_api_v1_message.mining_notification);

        // get networkdiff

        // update last_mining_notify_time time
        GLOBAL_STATE->last_mining_notify_time = esp_timer_get_time();

        // update minning_notify_receive_num
        if (GLOBAL_STATE->SYSTEM_MODULE.minning_notify_receive_num >= 5) {
            GLOBAL_STATE->SYSTEM_MODULE.minning_notify_receive_num = 0;
        } else {
            GLOBAL_STATE->SYSTEM_MODULE.minning_notify_receive_num = GLOBAL_STATE->SYSTEM_MODULE.minning_notify_receive_num + 1;
        }

        // 更新网络难度
        SYSTEM_update_net_diff(GLOBAL_STATE, stratum_api_v1_message.mining_notification->target);

    } else if (stratum_api_v1_message.method == MINING_SET_DIFFICULTY) {

        if (stratum_api_v1_message.new_difficulty > 0.000000) {
            ets_log_queue("Stratum: New Diff: %.4f\n", stratum_api_v1_message.new_difficulty);

            GLOBAL_STATE->stratum_difficulty = stratum_api_v1_message.new_difficulty;
            GLOBAL_STATE->stratum_difficulty_l = (uint32_t) (GLOBAL_STATE->stratum_difficulty * 1000000.0);
        }

    } else if (stratum_api_v1_message.method == MINING_SET_VERSION_MASK ||
               stratum_api_v1_message.method == STRATUM_RESULT_VERSION_MASK) {
        // 1fffe000
        ESP_LOGI(TAG, "New version Mask: %08lx", stratum_api_v1_message.version_mask);

        GLOBAL_STATE->version_mask = stratum_api_v1_message.version_mask;
        GLOBAL_STATE->new_stratum_version_rolling_msg = true;

    } else if (stratum_api_v1_message.method == STRATUM_RESULT) {

        if (GLOBAL_STATE->pool_auth_id != -1 && GLOBAL_STATE->pool_auth_id != -2 &&
            stratum_api_v1_message.message_id == GLOBAL_STATE->pool_auth_id) {

            if (stratum_api_v1_message.response_success) {
                printf("Stratum: [AUTH] SUCCESS! ID: %d\n", stratum_api_v1_message.message_id);
                GLOBAL_STATE->is_authorized = true;
                GLOBAL_STATE->pool_auth_id = -1;
            } else {
                printf("Stratum: [AUTH] FAILED! ID: %d\n", stratum_api_v1_message.message_id);
                GLOBAL_STATE->is_authorized = false;
                GLOBAL_STATE->pool_auth_id = -2; // -2 表示验证已完成但失败
            }

        }
        // --- 原有的 Share 提交结果逻辑 ---
        else {

            if (stratum_api_v1_message.response_success) {
                ets_log_queue("Stratum: Res -> Acc\n");
                SYSTEM_notify_accepted_share(GLOBAL_STATE);
            } else {
                ets_log_queue("Stratum: Res -> Rej\n");
                SYSTEM_notify_rejected_share(GLOBAL_STATE);
            }
            GLOBAL_STATE->last_submit_time = esp_timer_get_time();
        }

    } else {
    }
}
