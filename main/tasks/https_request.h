/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#ifndef HTTPSREQ_H_
#define HTTPSREQ_H_

#include <stdbool.h>
typedef struct
{
    char * tianqi_api_miyao;
    char * mycity;
    // tianqi
    int wendudanwei; // 0   1:C   2:F
    char tianqitext[60];
    char tianqiwendu[20];
    int tianqicode;     // tianqi code
    int pre_tianqicode; // baocun shangyici de code
    // shizhong
    char * ntpserver;
    char * shiqu; // sntp shiqu

    // Accuweather city code
    bool isdaytime; // 白天黑夜

} BitDskStructTianqi;

void https_tianqi_init(BitDskStructTianqi * module);
void cJSON_parse_tianqi(char * text, BitDskStructTianqi * module);
void BitDsk_https_task(void * pvParameters);

void BitDsk_clock_install(void * pvParameters);

#endif /* HTTPSREQ_H_ */
