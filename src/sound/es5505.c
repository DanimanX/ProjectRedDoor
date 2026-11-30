// SPDX-License-Identifier: BSD-3-Clause
// Copyright Aaron Giles (MAME ES5506/ES5505 reference).
#include "es5505.h"
#include <stdbool.h>

enum {
    STOP = 3, LOOP = 8, BIDIR = 16, IRQ_ENABLE = 32, REVERSE = 64,
    IRQ_PENDING = 128, LP3 = 0x400, LP4 = 0x800,
    FRACTION = 512, ACC_MASK = 0x1fffffff
};

enum { O4, O3, O3_PREVIOUS, O2, O2_PREVIOUS, O1 };

void es5505_init(es5505_t *es, const uint8_t *rom)
{
    es->rom = rom;
    es->active = 31;
    es->irq_vector = 0x80;
    for (unsigned i = 0; i < 32; i++) {
        es->voice[i].control = STOP;
        es->voice[i].volume[0] = es->voice[i].volume[1] = 0x80;
    }
    for (unsigned i = 0; i < 256; i++)
        es->volume[i] = ((16 | (i & 15)) << 11) >> (16 - (i >> 4));
}

static int16_t read_pcm(const es5505_t *es, unsigned voice, unsigned word)
{
    unsigned offset = (es->bank[voice] << 21) | ((word & 0xfffff) << 1);
    return (int16_t)((es->rom[offset] << 8) | es->rom[offset + 1]);
}

uint16_t es5505_read(es5505_t *es, unsigned reg)
{
    unsigned index = es->page & 31;
    es5505_voice_t *voice = &es->voice[index];
    switch (reg) {
    case 13: return es->active;
    case 14: {
        uint8_t vector = es->irq_vector;
        es->irq_vector = 0x80;
        return vector;
    }
    case 15: return es->page;
    }
    if (es->page >= 0x40)
        return reg == 8 ? es->mode | 0x07f8 : 0;
    if (reg == 0)
        return voice->control | 0xf000;
    if (es->page >= 0x20) {
        /* F3 firmware reads raw sample ROM through the stopped voice's O1. */
        if (reg == 6 && (voice->control & STOP))
            voice->history[O1] = read_pcm(es, index, voice->accum / FRACTION);
        return reg <= 6 ? (uint16_t)voice->history[reg - 1] : 0;
    }
    switch (reg) {
    case 1: return voice->frequency;
    case 2: return voice->start >> 16;
    case 3: return voice->start;
    case 4: return voice->end >> 16;
    case 5: return voice->end;
    case 6: return voice->k2;
    case 7: return voice->k1;
    case 8: return voice->volume[0] << 8;
    case 9: return voice->volume[1] << 8;
    case 10: return voice->accum >> 16;
    case 11: return voice->accum;
    default: return 0;
    }
}

static uint32_t merge(uint32_t prev, uint32_t data, uint32_t mask)
{
    return (prev & ~mask) | (data & mask);
}

void es5505_write(es5505_t *es, unsigned reg, uint16_t data, uint16_t mask)
{
    es5505_voice_t *voice = &es->voice[es->page & 31];
    switch (reg) {
    case 13: if (mask & 0xff) es->active = data & 31; return;
    case 14: return;
    case 15: if (mask & 0xff) es->page = data & 0x7f; return;
    }
    if (es->page >= 0x40) {
        if (reg == 8)
            es->mode = merge(es->mode, data, mask & 0xf807);
        return;
    }
    if (reg == 0) {
        voice->control = merge(voice->control, data, mask & 0x0fff);
        return;
    }
    if (es->page >= 0x20) {
        if (reg <= 6) {
            int32_t *history = &voice->history[reg - 1];
            uint32_t merged = merge((uint32_t)*history, data, mask);
            *history = (mask & 0xff00) ? (int16_t)merged : (int32_t)merged;
        }
        return;
    }
    switch (reg) {
    case 1: voice->frequency = merge(voice->frequency, data, mask & 0xfffe); break;
    case 2: voice->start = merge(voice->start, (uint32_t)data << 16, (uint32_t)(mask & 0x1fff) << 16); break;
    case 3: voice->start = merge(voice->start, data, mask & 0xffe0); break;
    case 4: voice->end = merge(voice->end, (uint32_t)data << 16, (uint32_t)(mask & 0x1fff) << 16); break;
    case 5: voice->end = merge(voice->end, data, mask & 0xffe0); break;
    case 6: voice->k2 = merge(voice->k2, data, mask & 0xfff0); break;
    case 7: voice->k1 = merge(voice->k1, data, mask & 0xfff0); break;
    case 8:
    case 9: if (mask & 0xff00) voice->volume[reg - 8] = data >> 8; break;
    case 10: voice->accum = merge(voice->accum, (uint32_t)data << 16, (uint32_t)(mask & 0x1fff) << 16); break;
    case 11: voice->accum = merge(voice->accum, data, mask); break;
    }
}

static int32_t lowpass(int32_t sample, int32_t previous, uint16_t k)
{
    return previous + (int64_t)(k >> 4) * (sample - (int64_t)previous) / 4096;
}

static int32_t highpass(int32_t sample, int32_t previous, int32_t previous_input, uint16_t k)
{
    return sample - (int64_t)previous_input + (int64_t)(k >> 4) * previous / 8192 + previous / 2;
}

static int32_t filter(es5505_voice_t *voice, int32_t sample)
{
    int32_t *p = voice->history;
    p[O1] = lowpass(sample, p[O1], voice->k1);
    p[O2_PREVIOUS] = p[O2];
    p[O2] = lowpass(p[O1], p[O2], voice->k1);
    p[O3_PREVIOUS] = p[O3];
    if (voice->control & (LP3 | LP4))
        p[O3] = lowpass(p[O2], p[O3], voice->control & LP3 ? voice->k1 : voice->k2);
    else
        p[O3] = highpass(p[O2], p[O3], p[O2_PREVIOUS], voice->k2);
    if (voice->control & LP4)
        p[O4] = lowpass(p[O3], p[O4], voice->k2);
    else
        p[O4] = highpass(p[O3], p[O4], p[O3_PREVIOUS], voice->k2);
    return p[O4];
}

static void advance_voice(es5505_voice_t *voice)
{
    bool reverse = (voice->control & REVERSE) != 0;
    uint32_t step = voice->frequency / 2;
    uint32_t accum = (voice->accum + (reverse ? -step : step)) & ACC_MASK;
    uint32_t boundary = reverse ? voice->start : voice->end;
    if (reverse ? accum < boundary : accum > boundary) {
        if (voice->control & IRQ_ENABLE)
            voice->control |= IRQ_PENDING;
        if (!(voice->control & LOOP))
            voice->control |= 1;
        else if (voice->control & BIDIR) {
            accum = (2 * boundary - accum) & ACC_MASK;
            voice->control ^= REVERSE;
        } else {
            uint32_t restart = reverse ? voice->end : voice->start;
            accum = (restart + accum - boundary) & ACC_MASK;
        }
    }
    voice->accum = accum;
}

void es5505_sample(es5505_t *es, int32_t output[8])
{
    for (unsigned i = 0; i < 8; i++)
        output[i] = 0;
    for (unsigned index = 0; index <= es->active; index++) {
        es5505_voice_t *voice = &es->voice[index];
        if (!(voice->control & STOP)) {
            unsigned word = voice->accum / FRACTION;
            int32_t frac = voice->accum % FRACTION;
            int32_t sample = (read_pcm(es, index, word) * (FRACTION - frac) +
                              read_pcm(es, index, word + 1) * frac) >> 9;
            sample = filter(voice, sample);
            unsigned channel = (voice->control >> 7) & 6;
            for (unsigned side = 0; side < 2; side++)
                output[channel + side] += (int64_t)sample * es->volume[voice->volume[side]] >> 11;
            advance_voice(voice);
        }
        if ((es->irq_vector & 0x80) && (voice->control & IRQ_PENDING)) {
            es->irq_vector = index;
            voice->control &= ~IRQ_PENDING;
        }
    }
}
