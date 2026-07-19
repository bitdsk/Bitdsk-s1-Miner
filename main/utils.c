/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#include "utils.h"

#include <ctype.h> // 添加字符检查函数
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mbedtls/sha256.h"
#include "mysha256.h"

#ifndef bswap_16
#define bswap_16(a) ((((uint16_t) (a) << 8) & 0xff00) | (((uint16_t) (a) >> 8) & 0xff))
#endif

#ifndef bswap_32
#define bswap_32(a)                                                                                                                \
    ((((uint32_t) (a) << 24) & 0xff000000) | (((uint32_t) (a) << 8) & 0xff0000) | (((uint32_t) (a) >> 8) & 0xff00) |               \
     (((uint32_t) (a) >> 24) & 0xff))
#endif

/*
 * General byte order swapping functions.
 */
#define bswap16(x) __bswap16(x)
#define bswap32(x) __bswap32(x)
#define bswap64(x) __bswap64(x)

uint32_t swab32(uint32_t v)
{
    return bswap_32(v);
}

// takes 80 bytes and flips every 4 bytes
void flip80bytes(void * dest_p, const void * src_p)
{
    uint32_t * dest = dest_p;
    const uint32_t * src = src_p;
    int i;

    for (i = 0; i < 20; i++)
        dest[i] = swab32(src[i]);
}

void flip64bytes(void * dest_p, const void * src_p)
{
    uint32_t * dest = dest_p;
    const uint32_t * src = src_p;
    int i;

    for (i = 0; i < 16; i++) {
        dest[i] = swab32(src[i]);
    }
}

void flip32bytes(void * dest_p, const void * src_p)
{
    uint32_t * dest = dest_p;
    const uint32_t * src = src_p;
    int i;

    for (i = 0; i < 8; i++) {
        dest[i] = swab32(src[i]);
    }
}

size_t bin2hex(const uint8_t * buf, size_t buflen, char * hex, size_t hexlen)
{
    static const char hex_chars[] = "0123456789abcdef";

    if (hexlen < buflen * 2 + 1) {
        return 0;
    }

    for (size_t i = 0; i < buflen; i++) {
        uint8_t byte = buf[i];
        hex[i * 2] = hex_chars[byte >> 4];
        hex[i * 2 + 1] = hex_chars[byte & 0x0F];
    }

    hex[buflen * 2] = '\0';
    return buflen * 2;
}

static inline uint8_t hex2val(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    return 0; // 无效字符返回0，实际可根据需求处理
}
size_t hex2bin(const char * hex, uint8_t * bin, size_t bin_len)
{
    size_t len = 0;
    const char * ptr = hex;
    size_t count = 0;

    // 统计有效的十六进制字符数量
    while (ptr[count] && isxdigit((unsigned char) ptr[count])) {
        count++;
    }

    // 处理奇数长度，补前导零
    int need_pad = count % 2;
    if (need_pad && count > 0) {
        if (len >= bin_len)
            return len; // 缓冲区已满
        bin[len++] = hex2val(*hex++);
        count--;
    }

    // 每次处理两个有效字符
    for (size_t i = 0; i < count && len < bin_len; i += 2) {
        uint8_t high = hex2val(hex[i]);
        uint8_t low = hex2val(hex[i + 1]);
        bin[len++] = (high << 4) | low;
    }

    return len;
}

void print_hex(const uint8_t * b, size_t len, const size_t in_line, const char * prefix)
{
    size_t i = 0;
    const uint8_t * end = b + len;

    if (prefix == NULL) {
        prefix = "";
    }

    printf("%s", prefix);
    while (b < end) {
        if (++i > in_line) {
            printf("\n%s", prefix);
            i = 1;
        }
        printf("%02X ", (uint8_t) *b++);
    }
    printf("\n");
    fflush(stdout);
}

char * double_sha256(const char * hex_string)
{

    size_t bin_len = strlen(hex_string) / 2;
    uint8_t * bin = malloc(bin_len);
    hex2bin(hex_string, bin, bin_len);

    unsigned char first_hash_output[32], second_hash_output[32];

    mbedtls_sha256(bin, bin_len, first_hash_output, 0);
    mbedtls_sha256(first_hash_output, 32, second_hash_output, 0);
    if (bin) {
        free(bin);
    }

    char * output_hash = malloc(64 + 1);
    bin2hex(second_hash_output, 32, output_hash, 65);
    return output_hash;
}

uint8_t * double_sha256_bin(const uint8_t * data, const size_t data_len)
{
    uint8_t * result = malloc(32);
    if (result == NULL) {
        return NULL; // 内存分配失败处理
    }

    uint8_t result1[32];
    custom_sha256_context_t ctx;
    custom_sha256_init(&ctx);
    custom_sha256_update(&ctx, data, data_len);
    custom_sha256_final(&ctx, result1);

    custom_sha256_context_t ctxx;
    custom_sha256_init(&ctxx);
    custom_sha256_update(&ctxx, result1, 32);
    custom_sha256_final(&ctxx, result);
    return result;
}

void single_sha256_bin(const uint8_t * data, const size_t data_len, uint8_t * dest)
{

    // Initialize SHA256 context
    mbedtls_sha256_context sha256_ctx;
    mbedtls_sha256_init(&sha256_ctx);
    mbedtls_sha256_starts(&sha256_ctx, 0);

    // Compute first SHA256 hash of header
    mbedtls_sha256_update(&sha256_ctx, data, 64);
    unsigned char hash[32];
    mbedtls_sha256_finish(&sha256_ctx, hash);

    // Compute midstate from hash
    memcpy(dest, hash, 32);
}

int swap_endian_words(const char * hex_str, uint8_t * output, size_t output_size)
{
    size_t hex_len = strlen(hex_str);

    // 检查十六进制字符串长度是否为8的倍数
    if (hex_len % 8 != 0) {
        return -1;
    }

    size_t byte_len = hex_len / 2;
    if (output_size < byte_len) {
        return -2;
    }

    // 高效转换：手动处理每对字符
    for (size_t word = 0; word < hex_len; word += 8) { // 每4字节处理
        for (int byte = 0; byte < 4; byte++) {
            // 计算当前字节的十六进制字符位置
            size_t hex_pos = word + byte * 2;

            // 手动转换两个字符为字节
            uint8_t val = 0;
            for (int i = 0; i < 2; i++) {
                char c = hex_str[hex_pos + i];
                val <<= 4;
                val |= (c <= '9') ? c - '0' : (c & 0xDF) - 'A' + 10; // 统一处理大小写
            }

            // 大端转小端：高位字节存到低位地址
            output[word / 2 + (3 - byte)] = val;
        }
    }

    return 0;
}

// 核心作用：反转字节数组顺序，常用于端序转换、协议解析、加密等场景。
// 注意事项：需确保输入有效性，适配不同长度的数据。
// 扩展性：可封装为支持不同数据类型（如 uint16_t、uint32_t）的通用函数。
void reverse_bytes(uint8_t * data, size_t len)
{

    for (int i = 0; i < len / 2; ++i) {
        uint8_t temp = data[i];
        data[i] = data[len - 1 - i];
        data[len - 1 - i] = temp;
    }
}

// 调用处改用内联提高效率

void prettyHex(unsigned char * buf, int len)
{
    int i;
    printf("[");
    for (i = 0; i < len - 1; i++) {
        printf("%02X ", buf[i]);
    }
    printf("%02X]\n", buf[len - 1]);
}

uint32_t flip32(uint32_t val)
{
    uint32_t ret = 0;
    ret |= (val & 0xFF) << 24;
    ret |= (val & 0xFF00) << 8;
    ret |= (val & 0xFF0000) >> 8;
    ret |= (val & 0xFF000000) >> 24;
    return ret;
}
