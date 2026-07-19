/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#include "work_queue.h"
#include "esp_log.h"

static const char * TAG = "BitDsk_WorkQueue";

void queue_init(work_queue * queue)
{
    queue->head = 0;
    queue->tail = 0;
    queue->count = 0;

    // 使用 FreeRTOS 同步原语
    queue->mutex = xSemaphoreCreateMutex();
    queue->not_empty = xSemaphoreCreateBinary();
    queue->not_full = xSemaphoreCreateBinary();

    // 初始信号量状态
    xSemaphoreGive(queue->not_full); // 开始时队列不满
}

void queue_enqueue(work_queue * queue, void * new_work)
{
    if (xSemaphoreTake(queue->mutex, portMAX_DELAY) == pdTRUE) {
        // 等待队列不满
        while (queue->count == QUEUE_SIZE) {
            xSemaphoreGive(queue->mutex); // 先释放互斥锁
            xSemaphoreTake(queue->not_full, portMAX_DELAY);
            xSemaphoreTake(queue->mutex, portMAX_DELAY);
        }

        queue->buffer[queue->tail] = new_work;
        queue->tail = (queue->tail + 1) % QUEUE_SIZE;
        queue->count++;

        // 通知等待的消费者
        if (queue->count == 1) {
            xSemaphoreGive(queue->not_empty);
        }

        xSemaphoreGive(queue->mutex);
    }
}

void * queue_dequeue(work_queue * queue)
{
    void * next_work = NULL;

    if (xSemaphoreTake(queue->mutex, portMAX_DELAY) == pdTRUE) {
        // 等待队列不空
        while (queue->count == 0) {
            xSemaphoreGive(queue->mutex); // 先释放互斥锁
            xSemaphoreTake(queue->not_empty, portMAX_DELAY);
            xSemaphoreTake(queue->mutex, portMAX_DELAY);
        }

        next_work = queue->buffer[queue->head];
        queue->head = (queue->head + 1) % QUEUE_SIZE;
        queue->count--;

        // 通知等待的生产者
        if (queue->count == QUEUE_SIZE - 1) {
            xSemaphoreGive(queue->not_full);
        }

        xSemaphoreGive(queue->mutex);
    }

    return next_work;
}

void queue_clear(work_queue * queue)
{
    if (xSemaphoreTake(queue->mutex, portMAX_DELAY) == pdTRUE) {
        while (queue->count > 0) {
            struct_mining_notify * next_work = queue->buffer[queue->head];
            STRATUM_V1_free_mining_notify(next_work);
            queue->head = (queue->head + 1) % QUEUE_SIZE;
            queue->count--;
        }

        // 清空后通知生产者可以继续
        xSemaphoreGive(queue->not_full);
        xSemaphoreGive(queue->mutex);
    }
}

void ASIC_jobs_queue_clear(work_queue * queue)
{
    if (xSemaphoreTake(queue->mutex, portMAX_DELAY) == pdTRUE) {
        while (queue->count > 0) {
            bm_job * next_work = queue->buffer[queue->head];
            if (next_work) {
                free(next_work);
            }

            queue->head = (queue->head + 1) % QUEUE_SIZE;
            queue->count--;
        }

        // 清空后通知生产者可以继续
        xSemaphoreGive(queue->not_full);
        xSemaphoreGive(queue->mutex);
    }
}
void ASIC_jobs_queue_clear_n(work_queue * queue)
{
    if (xSemaphoreTake(queue->mutex, portMAX_DELAY) == pdTRUE) {
        while (queue->count > 0) {

            queue->head = (queue->head + 1) % QUEUE_SIZE;
            queue->count--;
        }

        // 清空后通知生产者可以继续
        xSemaphoreGive(queue->not_full);
        xSemaphoreGive(queue->mutex);
    }
}
