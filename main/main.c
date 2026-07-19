/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#include "main.h"
#include "esp_event.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "work_queue.h"
#include "job_task.h"
#include "background_processor.h"
#include "connect.h"
#include "create_jobs_task.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "driver/uart.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_pm.h"
#include "esp_rom_sys.h"
#include "esp_tls.h"
#include "esp_wifi.h"
#include "ets_log.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "global_state.h"
#include "http_server.h"
#include "https_request.h"
#include "nvs_config.h"
#include "price_task.h"
#include "resource_manager.h"
#include "serial.h"
#include "soc/rtc.h"
#include "stratum_task.h"
#include "system.h"
#include "watchdog.h"
#include <stdatomic.h>

// 启动时探测屏幕类型
lcd_type_t g_screen_model = LCD_TYPE_ST7789;
void detect_screen_at_startup(void)
{
#define PIN_MISO 12
#define PIN_MOSI 13
#define PIN_SCLK 14
#define PIN_CS 15
#define PIN_DC 2
#define PIN_RST 5

    gpio_set_direction(PIN_RST, GPIO_MODE_OUTPUT);
    gpio_set_level(PIN_RST, 0);
    esp_rom_delay_us(100000);
    gpio_set_level(PIN_RST, 1);
    esp_rom_delay_us(120000);

    // 2. 总线初始化
    spi_bus_config_t buscfg = {
        .miso_io_num = PIN_MISO,
        .mosi_io_num = PIN_MOSI,
        .sclk_io_num = PIN_SCLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
    };
    spi_bus_initialize(SPI2_HOST, &buscfg, 0);

    // 3. 设备初始化：使用 Mode 0, 1MHz
    spi_device_handle_t temp_h;
    spi_device_interface_config_t devcfg = {
        .clock_speed_hz = 500 * 1000,
        .mode = 0,
        .spics_io_num = PIN_CS,
        .queue_size = 1,
        .flags = SPI_DEVICE_HALFDUPLEX,
        .command_bits = 8,
    };
    spi_bus_add_device(SPI2_HOST, &devcfg, &temp_h);

    // 4. 关键：发送 0x11 (Exit Sleep)
    // 很多屏幕在睡眠状态下 MISO 是高阻态，读不到数据
    spi_transaction_t t_sleep = {.cmd = 0x11};
    gpio_set_direction(PIN_DC, GPIO_MODE_OUTPUT);
    gpio_set_level(PIN_DC, 0);
    spi_device_polling_transmit(temp_h, &t_sleep);
    esp_rom_delay_us(120000); // 等待屏幕唤醒

    // 5. 探测：发送 0x09 (Read Display Status)
    // 这个指令通常返回 4 字节，ILI9341 和 ST7789 的默认值有区别
    spi_transaction_t t_read = {
        .flags = SPI_TRANS_USE_RXDATA,
        .cmd = 0x09,
        .rxlength = 32,
    };
    spi_device_polling_transmit(temp_h, &t_read);

    uint8_t b0 = t_read.rx_data[0];
    uint8_t b1 = t_read.rx_data[1];

    // 增强型判定逻辑
    if (b0 == 0x00 || b0 == 0xFF) {
        // 连基本状态都读不到，可能是接线问题或屏幕没供电
        g_screen_model = LCD_TYPE_ST7789; // 默认给一个，或者报错
    } else if ((b0 & 0x80) && (b1 == 0x31)) {
        // 如果最高位是1，且第二字节符合 0x31 这个通用的状态特征
        g_screen_model = LCD_TYPE_ILI9341;
    } else if (!(b0 & 0x80) && (b1 == 0x31)) {
        // 如果最高位是0，且第二字节符合 0x31
        g_screen_model = LCD_TYPE_ST7789;
    } else {
        g_screen_model = LCD_TYPE_ST7789;
    }

    // 归还资源，避免干扰 Flash
    spi_bus_remove_device(temp_h);
    spi_bus_free(SPI2_HOST);

    // 保护 1.8V Flash
    gpio_reset_pin(PIN_MISO);
    gpio_set_direction(PIN_MISO, GPIO_MODE_INPUT);
}

// Flash 电压自检
#include "esp_log.h"
#include "soc/rtc_cntl_reg.h"
#include "soc/rtc_cntl_struct.h"
#include <stdio.h>

void check_flash_voltage_status()
{
    uint32_t reg_val = READ_PERI_REG(RTC_CNTL_SDIO_CONF_REG);

    bool is_33V = (reg_val & RTC_CNTL_SDIO_TIEH);

    bool is_forced = (reg_val & RTC_CNTL_SDIO_FORCE);

    printf("\n--- [Flash Voltage Self-check] ---\n");
    if (is_forced) {
        printf("Mode: [Forced] (IO12 ignored)\n");
    } else {
        printf("Mode: [Sampled] (IO12 pin level)\n");
    }

    if (is_33V) {
        printf("Voltage: 3.3V (OK)\n");
    } else {
        printf("Voltage: 1.8V/1.9V (undervolt risk)\n");
    }
    printf("Register: 0x%08X\n", (unsigned int) reg_val);
    printf("----------------------------------\n\n");
}

#define CONFIG_EXAMPLE_GPIO_DIAGNOSTIC 9
#define HASH_LEN 32 /* SHA-256 digest length */

esp_pm_config_t pm_config_d = {.max_freq_mhz = 240, .min_freq_mhz = 240, .light_sleep_enable = false};

static BitDskGlobalState GLOBAL_STATE = {.pool_auth_id = -1,
                                   .is_authorized = false,
                                   .is_need_send_work = false,
                                   .miyao = NULL,
                                   .extranonce1 = NULL,
                                   .extranonce2_size = 0,
                                   .abandon_work = false,
                                   .stratum_difficulty = 0.001,
                                   .ASIC_difficulty = 1.0,
                                   .version_mask = 0,
                                   .board_ip = NULL,
                                   .board_gw = NULL,
                                   .last_mining_notify_time = 0,
                                   .watchdogtime = 0,
                                   .last_submit_time = 0,
                                   .restart_wifi_and_socket = false,
                                   .receive_line_fail_num = 0,
                                   .screen_type = 0,
                                   .chongliancishu = 0,
                                   .is_firmware_update = false,
                                   .boardversion = NULL,
                                   .boardtemp = 0.0,
                                   .fanspeedrpm = 0,
                                   .fanspeedbfb = 0,
                                   .isdtfanspeed = false,
                                   .ASIC_TASK_Handle = NULL,
                                   .CREAT_JOB_Handle = NULL,
                                   .MainHW_task_handle = NULL,
                                   .is_ap_mode = false,
                                   .wifi_retry_count = 0,
                                   .wifi_last_error = 0,
                                   .wifi_connected = false,
                                   .get_new_need_brk_hw = false,
                                   .get_new_need_brk_s = false,
                                   .abandon_work_hw = false,
                                   .abandon_work_s = false};
DRAM_ATTR __attribute__((aligned(64), used)) bitdsk_miner_state_t g_bitdsk_miner_state = {
    // 初始化 current_slot_index 为 0
    .current_slot_index = ATOMIC_VAR_INIT(0),

    // 初始化6个插槽的 available 标志为 true
    .slots = {{.ready = ATOMIC_VAR_INIT(false), .available = ATOMIC_VAR_INIT(true)},
              {.ready = ATOMIC_VAR_INIT(false), .available = ATOMIC_VAR_INIT(true)},
              {.ready = ATOMIC_VAR_INIT(false), .available = ATOMIC_VAR_INIT(true)},
              {.ready = ATOMIC_VAR_INIT(false), .available = ATOMIC_VAR_INIT(true)},
              {.ready = ATOMIC_VAR_INIT(false), .available = ATOMIC_VAR_INIT(true)},
              {.ready = ATOMIC_VAR_INIT(false), .available = ATOMIC_VAR_INIT(true)}}};
static const char * TAG = "BitDsk_Main";
static uint8_t get_screen_type()
{
    char * caches_str = nvs_config_get_string(NVS_CONFIG_BOARD_VERSION, "E1");
    if (strcmp(caches_str, "S1") == 0) {
        free(caches_str);
        caches_str = NULL;
        return 1;
    }
    free(caches_str);
    caches_str = NULL;
    return 0;
}

static void print_sha256(const uint8_t * image_hash, const char * label)
{
    char hash_print[HASH_LEN * 2 + 1];
    hash_print[HASH_LEN * 2] = 0;
    for (int i = 0; i < HASH_LEN; ++i) {
        sprintf(&hash_print[i * 2], "%02x", image_hash[i]);
    }
    ESP_LOGI(TAG, "%s: %s", label, hash_print);
}
static bool diagnostic(void)
{
    gpio_config_t io_conf;
    io_conf.intr_type = GPIO_INTR_DISABLE;
    io_conf.mode = GPIO_MODE_INPUT;
    io_conf.pin_bit_mask = (1ULL << CONFIG_EXAMPLE_GPIO_DIAGNOSTIC);
    io_conf.pull_down_en = GPIO_PULLDOWN_DISABLE;
    io_conf.pull_up_en = GPIO_PULLUP_ENABLE;
    gpio_config(&io_conf);

    ESP_LOGI(TAG, "Diagnostics (5 sec)...");
    vTaskDelay(5000 / portTICK_PERIOD_MS);

    bool diagnostic_is_ok = gpio_get_level(CONFIG_EXAMPLE_GPIO_DIAGNOSTIC);

    gpio_reset_pin(CONFIG_EXAMPLE_GPIO_DIAGNOSTIC);
    return diagnostic_is_ok;
}
static void get_mac_encrpy(char * buf, int len, char * key)
{
    int i, j;
    char tableA[62] = {'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h', 'i', 'j', 'k', 'l', 'm', 'n', 'o', 'p', 'q', 'r', 's', 't', 'u',
                       'v', 'w', 'x', 'y', 'z', 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P',
                       'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9'};
    char tableB[62] = {'2', 'b', 'c', 'd', 'e', 'f', 'g', 'c', 'd', 'e', 'B', 'C', 'I', 'J', 'D', 'E', 'F', 'f', '0', '1', 'm',
                       'a', 'b', 'h', 'i', 'j', 'n', 'U', 'V', 'W', 'X', 'Y', 'Z', 's', 't', 'u', 'v', 'w', 'x', 'y', 'z', 'A',
                       'G', 'H', 'k', 'l', 'o', 'p', 'q', 'r', 'T', 'K', 'L', 'M', 'N', 'O', 'P', '3', 'a', 'Q', 'R', 'S'};
    int tablelen = 62;
    strcpy(key, buf);
    for (i = 0; i < len; i++) {
        for (j = 0; j < tablelen; j++) {

            if (buf[i] == tableA[j]) {
                key[i] = tableB[j];
                break;
            }
        }
    }
    int idx = len;
    key[idx] = 'b';
    key[idx++] = 'i';
    key[idx++] = 't';
    key[idx++] = 'd';
    key[idx++] = 's';
    key[idx++] = 'k';
    key[idx++] = '\0';
}

void check_nvs_info_default()
{

    nvs_handle handle;
    esp_err_t err;
    size_t size = 0;
    uint16_t out;
    bool is_change = false;

    err = nvs_open("main", NVS_READWRITE, &handle);
    if (err != ESP_OK) {
    }
    // NVS_CONFIG_MYCOINOPEN

    // str

    // boardversion
    err = nvs_get_str(handle, NVS_CONFIG_BOARD_VERSION, NULL, &size);
    if (err != ESP_OK) {
        nvs_set_str(handle, NVS_CONFIG_BOARD_VERSION, "E1");
        printf("Writting updates in bv ");
        is_change = true;
    }
    err = nvs_get_str(handle, NVS_CONFIG_HOSTNAME, NULL, &size);
    if (err != ESP_OK) {
        nvs_set_str(handle, NVS_CONFIG_HOSTNAME, "bitdsk");
        printf("Writting updates in ht ");
        is_change = true;
    }
    // wifissid
    err = nvs_get_str(handle, NVS_CONFIG_WIFI_SSID, NULL, &size);
    if (err != ESP_OK) {
        nvs_set_str(handle, NVS_CONFIG_WIFI_SSID, "YOUR_WIFI_SSID");
        printf("Writting updates in wd ");
        is_change = true;
    }
    // wifipass
    err = nvs_get_str(handle, NVS_CONFIG_WIFI_PASS, NULL, &size);
    if (err != ESP_OK) {
        nvs_set_str(handle, NVS_CONFIG_WIFI_PASS, "YOUR_WIFI_PASSWORD");
        printf("Writting updates in wpass ");
        is_change = true;
    }
    // stratumurl
    err = nvs_get_str(handle, NVS_CONFIG_STRATUM_URL, NULL, &size);
    if (err != ESP_OK) {
        nvs_set_str(handle, NVS_CONFIG_STRATUM_URL, "x");
        printf("Writting updates in sttumul ");
        is_change = true;
    }
    // stratumuser
    err = nvs_get_str(handle, NVS_CONFIG_STRATUM_USER, NULL, &size);
    if (err != ESP_OK) {
        nvs_set_str(handle, NVS_CONFIG_STRATUM_USER, "x");
        printf("Writting updates in struser ");
        is_change = true;
    }
    // stratumpass
    err = nvs_get_str(handle, NVS_CONFIG_STRATUM_PASS, NULL, &size);
    if (err != ESP_OK) {
        nvs_set_str(handle, NVS_CONFIG_STRATUM_PASS, "x");
        printf("Writting updates in spass ");
        is_change = true;
    }
    // staticip
    err = nvs_get_str(handle, NVS_CONFIG_STATIC_IP, NULL, &size);
    if (err != ESP_OK) {
        nvs_set_str(handle, NVS_CONFIG_STATIC_IP, "x");
        printf("Writting updates in sip ");
        is_change = true;
    }
    // staticnetmask
    err = nvs_get_str(handle, NVS_CONFIG_STATIC_NETMASK, NULL, &size);
    if (err != ESP_OK) {
        nvs_set_str(handle, NVS_CONFIG_STATIC_NETMASK, "x");
        printf("Writting updates in stask ");
        is_change = true;
    }
    // staticopengw
    err = nvs_get_str(handle, NVS_CONFIG_STATIC_GW, NULL, &size);
    if (err != ESP_OK) {
        nvs_set_str(handle, NVS_CONFIG_STATIC_GW, "x");
        printf("Writting updates in stngw ");
        is_change = true;
    }
    // dnsmain
    err = nvs_get_str(handle, NVS_CONFIG_DNS_MAIN, NULL, &size);
    if (err != ESP_OK) {
        nvs_set_str(handle, NVS_CONFIG_DNS_MAIN, "x");
        printf("Writting updates in dain ");
        is_change = true;
    }
    // dnsbackup
    err = nvs_get_str(handle, NVS_CONFIG_DNS_BACKUP, NULL, &size);
    if (err != ESP_OK) {
        nvs_set_str(handle, NVS_CONFIG_DNS_BACKUP, "x");
        printf("Writting updates in dnup ");
        is_change = true;
    }
    // dnsfallback
    err = nvs_get_str(handle, NVS_CONFIG_DNS_FALLBACK, NULL, &size);
    if (err != ESP_OK) {
        nvs_set_str(handle, NVS_CONFIG_DNS_FALLBACK, "x");
        printf("Writting updates in dnback ");
        is_change = true;
    }
    // mmiyaoo
    err = nvs_get_str(handle, NVS_CONFIG_MMIYAOO, NULL, &size);
    if (err != ESP_OK) {
        nvs_set_str(handle, NVS_CONFIG_MMIYAOO, "x");
        printf("Writting updates in maoo ");
        is_change = true;
    }
    // xinzhimiyao
    err = nvs_get_str(handle, NVS_CONFIG_XZ_MIYAO, NULL, &size);
    if (err != ESP_OK) {
        nvs_set_str(handle, NVS_CONFIG_XZ_MIYAO, "x");
        printf("Writting updates in xiao ");
        is_change = true;
    }
    // chengshi
    err = nvs_get_str(handle, NVS_CONFIG_CHENGSHI, NULL, &size);
    if (err != ESP_OK) {
        nvs_set_str(handle, NVS_CONFIG_CHENGSHI, "x");
        printf("Writting updates in chi ");
        is_change = true;
    }
    // shiqu
    err = nvs_get_str(handle, NVS_CONFIG_SHIQU, NULL, &size);
    if (err != ESP_OK) {
        nvs_set_str(handle, NVS_CONFIG_SHIQU, "CST-8");
        printf("Writting updates in suq ");
        is_change = true;
    }
    // ntpserver
    err = nvs_get_str(handle, NVS_CONFIG_NTP_SER, NULL, &size);
    if (err != ESP_OK) {
        nvs_set_str(handle, NVS_CONFIG_NTP_SER, "ntp1.aliyun.com");
        printf("Writting updates in ntver ");
        is_change = true;
    }

    // coinname1
    err = nvs_get_str(handle, NVS_CONFIG_COINNAME1, NULL, &size);
    if (err != ESP_OK) {
        nvs_set_str(handle, NVS_CONFIG_COINNAME1, "BTC");
        printf("Writting updates in coe1 ");
        is_change = true;
    }
    // coinname2
    err = nvs_get_str(handle, NVS_CONFIG_COINNAME2, NULL, &size);
    if (err != ESP_OK) {
        nvs_set_str(handle, NVS_CONFIG_COINNAME2, "ETH");
        printf("Writting updates in co2 ");
        is_change = true;
    }
    // coinname3
    err = nvs_get_str(handle, NVS_CONFIG_COINNAME3, NULL, &size);
    if (err != ESP_OK) {
        nvs_set_str(handle, NVS_CONFIG_COINNAME3, "BNB");
        printf("Writting updates in coine3 ");
        is_change = true;
    }
    // coinname4
    err = nvs_get_str(handle, NVS_CONFIG_COINNAME4, NULL, &size);
    if (err != ESP_OK) {
        nvs_set_str(handle, NVS_CONFIG_COINNAME4, "SOL");
        printf("Writting updates in cname4 ");
        is_change = true;
    }
    // coinname5
    err = nvs_get_str(handle, NVS_CONFIG_COINNAME5, NULL, &size);
    if (err != ESP_OK) {
        nvs_set_str(handle, NVS_CONFIG_COINNAME5, "XRP");
        printf("Writting updates in cme5 ");
        is_change = true;
    }

    // jingweidu
    err = nvs_get_str(handle, NVS_CONFIG_JINGWEIDU, NULL, &size);
    if (err != ESP_OK) {
        nvs_set_str(handle, NVS_CONFIG_JINGWEIDU, "24.16272349703579,120.67592638941353");
        printf("Writting updates in cme5 ");
        is_change = true;
    }

    // citycode
    err = nvs_get_str(handle, NVS_CONFIG_CITY_CODE, NULL, &size);
    if (err != ESP_OK) {
        nvs_set_str(handle, NVS_CONFIG_CITY_CODE, "x");
        printf("Writting updates in cityc ");
        is_change = true;
    }

    // NVS_COFIG_HARD_ID
    err = nvs_get_str(handle, NVS_COFIG_HARD_ID, NULL, &size);
    if (err != ESP_OK) {
        nvs_set_str(handle, NVS_COFIG_HARD_ID, "x");
        is_change = true;
    }
    // NVS_COFIG_HARD_KEY
    err = nvs_get_str(handle, NVS_COFIG_HARD_KEY, NULL, &size);
    if (err != ESP_OK) {
        nvs_set_str(handle, NVS_COFIG_HARD_KEY, "x");
        is_change = true;
    }
    //

    // u16
    // stratumport
    err = nvs_get_u16(handle, NVS_CONFIG_STRATUM_PORT, &out);
    if (err != ESP_OK) {
        nvs_set_u16(handle, NVS_CONFIG_STRATUM_PORT, 3333);
        printf("Writting updates in strart ");
        is_change = true;
    }
    // asicfrequency
    err = nvs_get_u16(handle, NVS_CONFIG_ASIC_FREQ, &out);
    if (err != ESP_OK) {
        nvs_set_u16(handle, NVS_CONFIG_ASIC_FREQ, 300);
        printf("Writting updates in arequency ");
        is_change = true;
    }
    err = nvs_get_u16(handle, NVS_CONFIG_INVERT_SCREEN, &out);
    if (err != ESP_OK) {
        nvs_set_u16(handle, NVS_CONFIG_INVERT_SCREEN, 0);
        printf("Writting updates in invreen ");
        is_change = true;
    }
    // startfreq
    err = nvs_get_u16(handle, NVS_CONFIG_ASIC_STARTFREQ, &out);
    if (err != ESP_OK) {
        nvs_set_u16(handle, NVS_CONFIG_ASIC_STARTFREQ, 200);
        printf("Writting updates in stareq ");
        is_change = true;
    }

    // staticipopen
    err = nvs_get_u16(handle, NVS_CONFIG_STATIC_IP_OPEN, &out);
    if (err != ESP_OK) {
        nvs_set_u16(handle, NVS_CONFIG_STATIC_IP_OPEN, 0);
        printf("Writting updates in stapen ");
        is_change = true;
    }
    // watchdogtime
    err = nvs_get_u16(handle, NVS_CONFIG_WATCHDOGTIME, &out);
    if (err != ESP_OK) {
        nvs_set_u16(handle, NVS_CONFIG_WATCHDOGTIME, 0);
        printf("Writting updates in wattime ");
        is_change = true;
    }
    // wendudanwei
    err = nvs_get_u16(handle, NVS_CONFIG_TEMUNIT, &out);
    if (err != ESP_OK) {
        nvs_set_u16(handle, NVS_CONFIG_TEMUNIT, 0);
        printf("Writting updates in wendwei ");
        is_change = true;
    }
    // fenping
    err = nvs_get_u16(handle, NVS_CONFIG_FENPING, &out);
    if (err != ESP_OK) {
        nvs_set_u16(handle, NVS_CONFIG_FENPING, 0);
        printf("Writting updates in feng ");
        is_change = true;
    }

    // mycoinopen
    err = nvs_get_u16(handle, NVS_CONFIG_MYCOINOPEN, &out);
    if (err != ESP_OK) {
        nvs_set_u16(handle, NVS_CONFIG_MYCOINOPEN, 0);
        printf("Writting updates in mycpen ");
        is_change = true;
    }

    err = nvs_get_u16(handle, NVS_CONFIG_TIANQI_JIEKOU, &out);
    if (err != ESP_OK) {
        nvs_set_u16(handle, NVS_CONFIG_TIANQI_JIEKOU, 0);
        printf("Writting updates in tijie ");
        is_change = true;
    }
    // flipscreen
    err = nvs_get_u16(handle, NVS_CONFIG_FLIP_SCREEN, &out);
    if (err != ESP_OK) {
        nvs_set_u16(handle, NVS_CONFIG_FLIP_SCREEN, 0);
        printf("Writting updates in scre ");
        is_change = true;
    }
    // screenld    0-100
    err = nvs_get_u16(handle, NVS_CONFIG_SCREENLD, &out);
    if (err != ESP_OK) {
        nvs_set_u16(handle, NVS_CONFIG_SCREENLD, 80);
        printf("Writting updates in screld ");
        is_change = true;
    }
    // userfanspeed
    err = nvs_get_u16(handle, NVS_CONFIG_DEFAULTFAN_SPEED, &out);
    if (err != ESP_OK) {
        nvs_set_u16(handle, NVS_CONFIG_DEFAULTFAN_SPEED, 100);
        printf("Writting updates in uspeed ");
        is_change = true;
    }
    // NVS_CONFIG_OPENDTFAN_SPEED
    err = nvs_get_u16(handle, NVS_CONFIG_OPENDTFAN_SPEED, &out);
    if (err != ESP_OK) {
        nvs_set_u16(handle, NVS_CONFIG_OPENDTFAN_SPEED, 0);
        printf("Writting updates in dtfspee ");
        is_change = true;
    }

    // save
    if (is_change == true) {
        printf("Committing updates in NVS ... ");
        err = nvs_commit(handle);
        printf((err != ESP_OK) ? "Failed!\n" : "Done\n");
    }
    nvs_close(handle);
}

// 初始化GPIO函数
void gpio_led_Init(void)
{}

// --- 辅助工具：将字节数组转换为十六进制字符串 ---
// out_buf 的长度必须至少是 len * 2 + 1
void bytes_to_hex_str(const uint8_t * in_data, size_t len, char * out_buf)
{
    for (size_t i = 0; i < len; i++) {
        // %02X 表示输出大写十六进制，比如 0A, F3
        sprintf(out_buf + (i * 2), "%02X", in_data[i]);
    }
    out_buf[len * 2] = '\0'; // 必须添加字符串结束符
}
void app_main(void)
{
    ESP_LOGI(TAG, "==========================================");
    ESP_LOGI(TAG, "  Bitdsk Miner S1 - Bitcoin ASIC Firmware FOR CYD");
    ESP_LOGI(TAG, "  Copyright (c) 2026 Bitdsk (MIT License)");
    ESP_LOGI(TAG, "  https://github.com/bitdsk");
    ESP_LOGI(TAG, "==========================================");

    detect_screen_at_startup();

    // 强制将寄存器状态掰到 3.3V 锁定模式
    // 这样做是为了覆盖掉由于 IO12 干扰导致的错误采样值
    asm volatile("movi a2, 0x3ff48074\n" 
                 "l32i a3, a2, 0\n"
                 "movi a4, 0xC0000000\n"
                 "or   a3, a3, a4\n"
                 "s32i a3, a2, 0\n"
                 "memw\n");

    ets_log_init();

    // BOOTLOADER_APP_ROLLBACK_ENABLE

    uint8_t sha_256[HASH_LEN] = {0};
    esp_partition_t partition;

    // get sha256 digest for the partition table
    partition.address = ESP_PARTITION_TABLE_OFFSET;
    partition.size = ESP_PARTITION_TABLE_MAX_LEN;
    partition.type = ESP_PARTITION_TYPE_DATA;
    esp_partition_get_sha256(&partition, sha_256);
    print_sha256(sha_256, "SHA-256 for the partition table: ");

    // get sha256 digest for bootloader
    partition.address = ESP_BOOTLOADER_OFFSET;
    partition.size = ESP_PARTITION_TABLE_OFFSET;
    partition.type = ESP_PARTITION_TYPE_APP;
    esp_partition_get_sha256(&partition, sha_256);
    print_sha256(sha_256, "SHA-256 for bootloader: ");

    // get sha256 digest for running partition
    esp_partition_get_sha256(esp_ota_get_running_partition(), sha_256);
    print_sha256(sha_256, "SHA-256 for current firmware: ");

    const esp_partition_t * running = esp_ota_get_running_partition();
    esp_ota_img_states_t ota_state;
    if (esp_ota_get_state_partition(running, &ota_state) == ESP_OK) {
        if (ota_state == ESP_OTA_IMG_PENDING_VERIFY) {
            // run diagnostic function ...
            bool diagnostic_is_ok = diagnostic();
            if (diagnostic_is_ok) {
                ESP_LOGI(TAG, "Diagnostics completed successfully! Continuing execution ...");
                esp_ota_mark_app_valid_cancel_rollback();
            } else {
                ESP_LOGE(TAG, "Diagnostics failed! Start rollback to the previous version ...");
                esp_ota_mark_app_invalid_rollback_and_reboot();
            }
        }
    }

    // nvs_flash_init
    ESP_ERROR_CHECK(nvs_flash_init());
    check_nvs_info_default();
    // global_info_init
    GLOBAL_STATE.board_ip = malloc(20);
    memset(GLOBAL_STATE.board_ip, 0, 20);
    GLOBAL_STATE.board_gw = malloc(20);
    memset(GLOBAL_STATE.board_gw, 0, 20);

    // staticip
    GLOBAL_STATE.staticipopen = nvs_config_get_u16(NVS_CONFIG_STATIC_IP_OPEN, 0);
    GLOBAL_STATE.staticip = nvs_config_get_string(NVS_CONFIG_STATIC_IP, "0.0.0.0");
    GLOBAL_STATE.staticnetmask = nvs_config_get_string(NVS_CONFIG_STATIC_NETMASK, "0.0.0.0");
    GLOBAL_STATE.staticopengw = nvs_config_get_string(NVS_CONFIG_STATIC_GW, "0.0.0.0");

    // my_pool_address
    GLOBAL_STATE.my_pool_address = nvs_config_get_string(NVS_CONFIG_STRATUM_URL, "0.0.0.0");

    // watchdogtime
    GLOBAL_STATE.watchdogtime = nvs_config_get_u16(NVS_CONFIG_WATCHDOGTIME, 0);
    if (GLOBAL_STATE.watchdogtime != 0 && GLOBAL_STATE.watchdogtime < 15) {
        GLOBAL_STATE.watchdogtime = 15;
    }

    // boardversion
    char * caches_strr = nvs_config_get_string(NVS_CONFIG_BOARD_VERSION, "E1");
    GLOBAL_STATE.boardversion = malloc(strlen(caches_strr) + 1);
    memset(GLOBAL_STATE.boardversion, 0, strlen(caches_strr) + 1);
    strncpy(GLOBAL_STATE.boardversion, caches_strr, strlen(caches_strr));
    if (caches_strr != NULL) {
        free(caches_strr);
        caches_strr = NULL;
    }
    ESP_LOGE(TAG, "boardversion:%s", GLOBAL_STATE.boardversion);
    /// tianqi
    char * ntpser = nvs_config_get_string(NVS_CONFIG_NTP_SER, "ntp1.aliyun.com");
    GLOBAL_STATE.Tianqi_MODULE.ntpserver = malloc(strlen(ntpser) + 1);
    memset(GLOBAL_STATE.Tianqi_MODULE.ntpserver, 0, strlen(ntpser) + 1);
    strncpy(GLOBAL_STATE.Tianqi_MODULE.ntpserver, ntpser, strlen(ntpser));
    free(ntpser);
    ntpser = NULL;

    // shiqu
    char * shiquu = nvs_config_get_string(NVS_CONFIG_SHIQU, "CST-8");
    GLOBAL_STATE.Tianqi_MODULE.shiqu = malloc(strlen(shiquu) + 1);
    memset(GLOBAL_STATE.Tianqi_MODULE.shiqu, 0, strlen(shiquu) + 1);
    strncpy(GLOBAL_STATE.Tianqi_MODULE.shiqu, shiquu, strlen(shiquu));
    free(shiquu);
    shiquu = NULL;

    // wifi
    char * wifi_ssid = nvs_config_get_string(NVS_CONFIG_WIFI_SSID, "YOUR_WIFI_SSID");
    GLOBAL_STATE.SYSTEM_MODULE.ssid = malloc(strlen(wifi_ssid) + 1);
    memset(GLOBAL_STATE.SYSTEM_MODULE.ssid, 0, strlen(wifi_ssid) + 1);
    strncpy(GLOBAL_STATE.SYSTEM_MODULE.ssid, wifi_ssid, strlen(wifi_ssid));
    char * wifi_pass = nvs_config_get_string(NVS_CONFIG_WIFI_PASS, "YOUR_WIFI_PASSWORD");

    // hostname
    char * hostname = nvs_config_get_string(NVS_CONFIG_HOSTNAME, "bitdsk");
    char * dnsmain = nvs_config_get_string(NVS_CONFIG_DNS_MAIN, "x");
    char * dnsbackup = nvs_config_get_string(NVS_CONFIG_DNS_BACKUP, "x");
    char * dnsfallback = nvs_config_get_string(NVS_CONFIG_DNS_FALLBACK, "x");

    // mac_enc
    char * mac_enc = malloc(41);
    memset(mac_enc, 0, 41);

    // screen_type
    GLOBAL_STATE.screen_type = get_screen_type();

    // fan
    // uint16_t caches_n = nvs_config_get_u16(NVS_CONFIG_OPENDTFAN_SPEED, 0);
    // if (caches_n == 0) {
    //     GLOBAL_STATE.isdtfanspeed = false;
    // } else {
    //     GLOBAL_STATE.isdtfanspeed = true;
    // }

    system_init(&GLOBAL_STATE);
    // init  lvgl
    if (GLOBAL_STATE.screen_type == 1) {
        system_lvgl_int(&GLOBAL_STATE);
        xTaskCreatePinnedToCore(BitDsk_lvgl_task, "BitDsk_LvglTask", 4096, (void *) &GLOBAL_STATE, 3, NULL, 0);
    }

    xTaskCreatePinnedToCore(BitDsk_system_task, "BitDsk_SystemTask", 4096, (void *) &GLOBAL_STATE, 2, NULL, 0);

    ESP_LOGI(TAG, "Bitdsk Running");

    // ===========================  WIFI 处理函数 ===========================///////////////

    GLOBAL_STATE.is_ap_mode = true;

    // 初始化wifi
    wifi_init((void *) &GLOBAL_STATE, wifi_ssid, wifi_pass, hostname, GLOBAL_STATE.staticipopen, GLOBAL_STATE.staticip,
              GLOBAL_STATE.staticnetmask, GLOBAL_STATE.staticopengw, dnsmain, dnsbackup, dnsfallback, mac_enc);
    ESP_LOGI(TAG, "wifi init OK");
    // 启动HTTP服务
    start_rest_server((void *) &GLOBAL_STATE);
    ESP_LOGI(TAG, "start server OK");
    // 重置WiFi状态
    GLOBAL_STATE.wifi_retry_count = 0;
    GLOBAL_STATE.wifi_last_error = 0;
    GLOBAL_STATE.wifi_connected = false;
    xEventGroupClearBits(s_wifi_event_group, WIFI_CONNECTED_BIT | WIFI_FAIL_BIT);
    // 开始连接
    esp_wifi_connect();
    // 主连接状态循环 - 无限重连机制
    while (1) {
        if (GLOBAL_STATE.wifi_connected) {
            ESP_LOGI(TAG, "Connected to SSID: %s", wifi_ssid);
            strncpy(GLOBAL_STATE.SYSTEM_MODULE.wifi_status, "Connected!", 20);
            // 连接成功 跳出循环
            break;
        } else {
            // 根据断开原因显示不同状态
            if (GLOBAL_STATE.wifi_last_error == WIFI_REASON_AUTH_FAIL || GLOBAL_STATE.wifi_last_error == WIFI_REASON_AUTH_EXPIRE) {
                ESP_LOGE(TAG, "Authentication failed - check password");
                strncpy(GLOBAL_STATE.SYSTEM_MODULE.wifi_status, "Wrong Password", 20);
            } else if (GLOBAL_STATE.wifi_last_error == WIFI_REASON_NO_AP_FOUND) {
                ESP_LOGE(TAG, "SSID not found");
                strncpy(GLOBAL_STATE.SYSTEM_MODULE.wifi_status, "SSID Not Found", 20);
            } else if (GLOBAL_STATE.wifi_last_error != 0) {
                char status_msg[30];
                snprintf(status_msg, sizeof(status_msg), "Error: %d", GLOBAL_STATE.wifi_last_error);
                strncpy(GLOBAL_STATE.SYSTEM_MODULE.wifi_status, status_msg, 20);
            } else {
                // 正在连接中
                if (GLOBAL_STATE.wifi_retry_count > 0) {
                    char status_msg[30];
                    snprintf(status_msg, sizeof(status_msg), "Connecting (%d)", GLOBAL_STATE.wifi_retry_count);
                    strncpy(GLOBAL_STATE.SYSTEM_MODULE.wifi_status, status_msg, 20);
                } else {
                    strncpy(GLOBAL_STATE.SYSTEM_MODULE.wifi_status, "Connecting", 20);
                }
            }

            // 等待重连尝试
            vTaskDelay(1000 / portTICK_PERIOD_MS);
        }
        vTaskDelay(1000 / portTICK_PERIOD_MS);
    }
    GLOBAL_STATE.is_ap_mode = false;
    vTaskDelay(2000 / portTICK_PERIOD_MS);

    if (wifi_ssid) {
        free(wifi_ssid);
        wifi_ssid = NULL;
    }
    if (wifi_pass) {
        free(wifi_pass);
        wifi_pass = NULL;
    }
    if (hostname) {
        free(hostname);
        hostname = NULL;
    }
    if (dnsmain) {
        free(dnsmain);
        dnsmain = NULL;
    }
    if (dnsbackup) {
        free(dnsbackup);
        dnsbackup = NULL;
    }
    if (dnsfallback) {
        free(dnsfallback);
        dnsfallback = NULL;
    }

    // set the startup_done flag
    GLOBAL_STATE.SYSTEM_MODULE.startup_done = true;

    // 判断gpio引脚进入循环等待

    // 关闭 softap
    wifi_softap_off();

    //// 判断密钥相关
    GLOBAL_STATE.miyao = nvs_config_get_string(NVS_CONFIG_MMIYAOO, "x");
    // write new miyao key
    if (strcmp(GLOBAL_STATE.miyao, "BitDskBitdskBitDskBitdskBitdsk") == 0) {
        char * key = malloc(47);
        memset(key, 0, 47);
        get_mac_encrpy(mac_enc, 40, key);
        nvs_config_set_string(NVS_CONFIG_MMIYAOO, key);
        if (key) {
            free(key);
            key = NULL;
        }
        GLOBAL_STATE.miyao = nvs_config_get_string(NVS_CONFIG_MMIYAOO, "x");
    }

    // get miyao panduan
    char * keyy = malloc(47);
    memset(keyy, 0, 47);

    get_mac_encrpy(mac_enc, 40, keyy);
    if (strcmp(GLOBAL_STATE.miyao, keyy) != 0) {
        if (keyy != NULL) {
            free(keyy);
            keyy = NULL;
        }
        if (mac_enc != NULL) {
            free(mac_enc);
            mac_enc = NULL;
        }
        //
        while (1) {
            ESP_LOGE(TAG, "ERRRROR");
            vTaskDelay(10000);
        }
    }

    if (keyy) {
        free(keyy);
        keyy = NULL;
    }

  
    // 队列初始化
    queue_init(&GLOBAL_STATE.stratum_queue);
    queue_init(&GLOBAL_STATE.ASIC_jobs_queue);
    queue_init(&GLOBAL_STATE.g_hash_queue);

    GLOBAL_STATE.need_send_work_xMutex = xSemaphoreCreateMutex();

    xTaskCreatePinnedToCore(BitDsk_watchdog_task, "BitDsk_Watchdog", 4096, (void *) &GLOBAL_STATE, 1, NULL, 0);
    xTaskCreatePinnedToCore(BitDsk_socket_task, "BitDsk_SocketTask", 6144, (void *) &GLOBAL_STATE, 4, NULL, 0);

    // 创建信号量并清空 12 个 Job 槽位
    res_manager_init();
    xTaskCreatePinnedToCore(BitDsk_create_jobs_task, "BitDsk_CreatJobs", 6144, (void *) &GLOBAL_STATE, 5, NULL, 0);

    vTaskDelay(100);

    xTaskCreatePinnedToCore(BitDsk_bg_processor_task, "BitDsk_BgProcessor", 4096, &GLOBAL_STATE, 5, NULL, 0);

    vTaskDelay(pdMS_TO_TICKS(100));

    // 修改此处需同步修改 stratum_task.c 中 restart_wifi_ 的重启逻辑
    xTaskCreatePinnedToCore(BitDsk_ASIC_task, "BitDsk_AsicTask", 8192, (void *) &GLOBAL_STATE, 7, &GLOBAL_STATE.MainHW_task_handle, 1);

    https_tianqi_init(&GLOBAL_STATE.Tianqi_MODULE);
    xTaskCreate(BitDsk_https_task, "BitDsk_HttpsTask", 8192, (void *) &GLOBAL_STATE, 3, NULL);
    BitDsk_clock_install((void *) &GLOBAL_STATE);

    xTaskCreatePinnedToCore(BitDsk_screen_switch_task, "BitDsk_ScrSch", 4096, (void *) &GLOBAL_STATE, 3, NULL, 0);

    if (mac_enc != NULL) {
        free(mac_enc);
        mac_enc = NULL;
    }

    // LED GPIO
    gpio_led_Init();

    // 等待系统时间同步
    time_t now = 0;
    struct tm timeinfo = {0};
    int retry = 0;
    const int retry_count = 15;
    while (timeinfo.tm_year < (2020 - 1900) && ++retry < retry_count) {
        ESP_LOGI(TAG, "Waiting for system time to be set... (%d/%d)", retry, retry_count);
        vTaskDelay(2000 / portTICK_PERIOD_MS);
        time(&now);
        localtime_r(&now, &timeinfo);
    }

    if (retry <= retry_count) {
        char strftime_buf[64];
        strftime(strftime_buf, sizeof(strftime_buf), "%c", &timeinfo);
        ESP_LOGI(TAG, "The current date/time is: %s", strftime_buf);
    } else {
        ESP_LOGE(TAG, "Time synchronization failed!");
    }

    int mycoinopen = nvs_config_get_u16(NVS_CONFIG_MYCOINOPEN, 0);
    if (mycoinopen == 1) {
        start_price_task(&GLOBAL_STATE);
    }
}

void BitDsk_set_wifi_status(wifi_status_t status, uint16_t retry_count)
{
    memset(GLOBAL_STATE.SYSTEM_MODULE.wifi_status, 0, 20);
    snprintf(GLOBAL_STATE.SYSTEM_MODULE.wifi_status, 20, "Retrying: %d", retry_count);
    return;
}
