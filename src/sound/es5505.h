// SPDX-License-Identifier: BSD-3-Clause
// Copyright Aaron Giles (MAME ES5506/ES5505 reference).
#ifndef RD_ES5505_H
#define RD_ES5505_H

#include <stdint.h>

typedef struct {
    uint16_t control, frequency, k1, k2;
    uint8_t volume[2];
    uint32_t start, end, accum;
    int32_t history[6];
} es5505_voice_t;

typedef struct {
    const uint8_t *rom;
    es5505_voice_t voice[32];
    uint16_t volume[256];
    uint16_t mode;
    uint8_t page, active, irq_vector;
    uint8_t bank[32];
} es5505_t;

void es5505_init(es5505_t *es, const uint8_t *rom);
uint16_t es5505_read(es5505_t *es, unsigned reg);
void es5505_write(es5505_t *es, unsigned reg, uint16_t data, uint16_t mask);
void es5505_sample(es5505_t *es, int32_t output[8]);

#endif
