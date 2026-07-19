/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#ifndef MAIN_NVS_CONFIG_H
#define MAIN_NVS_CONFIG_H
#include <stdint.h>

#define NVS_CONFIG_BOARD_VERSION "boardversion"
#define NVS_CONFIG_HOSTNAME "hostname"
#define NVS_CONFIG_WIFI_SSID "wifissid"
#define NVS_CONFIG_WIFI_PASS "wifipass"
#define NVS_CONFIG_STRATUM_URL "stratumurl"
#define NVS_CONFIG_STRATUM_PORT "stratumport"
#define NVS_CONFIG_STRATUM_USER "stratumuser"
#define NVS_CONFIG_STRATUM_PASS "stratumpass"

#define NVS_CONFIG_STATIC_IP_OPEN "staticipopen"
#define NVS_CONFIG_STATIC_IP "staticip"
#define NVS_CONFIG_STATIC_NETMASK "staticnetmask"
#define NVS_CONFIG_STATIC_GW "staticopengw"
#define NVS_CONFIG_DNS_MAIN "dnsmain"
#define NVS_CONFIG_DNS_BACKUP "dnsbackup"
#define NVS_CONFIG_DNS_FALLBACK "dnsfallback"
#define NVS_CONFIG_SWARM "swarmconfig"
#define NVS_CONFIG_WATCHDOGTIME "watchdogtime"
#define NVS_CONFIG_MMIYAOO "mmiyaoo"

#define NVS_CONFIG_FENPING "fenping"

#define NVS_CONFIG_SHIQU "shiqu"
#define NVS_CONFIG_NTP_SER "ntpserver"

#define NVS_CONFIG_MYCOINOPEN "mycoinopen"
#define NVS_CONFIG_COINNAME1 "coinname1"
#define NVS_CONFIG_COINNAME2 "coinname2"
#define NVS_CONFIG_COINNAME3 "coinname3"
#define NVS_CONFIG_COINNAME4 "coinname4"
#define NVS_CONFIG_COINNAME5 "coinname5"

#define NVS_CONFIG_TIANQI_JIEKOU "tianqijiekou"
#define NVS_CONFIG_XZ_MIYAO "xinzhimiyao"
#define NVS_CONFIG_CHENGSHI "chengshi"
#define NVS_CONFIG_TEMUNIT "wendudanwei"

#define NVS_CONFIG_JINGWEIDU "jingweidu"

#define NVS_CONFIG_CITY_CODE "citycode"

// 屏幕参数
#define NVS_CONFIG_INVERT_SCREEN "invertscreen"
#define NVS_CONFIG_FLIP_SCREEN "flipscreen"
#define NVS_CONFIG_SCREENLD "screenld" // 屏幕亮度  0-100

#define NVS_CONFIG_DEFAULTFAN_SPEED "defaulefanspeed"
#define NVS_CONFIG_OPENDTFAN_SPEED "opendtfanspeed"

// 高级参数
#define NVS_CONFIG_ASIC_STARTFREQ "startfreq"    // 起始频率
#define NVS_CONFIG_ASIC_FREQ "asicfrequency"     // 最终频率
#define NVS_CONFIG_ASIC_BUJFREQ "bujinfrequency" // 步进频率

//
#define NVS_CONFIG_ASIC_COREFF "asiccoreff"     // job采用old方式all-core  或者 all
#define NVS_CONFIG_ASIC_COREFSHJ "asiccorefshj" // job发送频率加快 默认0   或者  0.3

// 硬件  CD  -   key
#define NVS_COFIG_HARD_ID "hard_id"
#define NVS_COFIG_HARD_KEY "hard_key"

char * nvs_config_get_string(const char * key, const char * default_value);
void nvs_config_set_string(const char * key, const char * default_value);
uint16_t nvs_config_get_u16(const char * key, const uint16_t default_value);
void nvs_config_set_u16(const char * key, const uint16_t value);

int64_t nvs_config_get_i64(const char * key, const int64_t default_value);
void nvs_config_set_i64(const char * key, const int64_t value);

uint64_t nvs_config_get_u64(const char * key, const uint64_t default_value);
void nvs_config_set_u64(const char * key, const uint64_t value);
#endif // MAIN_NVS_CONFIG_H
