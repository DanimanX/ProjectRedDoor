/* Native-code layer: runs the decompiled C routines in place of the interpreter.
 *
 * Musashi's instruction hook sees every PC. When it hits a hooked entry address the routine runs
 * natively against the real machine bus (src/native/f3mem_shim.c) inside a write journal:
 *   - returns 0: commit, set the registers and continue at the routine's return address;
 *   - returns -1 (a path that is not decompiled): roll the RAM back and let the interpreter run
 *     the routine instead (MMIO writes already issued cannot be undone and are counted).
 * Verify mode runs each call natively on the side, then lets the interpreter do the same call and
 * diffs registers, RAM and MMIO writes. */
#include "f3_native.h"
#include "native_bus.h"
#include "rd_native_table.h"
#include "m68k.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static f3_machine_t *G;
static int g_enabled, g_verify;

/* ---------------------------------------------------------------- journal */
/* The table entry whose translation is running, so a traced RAM write can name it. The entry
   type lives in rg_native_table.h (included above). */
static const rd_native_entry_t *g_current;

/* RD_WTRACE is shared with the machine (src/machine/f3.c); this only avoids the call when it
   is not enabled. */
void f3_wtrace_byte(uint32_t a, uint8_t v, const char *writer);
static int wtrace_needed(void) {
    static int on = -1;
    if (on < 0) on = getenv("RD_WTRACE") != NULL;
    return on;
}

typedef struct { uint32_t addr; uint8_t old; } jent_t;
static jent_t *jbuf; static size_t jn, jcap;
static int jactive, jmmio;
static int suppress_mmio;                      /* verify: record native MMIO writes instead of issuing them */
typedef struct { uint32_t addr; uint8_t v; } mw_t;
static mw_t *nmmio; static size_t nmmio_n, nmmio_cap;
static mw_t *imm;   static size_t imm_n,   imm_cap;

static void mw_push(mw_t **b, size_t *n, size_t *cap, uint32_t a, uint8_t v) {
    if (*n == *cap) { *cap = *cap ? *cap * 2 : 256; *b = (mw_t *)realloc(*b, *cap * sizeof **b); }
    (*b)[(*n)++] = (mw_t){a, v};
}
static void jlog(uint32_t a, uint8_t old) {
    if (jn == jcap) { jcap = jcap ? jcap * 2 : 4096; jbuf = (jent_t *)realloc(jbuf, jcap * sizeof *jbuf); }
    jbuf[jn++] = (jent_t){a, old};
}
/* The sound mailbox and the video control words are memory the game reads back inside a call, so the
   verifier compares their *content* instead of counting writes: the decomp may legitimately issue
   extra writes there (the 8-bit mailbox drops A1, so it stores the ring index twice). Counting them
   would reject correct translations. */
static int value_region(uint32_t a) {
    return (a >= 0xC00000u && a < 0xC00800u) || (a >= 0x660000u && a < 0x660020u);
}
/* RD_WATCH="start-end" also covers the native path, which writes RAM through a pointer
   instead of the bus. Kept separate from the machine's own switch so the two paths can be
   traced in one run. */
static int watch_trace(uint32_t a) {
    static int on = -1;
    static uint32_t lo = 0, hi = 0;
    if (on < 0) {
        const char *e = getenv("RD_WATCH");
        on = (e && sscanf(e, "%x-%x", &lo, &hi) == 2);
    }
    return on && a >= lo && a <= hi;
}

static void jrollback(void) {
    while (jn) { jent_t e = jbuf[--jn]; uint8_t *p = f3_ram_ptr(G, e.addr); if (p) *p = e.old; }
}

uint8_t rd_nb_rd8(uint32_t a) { return f3_bus_rd8(G, a); }
uint16_t rd_nb_rd16(uint32_t a) { return (uint16_t)(f3_bus_rd8(G, a) << 8 | f3_bus_rd8(G, a + 1)); }
uint32_t rd_nb_rd32(uint32_t a) { return (uint32_t)rd_nb_rd16(a) << 16 | rd_nb_rd16(a + 2); }
void rd_nb_wr8(uint32_t a, uint8_t v) {
    a &= 0xFFFFFF;
    if (a < 0x200000) return;                                   /* ROM */
    uint8_t *p = f3_ram_ptr(G, a);
    if (p) {
        if (wtrace_needed()) {
            char w[16];
            snprintf(w, sizeof w, "%06X", (unsigned)(g_current ? g_current->addr : 0u));
            f3_wtrace_byte(a, v, w);
        }
        if (watch_trace(a)) {
            /* PC and A5 here are the ones of the *caller*: a native call runs the translation without
               touching the emulated registers. The entry address is the useful piece of information. */
            const rd_native_entry_t *cur = g_current;
            fprintf(stderr, "W(native) %06X=%02X entry=%06X caller_pc=%06X frame=%llu\n", a, v,
                    cur ? cur->addr : 0u, (unsigned)m68k_get_reg(NULL, M68K_REG_PC),
                    (unsigned long long)(G ? G->frame : 0));
        }
        if (jactive) jlog(a, *p);
        *p = v;
        return;
    }
    if (jactive) jmmio++;
    if (suppress_mmio) {
        if (!value_region(a)) mw_push(&nmmio, &nmmio_n, &nmmio_cap, a, v);
        /* Two regions are memory as far as the game is concerned, because it writes them and reads
           them back in the same routine: the sound mailbox at 0xC00000 (a command block, then the
           ring index) and the video control words at 0x660000 (scroll, then the sprite bank/flip
           state). A trial that only recorded those writes would take a different branch. The
           caller restores both regions, so the interpreter still runs the call for real. */
        if ((a >= 0xC00000u && a < 0xC00800u) || (a >= 0x660000u && a < 0x660020u))
            f3_bus_wr8(G, a, v);
        /* The 93C46 pin port is a device input, not a bus side effect: a settings routine that
           bit-bangs the EEPROM inside a verify trial has to see the pins move. The caller restores
           the device state afterwards, so the interpreter still runs the call for real. */
        if (a >= 0x4A0000u && a < 0x4A0020u && ((a >> 2) & 7) == 4 && (a & 3) == 3)
            f3_eeprom_write_pins(&G->eeprom, v);
        return;
    }
    f3_bus_wr8(G, a, v);
}
void rd_nb_wr16(uint32_t a, uint16_t v) { rd_nb_wr8(a, (uint8_t)(v >> 8)); rd_nb_wr8(a + 1, (uint8_t)v); }
void rd_nb_wr32(uint32_t a, uint32_t v) { rd_nb_wr16(a, (uint16_t)(v >> 16)); rd_nb_wr16(a + 2, (uint16_t)v); }
uint8_t *rd_nb_ptr(uint32_t a) { static uint8_t scratch[8]; uint8_t *p = f3_ram_ptr(G, a); return p ? p : scratch; }
/* Device time, not an MMIO write: it also advances in verify mode, where a routine that polls the
   93C46 ready line would otherwise never see it clear. */
void rd_nb_eeprom_advance(uint32_t ns) { rd_eeprom_advance(&G->eeprom, ns); }

/* ---------------------------------------------------------------- tables, stats */
#define IDX_SIZE 0x100000
static uint16_t *hook_idx;                    /* (PC >> 1) -> table index + 1 */
static uint8_t *hook_bits;                    /* 1 bit per (PC >> 1): is there a hook? 128 KB, stays in cache (hook_idx is 2 MB) */
typedef struct {
    unsigned long long calls, bail, mmio_dirty, verified, mism;
    unsigned long long cycles;               /* verify: interpreter cycles spent in verified calls */
    unsigned long long seen;                 /* verify: every entry call, to sample hot routines */
    int avg_cycles;                          /* loaded profile: cycles charged per native call */
    int dirty;                               /* loaded/verified: not hooked */
    unsigned long long charged;              /* cycles replaced by native calls */
    int mmio_diff;                           /* verify: mismatch involved MMIO writes only */
    int disabled;
} estat_t;
static estat_t *est;
static f3_native_stats_t gst;
static const void *g_fm;

static uint32_t *only_list, *skip_list; static unsigned n_only, n_skip;
void f3_native_set_filter(const uint32_t *only, unsigned no, const uint32_t *skip, unsigned ns) {
    free(only_list); free(skip_list);
    only_list = no ? (uint32_t *)memcpy(malloc(no * 4), only, no * 4) : NULL; n_only = no;
    skip_list = ns ? (uint32_t *)memcpy(malloc(ns * 4), skip, ns * 4) : NULL; n_skip = ns;
}
static int allowed(uint32_t a) {
    for (unsigned i = 0; i < n_skip; i++) if (skip_list[i] == a) return 0;
    if (!n_only) return 1;
    for (unsigned i = 0; i < n_only; i++) if (only_list[i] == a) return 1;
    return 0;
}

/* ---------------------------------------------------------------- registers */
static void load_regs(f3regs_t *r) {
    for (int i = 0; i < 8; i++) {
        r->d[i] = m68k_get_reg(NULL, (m68k_register_t)(M68K_REG_D0 + i));
        r->a[i] = m68k_get_reg(NULL, (m68k_register_t)(M68K_REG_A0 + i));
    }
    r->pc = m68k_get_reg(NULL, M68K_REG_PC);
    r->sr = (uint16_t)m68k_get_reg(NULL, M68K_REG_SR);
}
static void store_regs(const f3regs_t *r, uint32_t pc, int set_sr) {
    for (int i = 0; i < 8; i++) {
        m68k_set_reg((m68k_register_t)(M68K_REG_D0 + i), r->d[i]);
        m68k_set_reg((m68k_register_t)(M68K_REG_A0 + i), r->a[i]);
    }
    if (set_sr) m68k_set_reg(M68K_REG_SR, r->sr);
    m68k_set_reg(M68K_REG_PC, pc);
}

/* ---------------------------------------------------------------- verify */
typedef struct {
    int active;
    const rd_native_entry_t *e; unsigned ei;
    uint32_t sp0, expect_pc;
    f3regs_t pre, post;
    long long cycles0;
    unsigned long long steps;
    uint8_t *post_ram;                        /* RAM image after the native run */
    uint8_t post_dpram[F3_DPRAM_SIZE];        /* sound mailbox after the native run */
    uint32_t post_vc[8];                      /* video control words after the native run */
    size_t nmm;                               /* native MMIO writes recorded */
} vstate_t;
static vstate_t V;
#define RAM_TOTAL (0x20000 + 0x8000 + 0x10000 + 0xC000 + 0x2000 + 0x2000 + 0x10000 + 0x10000)
static uint8_t *pre_ram;

static void ram_pack(uint8_t *dst) {
    size_t o = 0;
    #define CP(arr) memcpy(dst + o, arr, sizeof(arr)), o += sizeof(arr)
    CP(G->wram); CP(G->pal); CP(G->spr); CP(G->pf); CP(G->text); CP(G->chr); CP(G->line); CP(G->pivot);
    #undef CP
}
static void ram_unpack(const uint8_t *src) {
    size_t o = 0;
    #define CP(arr) memcpy(arr, src + o, sizeof(arr)), o += sizeof(arr)
    CP(G->wram); CP(G->pal); CP(G->spr); CP(G->pf); CP(G->text); CP(G->chr); CP(G->line); CP(G->pivot);
    #undef CP
}
static const char *ram_region(size_t off, uint32_t *base_out, size_t *start_out) {
    static const struct { const char *n; size_t sz; uint32_t base; } R[] = {
        {"wram", 0x20000, 0x400000}, {"pal", 0x8000, 0x440000}, {"spr", 0x10000, 0x600000}, {"pf", 0xC000, 0x610000},
        {"text", 0x2000, 0x61C000}, {"chr", 0x2000, 0x61E000}, {"line", 0x10000, 0x620000}, {"pivot", 0x10000, 0x630000}};
    size_t o = 0;
    for (unsigned i = 0; i < 8; i++) { if (off < o + R[i].sz) { *base_out = R[i].base; *start_out = o; return R[i].n; } o += R[i].sz; }
    *base_out = 0; *start_out = 0; return "?";
}

static void imm_hook(uint32_t a, uint8_t v) { if (!value_region(a)) mw_push(&imm, &imm_n, &imm_cap, a, v); }

static void verify_finish(void) {
    f3regs_t now; load_regs(&now);
    estat_t *st = &est[V.ei];
    const rd_native_entry_t *e = V.e;
    int bad = 0;
    char msg[2048]; size_t ml = 0;
    #define LOGF(...) do { if (ml < sizeof msg - 200) ml += (size_t)snprintf(msg + ml, sizeof msg - ml, __VA_ARGS__); } while (0)
    static int verify_sr = -1;
    if (verify_sr < 0) verify_sr = getenv("RD_VERIFY_SR") != NULL;
    for (int i = 0; i < 18; i++) {
        uint32_t mask = e->check_mask[i];
        if (!mask) {
            if (i < 16) mask = 0xFFFFFFFFu;
            else if (i == 17 && verify_sr) mask = 0x000Fu;
            else continue;
        }
        uint32_t a, b;
        if (i < 8) { a = now.d[i]; b = V.post.d[i]; }
        else if (i < 16) { a = now.a[i - 8]; b = V.post.a[i - 8]; }
        else if (i == 16) { a = now.pc; b = V.post.pc; }
        else { a = now.sr; b = V.post.sr; }
        if (i == 15) { a = now.a[7]; b = V.post.a[7]; }
        if ((a ^ b) & mask) { bad = 1; LOGF(" %s%d interp=%08x native=%08x;", i < 8 ? "D" : i < 15 ? "A" : i == 15 ? "SP" : i == 16 ? "PC" : "SR", i < 8 ? i : i < 15 ? i - 8 : 0, a, b); }
    }
    /* SP/PC for plain functions are always checked */
    if (e->kind == RD_KIND_FN && (now.a[7] != V.post.a[7])) { bad = 1; LOGF(" SP interp=%08x native=%08x;", now.a[7], V.post.a[7]); }
    /* RAM */
    uint8_t *cur = (uint8_t *)malloc(RAM_TOTAL);
    ram_pack(cur);
    unsigned nbad = 0;
    for (size_t i = 0; i < RAM_TOTAL; i++) {
        if (cur[i] == V.post_ram[i]) continue;
        uint32_t base; size_t start; const char *rn = ram_region(i, &base, &start);
        uint32_t addr = base + (uint32_t)(i - start);
        if (addr >= V.sp0 - 0x100 && addr < V.sp0 + 8) continue;         /* the callee's own stack frames */
        bad = 1;
        if (nbad++ < 6) LOGF(" %s[%06x] interp=%02x native=%02x;", rn, addr, cur[i], V.post_ram[i]);
    }
    if (nbad > 6) LOGF(" (+%u more bytes)", nbad - 6);
    free(cur);
    /* Read-back regions: the sound mailbox and the video control words. */
    {
        unsigned nd = 0;
        for (unsigned i = 0; i < F3_DPRAM_SIZE; ++i) {
            /* 0x482/0x483 are the A1-dropped mirror of the ring index at 0x480/0x481: the decomp stores
               it a second time because the real 8-bit mailbox aliases those addresses, while this
               machine models a flat 0x800-byte mailbox. Those two bytes carry no state of their own,
               so they stay outside the comparison. */
            if (i == 0x482u || i == 0x483u) continue;
            uint8_t cur_byte = f3_bus_rd8(G, 0xC00000u + i);
            if (cur_byte == V.post_dpram[i]) continue;
            bad = 1;
            if (nd++ < 6) LOGF(" dpram[%06x] interp=%02x native=%02x;", 0xC00000u + i, cur_byte, V.post_dpram[i]);
        }
        for (unsigned i = 0; i < 8; ++i)
            if (G->vc[i] != V.post_vc[i]) { bad = 1; LOGF(" vc[%u] interp=%08x native=%08x;", i, G->vc[i], V.post_vc[i]); }
    }
    /* MMIO writes */
    if (imm_n != nmmio_n) { bad = 1; LOGF(" mmio writes interp=%zu native=%zu;", imm_n, nmmio_n);
        for (size_t k = 0; k < imm_n && k < 24; k++) LOGF(" i%06x:%02x", imm[k].addr, imm[k].v); LOGF(";");
        for (size_t k = 0; k < nmmio_n && k < 24; k++) LOGF(" n%06x:%02x", nmmio[k].addr, nmmio[k].v); LOGF(";"); }
    else for (size_t k = 0; k < imm_n; k++)
        if (imm[k].addr != nmmio[k].addr || imm[k].v != nmmio[k].v) { bad = 1; LOGF(" mmio[%zu] interp=%06x:%02x native=%06x:%02x;", k, imm[k].addr, imm[k].v, nmmio[k].addr, nmmio[k].v); break; }
    st->verified++; gst.verified++;
    st->cycles += (unsigned long long)(f3_cycles_now() - V.cycles0);
    if (bad) {
        if (!nbad && imm_n != nmmio_n) st->mmio_diff++;
        st->mism++; gst.mismatches++;
        if (st->mism <= 3) fprintf(stderr, "VERIFY MISMATCH %06X %s (call %llu, frame %llu):%s\n", e->addr, e->name, st->calls, (unsigned long long)G->frame, msg);
    }
    G->mmio_hook = NULL;
    free(V.post_ram); V.post_ram = NULL;
    V.active = 0;
}

int f3_native_verify_pending(void) { return V.active; }

/* ---------------------------------------------------------------- the hook */
static int trace;                              /* RD_NATIVE_TRACE: log every verified call */

static uint32_t *trace_count;                  /* RD_CALLTRACE: per-entry visit counts */
static FILE *trace_file;
/* RD_PCTRACE_FRAME=N: inside frame N only, log every translated entry in execution order,
   with the ROM PC the CPU was at (which is the entry itself unless the frame was resumed). */
static long long pc_trace_frame = -1;
static FILE *pc_trace_file;

/* Counts a visit to a translated entry (see f3_native_trace_enable). */
static void rd_trace_hook(unsigned pc) {
    if (pc >= 0x200000) return;
    if (!(hook_bits[pc >> 4] & (1u << ((pc >> 1) & 7)))) return;
    unsigned idx = hook_idx[pc >> 1];
    if (!idx) return;
    trace_count[idx - 1]++;
    if (pc_trace_file && G && (long long)G->frame == pc_trace_frame) {
        static unsigned long seq;
        fprintf(pc_trace_file, "%lu,%06X,%06X\n", seq++, pc, rd_native_table[idx - 1].addr);
    }
}
static uint8_t dpram0[F3_DPRAM_SIZE];          /* verify: the sound mailbox before a trial call */
static uint32_t vc0[8];                        /* verify: the video control words before a trial call */
static uint8_t post_dpram[F3_DPRAM_SIZE];      /* verify: the sound mailbox right after a trial call */
static uint32_t post_vc[8];                    /* verify: the video control words right after a trial call */
static void rd_hook(unsigned pc) {
    /* The instruction hook is global to Musashi: the Taito EN sound 68000 (about 40 % of all executed instructions) runs through
       it too. Its PCs are unrelated to the main CPU's routines, so it must never look anything up here. */
    if (en_musashi_active()) return;
    if (V.active) {
        if (++V.steps > 4000000ull) {
            /* The interpreter never came back to the caller: the call could not be compared, so the routine is not
               verified. Counted as a mismatch, which keeps it out of the profile. */
            fprintf(stderr, "VERIFY TIMEOUT %06X\n", V.e->addr); est[V.ei].mism++; gst.mismatches++; G->mmio_hook = NULL; free(V.post_ram); V.post_ram = NULL; V.active = 0; return; }
        uint32_t sp = m68k_get_reg(NULL, M68K_REG_A7);
        int done = V.e->kind == RD_KIND_FN ? (pc == V.expect_pc && sp == V.post.a[7])
                                           : (pc == V.expect_pc);
        if (done) verify_finish();
        return;
    }
    if (pc >= 0x200000) return;
    if (!(hook_bits[pc >> 4] & (1u << ((pc >> 1) & 7)))) return;
    unsigned idx = hook_idx[pc >> 1];
    if (!idx) return;
    const rd_native_entry_t *e = &rd_native_table[idx - 1];
    estat_t *st = &est[idx - 1];
    if (st->disabled || st->dirty) return;

    f3regs_t r; load_regs(&r);
    uint32_t sp0 = r.a[7];
    /* RD_TRACE_ENTRY=ADDR: dump A4 and a few object fields before the call. */
    {
        static uint32_t te = 0; static int te_on = -1;
        if (te_on < 0) { const char *e = getenv("RD_TRACE_ENTRY"); te_on = (e && (te = (uint32_t)strtoul(e, NULL, 16)) != 0); }
        if (te_on && e->addr == te) {
            uint32_t a4 = r.a[4];
            fprintf(stderr, "ENTRY %06X frame=%llu a4=%06X a4+0=%04X a4+2=%04X a4+4=%04X a4+50=%04X a4+56=%08X\n",
                    e->addr, (unsigned long long)(G ? G->frame : 0), a4,
                    (unsigned)rd_nb_rd16(a4), (unsigned)rd_nb_rd16(a4 + 2),
                    (unsigned)rd_nb_rd16(a4 + 4), (unsigned)rd_nb_rd16(a4 + 0x50),
                    (unsigned)rd_nb_rd32(a4 + 0x56));
        }
    }
    if (g_verify) {
        /* hot routines: the first 300 calls, then 1 in 256; the rest run in the interpreter untouched.
           RD_VERIFY_ALL=1 verifies every call (slow, used when a rare call is the suspect). */
        static int verify_all = -1, verify_from = 0;
        if (verify_all < 0) {
            verify_all = getenv("RD_VERIFY_ALL") != NULL;
            const char *from_env = getenv("RD_VERIFY_FROM");
            if (from_env) verify_from = atoi(from_env);
        }
        /* RD_VERIFY_FROM=N: from frame N on, verify every call of every routine (the hot-call
           sampling would otherwise skip the rare call that matters). */
        st->seen++;
        int focus = verify_from && G && (long long)G->frame >= verify_from;
        /* RD_VERIFY_RATE=N: compare 1 call in N after the first 300 (default 256). A denser sample reaches the
           state-dependent calls a short capture misses, at a proportional cost in run time. */
        static unsigned verify_rate = 0;
        if (!verify_rate) { const char *re = getenv("RD_VERIFY_RATE"); verify_rate = re && atoi(re) > 0 ? (unsigned)atoi(re) : 256u; }
        if (!verify_all && !focus && st->seen > 300 && (st->seen % verify_rate)) return;
        ram_pack(pre_ram);
        if (trace) fprintf(stderr, "verify start %06X %s\n", e->addr, e->name);
        const f3_eeprom_t eep0 = G->eeprom;
        for (unsigned i = 0; i < F3_DPRAM_SIZE; ++i) dpram0[i] = f3_bus_rd8(G, 0xC00000u + i);
        for (unsigned i = 0; i < 8; ++i) vc0[i] = G->vc[i];
        jn = 0; jactive = 1; jmmio = 0; nmmio_n = 0; suppress_mmio = 1;
        int rc = e->fn(g_fm, &r);
        if (trace) fprintf(stderr, "verify done  %06X rc=%d\n", e->addr, rc);
        suppress_mmio = 0; jactive = 0;
        /* Snapshot the read-back regions before restoring them: they are compared by content. */
        for (unsigned i = 0; i < F3_DPRAM_SIZE; ++i) post_dpram[i] = f3_bus_rd8(G, 0xC00000u + i);
        for (unsigned i = 0; i < 8; ++i) post_vc[i] = G->vc[i];
        G->eeprom = eep0;                              /* the trial's device state is not the interpreter's */
        for (unsigned i = 0; i < F3_DPRAM_SIZE; ++i) f3_bus_wr8(G, 0xC00000u + i, dpram0[i]);
        for (unsigned i = 0; i < 8; ++i) G->vc[i] = vc0[i];
        st->calls++; gst.calls++;
        if (rc != 0) { ram_unpack(pre_ram); st->bail++; gst.bailouts++; return; }       /* nothing to compare */
        /* A translation resumes either through the stack (RTS leaves A7 at entry SP + 4) or at the exit
           PC it reports in r->pc (tail jumps, task yields, RTE handlers). A translation that does
           neither (IRQ prologues that fall through to an address the register-only captures never
           recorded) has no known continuation: leave it to the interpreter. */
        uint32_t expect_pc;
        if (r.pc != e->addr) expect_pc = r.pc;
        else if (r.a[7] == sp0 + 4u) expect_pc = (uint32_t)rd_nb_rd32(sp0);
        else { ram_unpack(pre_ram); st->bail++; gst.bailouts++; return; }
        V.post_ram = (uint8_t *)malloc(RAM_TOTAL);
        ram_pack(V.post_ram);
        for (unsigned i = 0; i < F3_DPRAM_SIZE; ++i) V.post_dpram[i] = post_dpram[i];
        for (unsigned i = 0; i < 8; ++i) V.post_vc[i] = post_vc[i];
        ram_unpack(pre_ram);                                                           /* back to the pre-call state */
        V.active = 1; V.e = e; V.ei = idx - 1; V.sp0 = sp0; V.post = r; V.steps = 0;
        V.expect_pc = expect_pc;
        V.cycles0 = f3_cycles_now();
        imm_n = 0; G->mmio_hook = imm_hook;
        return;                                                                        /* interpreter does the call */
    }
    jn = 0; jactive = 1; jmmio = 0;
    static int mmio_trace = -1;
    if (mmio_trace < 0) mmio_trace = getenv("RD_MMIO_TRACE") != NULL;
    size_t mmio_before = jmmio;
    g_current = e;
    int rc = e->fn(g_fm, &r);
    g_current = NULL;
    jactive = 0;
    if (mmio_trace && jmmio > mmio_before && G->frame > 5000 && G->frame < 5200)
        fprintf(stderr, "NATIVE-MMIO %s wrote %zu port bytes at frame %llu\n", e->name, jmmio - mmio_before,
                (unsigned long long)G->frame);
    st->calls++; gst.calls++;
    if (rc != 0) {
        jrollback();
        st->bail++; gst.bailouts++;
        if (jmmio) { st->mmio_dirty++; gst.mmio_dirty_bailouts++; }
        return;                                                                        /* interpreter runs it */
    }
    uint32_t newpc;
    if (r.pc != e->addr) newpc = r.pc;                                  /* the translation named its exit PC */
    else if (r.a[7] == sp0 + 4u) newpc = rd_nb_rd32(sp0);               /* the translation modelled its RTS */
    else {                                                              /* no known continuation */
        jrollback();
        st->bail++; gst.bailouts++;
        if (jmmio) { st->mmio_dirty++; gst.mmio_dirty_bailouts++; }
        return;
    }
    jn = 0;
    /* RD_TRACE_CONT=1: log every native continuation outside the program ROM; RD_TRACE_CONT_ALL=1
       logs every continuation in the frames named by RD_TRACE_CONT_FROM/TO, which is what catches
       a jump to a data address inside the ROM. */
    {
        static int tcont = -1;
        if (tcont < 0) tcont = getenv("RD_TRACE_CONT") != NULL;
        static int tcont_all = -1; static long long from = 0, to = 0;
        if (tcont_all < 0) {
            tcont_all = getenv("RD_TRACE_CONT_ALL") != NULL;
            const char *a = getenv("RD_TRACE_CONT_FROM");
            const char *b = getenv("RD_TRACE_CONT_TO");
            if (a) from = atoll(a);
            if (b) to = atoll(b);
        }
        int in_win = tcont_all && G && (long long)G->frame >= from && (long long)G->frame <= to;
        if ((tcont && newpc >= 0x200000u) || in_win)
            fprintf(stderr, "CONT %06X -> %06X frame=%llu\n", e->addr, newpc,
                    (unsigned long long)(G ? G->frame : 0));
    }
    store_regs(&r, newpc, 1);   /* the translation leaves SR as the ROM does */
    if (st->avg_cycles) {
        m68k_modify_timeslice(-st->avg_cycles);
        G->native_charged += st->avg_cycles;
        st->charged += (unsigned long long)st->avg_cycles; gst.native_cycles += (unsigned long long)st->avg_cycles;
    }
}

void f3_native_enable(f3_machine_t *m, int verify) {
    G = m; g_verify = verify;
    trace = getenv("RD_NATIVE_TRACE") != NULL;
    g_fm = rd_native_fm();
    hook_idx = (uint16_t *)calloc(IDX_SIZE, sizeof(uint16_t));
    hook_bits = (uint8_t *)calloc(IDX_SIZE / 8, 1);
    est = (estat_t *)calloc(rd_native_count + 1, sizeof *est);
    if (verify && !pre_ram) pre_ram = (uint8_t *)malloc(RAM_TOTAL);
    gst.hooked = 0;
    for (unsigned i = 0; i < rd_native_count; i++) {
        const rd_native_entry_t *e = &rd_native_table[i];
        if (e->addr >= 0x200000 || !allowed(e->addr)) continue;
        hook_idx[e->addr >> 1] = (uint16_t)(i + 1);
        hook_bits[e->addr >> 4] |= (uint8_t)(1u << ((e->addr >> 1) & 7));
        gst.hooked++;
    }
    m68k_set_instr_hook_callback(rd_hook);
    g_enabled = 1;
}

void f3_native_stats(f3_native_stats_t *out) { *out = gst; }

/* ------------------------------------------------------- per-frame call trace
 * RD_CALLTRACE=prefix: count how often each translated entry is reached per frame and write
 * "frame,addr,count" lines to prefix.csv when the frame ends. It counts *PC visits*, so the
 * interpreter-only build produces the same kind of data; comparing the two files shows a
 * routine that the recompiled path enters more or fewer times than the interpreter does. */
void f3_native_trace_enable(f3_machine_t *m) {
    G = m;
    if (!hook_idx) {
        hook_idx = (uint16_t *)calloc(IDX_SIZE, sizeof(uint16_t));
        hook_bits = (uint8_t *)calloc(IDX_SIZE / 8, 1);
        for (unsigned i = 0; i < rd_native_count; i++) {
            const rd_native_entry_t *e = &rd_native_table[i];
            if (e->addr >= 0x200000) continue;
            hook_idx[e->addr >> 1] = (uint16_t)(i + 1);
            hook_bits[e->addr >> 4] |= (uint8_t)(1u << ((e->addr >> 1) & 7));
        }
    }
    trace_count = (uint32_t *)calloc(rd_native_count + 1, sizeof *trace_count);
    const char *path = getenv("RD_CALLTRACE");
    char name[1024];
    snprintf(name, sizeof name, "%s.csv", path);
    trace_file = fopen(name, "w");
    if (trace_file) fprintf(trace_file, "frame,addr,count\n");
    const char *pc_frame_env = getenv("RD_PCTRACE_FRAME");
    if (pc_frame_env) {
        pc_trace_frame = atoll(pc_frame_env);
        snprintf(name, sizeof name, "%s.pc", path);
        pc_trace_file = fopen(name, "w");
        if (pc_trace_file) fprintf(pc_trace_file, "seq,pc,addr\n");
    }
    m68k_set_instr_hook_callback(rd_trace_hook);
}

void f3_native_trace_frame(void) {
    if (!trace_count) return;
    if (!trace_file) return;
    for (unsigned i = 0; i < rd_native_count; i++) {
        if (!trace_count[i]) continue;
        if (trace_file) fprintf(trace_file, "%llu,%06X,%u\n", (unsigned long long)G->frame, rd_native_table[i].addr, trace_count[i]);
        trace_count[i] = 0;
    }
}

void f3_native_report(void *file) {
    FILE *f = (FILE *)file;
    fprintf(f, "native: %u hooks, %llu calls, %llu bailouts (%llu after MMIO writes)", gst.hooked, gst.calls, gst.bailouts, gst.mmio_dirty_bailouts);
    if (g_verify) fprintf(f, ", %llu verified, %llu mismatches", gst.verified, gst.mismatches);
    if (G && G->cycles_total) {
        fprintf(f, ", recompiled code ran %.1f%% of all emulated cycles", 100.0 * (double)gst.native_cycles / (double)G->cycles_total);
    }
    fprintf(f, "\n");
    for (unsigned i = 0; i < rd_native_count; i++) {
        const estat_t *s = &est[i];
        if (!s->calls) continue;
        fprintf(f, "  %06X %-40s calls=%llu bail=%llu", rd_native_table[i].addr, rd_native_table[i].name, s->calls, s->bail);
        if (g_verify) fprintf(f, " verified=%llu mism=%llu avg_cycles=%llu", s->verified, s->mism, s->verified ? s->cycles / s->verified : 0);
        fprintf(f, "\n");
    }
}

/* A routine is admitted only if every call that ran natively matched the interpreter AND it
 * does not bail out of the translation on most of its calls. A high bail rate means the
 * translation only covers a corner of the ROM routine: the calls that do run natively are then
 * unchecked in practice (verification of a routine that bails is a handful of samples at best),
 * and the native half can have side effects the rollback does not undo. Elevator Action Returns'
 * 0x0BE28A is the case that made this rule necessary: 203 of 204 calls bailed, it was written
 * down as "clean", and its native path wrote 0xFFFF into the stage countdown. */
#define BAIL_PERCENT_MAX 2
int f3_native_profile_save(const char *path) {
    FILE *f = fopen(path, "w");
    if (!f) return -1;
    /* calls and bailouts are written too: the merge needs them to apply the same rule. */
    fprintf(f, "# addr\tstatus\tavg_cycles\tverified\tmismatches\tname\tcalls\tbails\n");
    for (unsigned i = 0; i < rd_native_count; i++) {
        const estat_t *s = &est[i];
        if (!s->verified && !s->calls) continue;
        int bails_out = s->calls && (s->bail * 100ull > s->calls * BAIL_PERCENT_MAX);
        /* A routine that was called but never compared is not verified either. */
        const char *status = (s->mism || bails_out || !s->verified) ? "dirty" : "clean";
        unsigned long long avg = s->verified ? s->cycles / s->verified : 0;
        fprintf(f, "%06X\t%s\t%llu\t%llu\t%llu\t%s\t%llu\t%llu\n", rd_native_table[i].addr, status,
                avg, s->verified, s->mism, rd_native_table[i].name, s->calls, s->bail);
    }
    fclose(f);
    return 0;
}

static void profile_apply_line(const char *line, uint8_t *listed, unsigned *nlines) {
    unsigned addr; char status[16]; unsigned long long cyc, ver = 1;
    if (line[0] == '#' || sscanf(line, "%x\t%15s\t%llu\t%llu", &addr, status, &cyc, &ver) < 3) return;
    if (!ver) strcpy(status, "dirty");   /* "clean" with zero compared calls was never verified */
    for (unsigned i = 0; i < rd_native_count; i++) if (rd_native_table[i].addr == addr) {
        listed[i] = 1; (*nlines)++;
        if (!strcmp(status, "dirty")) est[i].dirty = 1;
        else est[i].avg_cycles = (int)cyc;
    }
}
static void profile_finish(uint8_t *listed, unsigned nlines) {
    /* a profile means "only what was verified clean": everything else stays in the interpreter */
    if (nlines) for (unsigned i = 0; i < rd_native_count; i++) if (!listed[i]) est[i].dirty = 1;
    free(listed);
}

int f3_native_profile_load(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char line[512]; unsigned nlines = 0;
    uint8_t *listed = (uint8_t *)calloc(rd_native_count + 1, 1);
    while (fgets(line, sizeof line, f)) profile_apply_line(line, listed, &nlines);
    fclose(f);
    profile_finish(listed, nlines);
    return 0;
}

int f3_native_profile_load_string(const char *text) {
    char line[512]; unsigned nlines = 0;
    uint8_t *listed = (uint8_t *)calloc(rd_native_count + 1, 1);
    while (*text) {
        size_t n = strcspn(text, "\n"); if (n >= sizeof line) n = sizeof line - 1;
        memcpy(line, text, n); line[n] = 0;
        profile_apply_line(line, listed, &nlines);
        text += strcspn(text, "\n"); if (*text) text++;
    }
    profile_finish(listed, nlines);
    return (int)nlines;
}
