/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#ifndef MYSHA256_H
#define MYSHA256_H

#include <stddef.h>
#include <stdint.h>

typedef struct
{
    uint32_t state[8];  // 当前哈希状态
    uint32_t count[2];  // 消息位数计数
    uint8_t buffer[64]; // 输入缓冲区
} custom_sha256_context_t;

// 基本函数
void custom_sha256_init(custom_sha256_context_t * ctx);
void custom_sha256_update(custom_sha256_context_t * ctx, const uint8_t * data, size_t len);
void custom_sha256_final(custom_sha256_context_t * ctx, uint8_t digest[32]);
void custom_sha256_transform(custom_sha256_context_t * ctx, const uint8_t data[64]);

// 中间状态函数 - 直接使用 uint32_t
void custom_midstate_sha256_copy(const uint8_t * data, uint32_t state_out[8]);
void custom_sha256_load_state_from_words(custom_sha256_context_t * ctx, const uint32_t state[8]);

// 优化的双重SHA256计算
void optimized_double_sha256_fast(const uint32_t * midstate, const uint8_t * second_block_prefix, uint32_t nonce,
                                  uint8_t * final_hash);

#endif
