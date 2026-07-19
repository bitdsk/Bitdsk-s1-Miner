/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
/******************************************************************************
 *  *
 * References:
 *  1. Stratum Protocol - [link](https://reference.cash/mining/stratum-protocol)
 *****************************************************************************/
#include "stratum_api.h"
#include "cJSON.h"
#include "esp_log.h"
#include "global_function.h"
#include "global_state.h"
#include "lwip/sockets.h"
#include "stratum_task.h"
#include "utils.h"
#include "work_queue.h"
#include <stdio.h>
#include <string.h>

#define BUFFER_SIZE 1024
#define BUFFER_RECV 512

static char * json_rpc_buffer = NULL;
static size_t json_rpc_buffer_size = 0;
static size_t json_rpc_buffer_len = 0; // 跟踪有效数据长度
char recv_buffer[BUFFER_RECV];

static const char * TAG = "BitDsk_StratumApi";

static int send_uid = 1;

static void debug_stratum_tx(const char *);

void STRATUM_V1_reset_uid()
{
    ESP_LOGI(TAG, "Resetting stratum uid");

    send_uid = 1;
}
void cleanup_stratum_buffer()
{
    if (json_rpc_buffer) {
        free(json_rpc_buffer);
        json_rpc_buffer = NULL;
    }
    memset(recv_buffer, 0, BUFFER_RECV);
}
static void realloc_json_buffer(size_t needed)
{
    if (needed < json_rpc_buffer_size)
        return;

    size_t new_size = json_rpc_buffer_size;
    while (new_size <= needed)
        new_size += BUFFER_SIZE;

    char * new_buf = realloc(json_rpc_buffer, new_size);
    if (!new_buf) {
        free(json_rpc_buffer);
        json_rpc_buffer = NULL;
        json_rpc_buffer_size = 0;
        json_rpc_buffer_len = 0;
        ESP_LOGE(TAG, "Buffer realloc failed");
        return;
    }

    json_rpc_buffer = new_buf;
    json_rpc_buffer_size = new_size;
    memset(json_rpc_buffer + json_rpc_buffer_len, 0, json_rpc_buffer_size - json_rpc_buffer_len);
}

void initialize_buffer()
{
    json_rpc_buffer_size = BUFFER_SIZE;
    json_rpc_buffer = malloc(json_rpc_buffer_size);
    if (!json_rpc_buffer) {
        ESP_LOGE(TAG, "Failed to allocate initial buffer");
        exit(1);
    }
    memset(json_rpc_buffer, 0, json_rpc_buffer_size);
    json_rpc_buffer_len = 0;
    memset(recv_buffer, 0, BUFFER_RECV);
}

int get_main_socket_jsonstr(void * pvParameters)
{
    BitDskGlobalState * state = (BitDskGlobalState *) pvParameters;
    if (!json_rpc_buffer)
        initialize_buffer();

    int nbytes;
    struct timeval timeout = {1, 0}; // 1秒超时
    setsockopt(state->sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));

    while (1) {
        // 接收数据阶段
        if ((nbytes = recv(state->sock, recv_buffer, BUFFER_RECV - 1, 0)) <= 0) {
            if (nbytes == 0) {
                ESP_LOGI(TAG, "Connection closed gracefully");
                free(json_rpc_buffer);
                json_rpc_buffer = NULL;
                json_rpc_buffer_size = 0;
                json_rpc_buffer_len = 0;
                return 0;
            }

            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                vTaskDelay(10 / portTICK_PERIOD_MS);
                continue;
            }

            ESP_LOGE(TAG, "recv error: %s", strerror(errno));
            free(json_rpc_buffer);
            json_rpc_buffer = NULL;
            json_rpc_buffer_size = 0;
            json_rpc_buffer_len = 0;
            return 0;
        }

        // 缓冲区管理
        realloc_json_buffer(json_rpc_buffer_len + nbytes + 1);
        if (!json_rpc_buffer) {
            ESP_LOGE(TAG, "Buffer allocation failed");
            free(json_rpc_buffer);
            json_rpc_buffer = NULL;
            json_rpc_buffer_size = 0;
            json_rpc_buffer_len = 0;
            return 0;
        }

        // 数据追加
        memcpy(json_rpc_buffer + json_rpc_buffer_len, recv_buffer, nbytes);
        json_rpc_buffer_len += nbytes;
        json_rpc_buffer[json_rpc_buffer_len] = 0; // 确保字符串终止

        // 行处理阶段
        char * line_start = json_rpc_buffer;        // 当前处理起始位置
        char * newline = NULL;                      // 换行符位置指针
        size_t remaining_len = json_rpc_buffer_len; // 剩余数据长度
        while ((newline = strchr(line_start, '\n')) != NULL) {
            // 计算当前行有效长度（排除可能的回车符）
            size_t line_len = newline - line_start;
            if (line_len > 0 && line_start[line_len - 1] == '\r') {
                line_len--; // 处理 CRLF 换行符
            }

            // 分配行缓冲区（使用安全的内存管理）
            char * line = malloc(line_len + 1);
            if (!line) {
                ESP_LOGE(TAG, "Line buffer allocation failed");
                break;
            }
            // 复制有效数据
            memcpy(line, line_start, line_len);
            line[line_len] = '\0';

            // 提交处理
            stratum_task_c(state, line);
            free(line);

            // 更新处理位置和剩余长度
            size_t processed = newline - line_start + 1; // 包含换行符
            remaining_len -= processed;
            line_start += processed;

            // 安全边界检查
            if (remaining_len <= 0)
                break;
            vTaskDelay(1);
        }

        // 缓冲区整理
        size_t processed = line_start - json_rpc_buffer;
        if (processed > 0) {
            size_t remaining = json_rpc_buffer_len - processed;
            memmove(json_rpc_buffer, line_start, remaining);
            json_rpc_buffer_len = remaining;
            memset(json_rpc_buffer + json_rpc_buffer_len, 0, json_rpc_buffer_size - json_rpc_buffer_len);
        }

        // 退出条件 update os
        if (state->is_firmware_update == true) {
            return 1;
        }
        if (state->exit_on_auth) {
            //  1：验证成功了，去下边执行逻辑
            if (state->is_authorized)
                return 1;

            // 退出条件 2：验证失败了（我们刚才设置的 -2），也要跳出来，不能死循环
            if (state->pool_auth_id == -2)
                return 1;
        }

        vTaskDelay(1);
    }

    return 1;
}

void jiexi_jsonstr_parse(struct_StratumMsg * message, const char * stratum_json)
{
    cJSON * json = cJSON_Parse(stratum_json);

    cJSON * id_json = cJSON_GetObjectItem(json, "id");
    int16_t parsed_id = -1;
    if (id_json != NULL && cJSON_IsNumber(id_json)) {
        parsed_id = id_json->valueint;
    }
    message->message_id = parsed_id;

    cJSON * method_json = cJSON_GetObjectItem(json, "method");
    stratum_method result = STRATUM_UNKNOWN;

    if (method_json != NULL && cJSON_IsString(method_json)) {
        if (strcmp("mining.notify", method_json->valuestring) == 0) {
            result = MINING_NOTIFY;
        } else if (strcmp("mining.set_difficulty", method_json->valuestring) == 0) {
            result = MINING_SET_DIFFICULTY;
        } else if (strcmp("mining.set_version_mask", method_json->valuestring) == 0) {
            result = MINING_SET_VERSION_MASK;
        }
    } else {
        // parse results
        cJSON * result_json = cJSON_GetObjectItem(json, "result");
        if (result_json == NULL) {
            message->response_success = false;
        } else if (cJSON_IsBool(result_json)) {
            result = STRATUM_RESULT;
            if (cJSON_IsTrue(result_json)) {
                message->response_success = true;
            } else {
                message->response_success = false;
            }
        } else {
            cJSON * mask = cJSON_GetObjectItem(result_json, "version-rolling.mask");
            if (mask != NULL) {
                result = STRATUM_RESULT_VERSION_MASK;
                message->version_mask = strtoul(mask->valuestring, NULL, 16);
            }
        }
    }

    message->method = result;

    if (message->method == MINING_NOTIFY) {

        message->mining_notification = malloc(sizeof(struct_mining_notify));

        cJSON * params = cJSON_GetObjectItem(json, "params");

        message->mining_notification->job_id = malloc(strlen(cJSON_GetArrayItem(params, 0)->valuestring) + 1);
        memset(message->mining_notification->job_id, 0, strlen(cJSON_GetArrayItem(params, 0)->valuestring) + 1);
        strcpy(message->mining_notification->job_id, cJSON_GetArrayItem(params, 0)->valuestring);

        message->mining_notification->prev_block_hash = malloc(strlen(cJSON_GetArrayItem(params, 1)->valuestring) + 1);
        memset(message->mining_notification->prev_block_hash, 0, strlen(cJSON_GetArrayItem(params, 1)->valuestring) + 1);
        strcpy(message->mining_notification->prev_block_hash, cJSON_GetArrayItem(params, 1)->valuestring);

        message->mining_notification->coinbase_1 = malloc(strlen(cJSON_GetArrayItem(params, 2)->valuestring) + 1);
        memset(message->mining_notification->coinbase_1, 0, strlen(cJSON_GetArrayItem(params, 2)->valuestring) + 1);
        strcpy(message->mining_notification->coinbase_1, cJSON_GetArrayItem(params, 2)->valuestring);

        message->mining_notification->coinbase_2 = malloc(strlen(cJSON_GetArrayItem(params, 3)->valuestring) + 1);
        memset(message->mining_notification->coinbase_2, 0, strlen(cJSON_GetArrayItem(params, 3)->valuestring) + 1);
        strcpy(message->mining_notification->coinbase_2, cJSON_GetArrayItem(params, 3)->valuestring);

        // merkle_branch   n_merkle_branches  start
        cJSON * merkle_branch = cJSON_GetArrayItem(params, 4);
        message->mining_notification->n_merkle_branches = cJSON_GetArraySize(merkle_branch);
        if (message->mining_notification->n_merkle_branches > MAX_MERKLE_BRANCHES) {
            printf("Too many Merkle branches.\n");
            ESP_LOGE(TAG, "Too many Merkle branches.abort");
            abort();
        }

        message->mining_notification->merkle_branches = malloc(HASH_SIZE * message->mining_notification->n_merkle_branches);
        memset(message->mining_notification->merkle_branches, 0, HASH_SIZE * message->mining_notification->n_merkle_branches);
        for (size_t i = 0; i < message->mining_notification->n_merkle_branches; i++) {
            hex2bin(cJSON_GetArrayItem(merkle_branch, i)->valuestring,
                    message->mining_notification->merkle_branches + HASH_SIZE * i, HASH_SIZE * 2);
        }
        // merkle_branch   n_merkle_branches  end

        message->mining_notification->version = strtoul(cJSON_GetArrayItem(params, 5)->valuestring, NULL, 16); ////block version
        message->mining_notification->target =
            strtoul(cJSON_GetArrayItem(params, 6)->valuestring, NULL, 16); // nBits encoded network difficulty
        message->mining_notification->ntime = strtoul(cJSON_GetArrayItem(params, 7)->valuestring, NULL, 16); // nTime，时间戳
        ;

        // params can be varible length
        int paramsLength = cJSON_GetArraySize(params);
        int value = cJSON_IsTrue(cJSON_GetArrayItem(params, paramsLength - 1));
        message->mining_notification->should_abandon_work = value; // clean jobs，如果是true，则表示其它矿工爆块了，开始新一轮计算

    } else if (message->method == MINING_SET_DIFFICULTY) {
        cJSON * params = cJSON_GetObjectItem(json, "params");
        double difficulty = cJSON_GetArrayItem(params, 0)->valuedouble;
        message->new_difficulty = difficulty;
    } else if (message->method == MINING_SET_VERSION_MASK) {

        cJSON * params = cJSON_GetObjectItem(json, "params");
        uint32_t version_mask = strtoul(cJSON_GetArrayItem(params, 0)->valuestring, NULL, 16);

        message->version_mask = version_mask;
    }

    cJSON_Delete(json);
}

void STRATUM_V1_free_mining_notify(struct_mining_notify * params)
{
    if (params == NULL) {
        return;
    }
    // 直接释放所有成员（free(NULL) 是安全的）
    free(params->job_id);
    free(params->prev_block_hash);
    free(params->coinbase_1);
    free(params->coinbase_2);
    free(params->merkle_branches);

    free(params);
}

int _parse_stratum_subscribe_result_message(const char * result_json_str, char ** extranonce, int * extranonce2_len)
{
    cJSON * root = cJSON_Parse(result_json_str);
    if (root == NULL) {
        if (result_json_str != NULL) {
            ESP_LOGE(TAG, "Unable to parse %s", result_json_str);
        }

        return -1;
    }
    cJSON * result = cJSON_GetObjectItem(root, "result");
    if (result == NULL) {
        if (result_json_str != NULL) {
            ESP_LOGE(TAG, "Unable to parse subscribe result %s", result_json_str);
        }
        cJSON_Delete(root);
        return -1;
    }

    cJSON * extranonce2_len_json = cJSON_GetArrayItem(result, 2);
    if (extranonce2_len_json == NULL) {
        if (result->valuestring != NULL) {
            ESP_LOGE(TAG, "Unable to parse extranonce2_len: %s", result->valuestring);
        }
        cJSON_Delete(root);
        return -1;
    }

    //
    *extranonce2_len = extranonce2_len_json->valueint;

    cJSON * extranonce_json = cJSON_GetArrayItem(result, 1);
    if (extranonce_json == NULL) {
        if (result->valuestring != NULL) {
            ESP_LOGE(TAG, "Unable parse extranonce: %s", result->valuestring);
        }
        cJSON_Delete(root);
        return -1;
    }

    //
    if (*extranonce != NULL) {
        free(*extranonce);
        *extranonce = NULL;
    }
    *extranonce = malloc(strlen(extranonce_json->valuestring) + 1);
    memset(*extranonce, 0, strlen(extranonce_json->valuestring) + 1);
    strcpy(*extranonce, extranonce_json->valuestring);
    cJSON_Delete(root);

    return 1;
}

int STRATUM_V1_subscribe(int socket, char ** extranonce, int * extranonce2_len, char * bordversion)
{

    // Subscribe
    char subscribe_msg[BUFFER_SIZE];
    sprintf(subscribe_msg, "{\"id\": %d, \"method\": \"mining.subscribe\", \"params\": [\"bitdsk/%s\"]}\n", send_uid++,
            bordversion);

    debug_stratum_tx(subscribe_msg);
    write(socket, subscribe_msg, strlen(subscribe_msg));

    char * json_rpc_buffer_1 = malloc(1024);
    memset(json_rpc_buffer_1, 0, 1024);
    int nbytes;
    char recv_buffer[1024];
    do {
        memset(recv_buffer, 0, 1024);
        if (socket != -1) {
            nbytes = recv(socket, recv_buffer, 1024 - 1, 0);
        } else {
            nbytes = -1;
        }

        if (nbytes == -1) {
            free(json_rpc_buffer_1);
            json_rpc_buffer_1 = NULL;
            vTaskDelay(1000 / portTICK_PERIOD_MS);
            return 0;
        }
        strncat(json_rpc_buffer_1, recv_buffer, nbytes);
        vTaskDelay(1);
    } while (!strstr(json_rpc_buffer_1, "\n"));

    // --- 关键修改：避免 strtok 导致的逻辑中断和冗余内存复制 ---

    char * newline_pos = strchr(json_rpc_buffer_1, '\n');

    // 1. 检查是否找到换行符
    if (newline_pos == NULL) {
        ESP_LOGE(TAG, "Subscribe response error: No newline found.");
        free(json_rpc_buffer_1);
        return 0;
    }

    // 2. 将第一个换行符替换为 \0，从而将第一个 JSON 消息隔离出来
    *newline_pos = '\0';

    // json_rpc_buffer_1 现在指向第一个完整的 JSON 消息
    char * line = json_rpc_buffer_1;

    ESP_LOGI(TAG, "subscribe result-> %s", line);

    // 4. 调用解析函数
    int result_result_1 = _parse_stratum_subscribe_result_message(line, extranonce, extranonce2_len);

    // 5. 释放接收缓冲区 (只需释放一次)
    free(json_rpc_buffer_1);

    return result_result_1;
}

int STRATUM_V1_suggest_difficulty(int socket, double difficulty)
{

    char difficulty_msg[BUFFER_SIZE];
    sprintf(difficulty_msg, "{\"id\": %d, \"method\": \"mining.suggest_difficulty\", \"params\": [0.001]}\n", send_uid++);
    debug_stratum_tx(difficulty_msg);
    write(socket, difficulty_msg, strlen(difficulty_msg));
    /* TODO: fix race condition with first mining.notify message
    char * line;
    line = get_main_socket_jsonstr(socket);

    ESP_LOGI(TAG, "Received result %s", line);

    free(line);
    */

    return 1;
}

int STRATUM_V1_authenticate(int socket, const char * username, const char * pass)
{

    char authorize_msg[BUFFER_SIZE];

    int sent_id = send_uid;

    sprintf(authorize_msg, "{\"id\": %d, \"method\": \"mining.authorize\", \"params\": [\"%s\", \"%s\"]}\n", send_uid++, username,
            pass);

    write(socket, authorize_msg, strlen(authorize_msg));

    return sent_id;
}
// 字节序转换函数（如果没有 __builtin_bswap32）
uint32_t swap_uint32(uint32_t val)
{
    return ((val >> 24) & 0xff) | ((val >> 8) & 0xff00) | ((val << 8) & 0xff0000) | ((val << 24) & 0xff000000);
}

void reverse_hex_string(const char * input, char * output, size_t len)
{
    if (len % 2 != 0) {
        // 奇数长度，直接复制
        strcpy(output, input);
        return;
    }

    // 每2个字符为一组进行反转
    for (size_t i = 0; i < len; i += 2) {
        output[len - i - 2] = input[i];
        output[len - i - 1] = input[i + 1];
    }
    output[len] = '\0';
}
/// @param socket Socket to write to
/// @param username The client’s user name.
/// @param jobid The job ID for the work being submitted.
/// @param ntime The hex-encoded time value use in the block header.
/// @param extranonce_2 The hex-encoded value of extra nonce 2.
/// @param nonce The hex-encoded nonce value to use in the block header.
int STRATUM_V1_submit_share(int socket, const char * username, const char * jobid, const char * extranonce_2, const uint32_t ntime,
                            const uint32_t nonce, const uint32_t version)
{
    char submit_msg[BUFFER_SIZE];
    int written_bytes;
    sprintf(submit_msg,
            "{\"id\": %d, \"method\": \"mining.submit\", \"params\": [\"%s\", \"%s\", \"%s\", \"%08lx\", \"%08lx\", \"%08lx\"]}\n",
            send_uid++, username, jobid, extranonce_2, ntime, nonce, version);

    written_bytes = write(socket, submit_msg, strlen(submit_msg));

    if (written_bytes <= 0) {
        if (errno == EINTR) {
            written_bytes = 0;
        } else if (errno == EPIPE) {
            return (-1);
        } else {
            return (-1);
        }
    }
    return written_bytes;
}
int STRATUM_V1_submit_share2(int socket, const char * username, const char * jobid, const char * extranonce_2, const uint32_t ntime,
                             const uint32_t nonce, const uint32_t version)
{
    char submit_msg[BUFFER_SIZE];
    int written_bytes;
    sprintf(submit_msg, "{\"id\": %d, \"method\": \"mining.submit\", \"params\": [\"%s\", \"%s\", \"%s\", \"%08lx\", \"%08lx\"]}\n",
            send_uid++, username, jobid, extranonce_2, ntime, nonce);

    written_bytes = write(socket, submit_msg, strlen(submit_msg));

    if (written_bytes <= 0) {
        if (errno == EINTR) {
            written_bytes = 0;
        } else if (errno == EPIPE) {
            return (-1);
        } else {
            return (-1);
        }
    }
    return written_bytes;
}
void STRATUM_V1_configure_version_rolling(int socket, uint32_t * version_mask)
{
    // Configure
    char configure_msg[BUFFER_SIZE * 2];
    sprintf(configure_msg,
            "{\"id\": %d, \"method\": \"mining.configure\", \"params\": [[\"version-rolling\"], {\"version-rolling.mask\": "
            "\"ffffffff\"}]}\n",
            send_uid++);

    debug_stratum_tx(configure_msg);
    write(socket, configure_msg, strlen(configure_msg));

    return;
}

static void debug_stratum_tx(const char * msg)
{
    ESP_LOGI(TAG, "tx: %s", msg);
}
