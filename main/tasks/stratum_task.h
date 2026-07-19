/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#ifndef STRATUM_TASK_H_
#define STRATUM_TASK_H_

#include <stdbool.h>
void stratum_task_c(void * pvParameters, char * line);
void BitDsk_socket_task(void * pvParameters);

bool is_wifi_connected();
void restart_wifi_(void * pvParameters);
#endif
