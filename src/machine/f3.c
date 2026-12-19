/* Taito F3 main board: 68EC020 bus (MAME taito_f3.cpp f3_map), IRQ2/IRQ3, I/O ports, EEPROM. */
#include "f3.h"
#include "m68k.h"
#ifdef RD_NATIVE
#include "f3_native.h"
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static f3_machine_t *G;  /* Musashi callbacks are global */

/* RD_WTRACE=prefix: log every Work RAM write as "gameclock,addr,value,writer" to prefix.csv.
   The game clock is the word at 0x400142, so two runs that reach the same game state can be
   compared write for write even when the host frame numbers differ. */
static FILE *wtrace;
static int wtrace_on = -1;
static int wtrace_prev_clock, wtrace_phase;   /* the game clock restarts between phases */

void f3_wtrace_byte(uint32_t a, uint8_t v, const char *writer) {
    if (wtrace_on < 0) {
        const char *e = getenv("RD_WTRACE");
        wtrace_on = 0;
        if (e) {
            char name[1024];
            snprintf(name, sizeof name, "%s.csv", e);
            wtrace = fopen(name, "w");
            if (wtrace) { fprintf(wtrace, "seq,clock,addr,value,writer\n"); wtrace_on = 1; }
        }
    }
    if (!wtrace_on || !wtrace) return;
    if (a < 0x400000u || a >= 0x440000u) return;
    /* RD_WTRACE_ADDR="lo-hi" keeps the file small: only writes inside that window are logged. */
    static uint32_t lo = 0, hi = 0xFFFFFFFFu;
    static int ranged = -1;
    if (ranged < 0) {
        const char *e = getenv("RD_WTRACE_ADDR");
        ranged = (uint32_t)(e && sscanf(e, "%x-%x", &lo, &hi) == 2);
    }
    if (ranged && (a < lo || a > hi)) return;
    static unsigned long seq;
    unsigned clock = (unsigned)((G->wram[0x142] << 8) | G->wram[0x143]);
    if (clock + 4u < (unsigned)wtrace_prev_clock) wtrace_phase++;   /* counter restarted */
    wtrace_prev_clock = (int)clock;
    fprintf(wtrace, "%lu,%d.%u,%06X,%02X,%s\n", seq++, wtrace_phase, clock, a, v, writer);
}

/* RD_WATCH_RD="start-end" (hex): log reads in that range with the reading PC. Debug aid. */
static uint32_t wrd_lo = 0xFFFFFFFFu, wrd_hi = 0;
static int wrd_on = -1;

/* RD_WATCH="start-end" (hex): log every write in that range with the writing PC. Debug aid. */
static uint32_t watch_lo = 0xFFFFFFFFu, watch_hi = 0;
static int watch_on = -1;
static void watch_init(void) {
    const char *e = getenv("RD_WATCH");
    watch_on = 0;
    if (e && sscanf(e, "%x-%x", &watch_lo, &watch_hi) == 2) watch_on = 1;
}
uint8_t *f3_ram_ptr(f3_machine_t *m, uint32_t a);

/* ---------------------------------------------------------------- I/O ports */

static uint8_t eepromin(const f3_machine_t *m) {
    /* bit0 DO, bit1 service, bit2/3 unused (high), bits4..7 coins */
    uint8_t v = (uint8_t)(m->coin_pins | 0x0C);
    v = (uint8_t)((v & 0xFE) | (rd_eeprom_do(&m->eeprom) & 1));
    return v;
}

static uint32_t io_read32(f3_machine_t *m, uint32_t word) {
    switch (word) {
    case 0: { uint32_t e = eepromin(m); return (e << 24) | (e << 16) | m->in0; }
    case 1: return ((uint32_t)m->coin_word[0] << 16) | 0xFF00u | (m->in1 & 0xFF);
    case 2: return 0xFFFF0000u;  /* analog 1 (idle, dial at 0) */
    case 3: return 0xFFFF0000u;
    case 4: return 0xFFFFFFFFu;  /* players 3/4 */
    case 5: return ((uint32_t)m->coin_word[1] << 16) | 0x0000FF00u | 0xFFu;
    }
    return 0xFFFFFFFFu;
}

static void io_write8(f3_machine_t *m, uint32_t a, uint8_t v) {
    uint32_t word = (a >> 2) & 7, lane = a & 3;
    if (word == 1 && lane < 2) { /* coin counters/lockouts, readable back in IN.1 high half */
        m->coin_word[0] = (uint16_t)((m->coin_word[0] & (lane ? 0xFF00 : 0x00FF)) | (lane ? v : v << 8));
    } else if (word == 5 && lane < 2) {
        m->coin_word[1] = (uint16_t)((m->coin_word[1] & (lane ? 0xFF00 : 0x00FF)) | (lane ? v : v << 8));
    } else if (word == 4 && lane == 3) {
        f3_eeprom_write_pins(&m->eeprom, v);
    } else if (word == 0) {
        m->wd_enabled = 1;
        m->wd_left = 3LL * F3_CPU_HZ;   /* MAME default watchdog period: 3 s */
        if (getenv("RD_TRACE_RESET")) fprintf(stderr, "watchdog kick at frame %llu\n", (unsigned long long)m->frame);
    }
}

/* ---------------------------------------------------------------- bus */

static uint8_t rd8(f3_machine_t *m, uint32_t a) {
    a &= 0xFFFFFF;
    if (wrd_on < 0) { const char *e = getenv("RD_WATCH_RD"); wrd_on = 0;
                      if (e && sscanf(e, "%x-%x", &wrd_lo, &wrd_hi) == 2) wrd_on = 1; }
    if (wrd_on && a >= wrd_lo && a <= wrd_hi)
        fprintf(stderr, "R %06X pc=%06X frame=%llu\n", a,
                (unsigned)m68k_get_reg(NULL, M68K_REG_PC), (unsigned long long)m->frame);
    if (a < 0x200000) return m->rs.maincpu[a];
    if (a >= 0x400000 && a < 0x440000) return m->wram[a & 0x1FFFF];
    if (a >= 0x440000 && a < 0x448000) return m->pal[a - 0x440000];
    if (a >= 0x4A0000 && a < 0x4A0020) {
        uint32_t w = io_read32(m, (a >> 2) & 7);
        return (uint8_t)(w >> ((3 - (a & 3)) * 8));
    }
    if (a >= 0x600000 && a < 0x610000) return m->spr[a - 0x600000];
    if (a >= 0x610000 && a < 0x61C000) return m->pf[a - 0x610000];
    if (a >= 0x61C000 && a < 0x61E000) return m->text[a - 0x61C000];
    if (a >= 0x61E000 && a < 0x620000) return m->chr[a - 0x61E000];
    if (a >= 0x620000 && a < 0x630000) return m->line[a - 0x620000];
    if (a >= 0x630000 && a < 0x640000) return m->pivot[a - 0x630000];
    if (a >= 0xC00000 && a < 0xC00800) {
        if (m->snd.dpram_read8) return m->snd.dpram_read8(m->snd.ctx, a - 0xC00000);
        return m->dpram[a - 0xC00000];
    }
    if (m->unmapped_log < 20) {
        m->unmapped_log++;
        fprintf(stderr, "f3: read unmapped %06X pc=%06X\n", a, (unsigned)m68k_get_reg(NULL, M68K_REG_PC));
    }
    return 0;
}

static void wr8(f3_machine_t *m, uint32_t a, uint8_t v) {
    a &= 0xFFFFFF;
    if (watch_on < 0) watch_init();
    if (watch_on && a >= watch_lo && a <= watch_hi)
        fprintf(stderr, "W %06X=%02X pc=%06X frame=%llu a7=%08X\n", a, v,
                (unsigned)m68k_get_reg(NULL, M68K_REG_PC), (unsigned long long)m->frame,
                (unsigned)m68k_get_reg(NULL, M68K_REG_A7));
    if (a < 0x200000) return;
    if (m->mmio_hook && !f3_ram_ptr(m, a)) m->mmio_hook(a, v);
    if (a >= 0x400000 && a < 0x440000) {
        /* The interpreter's writes carry their own PC; the native layer logs its own (see
           f3_native.c) and reaches the array through f3_ram_ptr, not through this function. */
        /* getenv() once, not per byte: on Windows (UCRT) it takes a lock and scans the environment,
           which made every Work RAM write cost more than the emulated instruction. */
        static int wtrace_env = -1;
        if (wtrace_env < 0) wtrace_env = getenv("RD_WTRACE") != NULL;
        if (wtrace_on || wtrace_env) {
            char w[16];
            snprintf(w, sizeof w, "%06X", (unsigned)m68k_get_reg(NULL, M68K_REG_PC));
            f3_wtrace_byte(a, v, w);
        }
        m->wram[a & 0x1FFFF] = v;
        return;
    }
    if (a >= 0x440000 && a < 0x448000) { m->pal[a - 0x440000] = v; return; }
    if (a >= 0x4A0000 && a < 0x4A0020) { io_write8(m, a, v); return; }
    if (a >= 0x4C0000 && a < 0x4C0004) {
        uint32_t sh = (a & 1) ? 0 : 8;
        if (!(a & 2)) m->timer_ctl = (uint16_t)((m->timer_ctl & ~(0xFF << sh)) | (v << sh));
        return;
    }
    if (a >= 0x600000 && a < 0x610000) { m->spr[a - 0x600000] = v; return; }
    if (a >= 0x610000 && a < 0x61C000) { m->pf[a - 0x610000] = v; return; }
    if (a >= 0x61C000 && a < 0x61E000) { m->text[a - 0x61C000] = v; return; }
    if (a >= 0x61E000 && a < 0x620000) { m->chr[a - 0x61E000] = v; return; }
    if (a >= 0x620000 && a < 0x630000) { m->line[a - 0x620000] = v; return; }
    if (a >= 0x630000 && a < 0x640000) { m->pivot[a - 0x630000] = v; return; }
    if (a >= 0x660000 && a < 0x660020) {
        uint32_t i = (a - 0x660000) >> 2, sh = (3 - (a & 3)) * 8;
        m->vc[i] = (m->vc[i] & ~(0xFFu << sh)) | ((uint32_t)v << sh);
        return;
    }
    if (a >= 0xC00000 && a < 0xC00800) {
        if (m->snd.dpram_write8) m->snd.dpram_write8(m->snd.ctx, a - 0xC00000, v);
        else m->dpram[a - 0xC00000] = v;
        return;
    }
    if (a >= 0xC80000 && a < 0xC80004) { if (m->snd.reset_line) m->snd.reset_line(m->snd.ctx, 0); return; }
    if (a >= 0xC80100 && a < 0xC80104) { if (m->snd.reset_line) m->snd.reset_line(m->snd.ctx, 1); return; }
    /* 0x300000 sound bankswitch (Kirameki only): ignored */
}

unsigned int m68k_read_memory_8(unsigned int a)  {
    taito_en_t *e = en_musashi_active(); if (e) return en_musashi_bus.read8(e, a);
    return rd8(G, a);
}
unsigned int m68k_read_memory_16(unsigned int a) {
    taito_en_t *e = en_musashi_active(); if (e) return en_musashi_bus.read16(e, a);
    return (rd8(G, a) << 8) | rd8(G, a + 1);
}
unsigned int m68k_read_memory_32(unsigned int a) {
    taito_en_t *e = en_musashi_active(); if (e) return en_musashi_bus.read32(e, a);
    return ((unsigned)rd8(G, a) << 24) | (rd8(G, a + 1) << 16) | (rd8(G, a + 2) << 8) | rd8(G, a + 3);
}
void m68k_write_memory_8(unsigned int a, unsigned int v)  {
    taito_en_t *e = en_musashi_active(); if (e) { en_musashi_bus.write8(e, a, v); return; }
    wr8(G, a, (uint8_t)v);
}
void m68k_write_memory_16(unsigned int a, unsigned int v) {
    taito_en_t *e = en_musashi_active(); if (e) { en_musashi_bus.write16(e, a, v); return; }
    wr8(G, a, (uint8_t)(v >> 8)); wr8(G, a + 1, (uint8_t)v);
}
void m68k_write_memory_32(unsigned int a, unsigned int v) {
    taito_en_t *e = en_musashi_active(); if (e) { en_musashi_bus.write32(e, a, v); return; }
    wr8(G, a, (uint8_t)(v >> 24)); wr8(G, a + 1, (uint8_t)(v >> 16));
    wr8(G, a + 2, (uint8_t)(v >> 8)); wr8(G, a + 3, (uint8_t)v);
}
void m68k_write_memory_32_pd(unsigned int a, unsigned int v) {
    taito_en_t *e = en_musashi_active(); if (e && en_musashi_bus.write32_pd) { en_musashi_bus.write32_pd(e, a, v); return; }
    m68k_write_memory_32(a, v);
}
unsigned int m68k_read_disassembler_16(unsigned int a) { return m68k_read_memory_16(a); }
unsigned int m68k_read_disassembler_32(unsigned int a) { return m68k_read_memory_32(a); }

/* Exported bus accessors for the native-code layer (journal, shim). */
uint8_t f3_bus_rd8(f3_machine_t *m, uint32_t a) { return rd8(m, a); }
void f3_bus_wr8(f3_machine_t *m, uint32_t a, uint8_t v) { wr8(m, a, v); }
uint8_t *f3_ram_ptr(f3_machine_t *m, uint32_t a) {
    a &= 0xFFFFFF;
    if (a >= 0x400000 && a < 0x440000) return &m->wram[a & 0x1FFFF];
    if (a >= 0x440000 && a < 0x448000) return &m->pal[a - 0x440000];
    if (a >= 0x600000 && a < 0x610000) return &m->spr[a - 0x600000];
    if (a >= 0x610000 && a < 0x61C000) return &m->pf[a - 0x610000];
    if (a >= 0x61C000 && a < 0x61E000) return &m->text[a - 0x61C000];
    if (a >= 0x61E000 && a < 0x620000) return &m->chr[a - 0x61E000];
    if (a >= 0x620000 && a < 0x630000) return &m->line[a - 0x620000];
    if (a >= 0x630000 && a < 0x640000) return &m->pivot[a - 0x630000];
    if (a < 0x200000) return &m->rs.maincpu[a];
    return NULL;
}

/* ---------------------------------------------------------------- CPU / frame */

static int int_ack(int level) {
    (void)level;
    m68k_set_irq(0);               /* HOLD_LINE: released on acknowledge */
    return M68K_INT_ACK_AUTOVECTOR;
}

static uint8_t snd_dpram_r(void *c, uint32_t off) { return en_dpram_read8((taito_en_t *)c, off); }
static void snd_dpram_w(void *c, uint32_t off, uint8_t v) { en_dpram_write8((taito_en_t *)c, off, v); }
static void snd_reset(void *c, int asserted) { en_set_reset((taito_en_t *)c, asserted != 0); }

int f3_init(f3_machine_t *m, const char *zip_path, char *err, size_t err_size) {
    memset(m, 0, sizeof *m);
    if (rd_romset_load(&m->rs, zip_path, err, err_size)) return -1;
    G = m;
    f3_eeprom_init(&m->eeprom);
    m->en = en_create(m->rs.audiocpu, m->rs.ensoniq);
    if (!m->en) { if (err && err_size) snprintf(err, err_size, "cannot create sound board"); rd_romset_free(&m->rs); return -1; }
    m->snd.ctx = m->en; m->snd.dpram_read8 = snd_dpram_r; m->snd.dpram_write8 = snd_dpram_w; m->snd.reset_line = snd_reset;
    m->in0 = 0xFFFF; m->in1 = 0xFFFF; m->coin_pins = 0xFE | 0x00; m->coin_pins = 0xFE;
    m->coin_word[0] = m->coin_word[1] = 0;
    m68k_init();
    m68k_set_cpu_type(M68K_CPU_TYPE_68EC020);
    m68k_set_int_ack_callback(int_ack);
    f3_reset(m);
    return 0;
}

void f3_reset(f3_machine_t *m) {
    G = m;
    memset(m->wram, 0, sizeof m->wram);
    m->frame = 0;
    m->irq3_pending_cycles = -1;
    m->wd_enabled = 0;
    if (m->snd.reset_line) m->snd.reset_line(m->snd.ctx, 1);  /* sound CPU held in reset at power-on */
    m68k_pulse_reset();
}

long long f3_cycles_now(void) { return G->cycles_total + m68k_cycles_run(); }

void f3_soft_reset(f3_machine_t *m) {
    G = m;
    m->wd_enabled = 0;
    m->irq3_pending_cycles = -1;
    m68k_set_irq(0);
    if (m->snd.reset_line) m->snd.reset_line(m->snd.ctx, 1);
    f3_eeprom_write_pins(&m->eeprom, 0);
    m68k_pulse_reset();
}

void f3_free(f3_machine_t *m) { if (m->en) en_destroy(m->en); m->en = NULL; rd_romset_free(&m->rs); }

/* Run the main CPU for `cycles`, interleaving the sound CPU in short slices so the DPRAM
   handshake sees both sides advance together. */
/* Musashi cycles per real second: one frame (IRQ2 at line 256 + 10000 cycles) lasts 1/58.94 s. */
#define RD_FRAME_MUSASHI_CYCLES ((double)((int)F3_FRAME_CYCLES * 256 / 262 + 10000))
#define RD_TIME_HZ ((long long)(RD_FRAME_MUSASHI_CYCLES * 58.94))

/* Returns the overshoot (cycles consumed beyond the request: the last instruction or a native call charging its cost). */
static int run_cycles(f3_machine_t *m, int cycles) {
    const int SLICE = 1000;
    while (cycles > 0) {
        if (m->break_hit) return 0;
        int n = m->break_pc ? 1 : (cycles < SLICE ? cycles : SLICE);
        unsigned long long pt = rd_prof_on ? rd_prof_now() : 0;
        int done = m68k_execute(n);
        if (rd_prof_on) rd_prof_ns[0] += rd_prof_now() - pt;
        if (done <= 0 && !m->native_charged) done = n;
        done += (int)m->native_charged; m->native_charged = 0;      /* native calls spend emulated time too */
        if (m->break_pc && m68k_get_reg(NULL, M68K_REG_PC) == m->break_pc) { m->break_hit = 1; return 0; }
        cycles -= done;
        m->cycles_total += done;
        if (m->wd_enabled && (m->wd_left -= done) <= 0) {
            if (getenv("RD_TRACE_RESET")) fprintf(stderr, "watchdog reset at frame %llu, pc %06x\n",
                                                  (unsigned long long)m->frame, (unsigned)m68k_get_reg(NULL, M68K_REG_PC));
            f3_soft_reset(m);
        }
        rd_eeprom_advance(&m->eeprom, (uint32_t)((long long)done * 1000000000LL / RD_TIME_HZ));
        long long sc = (long long)done * EN_CPU_HZ + m->sound_cycle_carry;
        int scyc = (int)(sc / RD_TIME_HZ);
        m->sound_cycle_carry = (int)(sc % RD_TIME_HZ);
        if (scyc > 0 && m->en) {
            unsigned long long et = rd_prof_on ? rd_prof_now() : 0;
            en_run(m->en, scyc);
            if (rd_prof_on) rd_prof_ns[1] += rd_prof_now() - et;
        }
    }
    return -cycles;
}

void f3_run_frame(f3_machine_t *m) {
    G = m;
    /* Frame structure kept from 0.0.1 because it is what reproduces MAME's game behaviour: IRQ2 at vblank (line 256 of
       262), IRQ3 10000 cycles later. That is FRAME_CYCLES Musashi cycles per frame (> F3_FRAME_CYCLES: Musashi's 68020
       instruction timing is ~1.4 % shorter than MAME's for this code, so the frame needs more of its cycles to hold the
       same amount of game logic). One frame is still exactly 1/58.94 s of real time, so time-based devices (sound board,
       EEPROM) are scaled by RD_TIME_HZ below instead of the nominal 16 MHz. */
    const int total = (int)F3_FRAME_CYCLES;          /* 271461 */
    const int to_vblank = total * 256 / 262;
    int carry = m->frame_overshoot;                   // cycles the previous frame ran past its end: repay them now
    int ov = run_cycles(m, to_vblank - carry);
#ifdef RD_NATIVE
    for (int g = 0; g < 4000 && f3_native_verify_pending(); g++) run_cycles(m, 500);   /* let a verified call finish before the IRQ */
#endif
    if (getenv("RD_TRACE_IRQ") && m->frame > 7990 && m->frame < 8060)
        fprintf(stderr, "IRQ2 frame=%llu pc=%06X\n", (unsigned long long)m->frame, (unsigned)m68k_get_reg(NULL, M68K_REG_PC));
    m68k_set_irq(2);                                  /* vblank */
    ov = run_cycles(m, 10000 - ov);
    m->frame_overshoot = ov;
    if (getenv("RD_TRACE_IRQ") && m->frame > 7990 && m->frame < 8060)
        fprintf(stderr, "IRQ3 frame=%llu pc=%06X\n", (unsigned long long)m->frame, (unsigned)m68k_get_reg(NULL, M68K_REG_PC));
    m68k_set_irq(3);                                  /* video sync, ~10000 cycles later */
#ifdef RD_NATIVE
    f3_native_trace_frame();
#endif
    if (getenv("RD_TRACE_FRAME") && m->frame < 8200 && m->frame > 6280)
        fprintf(stderr, "FRAME %llu cycles=%lld\n", (unsigned long long)m->frame, (long long)m->cycles_total);
    m->frame++;
}

int f3_audio_pending(const f3_machine_t *m) { return m->en ? en_audio_pending(m->en) : 0; }

int f3_audio_render(f3_machine_t *m, int16_t *stereo, int frames) {
    return m->en ? en_render(m->en, stereo, frames) : 0;
}

int f3_eeprom_load(f3_machine_t *m, const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    uint8_t raw[F3_EEP_WORDS * 2];
    size_t n = fread(raw, 1, sizeof raw, f);
    fclose(f);
    if (n != sizeof raw) return -1;
    for (unsigned i = 0; i < F3_EEP_WORDS; i++) m->eeprom.words[i] = (uint16_t)(raw[2 * i + 1] << 8 | raw[2 * i]);  /* MAME nvram: little-endian words */
    return 0;
}

int f3_eeprom_save(const f3_machine_t *m, const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    for (unsigned i = 0; i < F3_EEP_WORDS; i++) {
        fputc(m->eeprom.words[i] & 0xFF, f); fputc(m->eeprom.words[i] >> 8, f);
    }
    fclose(f);
    return 0;
}
