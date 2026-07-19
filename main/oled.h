/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#ifndef OLEDST7789_H
#define OLEDST7789_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include "driver/gpio.h"
#include "esp_err.h"
typedef struct
{
    int cmd;               /*<! The specific LCD command */
    const void * data;     /*<! Buffer that holds the command specific data */
    size_t data_bytes;     /*<! Size of `data` in memory, in bytes */
    unsigned int delay_ms; /*<! Delay in milliseconds after this command */
} st7789_lcd_init_cmd_t;

typedef struct
{
    const st7789_lcd_init_cmd_t * init_cmds; /*!< Pointer to initialization commands array. Set to NULL if using default commands.
                                              *   The array should be declared as `static const` and positioned outside the
                                              * function. Please refer to `vendor_specific_init_default` in source file.
                                              */
    uint16_t init_cmds_size;                 /*<! Number of commands in above array */
} st7789_vendor_config_t;

void st7789_driver_hw_init();
void st7789_lcd_backlight(bool enable);
void off_on_lcd(bool enable);

#endif
