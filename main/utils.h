/*
 * SPDX-FileCopyrightText: 2026 Bitdsk
 * SPDX-License-Identifier: MIT
 */
#ifndef STRATUM_UTILS_H
#define STRATUM_UTILS_H

#include <stddef.h>
#include <stdint.h>

size_t bin2hex(const uint8_t * buf, size_t buflen, char * hex, size_t hexlen);

void flip80bytes(void * dest_p, const void * src_p);
void flip32bytes(void * dest_p, const void * src_p);

size_t hex2bin(const char * hex, uint8_t * bin, size_t bin_len);

void print_hex(const uint8_t * b, size_t len, const size_t in_line, const char * prefix);

char * double_sha256(const char * hex_string);

uint8_t * double_sha256_bin(const uint8_t * data, const size_t data_len);

void single_sha256_bin(const uint8_t * data, const size_t data_len, uint8_t * dest);

int swap_endian_words(const char * hex_str, uint8_t * output, size_t output_size);

void reverse_bytes(uint8_t * data, size_t len);

void prettyHex(unsigned char * buf, int len);

uint32_t flip32(uint32_t val);

#endif // STRATUM_UTILS_H
