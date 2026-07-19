/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#ifndef SYSTEM_H_
#define SYSTEM_H_
#include "driver/gpio.h"
#include "global_state.h"
#include <stdbool.h>
#include <stdint.h>

void BitDsk_lvgl_task(void * parameters);
void BitDsk_system_task(void * parameters);
void BitDsk_screen_switch_task(void * pvParameters);

void system_init(BitDskGlobalState * GLOBAL_STATE);
void system_lvgl_int(BitDskGlobalState * GLOBAL_STATE);

void SYSTEM_notify_accepted_share(BitDskGlobalState * GLOBAL_STATE);
void SYSTEM_notify_rejected_share(BitDskGlobalState * GLOBAL_STATE);
void SYSTEM_notify_found_nonce(BitDskGlobalState * GLOBAL_STATE, double nonce_diff);
void SYSTEM_notify_found_nonce_old(BitDskGlobalState * GLOBAL_STATE, double pool_diff, double nonce_diff);
void SYSTEM_check_for_best_diff(BitDskGlobalState * GLOBAL_STATE, double pool_diff);

void SYSTEM_notify_new_ntime(BitDskGlobalState * GLOBAL_STATE, uint32_t ntime);
void SYSTEM_update_net_diff(BitDskGlobalState * GLOBAL_STATE, uint32_t nbits);
void STSTEM_lvgl_img_hidden();
void SYSTEM_load_and_refresh_chart(BitDskGlobalState * GLOBAL_STATE);
void system_update_hash_task(void * pvParameters);

void i2c_master_init(void);
esp_err_t i2c_master_delete(void);
#endif /* SYSTEM_H_ */
