/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#include "nvs_config.h"
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "cyd_backlight.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_err.h"
#include "esp_lcd_panel_commands.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "global_state.h"
#include "lvgl/lvgl.h"
#include "oled.h"

#define LCD_W_RES 320
#define LCD_H_RES 240

#define LCD_SPI_HOST SPI2_HOST

// 屏幕SPI引脚
#define GPIO_SCL GPIO_NUM_14    // SPI时钟
#define GPIO_SDA GPIO_NUM_13    // SPI MOSI
#define GPIO_MISO GPIO_NUM_12   // MISO引脚
#define GPIO_CS GPIO_NUM_15     // 屏幕片选
#define GPIO_DC GPIO_NUM_2      // D/C
#define GPIO_RES -1             // 无复位引脚（开发板RST为-1）  // 连接在ESP32的EN引脚
#define GPIO_BLK GPIO_NUM_21    // 背光
#define GPIO_LED_RED GPIO_NUM_4 // 控制后边的灯（红色）

#define SPI_FREQ (30 * 1000 * 1000)
#define LCD_CMD_BITS 8
#define LCD_PARAM_BITS 8
#define SPI_MODE 0

// 触摸部分引脚（XPT2046）
#define GPIO_TOUCH_IRQ GPIO_NUM_36  // 触摸中断
#define GPIO_TOUCH_CS GPIO_NUM_33   // 触摸片选
#define GPIO_TOUCH_MOSI GPIO_NUM_32 // 触摸SPI MOSI
#define GPIO_TOUCH_MISO GPIO_NUM_39 // 触摸SPI MISO
#define GPIO_TOUCH_CLK GPIO_NUM_25  // 触摸SPI时钟
// XPT2046 SPI 命令
#define CMD_READ_X 0xD0     // 1101 0000 (X轴读取, 12位, 差分)
#define CMD_READ_Y 0x90     // 1001 0000 (Y轴读取, 12位, 差分)
#define CMD_READ_Z1 0xB0    // 1011 0000 (Z1读取)
#define CMD_POWER_DOWN 0x80 // 1000 0000 (掉电模式)

#define XPT2046_MIN_X 400  // 原始X轴ADC最小值
#define XPT2046_MAX_X 3600 // 原始X轴ADC最大值
#define XPT2046_MIN_Y 400  // 原始Y轴ADC最小值
#define XPT2046_MAX_Y 3700 // 原始Y轴ADC最大值
#define CAL_BUF_SIZE 5     // 采样次数 (用于取平均值)
#define THRESHOLD_DIFF 50  // 触摸抖动阈值

// 全局句柄
spi_device_handle_t touch_spi_handle = NULL; // 触摸SPI设备句柄

#define LVGL_TICK_PERIOD_MS 2

esp_lcd_panel_io_handle_t io_handle = NULL;
esp_lcd_panel_handle_t panel_handle = NULL;

lv_disp_t * lvgl_disp = NULL;

static const char * TAG = "BitDsk_Oled";

// 函数声明
void led_red_power(bool enable);

// 触摸软件模拟spi3
/**
 * @brief 模拟 SPI 交换字节 (Bit-Banging)
 * 使用你已经定义的 GPIO_TOUCH_CLK, MOSI, MISO 引脚
 */
static uint8_t touch_soft_spi_xchg(uint8_t data)
{
    uint8_t rx_data = 0;
    for (int i = 0; i < 8; i++) {
        // MOSI 数据准备 (高位在前)
        gpio_set_level(GPIO_TOUCH_MOSI, (data << i) & 0x80);

        // 时钟上升沿读取 MISO
        gpio_set_level(GPIO_TOUCH_CLK, 1);
        esp_rom_delay_us(1); // 极短延时保证信号稳定

        if (gpio_get_level(GPIO_TOUCH_MISO)) {
            rx_data |= (0x80 >> i);
        }

        // 时钟下降沿
        gpio_set_level(GPIO_TOUCH_CLK, 0);
        esp_rom_delay_us(1);
    }
    return rx_data;
}

// ------------>------------>------------>////////////////       xpt2046 函数
/**
 * @brief 重写：通过 模拟SPI 读取 XPT2046 寄存器
 */
uint16_t xpt2046_read_register(uint8_t cmd)
{
    // 拉低片选开始通信
    gpio_set_level(GPIO_TOUCH_CS, 0);

    // 发送命令字节
    touch_soft_spi_xchg(cmd);

    // 读取 16 位原始数据
    uint8_t msb = touch_soft_spi_xchg(0x00);
    uint8_t lsb = touch_soft_spi_xchg(0x00);

    // 拉高片选结束通信
    gpio_set_level(GPIO_TOUCH_CS, 1);

    // 组合数据：XPT2046 返回的是 12 位有效位 (在 D15-D4)
    uint16_t raw_val = (msb << 8) | lsb;
    return raw_val >> 3;
}

/**
 * @brief 读取并平均 X/Y 坐标
 * @param cmd XPT2046 命令
 * @return 经过平均和去除噪声后的 ADC 值
 */
static uint16_t xpt2046_read_avg(uint8_t cmd)
{
    uint16_t raw_values[CAL_BUF_SIZE] = {0};
    uint32_t sum = 0;

    // 1. 连续采样 CAL_BUF_SIZE 次
    for (int i = 0; i < CAL_BUF_SIZE; i++) {
        raw_values[i] = xpt2046_read_register(cmd);
        // 短暂延时以稳定 ADC
        esp_rom_delay_us(10);
    }

    // 2. 排序 (简单冒泡排序)
    for (int i = 0; i < CAL_BUF_SIZE - 1; i++) {
        for (int j = 0; j < CAL_BUF_SIZE - 1 - i; j++) {
            if (raw_values[j] > raw_values[j + 1]) {
                uint16_t temp = raw_values[j];
                raw_values[j] = raw_values[j + 1];
                raw_values[j + 1] = temp;
            }
        }
    }

    // 3. 掐头去尾 (取中间 CAL_BUF_SIZE - 2 个值求平均)
    for (int i = 1; i < CAL_BUF_SIZE - 1; i++) {
        sum += raw_values[i];
    }

    // 4. 返回平均值
    return sum / (CAL_BUF_SIZE - 2);
}

/**
 * @brief 触摸驱动底层读取函数 (完整实现)
 * @param x 输出的校准后的 x 坐标 (0 - LCD_W_RES)
 * @param y 输出的校准后的 y 坐标 (0 - LCD_H_RES)
 * @return 是否正在触摸
 */
bool xpt2046_read_coords(uint16_t * x, uint16_t * y)
{
    // 1. 检查中断引脚。
    if (gpio_get_level(GPIO_TOUCH_IRQ) != 0) {
        return false; // 没有触摸
    }

    uint16_t raw_x = xpt2046_read_avg(CMD_READ_X);
    uint16_t raw_y = xpt2046_read_avg(CMD_READ_Y);

    // 3. 再次检查触摸状态
    if (gpio_get_level(GPIO_TOUCH_IRQ) != 0) {
        return false;
    }

    // 4. 原始值校准范围检查
    // 警告：这里的 MIN/MAX 值是假设的，请根据实际情况 重新校准
    if (raw_x < XPT2046_MIN_X || raw_x > XPT2046_MAX_X || raw_y < XPT2046_MIN_Y || raw_y > XPT2046_MAX_Y) {
        return false;
    }

    // 5. 线性映射 (将 ADC 值映射到屏幕像素)

    // 5a. Mapped Y (Raw Y -> Final X): Raw Y 对应屏幕宽度 320
    int32_t y_mapped_to_width = (int32_t) raw_y - XPT2046_MIN_Y;
    y_mapped_to_width = y_mapped_to_width * LCD_W_RES / (XPT2046_MAX_Y - XPT2046_MIN_Y);

    // 5b. Mapped X (Raw X -> Final Y): Raw X 对应屏幕高度 240
    int32_t x_mapped_to_height = (int32_t) raw_x - XPT2046_MIN_X;
    x_mapped_to_height = x_mapped_to_height * LCD_H_RES / (XPT2046_MAX_X - XPT2046_MIN_X);

    // -----------------------------------------------------------
    // 5c. 【修正】：强制轴交换以匹配显示驱动的 swap_xy(true)
    // -----------------------------------------------------------
    int32_t final_x, final_y;

    // 1. 轴交换：触摸 Y 映射到屏幕 X，触摸 X 映射到屏幕 Y
    final_x = y_mapped_to_width;  // 触摸Y值 映射到 屏幕X轴 (320)
    final_y = x_mapped_to_height; // 触摸X值 映射到 屏幕Y轴 (240)

    final_x = LCD_W_RES - final_x; // 如果 X 轴反了，启用
    final_y = LCD_H_RES - final_y; // 如果 Y 轴反了，启用

    // 6. 边界钳位 (确保坐标在屏幕范围内)
    *x = (uint16_t) LV_CLAMP(0, final_x, LCD_W_RES - 1);
    *y = (uint16_t) LV_CLAMP(0, final_y, LCD_H_RES - 1);

    // 7. 发送掉电命令
    xpt2046_read_register(CMD_POWER_DOWN);

    return true; // 成功读取触摸坐标
}

/**
 * @brief LVGL 输入设备读取回调函数
 */
static void lvgl_touch_read_cb(lv_indev_drv_t * drv, lv_indev_data_t * data)
{
    uint16_t x = 0;
    uint16_t y = 0;

    bool touched = xpt2046_read_coords(&x, &y);

    if (touched) {
        data->point.x = x;
        data->point.y = y;
        data->state = LV_INDEV_STATE_PRESSED;
    } else {
        data->state = LV_INDEV_STATE_RELEASED;
    }
}

// ------------>------------>------------>/////////////////////////////////////////////

// 专为 ILI9341 优化的初始化序列，解决红蓝颠倒和偏移问题
static const st7789_lcd_init_cmd_t ili9341_init_cmds[] = {
    {0xCF, (uint8_t[]){0x00, 0xC1, 0x30}, 3, 0},
    {0xED, (uint8_t[]){0x64, 0x03, 0x12, 0x81}, 4, 0},
    {0xE8, (uint8_t[]){0x85, 0x00, 0x78}, 3, 0},
    {0xCB, (uint8_t[]){0x39, 0x2C, 0x00, 0x34, 0x02}, 5, 0},
    {0xF7, (uint8_t[]){0x20}, 1, 0},
    {0xEA, (uint8_t[]){0x00, 0x00}, 2, 0},
    {0xC0, (uint8_t[]){0x23}, 1, 0}, // 功率控制
    {0xC1, (uint8_t[]){0x10}, 1, 0},
    {0xC5, (uint8_t[]){0x3e, 0x28}, 2, 0}, // VCOM
    {0xC7, (uint8_t[]){0x86}, 1, 0},
    {0x36, (uint8_t[]){0x48}, 1, 0},             // 内存访问控制: 强制 BGR 修正蓝红反转
    {0x3A, (uint8_t[]){0x55}, 1, 0},             // 16位格式
    {0xB1, (uint8_t[]){0x00, 0x18}, 2, 0},       // 帧率
    {0xB6, (uint8_t[]){0x08, 0x82, 0x27}, 3, 0}, // 显示功能
    {0x11, (uint8_t[]){0}, 0, 120},              // 唤醒
    {0x29, (uint8_t[]){0}, 0, 120},              // 开启显示
    {0, {0}, 0, 0xFF},
};

static const st7789_lcd_init_cmd_t lcd_init_cmds[] = {
    // 电源控制1
    {0xCF, (uint8_t[]){0x00, 0x83, 0X30}, 3, 0},

    // 电源控制2
    {0xED, (uint8_t[]){0x64, 0x03, 0X12, 0X81}, 4, 0},

    // 电源控制2（扩展）
    {0xC4, (uint8_t[]){0x85, 0x01, 0x79}, 3, 0},

    // 电源控制3
    {0xCB, (uint8_t[]){0x39, 0x2C, 0x00, 0x34, 0x02}, 5, 0},

    // 电源控制4
    {0xF7, (uint8_t[]){0x20}, 1, 0},

    // 电源控制5
    {0xEA, (uint8_t[]){0x00, 0x00}, 2, 0},

    // LCM控制
    {0xC0, (uint8_t[]){0x26}, 1, 0},

    // ID设置
    {0xC1, (uint8_t[]){0x11}, 1, 0},

    // VCOM偏移设置
    {0xC5, (uint8_t[]){0x35, 0x3E}, 2, 0},

    // CABC控制
    {0xC6, (uint8_t[]){0xBE}, 1, 0},

    // 颜色格式设置
    {0x3A, (uint8_t[]){0x55}, 1, 0}, // 16位RGB565

    // 反显开启
    {0x21, (uint8_t[]){0}, 0, 0},

    // RGB控制
    {0xB0, (uint8_t[]){0x00, 0x1B}, 2, 0},

    // 3G控制
    {0xF2, (uint8_t[]){0x08}, 1, 0},

    // 伽马设置
    {0x26, (uint8_t[]){0x01}, 1, 0},

    // 正极伽马校正
    {0xE0, (uint8_t[]){0xD0, 0x00, 0x02, 0x07, 0x0A, 0x28, 0x32, 0x44, 0x42, 0x06, 0x0E, 0x12, 0x14, 0x17}, 14, 0},

    // 负极伽马校正
    {0xE1, (uint8_t[]){0xD0, 0x00, 0x02, 0x07, 0x0A, 0x28, 0x31, 0x54, 0x47, 0x0E, 0x1C, 0x17, 0x1B, 0x1E}, 14, 0},

    // 列地址设置
    {0x2A, (uint8_t[]){0x00, 0x00, 0x00, 0xEF}, 4, 0}, // 0-239

    // 行地址设置
    {0x2B, (uint8_t[]){0x00, 0x00, 0x01, 0x3f}, 4, 0}, // 0-319

    // 内存写入
    {0x2C, (uint8_t[]){0}, 0, 0},

    // 门控制
    {0xB7, (uint8_t[]){0x07}, 1, 0},

    // 显示功能控制
    {0xB6, (uint8_t[]){0x0A, 0x82, 0x27, 0x00}, 4, 0},

    // 退出睡眠模式
    {0x11, (uint8_t[]){0}, 0, 120}, // 延迟120ms

    // 开启显示
    {0x29, (uint8_t[]){0}, 0, 120}, // 延迟120ms

    // 结束标记
    {0, {0}, 0, 0xFF},
};
#define SWAP_BYTES(x) ((x >> 8) | (x << 8))
static void lvgl_flush_cb(lv_disp_drv_t * drv, const lv_area_t * area, lv_color_t * color_map)
{

    esp_lcd_panel_handle_t panel_handle = (esp_lcd_panel_handle_t) drv->user_data;
    const int offsetx1 = area->x1;
    const int offsetx2 = area->x2;
    const int offsety1 = area->y1;
    const int offsety2 = area->y2;

    uint32_t size = (offsetx2 - offsetx1 + 1) * (offsety2 - offsety1 + 1);

    // ******** 关键修改点：手动字节交换 *********
    // 遍历整个颜色缓冲区，交换每个 16 位像素的字节
    for (uint32_t i = 0; i < size; i++) {
        color_map[i].full = SWAP_BYTES(color_map[i].full);
    }
    // *****************************************

    esp_lcd_panel_draw_bitmap(panel_handle, offsetx1, offsety1, offsetx2 + 1, offsety2 + 1, color_map);
}
static void increase_lvgl_tick(void * arg)
{
    lv_tick_inc(LVGL_TICK_PERIOD_MS);
}
static bool notify_flush_ready(esp_lcd_panel_io_handle_t panel_io, esp_lcd_panel_io_event_data_t * edata, void * user_ctx)
{
    lv_disp_drv_t * disp_driver = (lv_disp_drv_t *) user_ctx;
    lv_disp_flush_ready(disp_driver);
    return false;
}
// Initialialize the OLED Screen
void st7789_driver_hw_init()
{

    static lv_disp_draw_buf_t draw_buf;
    static lv_disp_drv_t disp_drv;

    vTaskDelay(pdMS_TO_TICKS(100)); // 给电源稳定时间

    // init 初始化SPI
    spi_bus_config_t buscfg = {
        .sclk_io_num = GPIO_SCL,           // 连接 LCD SCK（SCL） 信号的 IO 编号
        .mosi_io_num = GPIO_SDA,           // 连接 LCD MOSI（SDO、SDA） 信号的 IO 编号
        .miso_io_num = GPIO_MISO,          // 连接 LCD MISO（SDI） 信号的 IO 编号，如果不需要从 LCD 读取数据，可以设为 `-1`
        .quadwp_io_num = -1,               // Quad SPI LCD driver is not yet supported
        .quadhd_io_num = -1,               // Quad SPI LCD driver is not yet supported
        .flags = SPICOMMON_BUSFLAG_MASTER, // SPI主模式
        .max_transfer_sz = LCD_W_RES * LCD_H_RES * sizeof(uint16_t), // 表示 SPI 单次传输允许的最大字节数上限，通常设为全屏大小即可
    };
    ESP_ERROR_CHECK(spi_bus_initialize(LCD_SPI_HOST, &buscfg, SPI_DMA_CH_AUTO));

    esp_lcd_panel_io_spi_config_t io_config = {
        .dc_gpio_num = GPIO_DC,                    // 连接 LCD DC（RS） 信号的 IO 编号，可以设为 `-1` 表示不使用
        .cs_gpio_num = GPIO_CS,                    // 连接 LCD CS 信号的 IO 编号，可以设为 `-1` 表示不使用
        .pclk_hz = SPI_FREQ,                       // SPI 的时钟频率（Hz），ESP 最高支持 80M（SPI_MASTER_FREQ_80M）
                                                   // 需根据 LCD 驱动 IC 的数据手册确定其最大值
        .lcd_cmd_bits = LCD_CMD_BITS,              // 单位 LCD 命令的比特数，应为 8 的整数倍
        .lcd_param_bits = LCD_PARAM_BITS,          // 单位 LCD 参数的比特数，应为 8 的整数倍
        .spi_mode = SPI_MODE,                      // SPI 模式（0-3），需根据 LCD 驱动 IC 的数据手册以及硬件的配置确定（如 IM[3:0]）
        .trans_queue_depth = 10,                   // SPI 设备传输数据的队列深度，一般设为 10 即可
        .on_color_trans_done = notify_flush_ready, // 单次调用 `esp_lcd_panel_draw_bitmap()` 传输完成后的回调函数
        .user_ctx = &disp_drv,                     // 传给回调函数的用户参数

        .flags =
            {
                // 以下为 SPI 时序的相关参数，需根据 LCD 驱动 IC 的数据手册以及硬件的配置确定
                .sio_mode = 0,       // 通过一根数据线（MOSI）读写数据，0: Interface I 型，1: Interface II 型
                                     // 尝试不同的字节顺序
                .lsb_first = 0,      // MSB first (通常为0)
                .cs_high_active = 0, // CS低有效

            },
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(LCD_SPI_HOST, &io_config, &io_handle));

    vTaskDelay(pdMS_TO_TICKS(100));

    /* 创建 LCD 设备 */

    st7789_vendor_config_t vendor_config = {
        // 用于替换驱动组件中的初始化命令及参数
        .init_cmds = (g_screen_model == LCD_TYPE_ILI9341) ? ili9341_init_cmds : lcd_init_cmds,
        .init_cmds_size = (g_screen_model == LCD_TYPE_ILI9341) ? (sizeof(ili9341_init_cmds) / sizeof(st7789_lcd_init_cmd_t))
                                                               : (sizeof(lcd_init_cmds) / sizeof(st7789_lcd_init_cmd_t)),
    };
    esp_lcd_panel_dev_config_t panel_config = {
        .reset_gpio_num = GPIO_RES, // 连接 LCD 复位信号的 IO 编号，可以设为 `-1` 表示不使用
        /* --- 修改点 B: 修正红蓝颠倒 (RGB vs BGR) --- */
        .rgb_ele_order = (g_screen_model == LCD_TYPE_ILI9341) ? LCD_RGB_ELEMENT_ORDER_BGR
                                                              : LCD_RGB_ELEMENT_ORDER_RGB, // 像素色彩的元素顺序（RGB/BGR），
        .bits_per_pixel = 16,            // 色彩格式的位数（RGB565：16，RGB666：18），
                                         // 一般通过命令 `LCD_CMD_COLMOD（3Ah）` 控制
        .vendor_config = &vendor_config, // 用于替换驱动组件中的初始化命令及参数
    };
    // 注意：这里调用的依然是 esp_lcd_new_panel_st7789，因为它对 ILI9341 的基础协议是通用的
    ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(io_handle, &panel_config, &panel_handle));

    /* 初始化 LCD 设备 */
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel_handle));

    // 然后设置其他参数 反色（根据实际效果决定是否需要）
    // ILI9341 经常需要和 ST7789 相反的反色逻辑才能显示正常颜色
    bool invert_val = (g_screen_model == LCD_TYPE_ILI9341) ? false : false;
    ESP_ERROR_CHECK(esp_lcd_panel_invert_color(panel_handle, invert_val)); // 关闭反色

    // 修正方向
    ESP_ERROR_CHECK(esp_lcd_panel_swap_xy(panel_handle, true)); // 交换XY
    // NVS_CONFIG_FLIP_SCREEN 反显
    uint8_t bFlip = nvs_config_get_u16(NVS_CONFIG_FLIP_SCREEN, 0);
    if (g_screen_model == LCD_TYPE_ILI9341) {
        if (bFlip == 0) {
            ESP_ERROR_CHECK(esp_lcd_panel_mirror(panel_handle, true, true));
        } else {
            ESP_ERROR_CHECK(esp_lcd_panel_mirror(panel_handle, false, false));
        }
    } else {
        // ST7789 原有镜像逻辑
        if (bFlip == 0) {
            ESP_ERROR_CHECK(esp_lcd_panel_mirror(panel_handle, false, true));
        } else {
            ESP_ERROR_CHECK(esp_lcd_panel_mirror(panel_handle, true, false));
        }
    }

    // 设置偏移（根据屏幕实际布局调整）
    ESP_ERROR_CHECK(esp_lcd_panel_set_gap(panel_handle, 0, 0));

    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel_handle, true));

    vTaskDelay(pdMS_TO_TICKS(100)); // 确保显示稳定
                                    // 检测屏幕

    /* 初始化LVGL库 */
    lv_init();

    /* 必须从内部RAM分配显存，这样刷新速度快 */

    lv_color_t * p_disp_buf1 = malloc(LCD_H_RES * 20 * sizeof(lv_color_t));
    assert(p_disp_buf1);
    lv_color_t * p_disp_buf2 = malloc(LCD_H_RES * 20 * sizeof(lv_color_t));
    assert(p_disp_buf2);

    ESP_LOGI(TAG, "Try allocate two %u * %u display buffer, size:%u Byte", LCD_H_RES, 20, LCD_H_RES * 20 * sizeof(lv_color_t) * 2);

    /* 初始化显示缓存 */
    lv_disp_draw_buf_init(&draw_buf, p_disp_buf1, p_disp_buf2, LCD_H_RES * 20);

    /* 初始化显示驱动 */
    lv_disp_drv_init(&disp_drv);

    /*设置水平和垂直宽度*/
    disp_drv.hor_res = LCD_W_RES; // 水平宽度
    disp_drv.ver_res = LCD_H_RES; // 垂直宽度

    disp_drv.flush_cb = lvgl_flush_cb;
    /*设置显示缓存*/
    disp_drv.draw_buf = &draw_buf;
    disp_drv.user_data = panel_handle;

    /*注册显示驱动*/
    lv_disp_t * disp = lv_disp_drv_register(&disp_drv);

    ESP_LOGI(TAG, "Install LVGL tick timer");

    const esp_timer_create_args_t lvgl_tick_timer_args = {.callback = &increase_lvgl_tick, .name = "lvgl_tick"};
    esp_timer_handle_t lvgl_tick_timer = NULL;
    esp_timer_create(&lvgl_tick_timer_args, &lvgl_tick_timer);
    esp_timer_start_periodic(lvgl_tick_timer, LVGL_TICK_PERIOD_MS * 1000);

    gpio_config_t touch_io_cfg = {
        .pin_bit_mask = (1ULL << GPIO_TOUCH_CLK) | (1ULL << GPIO_TOUCH_MOSI) | (1ULL << GPIO_TOUCH_CS),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
    };
    gpio_config(&touch_io_cfg);

    gpio_config_t touch_input_cfg = {
        .pin_bit_mask = (1ULL << GPIO_TOUCH_MISO) | (1ULL << GPIO_TOUCH_IRQ),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE, // MISO 建议上拉
    };
    gpio_config(&touch_input_cfg);

    // 2. 设置初始电平
    gpio_set_level(GPIO_TOUCH_CS, 1);  // 默认不选通
    gpio_set_level(GPIO_TOUCH_CLK, 0); // 时钟默认低

    // 3. 注册 LVGL 输入设备 (只需改动 user_data)
    static lv_indev_drv_t indev_drv;
    lv_indev_drv_init(&indev_drv);
    indev_drv.type = LV_INDEV_TYPE_POINTER;
    indev_drv.read_cb = lvgl_touch_read_cb;
    indev_drv.user_data = NULL; // 模拟SPI不再需要硬件句柄

    lv_indev_drv_register(&indev_drv);

    ESP_LOGI(TAG, "LVGL Touch Driver (XPT2046 via Soft-SPI) registered.");

    // 1. 初始化背光
    cyd_backlight_init();

    // 2. 设置亮度为 60%
    uint8_t myscreenld = nvs_config_get_u16(NVS_CONFIG_SCREENLD, 80);
    cyd_backlight_set(myscreenld);

    // 关闭 红灯
    gpio_config_t vcc_config = {
        .pin_bit_mask = (1ULL << GPIO_LED_RED),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&vcc_config);
    led_red_power(true);
}

void off_on_lcd(bool enable)
{
    if (enable) {
        ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel_handle, true));
    } else {
        ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel_handle, false));
    }
}

// 添加屏幕电源控制函数
void led_red_power(bool enable)
{

    if (enable) {
        gpio_set_level(GPIO_LED_RED, 1); // 关闭红色
        vTaskDelay(pdMS_TO_TICKS(10));   // 短暂延时确保电源稳定
    } else {
        gpio_set_level(GPIO_LED_RED, 0); // 打开红色
    }
}

void st7789_lcd_backlight(bool enable)
{
    if (enable) {
        gpio_set_level(GPIO_BLK, 1);
    } else {
        gpio_set_level(GPIO_BLK, 0);
    }
}
