/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#ifndef ETS_LOG_H
#define ETS_LOG_H

#include <stdbool.h>
#include <stdint.h>

// 缓冲区大小，设为 2 的幂次方（如 1024, 2048），方便快速求余
#define LOG_BUF_SIZE 2048

void ets_log_init(void);
// 模仿 printf 的用法，但在内部它是异步的
void ets_log_queue(const char * fmt, ...);

#endif
