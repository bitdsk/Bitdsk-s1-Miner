/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#ifndef CONNECT_H_
#define CONNECT_H_

#include "lwip/sys.h"
#include <arpa/inet.h>
#include <lwip/netdb.h>

#include "freertos/event_groups.h"

#include "esp_wifi_types.h"

#define WIFI_SSID CONFIG_ESP_WIFI_SSID
#define WIFI_PASS CONFIG_ESP_WIFI_PASSWORD

#define WIFI_MAXIMUM_RETRY CONFIG_ESP_MAXIMUM_RETRY

/* The event group allows multiple bits for each event, but we only care about two events:
 * - we are connected to the AP with an IP
 * - we failed to connect after the maximum amount of retries */

// 定义事件组
extern EventGroupHandle_t s_wifi_event_group;
#define WIFI_CONNECTED_BIT BIT0
#define WIFI_FAIL_BIT BIT1

typedef enum
{
    WIFI_CONNECTED,
    WIFI_DISCONNECTED,
    WIFI_CONNECTING,
    WIFI_DISCONNECTING,
    WIFI_CONNECT_FAILED,
    WIFI_RETRYING,
} wifi_status_t;

typedef struct
{
    char * ip;
    char * gw;

} wifi_info;

void toggle_wifi_softap(void);
void wifi_softap_off(void);
void wifi_init(void * pvParameters, const char * wifi_ssid, const char * wifi_pass, const char * hostname, int staticipopen,
               char * staticip, char * staticnetmask, char * staticopengw, char * dnsmain, char * dnsbackup, char * dnsfallback,
               char * mac_enc);
EventBits_t wifi_connect(void);
void generate_ssid(char * ssid);
#endif /* CONNECT_H_ */
