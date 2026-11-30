/* f3run: headless interpreter run. f3run elvactr.zip FRAMES [dump_prefix]
   Prints PC every 60 frames and dumps WRAM/video RAM at the end for comparison with ref/. */
#include "f3.h"
#include "m68k.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef RD_NATIVE
#include "f3_native.h"
#endif
static f3_machine_t M;
static void dump(const char *pfx, const char *name, const uint8_t *p, size_t n) {
    char path[512]; snprintf(path, sizeof path, "%s_%s.bin", pfx, name);
    FILE *f = fopen(path, "wb"); if (f) { fwrite(p, 1, n, f); fclose(f); }
}
int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: f3run elvactr.zip frames [prefix]\n"); return 2; }
    char err[256];
    if (f3_init(&M, argv[1], err, sizeof err)) { fprintf(stderr, "error: %s\n", err); return 1; }
    int frames = atoi(argv[2]);
#ifdef RD_NATIVE
    if (getenv("RD_NATIVE") || getenv("RD_VERIFY")) {
        uint32_t only[256], skip[256]; unsigned no = 0, ns = 0;
        const char *o = getenv("RD_NATIVE_ONLY"), *k = getenv("RD_NATIVE_SKIP");
        for (; o && *o && no < 256; ) { only[no++] = (uint32_t)strtoul(o, (char **)&o, 16); if (*o == ',') o++; }
        for (; k && *k && ns < 256; ) { skip[ns++] = (uint32_t)strtoul(k, (char **)&k, 16); if (*k == ',') k++; }
        f3_native_set_filter(only, no, skip, ns);
        f3_native_enable(&M, getenv("RD_VERIFY") != NULL);
        /* RD_PROFILE=1 loads the profile embedded at build time, so a headless run reproduces the
           shipped native subset exactly (a run without it hooks everything at zero cycle cost). */
        if (!getenv("RD_VERIFY") && getenv("RD_PROFILE")) f3_native_profile_load_string(rd_native_profile_text);
    }
#endif
    if (getenv("RD_BREAK")) M.break_pc = (uint32_t)strtoul(getenv("RD_BREAK"), 0, 16);
    /* RD_PRESS="5:4300-4306,1:6300-6308,z:7500-9000": the same scripted input the host takes,
       so a debug run can replay a play-through in the interpreter. */
    struct press { int key, bit0, bit1, from, to; } pres[64];
    int npress = 0;
    const char *press_spec = getenv("RD_PRESS");
    if (press_spec) {
        const char *q = press_spec;
        while (*q && npress < 64) {
            char name[8] = {0}; int from, to;
            const char *colon = strchr(q, ':');
            if (!colon) break;
            size_t len = (size_t)(colon - q); if (len > 7) len = 7;
            memcpy(name, q, len);
            if (sscanf(colon + 1, "%d-%d", &from, &to) != 2) break;
            struct press *pp = &pres[npress++];
            pp->from = from; pp->to = to; pp->key = 0; pp->bit0 = pp->bit1 = -1;
            if ((name[0] == 'i' || name[0] == 'j') && name[1]) {
                int bit = atoi(name + 1);
                if (name[0] == 'i') pp->bit0 = bit; else pp->bit1 = bit;
            } else pp->key = name[0];
            q = strchr(colon + 1, ',');
            if (!q) break;
            q++;
        }
    }
    /* RD_DUMP="prefix:from:to": Work RAM after every frame in [from, to), one file per frame.
       Lets a RAM diff show what a transition (a death, a stage change) actually writes. */
    char dump_prefix[512] = ""; int dump_from = 0, dump_to = -1;
    if (getenv("RD_DUMP")) sscanf(getenv("RD_DUMP"), "%511[^:]:%d:%d", dump_prefix, &dump_from, &dump_to);
    for (int i = 0; i < frames; i++) {
        M.in0 = 0xFFFF; M.in1 = 0xFFFF; M.coin_pins = 0xFE;
        for (int k = 0; k < npress; k++) {
            if (i < pres[k].from || i > pres[k].to) continue;
            if (pres[k].bit0 >= 0) { M.in0 &= (uint16_t)~(1u << pres[k].bit0); continue; }
            if (pres[k].bit1 >= 0) { M.in1 &= (uint16_t)~(1u << pres[k].bit1); continue; }
            switch (pres[k].key) {
            case '5': M.coin_pins &= (uint8_t)~0x10; break;
            case '1': M.in0 &= (uint16_t)~(1u << 12); break;
            case '2': M.in0 &= (uint16_t)~(1u << 13); break;
            case 'z': M.in0 &= (uint16_t)~(1u << 0); break;
            case 'x': M.in0 &= (uint16_t)~(1u << 1); break;
            case 'c': M.in0 &= (uint16_t)~(1u << 2); break;
            case 'v': M.in0 &= (uint16_t)~(1u << 3); break;
            case 'u': M.in1 &= (uint16_t)~(1u << 0); break;
            case 'd': M.in1 &= (uint16_t)~(1u << 1); break;
            case 'l': M.in1 &= (uint16_t)~(1u << 2); break;
            case 'r': M.in1 &= (uint16_t)~(1u << 3); break;
            }
        }
        f3_run_frame(&M);
        if (dump_prefix[0] && i >= dump_from && (dump_to < 0 || i < dump_to)) {
            char path[640]; snprintf(path, sizeof path, "%s_%05d.bin", dump_prefix, i);
            dump(path, "wram", M.wram, sizeof M.wram);
        }
        if (M.break_hit) {
            printf("BREAK at frame %d pc=%06x\n", i, m68k_get_reg(NULL, M68K_REG_PC));
            for (int r = 0; r < 8; r++) printf("D%d=%08x A%d=%08x\n", r, m68k_get_reg(NULL, (m68k_register_t)(M68K_REG_D0 + r)), r, m68k_get_reg(NULL, (m68k_register_t)(M68K_REG_A0 + r)));
            unsigned sp = m68k_get_reg(NULL, M68K_REG_SP);
            for (int k = 0; k < 8; k++) printf("[SP+%02x]=%08x\n", k * 4, M.wram[(sp - 0x400000 + k*4) & 0x1FFFF] << 24 | M.wram[(sp - 0x400000 + k*4 + 1) & 0x1FFFF] << 16 | M.wram[(sp - 0x400000 + k*4 + 2) & 0x1FFFF] << 8 | M.wram[(sp - 0x400000 + k*4 + 3) & 0x1FFFF]);
            break;
        }
        if (i % 60 == 0) printf("frame %d pc=%06x sp=%08x\n", i, m68k_get_reg(NULL, M68K_REG_PC), m68k_get_reg(NULL, M68K_REG_SP));
    }
    if (argc > 3) {
        dump(argv[3], "wram", M.wram, sizeof M.wram); dump(argv[3], "pal", M.pal, sizeof M.pal);
        dump(argv[3], "spr", M.spr, sizeof M.spr); dump(argv[3], "pf", M.pf, sizeof M.pf);
        dump(argv[3], "text", M.text, sizeof M.text); dump(argv[3], "chr", M.chr, sizeof M.chr);
        dump(argv[3], "line", M.line, sizeof M.line); dump(argv[3], "pivot", M.pivot, sizeof M.pivot);
        dump(argv[3], "ctrl", (const uint8_t *)M.vc, sizeof M.vc);
    }
#ifdef RD_NATIVE
    if (getenv("RD_NATIVE") || getenv("RD_VERIFY")) f3_native_report(stdout);
#endif
    if (getenv("RD_EEPROM_OUT")) f3_eeprom_save(&M, getenv("RD_EEPROM_OUT"));
    f3_free(&M);
    return 0;
}
