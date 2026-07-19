/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#ifndef WORK_QUEUE_H
#define WORK_QUEUE_H

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mining.h"

#define QUEUE_SIZE 6

typedef struct
{
    void * buffer[QUEUE_SIZE];
    int head;
    int tail;
    int count;
    SemaphoreHandle_t mutex;
    SemaphoreHandle_t not_empty;
    SemaphoreHandle_t not_full;
} work_queue;

void queue_init(work_queue * queue);
void queue_enqueue(work_queue * queue, void * new_work);
void ASIC_jobs_queue_clear(work_queue * queue);
void ASIC_jobs_queue_clear_n(work_queue * queue);
void * queue_dequeue(work_queue * queue);
void queue_clear(work_queue * queue);

#endif // WORK_QUEUE_H
