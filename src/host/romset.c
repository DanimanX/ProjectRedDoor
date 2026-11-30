#include "romset.h"
#include "miniz.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum { L_STRAIGHT, L_BYTE16, L_BYTE32, L_WORD32 } load_t;
typedef enum { R_MAIN, R_SPR, R_SPRHI, R_TILE, R_TILEHI, R_AUDIO, R_ENS } region_t;

typedef struct {
    uint32_t crc;
    const char *name;     /* MAME name, for messages only */
    region_t region;
    load_t load;
    size_t offset;        /* ROM_LOAD offset inside the region */
    size_t size;
} rom_t;

/* ROM_START( elvactr ) in MAME's taito_f3.cpp: Elevator Action Returns, Ver 2.2O 1995/02/20.
   The elvactrj and elvact2u variants share the graphics and sound ROMs and differ only in the program
   ROMs, so this loader accepts only the World set. */
static const rom_t ROMS[] = {
    {0xea5f5a32, "e02-12", R_MAIN,   L_BYTE32, 0x000000, 0x080000},
    {0xbcced8ff, "e02-11", R_MAIN,   L_BYTE32, 0x000001, 0x080000},
    {0x72f1b952, "e02-10", R_MAIN,   L_BYTE32, 0x000002, 0x080000},
    {0xcd97182b, "e02-16", R_MAIN,   L_BYTE32, 0x000003, 0x080000},
    {0xc884ebb5, "e02-03", R_SPR,    L_BYTE16, 0x000000, 0x200000},
    {0xc8e06cfb, "e02-02", R_SPR,    L_BYTE16, 0x000001, 0x200000},
    {0x2ba94726, "e02-01", R_SPRHI,  L_STRAIGHT, 0x000000, 0x200000},
    {0x29c9bd02, "e02-08", R_TILE,   L_WORD32, 0x000000, 0x200000},
    {0x5eeee925, "e02-07", R_TILE,   L_WORD32, 0x000002, 0x200000},
    {0x4c8726e9, "e02-06", R_TILEHI, L_STRAIGHT, 0x000000, 0x200000},
    {0x80932702, "e02-13", R_AUDIO,  L_BYTE16, 0x100000, 0x040000},
    {0x706671a5, "e02-14", R_AUDIO,  L_BYTE16, 0x100001, 0x040000},
    {0xb74307af, "e02-04", R_ENS,    L_BYTE16, 0x000000, 0x200000},
    {0xeb729855, "e02-05", R_ENS,    L_BYTE16, 0x400000, 0x200000},
};
#define NROMS (sizeof ROMS / sizeof ROMS[0])

static uint8_t **region_ptr(rd_romset_t *rs, region_t r, size_t **sz) {
    switch (r) {
    case R_MAIN:   *sz = &rs->maincpu_size;    return &rs->maincpu;
    case R_SPR:    *sz = &rs->sprites_size;    return &rs->sprites;
    case R_SPRHI:  *sz = &rs->sprites_hi_size; return &rs->sprites_hi;
    case R_TILE:   *sz = &rs->tilemap_size;    return &rs->tilemap;
    case R_TILEHI: *sz = &rs->tilemap_hi_size; return &rs->tilemap_hi;
    case R_AUDIO:  *sz = &rs->audiocpu_size;   return &rs->audiocpu;
    default:       *sz = &rs->ensoniq_size;    return &rs->ensoniq;
    }
}

static void place(uint8_t *dst, const rom_t *r, const uint8_t *src) {
    switch (r->load) {
    case L_STRAIGHT:
        memcpy(dst + r->offset, src, r->size);
        break;
    case L_BYTE16:
        for (size_t i = 0; i < r->size; i++) dst[r->offset + 2 * i] = src[i];
        break;
    case L_BYTE32:
        for (size_t i = 0; i < r->size; i++) dst[r->offset + 4 * i] = src[i];
        break;
    case L_WORD32:
        for (size_t i = 0; i < r->size / 2; i++) {
            dst[r->offset + 4 * i]     = src[2 * i];
            dst[r->offset + 4 * i + 1] = src[2 * i + 1];
        }
        break;
    }
}

static void set_err(char *err, size_t n, const char *fmt, const char *a, unsigned b) {
    if (err && n) snprintf(err, n, fmt, a, b);
}

int rd_romset_load(rd_romset_t *rs, const char *zip_path, char *err, size_t err_size) {
    static const size_t SIZES[] = {0x200000, 0x400000, 0x200000, 0x400000, 0x200000, 0x180000, 0x800000};
    memset(rs, 0, sizeof *rs);

    mz_zip_archive zip;
    memset(&zip, 0, sizeof zip);
    if (!mz_zip_reader_init_file(&zip, zip_path, 0)) {
        set_err(err, err_size, "cannot open zip '%s' (miniz %u)", zip_path, 0);
        return -1;
    }
    for (size_t i = 0; i < sizeof SIZES / sizeof SIZES[0]; i++) {
        size_t *sz;
        uint8_t **p = region_ptr(rs, (region_t)i, &sz);
        *p = (uint8_t *)calloc(1, SIZES[i]);
        *sz = SIZES[i];
        if (!*p) { mz_zip_reader_end(&zip); rd_romset_free(rs); return -1; }
    }

    int rc = 0;
    mz_uint nfiles = mz_zip_reader_get_num_files(&zip);
    for (size_t k = 0; k < NROMS && !rc; k++) {
        const rom_t *r = &ROMS[k];
        int found = -1;
        for (mz_uint f = 0; f < nfiles; f++) {
            mz_zip_archive_file_stat st;
            if (mz_zip_reader_file_stat(&zip, f, &st) && !st.m_is_directory &&
                st.m_crc32 == r->crc) { found = (int)f; break; }
        }
        if (found < 0) {
            set_err(err, err_size, "missing ROM %s (CRC %08x)", r->name, r->crc);
            rc = -1; break;
        }
        size_t got = 0;
        uint8_t *buf = (uint8_t *)mz_zip_reader_extract_to_heap(&zip, (mz_uint)found, &got, 0);
        if (!buf || got != r->size) {
            set_err(err, err_size, "bad size or extract failure for %s (%u bytes)", r->name, (unsigned)got);
            free(buf); rc = -1; break;
        }
        size_t *sz;
        uint8_t **dst = region_ptr(rs, r->region, &sz);
        place(*dst, r, buf);
        free(buf);
    }
    mz_zip_reader_end(&zip);
    if (rc) rd_romset_free(rs);
    return rc;
}

void rd_romset_free(rd_romset_t *rs) {
    free(rs->maincpu); free(rs->sprites); free(rs->sprites_hi); free(rs->tilemap);
    free(rs->tilemap_hi); free(rs->audiocpu); free(rs->ensoniq);
    memset(rs, 0, sizeof *rs);
}
