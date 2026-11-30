/* f3run: headless interpreter run. f3run elvactr.zip FRAMES [dump_prefix]
   Prints PC every 60 frames and dumps WRAM/video RAM at the end for comparison with ref/. */
#include "f3.h"
#include "m68k.h"
#include <stdio.h>
#include <stdlib.h>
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
    for (int i = 0; i < frames; i++) {
        f3_run_frame(&M);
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
