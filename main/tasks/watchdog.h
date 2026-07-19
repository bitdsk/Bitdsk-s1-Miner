/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#ifndef WATCHDOG_TASK_H_
#define WATCHDOG_TASK_H_
#include "global_state.h"

void BitDsk_watchdog_task(void * pvParameters);
void init_adjuster(void * pvParameters);
void update_interval(void * pvParameters);
void on_nonce_received(void * pvParameters, uint32_t nonces);
#endif
