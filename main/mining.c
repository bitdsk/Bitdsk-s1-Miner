/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#include "mining.h"
#include "esp_log.h"
#include "global_function.h"
#include "hal/misc.h"
#include "mbedtls/sha256.h"
#include "mysha256.h"
#include "utils.h"
#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
void free_bm_job(bm_job * job)
{
    if (job != NULL) {
        free(job);
        job = NULL;
    }
}
static inline uint32_t read_big_endian_uint32(const uint8_t * data)
{
    return (data[0] << 24) | (data[1] << 16) | (data[2] << 8) | data[3];
}

uint32_t increment_bitmask(const uint32_t value, const uint32_t mask)
{
    // if mask is zero, just return the original value
    if (mask == 0)
        return value;

    uint32_t carry = (value & mask) + (mask & -mask);      // increment the least significant bit of the mask
    uint32_t overflow = carry & ~mask;                     // find overflowed bits that are not in the mask
    uint32_t new_value = (value & ~mask) | (carry & mask); // set bits according to the mask

    // Handle carry propagation
    if (overflow > 0) {
        uint32_t carry_mask = (overflow << 1);                // shift left to get the mask where carry should be propagated
        new_value = increment_bitmask(new_value, carry_mask); // recursively handle carry propagation
    }

    return new_value;
}

char * construct_coinbase_tx(const char * coinbase_1, const char * coinbase_2, const char * extranonce1, const char * extranonce2)
{
    // 计算各部分长度
    size_t len1 = strlen(coinbase_1);
    size_t len2 = strlen(extranonce1);
    size_t len3 = strlen(extranonce2);
    size_t len4 = strlen(coinbase_2);

    // 计算总长度（包含 null 终止符）
    size_t total_len = len1 + len2 + len3 + len4 + 1;

    // 分配内存并检查是否成功
    char * coinbase_tx = malloc(total_len);
    if (!coinbase_tx)
        return NULL;

    // 使用指针逐段拷贝数据
    char * p = coinbase_tx;
    memcpy(p, coinbase_1, len1); // 拷贝第一部分
    p += len1;
    memcpy(p, extranonce1, len2); // 拷贝第二部分
    p += len2;
    memcpy(p, extranonce2, len3); // 拷贝第三部分
    p += len3;
    memcpy(p, coinbase_2, len4); // 拷贝第四部分
    p += len4;
    *p = '\0'; // 添加终止符

    return coinbase_tx;
}

// 在 mining.c 顶部定义静态缓冲区，确保它们在 DRAM 中
static DRAM_ATTR uint8_t s_merkle_buf[64];
static DRAM_ATTR char s_merkle_hex_res[65];

// 1. 彻底去掉 malloc 的双重哈希
void double_sha256_bin_inplace(const uint8_t * data, size_t len, uint8_t * out)
{
    uint8_t hash1[32];
    custom_sha256_context_t ctx;

    custom_sha256_init(&ctx);
    custom_sha256_update(&ctx, data, len);
    custom_sha256_final(&ctx, hash1);

    custom_sha256_init(&ctx);
    custom_sha256_update(&ctx, hash1, 32);
    custom_sha256_final(&ctx, out);
}

// 静态 Merkle 计算
char * calculate_merkle_root_hash_static(const char * coinbase_tx, const uint8_t * merkle_branches, const int n_merkle_branches)
{
    if (!coinbase_tx)
        return NULL;

    size_t coinbase_tx_bin_len = strlen(coinbase_tx) / 2;
    uint8_t coinbase_bin[1024];
    if (coinbase_tx_bin_len > 1024)
        return NULL;

    hex2bin(coinbase_tx, coinbase_bin, coinbase_tx_bin_len);

    uint8_t current_root[32];
    double_sha256_bin_inplace(coinbase_bin, coinbase_tx_bin_len, current_root);

    for (int i = 0; i < n_merkle_branches; i++) {
        memcpy(s_merkle_buf, current_root, 32);
        memcpy(s_merkle_buf + 32, merkle_branches + (i * 32), 32);
        double_sha256_bin_inplace(s_merkle_buf, 64, current_root);
    }

    // 物理强制覆盖，确保结果新鲜
    memset(s_merkle_hex_res, 0, 65);
    bin2hex(current_root, 32, s_merkle_hex_res, 65);
    return s_merkle_hex_res;
}
char * calculate_merkle_root_hash(const char * coinbase_tx, const uint8_t merkle_branches[][32], const int num_merkle_branches)
{

    size_t coinbase_tx_bin_len = strlen(coinbase_tx) / 2;
    uint8_t * coinbase_tx_bin = malloc(coinbase_tx_bin_len);
    hex2bin(coinbase_tx, coinbase_tx_bin, coinbase_tx_bin_len);

    uint8_t * new_root = double_sha256_bin(coinbase_tx_bin, coinbase_tx_bin_len);
    if (coinbase_tx_bin) {
        free(coinbase_tx_bin);
    }

    uint8_t both_merkles[65];
    memcpy(both_merkles, new_root, 32);
    if (new_root) {
        free(new_root);
    }

    for (int i = 0; i < num_merkle_branches; i++) {
        memcpy(both_merkles + 32, merkle_branches[i], 32);
        uint8_t * new_root = double_sha256_bin(both_merkles, 64);
        memcpy(both_merkles, new_root, 32);
        if (new_root) {
            free(new_root);
        }
    }

    char * merkle_root_hash = malloc(65);
    memset(merkle_root_hash, 0, 65);
    bin2hex(both_merkles, 32, merkle_root_hash, 65);
    return merkle_root_hash;
}
// take a struct_mining_notify struct with ascii hex strings and convert it to a bm_job struct
bm_job construct_bm_job(struct_mining_notify * mining_notification, const char * merkle_root, const uint32_t version_mask)
{
    bm_job new_job = {0}; // 初始化结构体

    // 直接拷贝版本号、目标值、时间戳等基础字段
    new_job.version = mining_notification->version;
    new_job.starting_nonce = 0;

    new_job.end_nonce = 0x00026000;

    new_job.target_swp32 = HAL_SWAP32(mining_notification->target);
    new_job.ntime = mining_notification->ntime;
    new_job.ntime_swap32 = HAL_SWAP32(new_job.ntime);

    uint8_t merkle_root_l[32];
    hex2bin(merkle_root, merkle_root_l, 32); // 十六进制转二进制

    // 前一个区块哈希处理
    uint8_t prev_block_hash_l[32];
    swap_endian_words(mining_notification->prev_block_hash, prev_block_hash_l, 32);

    new_job.midstate_data_ca_32_swapped[0] = HAL_SWAP32(mining_notification->version);
    new_job.midstate_data_ca_32_swapped[1] = read_big_endian_uint32(prev_block_hash_l);
    new_job.midstate_data_ca_32_swapped[2] = read_big_endian_uint32(prev_block_hash_l + 4);
    new_job.midstate_data_ca_32_swapped[3] = read_big_endian_uint32(prev_block_hash_l + 8);
    new_job.midstate_data_ca_32_swapped[4] = read_big_endian_uint32(prev_block_hash_l + 12);
    new_job.midstate_data_ca_32_swapped[5] = read_big_endian_uint32(prev_block_hash_l + 16);
    new_job.midstate_data_ca_32_swapped[6] = read_big_endian_uint32(prev_block_hash_l + 20);
    new_job.midstate_data_ca_32_swapped[7] = read_big_endian_uint32(prev_block_hash_l + 24);
    new_job.midstate_data_ca_32_swapped[8] = read_big_endian_uint32(prev_block_hash_l + 28);
    new_job.midstate_data_ca_32_swapped[9] = read_big_endian_uint32(merkle_root_l);
    new_job.midstate_data_ca_32_swapped[10] = read_big_endian_uint32(merkle_root_l + 4);
    new_job.midstate_data_ca_32_swapped[11] = read_big_endian_uint32(merkle_root_l + 8);
    new_job.midstate_data_ca_32_swapped[12] = read_big_endian_uint32(merkle_root_l + 12);
    new_job.midstate_data_ca_32_swapped[13] = read_big_endian_uint32(merkle_root_l + 16);
    new_job.midstate_data_ca_32_swapped[14] = read_big_endian_uint32(merkle_root_l + 20);
    new_job.midstate_data_ca_32_swapped[15] = read_big_endian_uint32(merkle_root_l + 24);

    new_job.merkle_root28_32 = read_big_endian_uint32(merkle_root_l + 28);

    // 暂时不用 注释

    return new_job;
}

char * extranonce_2_generate(uint32_t num, uint32_t size)
{
    // 仅支持 1~8 字节，非法值回退到 4 字节
    if (size == 0 || size > 8) {
        size = 4;
    }

    const size_t hex_len = (size_t) size * 2U;

    // size 字节 => size*2 个十六进制字符 + '\0'
    char * str = malloc(hex_len + 1U);
    if (!str)
        return NULL;

    // 左侧默认补 0（右对齐）
    memset(str, '0', hex_len);
    str[hex_len] = '\0';

    // 当前计数器仍是 32bit，因此固定生成 8 个 hex 字符
    char buf[9];
    snprintf(buf, sizeof(buf), "%08" PRIx32, num);

    if (hex_len >= 8U) {
        memcpy(str + (hex_len - 8U), buf, 8U);
    } else {
        // 极小 size（<4 字节）时，截取低位部分
        memcpy(str, buf + (8U - hex_len), hex_len);
    }

    return str;
}

/* truediffone == 0x00000000FFFF0000000000000000000000000000000000000000000000000000
 */

static const double truediffone = 26959535291011309493156476344723991336010898738574164086137773096960.0;
static const double bits192 = 6277101735386680763835789423207666416102355444464034512896.0;
static const double bits128 = 340282366920938463463374607431768211456.0;
static const double bits64 = 18446744073709551616.0;

// 舍弃最低位的 p0，保留 p1, p2, p3
double le256todouble_high_precision(const void * target)
{
    const uint64_t * p = (const uint64_t *) target;

    // 连续读取 3 个 64 位，剩下的 p[0] 完全不碰，省去一次总线周期
    uint64_t v3 = p[3];
    uint64_t v2 = p[2];
    uint64_t v1 = p[1];

    return (double) v3 * bits192 + (double) v2 * bits128 + (double) v1 * bits64;
}
// 只要高位 p2 和 p3
double le256todouble_top_half(const void * target)
{
    // 强制转换为 64 位指针，利用 32 字节对齐优势
    const uint64_t * p = (const uint64_t *) target;

    // 只读取 p[2] 和 p[3]，这是哈希值中权重最高的部分
    // 内存访问仅 2 次 64 位加载，指令极其简单
    uint64_t high_64 = p[3];
    uint64_t low_64 = p[2];

    // 后续完全是 CPU 内部的寄存器计算
    return (double) high_64 * bits192 + (double) low_64 * bits128;
}

double le256todouble_final_limit(const void * target)
{
    // 强制转换为 64 位指针，利用 32 字节对齐优势
    const uint64_t * p = (const uint64_t *) target;

    // 只有 4 次读取动作，剩下的全是寄存器内的浮点运算
    // 这是避开 SRAM 总线“锁”干扰的最快路径
    return (double) p[3] * bits192 + (double) p[2] * bits128 + (double) p[1] * bits64 + (double) p[0];
}
/* 优化后的转换函数 */
double le256todouble_full_unroll(const void * target)
{
    const uint8_t * d = (const uint8_t *) target;

    // 完全展开所有操作
    uint64_t p0 = (uint64_t) d[0] | ((uint64_t) d[1] << 8) | ((uint64_t) d[2] << 16) | ((uint64_t) d[3] << 24) |
                  ((uint64_t) d[4] << 32) | ((uint64_t) d[5] << 40) | ((uint64_t) d[6] << 48) | ((uint64_t) d[7] << 56);

    uint64_t p1 = (uint64_t) d[8] | ((uint64_t) d[9] << 8) | ((uint64_t) d[10] << 16) | ((uint64_t) d[11] << 24) |
                  ((uint64_t) d[12] << 32) | ((uint64_t) d[13] << 40) | ((uint64_t) d[14] << 48) | ((uint64_t) d[15] << 56);

    uint64_t p2 = (uint64_t) d[16] | ((uint64_t) d[17] << 8) | ((uint64_t) d[18] << 16) | ((uint64_t) d[19] << 24) |
                  ((uint64_t) d[20] << 32) | ((uint64_t) d[21] << 40) | ((uint64_t) d[22] << 48) | ((uint64_t) d[23] << 56);

    uint64_t p3 = (uint64_t) d[24] | ((uint64_t) d[25] << 8) | ((uint64_t) d[26] << 16) | ((uint64_t) d[27] << 24) |
                  ((uint64_t) d[28] << 32) | ((uint64_t) d[29] << 40) | ((uint64_t) d[30] << 48) | ((uint64_t) d[31] << 56);

    return p3 * bits192 + p2 * bits128 + p1 * bits64 + p0;
}

#include <math.h>

double le256todouble_scheme2(const void * target)
{
    const uint8_t * d = (const uint8_t *) target;

    // 将256位分为4个64位块
    uint64_t p0 = (uint64_t) d[0] | ((uint64_t) d[1] << 8) | ((uint64_t) d[2] << 16) | ((uint64_t) d[3] << 24) |
                  ((uint64_t) d[4] << 32) | ((uint64_t) d[5] << 40) | ((uint64_t) d[6] << 48) | ((uint64_t) d[7] << 56);

    uint64_t p1 = (uint64_t) d[8] | ((uint64_t) d[9] << 8) | ((uint64_t) d[10] << 16) | ((uint64_t) d[11] << 24) |
                  ((uint64_t) d[12] << 32) | ((uint64_t) d[13] << 40) | ((uint64_t) d[14] << 48) | ((uint64_t) d[15] << 56);

    uint64_t p2 = (uint64_t) d[16] | ((uint64_t) d[17] << 8) | ((uint64_t) d[18] << 16) | ((uint64_t) d[19] << 24) |
                  ((uint64_t) d[20] << 32) | ((uint64_t) d[21] << 40) | ((uint64_t) d[22] << 48) | ((uint64_t) d[23] << 56);

    uint64_t p3 = (uint64_t) d[24] | ((uint64_t) d[25] << 8) | ((uint64_t) d[26] << 16) | ((uint64_t) d[27] << 24) |
                  ((uint64_t) d[28] << 32) | ((uint64_t) d[29] << 40) | ((uint64_t) d[30] << 48) | ((uint64_t) d[31] << 56);

    double result = 0.0;

    // 使用加法而不是乘法来避免中间精度损失
    result += (double) p0;             // 乘以2^0
    result += ldexp((double) p1, 64);  // 乘以2^64
    result += ldexp((double) p2, 128); // 乘以2^128
    result += ldexp((double) p3, 192); // 乘以2^192

    return result;
}

double le256todouble_optimized(const void * target)
{
    const uint8_t * d = (const uint8_t *) target;

    // 提取 p2: 对应 d[16] 到 d[23] (Little Endian)
    uint64_t p2 = (uint64_t) d[16] | ((uint64_t) d[17] << 8) | ((uint64_t) d[18] << 16) | ((uint64_t) d[19] << 24) |
                  ((uint64_t) d[20] << 32) | ((uint64_t) d[21] << 40) | ((uint64_t) d[22] << 48) | ((uint64_t) d[23] << 56);

    // 提取 p3: 对应 d[24] 到 d[31] (最高 64 位)
    uint64_t p3 = (uint64_t) d[24] | ((uint64_t) d[25] << 8) | ((uint64_t) d[26] << 16) | ((uint64_t) d[27] << 24) |
                  ((uint64_t) d[28] << 32) | ((uint64_t) d[29] << 40) | ((uint64_t) d[30] << 48) | ((uint64_t) d[31] << 56);

    // 核心修正：
    // 舍弃 p1 和 p0。在目前的难度下，它们的贡献对浮点精度来说是噪音。
    // 仅保留 p3 和 p2，最大限度地保留最高 128 位的信息。
    return (double) p3 * bits192 + (double) p2 * bits128;
}
double le256todouble_optimized_onlyp3(const void * target)
{
    const uint8_t * d = (const uint8_t *) target;

    // 提取 p3: 对应 d[24] 到 d[31] (最高 64 位)
    uint64_t p3 = (uint64_t) d[24] | ((uint64_t) d[25] << 8) | ((uint64_t) d[26] << 16) | ((uint64_t) d[27] << 24) |
                  ((uint64_t) d[28] << 32) | ((uint64_t) d[29] << 40) | ((uint64_t) d[30] << 48) | ((uint64_t) d[31] << 56);

    // 核心：只保留 p3，消除 p2 的貢獻。
    return (double) p3 * bits192;
}
double le256todouble(const void * target)
{
    const uint8_t * d = (const uint8_t *) target;
    return *(const uint64_t *) (d + 24) * bits192 + *(const uint64_t *) (d + 16) * bits128 + *(const uint64_t *) (d + 8) * bits64 +
           *(const uint64_t *) (d);
}
double be256todouble(const void * target)
{
    const uint8_t * d = (const uint8_t *) target;
    return *(const uint64_t *) (d) *bits192 + *(const uint64_t *) (d + 8) * bits128 + *(const uint64_t *) (d + 16) * bits64 +
           *(const uint64_t *) (d + 24);
}

// 快速检查前导零位数
bool has_sufficient_leading_zeros(const uint8_t * hash, int min_zeros)
{
    int leading_zeros = 0;

    for (int i = 0; i < 32; i++) {
        if (hash[i] == 0) {
            leading_zeros += 8;
            if (leading_zeros >= min_zeros)
                return true;
        } else {
            uint8_t byte = hash[i];
            int bits = 0;
            while ((byte & 0x80) == 0) {
                bits++;
                byte <<= 1;
                if (leading_zeros + bits >= min_zeros)
                    return true;
            }
            break;
        }
    }

    return leading_zeros >= min_zeros;
}

/* 优化后的nonce测试函数 */
double test_nonce_value(const bm_job * job, const uint32_t nonce, const uint32_t rolled_version)
{

    return 0.0;
}

// 大端序版本
double calculate_difficulty_from_hash_correct(const uint8_t * hash_result)
{
    const double s64 = le256todouble(hash_result);
    return s64 ? truediffone / s64 : 0.00;
}
// 小端序版本
double calculate_difficulty_from_hash_correct_x(const uint8_t * hash_result)
{
    const double s64 = be256todouble(hash_result);
    return s64 ? truediffone / s64 : 0.00;
}
void fast_double_sha256(const uint8_t * data, uint8_t * output)
{
    uint8_t first_hash[32];

// 强制内联和循环展开
#pragma GCC unroll 4
    for (int i = 0; i < 1; i++) { // 伪循环，用于触发优化
        mbedtls_sha256(data, 80, first_hash, 0);
        mbedtls_sha256(first_hash, 32, output, 0);
    }
}
