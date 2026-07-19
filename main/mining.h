/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#ifndef MINING_H
#define MINING_H

#include <stdbool.h>
#include <stdint.h>
#include "stratum_api.h"
typedef struct __attribute__((aligned(16)))
{
    uint32_t version;
    uint32_t version_mask;
    uint32_t ntime;
    uint32_t ntime_swap32;
    uint32_t target_swp32; // aka difficulty, aka nbits
    uint32_t starting_nonce;
    uint32_t end_nonce;
    uint32_t midstate_data_ca_32_swapped[16];
    uint32_t merkle_root28_32;

    char jobid[28];
    // 支持最大 8 字节 extranonce2（16 个 Hex 字符）+ '\0'
    char extranonce2[17];
    // --- 补充字段 ---
    uint8_t _padding[3]; // 保持 bm_job 总大小为 144 字节
} bm_job;

// 保持与资源池布局一致（resource_manager.h 中按 144 字节做了偏移设计）
_Static_assert(sizeof(bm_job) == 144, "job size must stay 144 bytes");

double le256todouble_scheme2(const void * target);
double le256todouble_high_precision(const void * target);
double le256todouble_top_half(const void * target);
double le256todouble_final_limit(const void * target);
void free_bm_job(bm_job * job);
char * construct_coinbase_tx(const char * coinbase_1, const char * coinbase_2, const char * extranonce1, const char * extranonce2);
char * calculate_merkle_root_hash_static(const char * coinbase_tx, const uint8_t * merkle_branches, const int n_merkle_branches);
char * calculate_merkle_root_hash(const char * coinbase_tx, const uint8_t merkle_branches[][32], const int num_merkle_branches);

bm_job construct_bm_job(struct_mining_notify * mining_notification, const char * merkle_root, const uint32_t version_mask);

double test_nonce_value(const bm_job * job, const uint32_t nonce, const uint32_t rolled_version);
double calculate_difficulty_from_hash_correct(const uint8_t * hash_result);

double calculate_difficulty_by_zeros(const uint8_t * hash);
char * extranonce_2_generate(uint32_t num, uint32_t size);

uint32_t increment_bitmask(const uint32_t value, const uint32_t mask);

double le256todouble(const void * target);
double le256todouble_full_unroll(const void * target);
double be256todouble(const void * target);

bool has_sufficient_leading_zeros(const uint8_t * hash, int min_zeros);
void fast_double_sha256(const uint8_t * data, uint8_t * output);
double calculate_difficulty_from_hash_correct_x(const uint8_t * hash_result);
double le256todouble_optimized(const void * target);
double le256todouble_optimized_onlyp3(const void * target);
#endif // MINING_H
