/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */

// 使用示例：

#include "mysha256.h"
#include "esp_attr.h"
#include <string.h>

// 将常量放在IRAM中以提高访问速度
static const uint32_t k[64] IRAM_ATTR = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01,
    0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
    0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
    0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08,
    0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
    0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

// 使用ESP32优化的位操作宏
// 利用XTENSA架构的特性优化位旋转
#define ESP32_ROTR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

// 优化的SHA256基本函数
// 使用ESP32的单周期乘法优化位旋转
static inline uint32_t IRAM_ATTR esp32_rotr(uint32_t x, uint32_t n)
{
    // 利用ESP32的单周期操作特性
    return (x >> n) | (x << (32 - n));
}

// 优化的SHA256常量函数，减少指令数
static inline uint32_t IRAM_ATTR opt_ch(uint32_t x, uint32_t y, uint32_t z)
{
    // 使用位操作避免分支
    return (x & y) ^ (~x & z);
}

static inline uint32_t IRAM_ATTR opt_maj(uint32_t x, uint32_t y, uint32_t z)
{
    // 重排计算顺序减少依赖
    return (x & y) ^ ((x ^ y) & z);
}

static inline uint32_t IRAM_ATTR opt_ep0(uint32_t x)
{
    // 合并计算减少指令数
    uint32_t rotr2 = (x >> 2) | (x << 30);
    uint32_t rotr13 = (x >> 13) | (x << 19);
    uint32_t rotr22 = (x >> 22) | (x << 10);
    return rotr2 ^ rotr13 ^ rotr22;
}

static inline uint32_t IRAM_ATTR opt_ep1(uint32_t x)
{
    uint32_t rotr6 = (x >> 6) | (x << 26);
    uint32_t rotr11 = (x >> 11) | (x << 21);
    uint32_t rotr25 = (x >> 25) | (x << 7);
    return rotr6 ^ rotr11 ^ rotr25;
}
static inline uint32_t IRAM_ATTR opt_sig0(uint32_t x)
{
    return esp32_rotr(x, 7) ^ esp32_rotr(x, 18) ^ (x >> 3);
}

static inline uint32_t IRAM_ATTR opt_sig1(uint32_t x)
{
    return esp32_rotr(x, 17) ^ esp32_rotr(x, 19) ^ (x >> 10);
}

// 批量处理优化：一次处理多个字，减少循环开销
static inline void IRAM_ATTR bulk_message_expansion(uint32_t w[64], int start)
{
    // 一次展开4个消息字
    for (int i = start; i < start + 4 && i < 64; i++) {
        w[i] = opt_sig1(w[i - 2]) + w[i - 7] + opt_sig0(w[i - 15]) + w[i - 16];
    }
}

// 初始化SHA256上下文
void IRAM_ATTR custom_sha256_init(custom_sha256_context_t * ctx)
{
    ctx->state[0] = 0x6a09e667;
    ctx->state[1] = 0xbb67ae85;
    ctx->state[2] = 0x3c6ef372;
    ctx->state[3] = 0xa54ff53a;
    ctx->state[4] = 0x510e527f;
    ctx->state[5] = 0x9b05688c;
    ctx->state[6] = 0x1f83d9ab;
    ctx->state[7] = 0x5be0cd19;
    ctx->count[0] = ctx->count[1] = 0;
}

// 从32位字数组直接加载中间状态
void IRAM_ATTR custom_sha256_load_state_from_words(custom_sha256_context_t * ctx, const uint32_t state[8])
{
    memcpy(ctx->state, state, 32);
    ctx->count[0] = 512;
    ctx->count[1] = 0;
    memset(ctx->buffer, 0, 64);
}

// 获取中间状态 - 直接返回 uint32_t 数组
void custom_midstate_sha256_copy(const uint8_t * data, uint32_t state_out[8])
{
    custom_sha256_context_t ctx;
    custom_sha256_init(&ctx);
    custom_sha256_update(&ctx, data, 64);

    // 直接复制状态
    memcpy(state_out, ctx.state, 32);
}

void IRAM_ATTR custom_sha256_transform(custom_sha256_context_t * ctx, const uint8_t data[64])
{
    uint32_t a, b, c, d, e, f, g, h;
    uint32_t w[64];

    // 数据加载
    const uint32_t * data_words = (const uint32_t *) data;
    for (int i = 0; i < 16; i++) {
        uint32_t word = data_words[i];
        w[i] = ((word & 0xFF) << 24) | ((word & 0xFF00) << 8) | ((word >> 8) & 0xFF00) | (word >> 24);
    }

    // 消息扩展
    for (int i = 16; i < 64; i++) {
        w[i] = opt_sig1(w[i - 2]) + w[i - 7] + opt_sig0(w[i - 15]) + w[i - 16];
    }

    // 加载初始状态
    a = ctx->state[0];
    b = ctx->state[1];
    c = ctx->state[2];
    d = ctx->state[3];
    e = ctx->state[4];
    f = ctx->state[5];
    g = ctx->state[6];
    h = ctx->state[7];

    // 完全展开的64轮计算
    // 第1轮
    uint32_t t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[0] + w[0];
    uint32_t t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第2轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[1] + w[1];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第3轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[2] + w[2];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第4轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[3] + w[3];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第5轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[4] + w[4];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第6轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[5] + w[5];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第7轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[6] + w[6];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第8轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[7] + w[7];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第9轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[8] + w[8];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第10轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[9] + w[9];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第11轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[10] + w[10];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第12轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[11] + w[11];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第13轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[12] + w[12];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第14轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[13] + w[13];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第15轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[14] + w[14];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第16轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[15] + w[15];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第17轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[16] + w[16];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第18轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[17] + w[17];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第19轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[18] + w[18];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第20轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[19] + w[19];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第21轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[20] + w[20];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第22轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[21] + w[21];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第23轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[22] + w[22];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第24轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[23] + w[23];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第25轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[24] + w[24];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第26轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[25] + w[25];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第27轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[26] + w[26];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第28轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[27] + w[27];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第29轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[28] + w[28];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第30轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[29] + w[29];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第31轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[30] + w[30];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第32轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[31] + w[31];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第33轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[32] + w[32];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第34轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[33] + w[33];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第35轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[34] + w[34];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第36轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[35] + w[35];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第37轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[36] + w[36];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第38轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[37] + w[37];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第39轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[38] + w[38];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第40轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[39] + w[39];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第41轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[40] + w[40];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第42轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[41] + w[41];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第43轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[42] + w[42];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第44轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[43] + w[43];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第45轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[44] + w[44];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第46轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[45] + w[45];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第47轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[46] + w[46];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第48轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[47] + w[47];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第49轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[48] + w[48];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第50轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[49] + w[49];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第51轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[50] + w[50];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第52轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[51] + w[51];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第53轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[52] + w[52];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第54轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[53] + w[53];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第55轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[54] + w[54];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第56轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[55] + w[55];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第57轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[56] + w[56];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第58轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[57] + w[57];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第59轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[58] + w[58];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第60轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[59] + w[59];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第61轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[60] + w[60];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第62轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[61] + w[61];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第63轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[62] + w[62];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 第64轮
    t1 = h + opt_ep1(e) + opt_ch(e, f, g) + k[63] + w[63];
    t2 = opt_ep0(a) + opt_maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;

    // 更新状态
    ctx->state[0] += a;
    ctx->state[1] += b;
    ctx->state[2] += c;
    ctx->state[3] += d;
    ctx->state[4] += e;
    ctx->state[5] += f;
    ctx->state[6] += g;
    ctx->state[7] += h;
}

// 强制内联的快速内存拷贝，专门针对 4 字节对齐优化
// 避免了 memcpy 内部复杂的对齐判定和函数跳转开销
static inline void fast_word_copy(uint8_t * dest, const uint8_t * src, size_t n)
{
    // 如果数据长度是 4 的倍数且地址对齐，直接按字拷贝
    if ((((uintptr_t) dest | (uintptr_t) src | n) & 0x03) == 0) {
        uint32_t * d = (uint32_t *) dest;
        const uint32_t * s = (const uint32_t *) src;
        n >>= 2;
        while (n--) {
            *d++ = *s++;
        }
    } else {
        // 不对齐的情况下才退化到原始拷贝
        while (n--) {
            *dest++ = *src++;
        }
    }
}

void IRAM_ATTR custom_sha256_update(custom_sha256_context_t * ctx, const uint8_t * data, size_t len)
{
    uint32_t i, index, partLen;
    uint32_t len_bits = (uint32_t) (len << 3);

    // 1. 获取当前缓冲区已存数据的字节偏移
    index = (ctx->count[0] >> 3) & 0x3F;

    // 2. 更新位数计数（直接在寄存器中计算，减少内存写回次数）
    ctx->count[1] += (len >> 29);
    if ((ctx->count[0] += len_bits) < len_bits) {
        ctx->count[1]++;
    }

    partLen = 64 - index;

    // 3. 优化：批量处理完整块
    if (len >= partLen) {
        // 使用快速拷贝填充 buffer 剩余空间
        fast_word_copy(&ctx->buffer[index], data, partLen);
        custom_sha256_transform(ctx, ctx->buffer);

        // 处理后续完整的 64 字节块
        // 这里是计算的核心，i + 63 < len 的判断保证了 &data[i] 指向完整的 64 字节
        for (i = partLen; i + 63 < len; i += 64) {
            custom_sha256_transform(ctx, &data[i]);
        }
        index = 0;
    } else {
        i = 0;
    }

    // 4. 缓冲剩余数据
    if (len > i) {
        fast_word_copy(&ctx->buffer[index], &data[i], len - i);
    }
}

void IRAM_ATTR custom_sha256_final(custom_sha256_context_t * ctx, uint8_t digest[32])
{
    uint32_t index, padLen;
    uint8_t bits[8];
    static const uint8_t padding[64] = {0x80, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                                        0,    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                                        0,    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};

    // 保存长度（位）为大端序
    uint64_t bitLength = ((uint64_t) ctx->count[1] << 32) | ctx->count[0];
    for (int i = 0; i < 8; i++) {
        bits[i] = (bitLength >> (56 - i * 8)) & 0xff;
    }

    // 计算填充
    index = (ctx->count[0] >> 3) & 0x3f;
    padLen = (index < 56) ? (56 - index) : (120 - index);

    // 添加填充
    custom_sha256_update(ctx, padding, padLen);

    // 添加长度
    custom_sha256_update(ctx, bits, 8);

    // 生成最终哈希值
    for (int i = 0; i < 8; i++) {
        uint32_t word = ctx->state[i];
        digest[i * 4] = (word >> 24) & 0xff;
        digest[i * 4 + 1] = (word >> 16) & 0xff;
        digest[i * 4 + 2] = (word >> 8) & 0xff;
        digest[i * 4 + 3] = word & 0xff;
    }
}

// 获取中间状态
void custom_midstate_sha256(const uint8_t * data, uint8_t * midstate)
{
    custom_sha256_context_t ctx;

    custom_sha256_init(&ctx);
    custom_sha256_update(&ctx, data, 64);

    // 将状态转换为大端序字节数组
    for (int i = 0; i < 8; i++) {
        uint32_t word = ctx.state[i];
        midstate[i * 4] = (word >> 24) & 0xFF;
        midstate[i * 4 + 1] = (word >> 16) & 0xFF;
        midstate[i * 4 + 2] = (word >> 8) & 0xFF;
        midstate[i * 4 + 3] = word & 0xFF;
    }
}

/// 极简双重SHA256计算 - 完全使用 uint32_t
void IRAM_ATTR optimized_double_sha256_fast(const uint32_t * midstate, const uint8_t * second_block_prefix, uint32_t nonce,
                                            uint8_t * final_hash)
{
    custom_sha256_context_t ctx;
    uint8_t first_hash[32];

    // 第一次SHA256：从中间状态继续
    custom_sha256_load_state_from_words(&ctx, midstate);

    // 构建并处理第二个块
    uint8_t second_block[64] = {0};
    memcpy(second_block, second_block_prefix, 12);
    memcpy(second_block + 12, &nonce, 4);
    second_block[16] = 0x80;
    second_block[62] = 0x02;
    second_block[63] = 0x80;

    custom_sha256_transform(&ctx, second_block);

    // 转换为字节数组用于第二次哈希
    for (int i = 0; i < 8; i++) {
        uint32_t word = ctx.state[i];
        first_hash[i * 4] = (word >> 24) & 0xFF;
        first_hash[i * 4 + 1] = (word >> 16) & 0xFF;
        first_hash[i * 4 + 2] = (word >> 8) & 0xFF;
        first_hash[i * 4 + 3] = word & 0xFF;
    }

    // 第二次SHA256：完整的哈希计算
    custom_sha256_init(&ctx);
    custom_sha256_update(&ctx, first_hash, 32);
    custom_sha256_final(&ctx, final_hash);
}
