/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#include "global_function.h"
#include "esp_log.h"
#include "esp_system.h"
#include <string.h>

static const char * TAG = "BitDsk_GloFun";

char * shenqing_neicun(int daxiao)
{
    char * caches_str = malloc(daxiao);
    memset(caches_str, 0, daxiao);
    return caches_str;
}

void shifang_neicun(char * caches_str)
{
    if (caches_str != NULL) {
        free(caches_str);
        caches_str = NULL;
    }
}
