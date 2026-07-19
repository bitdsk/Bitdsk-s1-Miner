/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */

#include "esp_event.h"

#include "esp_system.h"

#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"

#include "esp_wifi_types.h" // 确保包含此头文件以获取 wifi_phy_rate_t 定义

#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"

#include "lwip/err.h"
#include "lwip/lwip_napt.h"
#include "lwip/sys.h"
#include "nvs_flash.h"
#include <string.h>

#include "connect.h"
#include "main.h"

#include "global_state.h"

#define MAX_IP_LEN 16
#define MAX_DNS_LEN 16
#define MAX_HOSTNAME_LEN 32

// 1. 定义配置结构体
typedef struct
{
    esp_netif_t * netif_sta;
    char static_ip[MAX_IP_LEN];
    char static_netmask[MAX_IP_LEN];
    char static_gw[MAX_IP_LEN];
    char dns_main[MAX_DNS_LEN];
    char dns_backup[MAX_DNS_LEN];
    char dns_fallback[MAX_DNS_LEN];
} wifi_config_context_t;

static const char * TAG = "BitDsk_Connect";
static BitDskGlobalState * GLOBAL_STATE;
EventGroupHandle_t s_wifi_event_group = NULL;
static wifi_config_context_t config_ctx = {0};
/**
 * @brief 验证IPv4地址格式是否有效
 * @param ip IPv4地址字符串
 * @return true 有效, false 无效
 */
static bool is_valid_ipv4(const char * ip)
{
    if (!ip)
        return false;

    struct sockaddr_in sa;
    int result = inet_pton(AF_INET, ip, &(sa.sin_addr));

    // 额外检查是否有四个部分
    if (result == 1) {
        int part_count = 0;
        const char * p = ip;

        while (*p) {
            if (*p == '.')
                part_count++;
            p++;
        }

        return part_count == 3;
    }

    return false;
}
// 安全字符串复制函数
static void safe_strcpy(char * dest, const char * src, size_t dest_size)
{
    if (src && dest) {
        strncpy(dest, src, dest_size - 1);
        dest[dest_size - 1] = '\0';
    }
}

// 配置静态IP
void configure_static_ip(esp_netif_t * netif, char * ip, char * netmask, char * gw, char * dns_main, char * dns_backup,
                         char * dns_fallback)
{
    // 1. 验证IP地址格式
    if (!is_valid_ipv4(ip) || !is_valid_ipv4(netmask) || !is_valid_ipv4(gw)) {
        ESP_LOGE(TAG, "Aborting static IP config due to invalid IP format");
        return;
    }

    // 添加NULL指针检查
    if (netif == NULL) {
        ESP_LOGE(TAG, "configure_static_ip: netif is NULL!");
        return;
    }
    // 1. 停止DHCP客户端
    esp_err_t err = esp_netif_dhcpc_stop(netif);
    if (err != ESP_OK && err != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED) {
        ESP_LOGE(TAG, "Failed to stop DHCP client: %s", esp_err_to_name(err));
    }

    // 2. 配置静态IP地址
    esp_netif_ip_info_t info;
    memset(&info, 0, sizeof(esp_netif_ip_info_t));

    unsigned char bufipv4[4] = {0};
    unsigned char bufnetmask[4] = {0};
    unsigned char bufgw[4] = {0};

    // 解析IP地址
    if (inet_pton(AF_INET, ip, bufipv4) != 1) {
        ESP_LOGE(TAG, "Invalid IP format: %s", ip);
    } else if (inet_pton(AF_INET, netmask, bufnetmask) != 1) {
        ESP_LOGE(TAG, "Invalid netmask format: %s", netmask);
    } else if (inet_pton(AF_INET, gw, bufgw) != 1) {
        ESP_LOGE(TAG, "Invalid gateway format: %s", gw);
    } else {
        // 设置IP信息
        IP4_ADDR(&info.ip, bufipv4[0], bufipv4[1], bufipv4[2], bufipv4[3]);
        IP4_ADDR(&info.netmask, bufnetmask[0], bufnetmask[1], bufnetmask[2], bufnetmask[3]);
        IP4_ADDR(&info.gw, bufgw[0], bufgw[1], bufgw[2], bufgw[3]);

        esp_netif_set_ip_info(netif, &info);
        ESP_LOGI(TAG, "Static IP configured: %s/%s gw:%s", ip, netmask, gw);
    }

    // 3. 配置DNS服务器
    if (dns_main || dns_backup || dns_fallback) {
        esp_netif_dns_info_t dns_info;
        memset(&dns_info, 0, sizeof(esp_netif_dns_info_t));

        esp_netif_set_dns_info(netif, ESP_NETIF_DNS_MAIN, &dns_info);
        esp_netif_set_dns_info(netif, ESP_NETIF_DNS_BACKUP, &dns_info);
        esp_netif_set_dns_info(netif, ESP_NETIF_DNS_FALLBACK, &dns_info);

        // 设置主DNS
        if (dns_main && is_valid_ipv4(dns_main) && strlen(dns_main) > 0) {
            unsigned char bufdns[4] = {0};
            if (inet_pton(AF_INET, dns_main, bufdns) == 1) {
                esp_netif_dns_info_t dns_info = {.ip.type = ESP_IPADDR_TYPE_V4,
                                                 .ip.u_addr.ip4.addr = ESP_IP4TOADDR(bufdns[0], bufdns[1], bufdns[2], bufdns[3])};
                esp_netif_set_dns_info(netif, ESP_NETIF_DNS_MAIN, &dns_info);
                ESP_LOGI(TAG, "Main DNS set: %s", dns_main);
            } else {
                ESP_LOGE(TAG, "Invalid main DNS format: %s", dns_main);
            }
        }

        // 设置备份DNS
        if (dns_backup && is_valid_ipv4(dns_backup) && strlen(dns_backup) > 0) {
            unsigned char bufdns[4] = {0};
            if (inet_pton(AF_INET, dns_backup, bufdns) == 1) {
                esp_netif_dns_info_t dns_info = {.ip.type = ESP_IPADDR_TYPE_V4,
                                                 .ip.u_addr.ip4.addr = ESP_IP4TOADDR(bufdns[0], bufdns[1], bufdns[2], bufdns[3])};
                esp_netif_set_dns_info(netif, ESP_NETIF_DNS_BACKUP, &dns_info);
                ESP_LOGI(TAG, "Backup DNS set: %s", dns_backup);
            } else {
                ESP_LOGE(TAG, "Invalid backup DNS format: %s", dns_backup);
            }
        }

        // 设置备用DNS
        if (dns_fallback && is_valid_ipv4(dns_fallback) && strlen(dns_fallback) > 0) {
            unsigned char bufdns[4] = {0};
            if (inet_pton(AF_INET, dns_fallback, bufdns) == 1) {
                esp_netif_dns_info_t dns_info = {.ip.type = ESP_IPADDR_TYPE_V4,
                                                 .ip.u_addr.ip4.addr = ESP_IP4TOADDR(bufdns[0], bufdns[1], bufdns[2], bufdns[3])};
                esp_netif_set_dns_info(netif, ESP_NETIF_DNS_FALLBACK, &dns_info);
                ESP_LOGI(TAG, "Fallback DNS set: %s", dns_fallback);
            } else {
                ESP_LOGE(TAG, "Invalid fallback DNS format: %s", dns_fallback);
            }
        }
    }
}
// 添加智能重连函数
static void smart_reconnect(int attempt)
{
    // 计算退避时间 (2^attempt 秒，最大10分钟)
    uint32_t delay_ms = 2000 + (attempt * 1000); // 基础2秒+递增
    if (delay_ms > 30000)
        delay_ms = 30000; // 最大30秒

    ESP_LOGI(TAG, "Will reconnect in %.1f seconds (attempt %d)", delay_ms / 1000.0, attempt);

    // 延迟重连
    vTaskDelay(delay_ms / portTICK_PERIOD_MS);

    // 现在安全连接
    esp_err_t err = esp_wifi_connect();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Reconnect failed: %s", esp_err_to_name(err));
    }
}

static void event_handler(void * arg, esp_event_base_t event_base, int32_t event_id, void * event_data)
{

    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {

        vTaskDelay(100 / portTICK_PERIOD_MS);
        esp_wifi_connect();
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t * disconnected = (wifi_event_sta_disconnected_t *) event_data;

        // 保存断开原因到全局状态
        GLOBAL_STATE->wifi_last_error = disconnected->reason;
        GLOBAL_STATE->wifi_connected = false;
        ESP_LOGE(TAG, "Disconnect reason: %d", disconnected->reason);

        // 更新重试计数
        GLOBAL_STATE->wifi_retry_count++;
        BitDsk_set_wifi_status(WIFI_RETRYING, GLOBAL_STATE->wifi_retry_count);
        ESP_LOGI(TAG, "Retrying WiFi connection (attempt %d)...", GLOBAL_STATE->wifi_retry_count);

        smart_reconnect(GLOBAL_STATE->wifi_retry_count);

    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {

        ip_event_got_ip_t * event = (ip_event_got_ip_t *) event_data;

        // 保存IP信息 (使用安全复制)
        char ip_str[20];
        snprintf(ip_str, sizeof(ip_str), IPSTR, IP2STR(&event->ip_info.ip));
        safe_strcpy(GLOBAL_STATE->board_ip, ip_str, 20);

        char gw_str[20];
        snprintf(gw_str, sizeof(gw_str), IPSTR, IP2STR(&event->ip_info.gw));
        safe_strcpy(GLOBAL_STATE->board_gw, gw_str, 20);

        ESP_LOGI(TAG, "Bitdsk ip: %s", ip_str);
        ESP_LOGI(TAG, "Bitdsk gw: %s", gw_str);

        // 连接成功时重置状态
        GLOBAL_STATE->wifi_retry_count = 0;
        GLOBAL_STATE->wifi_last_error = 0;
        GLOBAL_STATE->wifi_connected = true;
        xEventGroupSetBits(s_wifi_event_group, WIFI_CONNECTED_BIT);

        wifi_ap_record_t ap_info;
        if (esp_wifi_sta_get_ap_info(&ap_info) == ESP_OK) {
            ESP_LOGI(TAG, "Connected with RSSI: %d dBm", ap_info.rssi);
            GLOBAL_STATE->wifi_rssi = ap_info.rssi;
        }
    }
}

void generate_ssid(char * ssid)
{
    uint8_t mac[6];
    esp_wifi_get_mac(ESP_IF_WIFI_AP, mac);

    // Format the last 4 bytes of the MAC address as a hexadecimal string
    snprintf(ssid, 32, "Bitdsk_%02X%02X", mac[4], mac[5]);
}

esp_netif_t * wifi_init_softap(void)
{
    esp_netif_t * esp_netif_ap = esp_netif_create_default_wifi_ap();

    // Define a buffer for the SSID
    char ssid_with_mac[13]; // "Bitdsk" + 4 bytes from MAC address

    // Generate the SSID
    generate_ssid(ssid_with_mac);

    wifi_config_t wifi_ap_config;
    memset(&wifi_ap_config, 0, sizeof(wifi_ap_config)); // Clear the structure
    strncpy((char *) wifi_ap_config.ap.ssid, ssid_with_mac, sizeof(wifi_ap_config.ap.ssid));
    wifi_ap_config.ap.ssid_len = strlen(ssid_with_mac);
    wifi_ap_config.ap.channel = 1;
    wifi_ap_config.ap.max_connection = 30;
    wifi_ap_config.ap.authmode = WIFI_AUTH_OPEN;
    wifi_ap_config.ap.pmf_cfg.required = false;

    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &wifi_ap_config));

    return esp_netif_ap;
}

void toggle_wifi_softap(void)
{
    wifi_mode_t mode = WIFI_MODE_NULL;
    ESP_ERROR_CHECK(esp_wifi_get_mode(&mode));

    if (mode == WIFI_MODE_APSTA) {
        ESP_LOGI(TAG, "ESP_WIFI Access Point Off");
        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    } else {
        ESP_LOGI(TAG, "ESP_WIFI Access Point On");
        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    }
}

void wifi_softap_off(void)
{
    ESP_LOGI(TAG, "ESP_WIFI Access Point Off");
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
}

/* Initialize wifi station */
esp_netif_t * wifi_init_sta(const char * wifi_ssid, const char * wifi_pass, bool static_ip_enabled, const char * static_ip,
                            const char * static_netmask, const char * static_gw, const char * dns_main, const char * dns_backup,
                            const char * dns_fallback)
{

    esp_netif_t * esp_netif_sta = esp_netif_create_default_wifi_sta();
    // 提前配置静态IP
    if (static_ip_enabled) {
        configure_static_ip(esp_netif_sta, static_ip, static_netmask, static_gw, dns_main, dns_backup, dns_fallback);
    }

    wifi_config_t wifi_sta_config = {
        .sta =
            {
                .threshold = {.rssi = -80, // 设置合理的RSSI阈值
                              .authmode = WIFI_AUTH_OPEN},
                // .threshold.authmode = WIFI_AUTH_OPEN,
                .btm_enabled = 0,              // 确保是 0，禁用 BSS 过渡管理
                .rm_enabled = 0,               // 确保是 0，禁用无线电测量
                .scan_method = WIFI_FAST_SCAN, // WIFI_FAST_SCAN WIFI_ALL_CHANNEL_SCAN
                .sort_method = WIFI_CONNECT_AP_BY_SIGNAL,
                .pmf_cfg = {.capable = true, .required = false},
                .listen_interval = 1 // 监听间隔
            },
    };

    // 安全复制SSID和密码
    if (wifi_ssid) {
        strncpy((char *) wifi_sta_config.sta.ssid, wifi_ssid, sizeof(wifi_sta_config.sta.ssid));
        wifi_sta_config.sta.ssid[sizeof(wifi_sta_config.sta.ssid) - 1] = '\0';
    }
    // 安全复制密码（如果存在）
    if (wifi_pass && strlen(wifi_pass) > 0) {
        strncpy((char *) wifi_sta_config.sta.password, wifi_pass, sizeof(wifi_sta_config.sta.password));
        wifi_sta_config.sta.password[sizeof(wifi_sta_config.sta.password) - 1] = '\0';
    } else {
        // 确保密码字段为空
        memset(wifi_sta_config.sta.password, 0, sizeof(wifi_sta_config.sta.password));
    }

    // 设置WiFi配置
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_sta_config));
    ESP_LOGI(TAG, "wifi_init_sta finished.");

    wifi_country_t country_config = {.cc = "01", // 国际通用代码
                                     .schan = 1,
                                     .nchan = 13, // 支持1-13信道
                                     .policy = WIFI_COUNTRY_POLICY_AUTO};
    ESP_ERROR_CHECK(esp_wifi_set_country(&country_config));

    // 设置固定带宽为HT20（最稳定）
    ESP_ERROR_CHECK(esp_wifi_set_bandwidth(ESP_IF_WIFI_STA, WIFI_BW_HT20));

    return esp_netif_sta;
}
void wifi_init(void * pvParameters, const char * wifi_ssid, const char * wifi_pass, const char * hostname, int staticipopen,
               char * staticip, char * staticnetmask, char * staticopengw, char * dnsmain, char * dnsbackup, char * dnsfallback,
               char * mac_enc)
{

    GLOBAL_STATE = (BitDskGlobalState *) pvParameters;
    s_wifi_event_group = xEventGroupCreate();

    // 1. 初始化网络堆栈
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    // 初始化WiFi
    ESP_LOGI(TAG, "ESP_WIFI Init");
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));

    // 6. 配置协议（必须在设置模式后，启动前）
    // 强制仅使用2.4GHz协议
    ESP_ERROR_CHECK(esp_wifi_set_protocol(WIFI_IF_STA, WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G | WIFI_PROTOCOL_11N));

    // 初始化AP
    ESP_LOGI(TAG, "ESP_WIFI Access Point On");
    wifi_init_softap();

    // 初始化STA
    ESP_LOGI(TAG, "ESP_WIFI_MODE_STA");
    esp_netif_t * esp_netif_sta =
        wifi_init_sta(wifi_ssid, wifi_pass, GLOBAL_STATE->staticipopen, GLOBAL_STATE->staticip, GLOBAL_STATE->staticnetmask,
                      GLOBAL_STATE->staticopengw, dnsmain, dnsbackup, dnsfallback);
    memset(&config_ctx, 0, sizeof(config_ctx));
    config_ctx.netif_sta = esp_netif_sta;
    // 安全复制配置参数
    if (staticipopen == 1) {
        safe_strcpy(config_ctx.static_ip, staticip, sizeof(config_ctx.static_ip));
        safe_strcpy(config_ctx.static_netmask, staticnetmask, sizeof(config_ctx.static_netmask));
        safe_strcpy(config_ctx.static_gw, staticopengw, sizeof(config_ctx.static_gw));
    }

    // 6. 注册事件处理器时传递上下文
    esp_event_handler_instance_t instance_any_id;
    esp_event_handler_instance_t instance_got_ip;

    ESP_ERROR_CHECK(
        esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &event_handler, &config_ctx, &instance_any_id));

    ESP_ERROR_CHECK(
        esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &event_handler, &config_ctx, &instance_got_ip));

    // 启动WiFi
    ESP_ERROR_CHECK(esp_wifi_start());

    ESP_ERROR_CHECK(esp_wifi_set_inactive_time(WIFI_IF_STA, 600)); // 10分钟

    // 设置主机名
    if (hostname) {
        char safe_hostname[MAX_HOSTNAME_LEN];
        safe_strcpy(safe_hostname, hostname, sizeof(safe_hostname));
        esp_err_t err = esp_netif_set_hostname(esp_netif_sta, safe_hostname);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "esp_netif_set_hostname failed: %s", esp_err_to_name(err));
        } else {
            ESP_LOGI(TAG, "ESP_WIFI setting hostname to: %s", safe_hostname);
        }
    }

    // 生成MAC地址字符串用于验证密钥
    uint8_t mac[6];
    char * mac_enc_back = malloc(41);
    memset(mac_enc_back, 0, 41);

    esp_wifi_get_mac(ESP_IF_WIFI_STA, mac);
    snprintf(mac_enc_back, 40, "%02Xb%02Xit%02Xd%02Xs%02Xk%02Xks", mac[3], mac[2], mac[1], mac[4], mac[5], mac[4]);
    strcpy(mac_enc, mac_enc_back);

    free(mac_enc_back);
    mac_enc_back = NULL;

    ESP_LOGI(TAG, "WiFi initialization complete");
    return;
}
EventBits_t wifi_connect(void)
{
    EventBits_t bits = xEventGroupWaitBits(s_wifi_event_group, WIFI_CONNECTED_BIT | WIFI_FAIL_BIT, pdFALSE, pdFALSE, portMAX_DELAY);
    return bits;
}
