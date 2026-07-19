/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#ifndef STRATUM_API_H
#define STRATUM_API_H

#include <stddef.h>
#include "cJSON.h"
#include <stdbool.h>
#include <stdint.h>

#define MAX_MERKLE_BRANCHES 32
#define HASH_SIZE 32
#define COINBASE_SIZE 100
#define COINBASE2_SIZE 128

typedef enum
{
    STRATUM_UNKNOWN,
    MINING_NOTIFY,
    MINING_SET_DIFFICULTY,
    MINING_SET_VERSION_MASK,
    STRATUM_RESULT,
    STRATUM_RESULT_SETUP,
    STRATUM_RESULT_VERSION_MASK,
    STRATUM_RESULT_SUBSCRIBE
} stratum_method;

static const int STRATUM_ID_SUBSCRIBE = 1;
static const int STRATUM_ID_CONFIGURE = 2;

typedef struct __attribute__((aligned(4)))
{
    double difficulty;         // 8 字节成员优先，确保 8 字节对齐
    char * job_id;             // 4 字节指针 (原注释内容)
    char * prev_block_hash;    // 4 字节指针 (原注释内容)
    char * coinbase_1;         // 4 字节 generation tx part1
    char * coinbase_2;         // 4 字节 generation tx part2
    uint8_t * merkle_branches; // 4 字节指针 (原注释内容)
    size_t n_merkle_branches;  // 4 字节 (原注释内容)
    uint32_t version;          /// 4 字节 block version
    uint32_t target;           // nBits encoded network difficulty 就是 nbits 这里写 target ，发送任务核心里 是 nbits 混淆
    uint32_t ntime;            // nTime，时间戳
    int should_abandon_work;   // clean jobs，如果是true，则表示其它矿工爆块了，开始新一轮计算
} struct_mining_notify;

typedef struct __attribute__((aligned(4)))
{
    // 8 字节成员放首位，防止产生空洞
    double new_difficulty; // 8 字节，移到最前 记录 "method":"mining.set_difficulty" 的新数值

    // 4 字节成员（指针、enum、uint32）
    struct_mining_notify * mining_notification; // 4 字节 (指针) 指向 mining.notify 结构体
    uint32_t version_mask;                      // 4 字节 mining.set_version_mask
    stratum_method method;                      // 4 字节 Indicates the type of request the message represents.

    // 小字节成员放末尾
    int16_t message_id;    // 2 字节 ID
    bool response_success; // 1 字节 result: 响应成功标志
    // 编译器会自动在此处补 1 字节 Padding，使整个结构体大小为 4 的倍数
} struct_StratumMsg;

uint32_t swap_uint32(uint32_t val);
int get_main_socket_jsonstr(void * pvParameters);

int STRATUM_V1_subscribe(int socket, char ** extranonce, int * extranonce2_len, char * model);

void jiexi_jsonstr_parse(struct_StratumMsg * message, const char * stratum_json);

void STRATUM_V1_free_mining_notify(struct_mining_notify * params);

int STRATUM_V1_authenticate(int socket, const char * username, const char * pass);

void STRATUM_V1_configure_version_rolling(int socket, uint32_t * version_mask);

int STRATUM_V1_suggest_difficulty(int socket, double difficulty);
void reverse_hex_string(const char * input, char * output, size_t len);
int STRATUM_V1_submit_share(int socket, const char * username, const char * jobid, const char * extranonce_2, const uint32_t ntime,
                            const uint32_t nonce, const uint32_t version);
int STRATUM_V1_submit_share2(int socket, const char * username, const char * jobid, const char * extranonce_2, const uint32_t ntime,
                             const uint32_t nonce, const uint32_t version);

void STRATUM_V1_reset_uid();
void cleanup_stratum_buffer();
#endif // STRATUM_API_H
