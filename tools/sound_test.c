// SPDX-License-Identifier: MIT
#include "m68k.h"
#include "romset.h"
#include "taito_en.h"

#include <inttypes.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

unsigned m68k_read_memory_8(unsigned a) { return en_musashi_bus.read8(en_musashi_active(), a); }
unsigned m68k_read_memory_16(unsigned a) { return en_musashi_bus.read16(en_musashi_active(), a); }
unsigned m68k_read_memory_32(unsigned a) { return en_musashi_bus.read32(en_musashi_active(), a); }
void m68k_write_memory_8(unsigned a, unsigned d) { en_musashi_bus.write8(en_musashi_active(), a, d); }
void m68k_write_memory_16(unsigned a, unsigned d) { en_musashi_bus.write16(en_musashi_active(), a, d); }
void m68k_write_memory_32(unsigned a, unsigned d) { en_musashi_bus.write32(en_musashi_active(), a, d); }
void m68k_write_memory_32_pd(unsigned a, unsigned d) { en_musashi_bus.write32_pd(en_musashi_active(), a, d); }

typedef struct {
    FILE *file;
    uint32_t frames;
} wave_t;

static uint32_t le(const unsigned char *bytes, unsigned count)
{
    uint32_t result = 0;
    for (unsigned i = 0; i < count; i++)
        result |= (uint32_t)bytes[i] << (8 * i);
    return result;
}

static int wave_read_header(wave_t *wave)
{
    unsigned char chunk[16];
    if (fread(chunk, 1, 12, wave->file) != 12 ||
        memcmp(chunk, "RIFF", 4) || memcmp(chunk + 8, "WAVE", 4))
        return 0;
    int valid_format = 0;
    while (fread(chunk, 1, 8, wave->file) == 8) {
        uint32_t size = le(chunk + 4, 4);
        if (!memcmp(chunk, "data", 4)) {
            wave->frames = size / 4;
            return valid_format && size && size % 4 == 0;
        }
        uint64_t skip = (uint64_t)size + (size & 1);
        if (!memcmp(chunk, "fmt ", 4)) {
            if (size < 16 || fread(chunk, 1, 16, wave->file) != 16)
                return 0;
            valid_format = le(chunk, 2) == 1 && le(chunk + 2, 2) == 2 &&
                           le(chunk + 4, 4) == EN_OUTPUT_HZ && le(chunk + 14, 2) == 16;
            skip -= 16;
        }
        if (skip > LONG_MAX || fseek(wave->file, (long)skip, SEEK_CUR))
            return 0;
    }
    return 0;
}

static void write_le(unsigned char *bytes, uint32_t value, unsigned count)
{
    for (unsigned i = 0; i < count; i++)
        bytes[i] = value >> (8 * i);
}

static int wave_write_header(FILE *file, uint32_t frames)
{
    if (frames > (UINT32_MAX - 36) / 4)
        return 0;
    unsigned char header[44] = {
        'R','I','F','F', 0,0,0,0, 'W','A','V','E', 'f','m','t',' ',
        16,0,0,0, 1,0, 2,0, 0,0,0,0, 0,0,0,0, 4,0, 16,0, 'd','a','t','a'
    };
    write_le(header + 4, 36 + frames * 4, 4);
    write_le(header + 24, EN_OUTPUT_HZ, 4);
    write_le(header + 28, EN_OUTPUT_HZ * 4, 4);
    write_le(header + 40, frames * 4, 4);
    return fwrite(header, 1, sizeof header, file) == sizeof header;
}

typedef struct {
    uint64_t cycle;
    unsigned address, data;
} event_t;

static int next_event(FILE *file, event_t *event)
{
    char line[128];
    uint64_t previous = event->cycle;
    while (fgets(line, sizeof line, file)) {
        if (line[0] == '#' || line[0] == '\n')
            continue;
        long double seconds;
        unsigned frame;
        char extra;
        if (sscanf(line, "%Lf %u %x %x %c", &seconds, &frame, &event->address, &event->data, &extra) != 4 ||
            !isfinite(seconds) || seconds < 0 || seconds > (UINT64_MAX / EN_CPU_HZ) ||
            event->data > 255 || !((event->address >= 0xc00000 && event->address <= 0xc007ff) ||
            event->address == 0xc80000 || event->address == 0xc80100))
            return -1;
        event->cycle = (uint64_t)(seconds * EN_CPU_HZ + 0.5L);
        return event->cycle >= previous ? 1 : -1;
    }
    return ferror(file) ? -1 : 0;
}

typedef struct {
    double sum_a, sum_b, square_a, square_b, cross, square_error;
    uint64_t count;
} metrics_t;

static void measure(metrics_t *metric, int actual, int expected)
{
    double delta = (double)actual - expected;
    metric->sum_a += actual;
    metric->sum_b += expected;
    metric->square_a += (double)actual * actual;
    metric->square_b += (double)expected * expected;
    metric->cross += (double)actual * expected;
    metric->square_error += delta * delta;
    metric->count++;
}

static void report(const char *channel, const metrics_t *m)
{
    double n = (double)m->count;
    double variance_a = m->square_a - m->sum_a * m->sum_a / n;
    double variance_b = m->square_b - m->sum_b * m->sum_b / n;
    double covariance = m->cross - m->sum_a * m->sum_b / n;
    printf("%s RMS error %.2f PCM units, replay RMS %.2f, MAME RMS %.2f, Pearson r ",
           channel, sqrt(m->square_error / n), sqrt(m->square_a / n), sqrt(m->square_b / n));
    if (variance_a > 0 && variance_b > 0)
        printf("%.6f\n", covariance / sqrt(variance_a * variance_b));
    else
        puts("undefined (silent or constant channel)");
}

static int replay(taito_en_t *en, FILE *commands, const wave_t *reference, FILE *output)
{
    enum { BLOCK = 512 };
    event_t event = {0};
    int state = next_event(commands, &event);
    if (state <= 0) {
        fputs("Empty or invalid command log\n", stderr);
        return 0;
    }
    unsigned events = 0;
    unsigned rendered = 0;
    uint64_t cycle = 0;
    metrics_t metrics[2] = {0};
    if (!wave_write_header(output, reference->frames))
        return 0;
    while (rendered < reference->frames) {
        int frames = reference->frames - rendered < BLOCK ? (int)(reference->frames - rendered) : BLOCK;
        int16_t pcm[2 * BLOCK];
        unsigned char expected[4 * BLOCK], actual[4 * BLOCK];
        int ready = 0;
        while (ready < frames) {
            uint64_t end = cycle + ((uint64_t)(frames - ready) * EN_CPU_HZ + EN_OUTPUT_HZ - 1) / EN_OUTPUT_HZ;
            if (state > 0 && event.cycle < end)
                end = event.cycle;
            if (end > cycle) {
                int cycles = (int)(end - cycle);
                if (en_run(en, cycles) != cycles)
                    return 0;
                cycle = end;
            }
            while (state > 0 && event.cycle == cycle) {
                if (event.address >= 0xc80000)
                    en_set_reset(en, event.address == 0xc80100);
                else
                    en_dpram_write8(en, event.address - 0xc00000, (uint8_t)event.data);
                events++;
                state = next_event(commands, &event);
            }
            if (state < 0) {
                fprintf(stderr, "Invalid command log after record %u\n", events);
                return 0;
            }
            ready += en_render(en, pcm + 2 * ready, frames - ready);
        }
        if (fread(expected, 4, frames, reference->file) != (unsigned)frames)
            return 0;
        for (int i = 0; i < 2 * frames; i++) {
            int16_t sample = (int16_t)le(expected + 2 * i, 2);
            write_le(actual + 2 * i, (uint16_t)pcm[i], 2);
            measure(&metrics[i & 1], pcm[i], sample);
        }
        if (fwrite(actual, 4, frames, output) != (unsigned)frames)
            return 0;
        rendered += frames;
    }
    printf("Replayed %u writes, compared %u stereo frames at %d Hz\n", events, rendered, EN_OUTPUT_HZ);
    report("Left ", &metrics[0]);
    report("Right", &metrics[1]);
    return events && metrics[0].square_a > 0 && metrics[1].square_a > 0 &&
           metrics[0].square_b > 0 && metrics[1].square_b > 0;
}

int main(int argc, char **argv)
{
    if (argc != 5) {
        fprintf(stderr, "Usage: %s elvactr.zip commands.txt mame.wav replay.wav\n", argv[0]);
        return 2;
    }
    if (!strcmp(argv[4], argv[1]) || !strcmp(argv[4], argv[2]) || !strcmp(argv[4], argv[3])) {
        fputs("Replay output must use a separate path\n", stderr);
        return 2;
    }
    rd_romset_t rom;
    char error[256];
    if (rd_romset_load(&rom, argv[1], error, sizeof error)) {
        fprintf(stderr, "ROM load failed: %s\n", error);
        return 1;
    }

    m68k_init();
    m68k_set_cpu_type(M68K_CPU_TYPE_68EC020);
    m68k_set_reg(M68K_REG_D0, 0x5a123456);
    taito_en_t *en = en_create(rom.audiocpu, rom.ensoniq);
    FILE *commands = fopen(argv[2], "r");
    wave_t reference = { .file = fopen(argv[3], "rb") };
    FILE *output = NULL;
    int ok = en && commands && reference.file && wave_read_header(&reference);
    if (ok) {
        output = fopen(argv[4], "wb");
        ok = output && replay(en, commands, &reference, output);
    }
    if (en_musashi_active() || m68k_get_reg(NULL, M68K_REG_D0) != 0x5a123456 ||
        m68k_get_reg(NULL, M68K_REG_CPU_TYPE) != M68K_CPU_TYPE_68EC020) {
        fputs("Sound CPU contaminated the caller's Musashi context\n", stderr);
        ok = 0;
    }
    if (output && fclose(output)) ok = 0;
    if (reference.file) fclose(reference.file);
    if (commands) fclose(commands);
    en_destroy(en);
    rd_romset_free(&rom);
    if (!ok)
        fputs("Replay failed: check the command log, audio signal and 48 kHz stereo PCM WAV paths\n", stderr);
    return ok ? 0 : 1;
}
