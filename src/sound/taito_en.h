// SPDX-License-Identifier: MIT
#ifndef RD_TAITO_EN_H
#define RD_TAITO_EN_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    EN_CPU_HZ = 15238090,
    EN_OUTPUT_HZ = 48000,
    EN_DPRAM_SIZE = 2048,
    EN_PROGRAM_ROM_SIZE = 0x180000,
    EN_SAMPLE_ROM_SIZE = 0x800000
};

typedef struct taito_en taito_en_t;

/* ROM buffers are borrowed for the life of the board. The CPU starts held in reset. */
taito_en_t *en_create(const uint8_t program_rom[EN_PROGRAM_ROM_SIZE],
                      const uint8_t sample_rom[EN_SAMPLE_ROM_SIZE]);
void en_destroy(taito_en_t *en);
/* Optional per-component timing (RD_PROF=1, dev aid): ns spent in 0 main CPU, 1 en_run (all), 2 sound CPU, 3 sync_audio (all),
   4 ES5505, 5 ES5510. Counters are only touched when rd_prof_on is set. */
extern int rd_prof_on;
extern unsigned long long rd_prof_ns[8];
unsigned long long rd_prof_now(void);
int en_run(taito_en_t *en, int cycles);
void en_set_reset(taito_en_t *en, bool asserted);
uint8_t en_dpram_read8(taito_en_t *en, unsigned offset);
void en_dpram_write8(taito_en_t *en, unsigned offset, uint8_t data);
/* Drain up to frames interleaved signed 16-bit stereo frames at EN_OUTPUT_HZ. */
int en_render(taito_en_t *en, int16_t *stereo, int frames);
/* Frames produced by the board and not yet drained by en_render (ring holds 65536). */
int en_audio_pending(const taito_en_t *en);

typedef struct en_musashi_bus {
    unsigned (*read8)(taito_en_t *en, unsigned address);
    unsigned (*read16)(taito_en_t *en, unsigned address);
    unsigned (*read32)(taito_en_t *en, unsigned address);
    void (*write8)(taito_en_t *en, unsigned address, unsigned data);
    void (*write16)(taito_en_t *en, unsigned address, unsigned data);
    void (*write32)(taito_en_t *en, unsigned address, unsigned data);
    void (*write32_pd)(taito_en_t *en, unsigned address, unsigned data);
} en_musashi_bus_t;

/* The main machine owns all m68k_*_memory symbols and dispatches through
   this table when en_musashi_active() returns a board. */
extern const en_musashi_bus_t en_musashi_bus;
taito_en_t *en_musashi_active(void);

#ifdef __cplusplus
}
#endif
#endif
