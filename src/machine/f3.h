#ifndef RD_F3_H
#define RD_F3_H
#include <stdint.h>
#include <stddef.h>
#include "romset.h"
#include "eeprom93c46.h"
#include "taito_en.h"

#ifdef __cplusplus
extern "C" {
#endif

#define F3_CPU_HZ        16000000
#define F3_REFRESH_X1000 58940      /* 58.94 Hz */
#define F3_FRAME_CYCLES  (F3_CPU_HZ / 58.94)

/* Sound hooks: the main bus calls these for 0xC00000..0xC007FF and the reset lines. */
typedef struct {
    uint8_t (*dpram_read8)(void *ctx, uint32_t off);
    void    (*dpram_write8)(void *ctx, uint32_t off, uint8_t v);
    void    (*reset_line)(void *ctx, int asserted);
    void    *ctx;
} f3_sound_hooks_t;

typedef struct {
    rd_romset_t rs;
    uint8_t wram[0x20000];
    uint8_t pal[0x8000];
    uint8_t spr[0x10000];
    uint8_t pf[0xC000];
    uint8_t text[0x2000];
    uint8_t chr[0x2000];
    uint8_t line[0x10000];
    uint8_t pivot[0x10000];
    uint8_t dpram[0x800];          /* used when no sound hooks are set */
    uint32_t vc[8];                /* 0x660000..0x66001C (control 0 / control 1) */
    f3_eeprom_t eeprom;
    f3_sound_hooks_t snd;
    taito_en_t *en;                /* sound board (68000 + ES5505 + ES5510) */
    int sound_cycle_carry;
    int frame_overshoot;           /* cycles the last frame ran past its budget, repaid by the next */
    /* host inputs, active low like the hardware; 1 = released */
    uint16_t in0;                  /* buttons/start/service/tilt (IN.0 low half) */
    uint16_t in1;                  /* joysticks P1/P2 in bits 0..7 (bits 8..15 must stay 1) */
    uint8_t  coin_pins;            /* bits 4..7 = COIN1..4, bit1 = service switch; 1 = released */
    uint16_t coin_word[2];
    uint16_t timer_ctl;
    /* run state */
    int irq3_pending_cycles;
    uint64_t frame;
    long long native_charged;      /* cycles charged by native calls since the last timeslice accounting */
    long long cycles_total;        /* CPU cycles run in completed timeslices */
    uint32_t last_pc_sample;
    int unmapped_log;
    long long wd_left;             /* watchdog: CPU cycles until a soft reset (armed by the first kick) */
    int wd_enabled;
    void (*mmio_hook)(uint32_t addr, uint8_t v);   /* called for every byte written outside RAM/ROM (native verify) */
    uint32_t break_pc;             /* debug: stop f3_run_frame when the PC reaches this (0 = off) */
    int break_hit;
} f3_machine_t;

int  f3_init(f3_machine_t *m, const char *zip_path, char *err, size_t err_size);
void f3_free(f3_machine_t *m);
long long f3_cycles_now(void);                /* monotonic, valid inside Musashi callbacks */
void f3_reset(f3_machine_t *m);               /* power-on: clears RAM */
void f3_soft_reset(f3_machine_t *m);          /* watchdog reset: CPU + sound board, RAM kept */
int  f3_audio_pending(const f3_machine_t *m);   /* sound frames produced but not yet drained */
int  f3_audio_render(f3_machine_t *m, int16_t *stereo, int frames); /* interleaved L/R at EN_OUTPUT_HZ */
void f3_run_frame(f3_machine_t *m);           /* ~16 MHz / 58.94 Hz of CPU time, IRQ2 then IRQ3 */
/* Bus accessors and RAM lookup for the native layer. f3_ram_ptr returns NULL outside RAM/ROM. */
uint8_t  f3_bus_rd8(f3_machine_t *m, uint32_t a);
void     f3_bus_wr8(f3_machine_t *m, uint32_t a, uint8_t v);
uint8_t *f3_ram_ptr(f3_machine_t *m, uint32_t a);

int  f3_eeprom_load(f3_machine_t *m, const char *path);
int  f3_eeprom_save(const f3_machine_t *m, const char *path);

#ifdef __cplusplus
}
#endif
#endif
