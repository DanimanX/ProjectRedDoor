// SPDX-License-Identifier: MIT
#ifndef F3_VIDEO_H
#define F3_VIDEO_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { F3V_WIDTH = 320, F3V_HEIGHT = 232 };

typedef struct {
    const uint8_t *tilemap;     /* 0x400000 bytes */
    const uint8_t *tilemap_hi;  /* 0x200000 bytes */
    const uint8_t *sprites;    /* 0x400000 bytes */
    const uint8_t *sprites_hi; /* 0x200000 bytes */

    /* Byte arrays in 68020 bus order. */
    const uint8_t *pal;   /* 0x8000 bytes */
    const uint8_t *spr;   /* 0x10000 bytes */
    const uint8_t *pf;    /* 0xc000 bytes */
    const uint8_t *text;  /* 0x2000 bytes */
    const uint8_t *chr;   /* 0x2000 bytes */
    const uint8_t *line;  /* 0x10000 bytes */
    const uint8_t *pivot; /* 0x10000 bytes */

    /* Eight host-order values from bus addresses 0x660000 through 0x66001c. */
    const uint32_t *ctrl;

    /* MAME's f3_config extend: 1 = four 64x32 playfields of 0x2000 bytes each
       (Elevator Action Returns); 0 = eight 32x32 playfields of 0x1000 bytes with
       the alternate-tilemap select (Darius Gaiden and most other F3 games). */
    int playfield_extend;
} f3v_inputs_t;

/* Writes (320 * scale) by (232 * scale) packed 0xRRGGBBAA pixels, row-major.
   All input pointers and the output buffer must be valid. Scale must be >= 1.
   The output is left untouched if temporary memory allocation fails. */
void f3v_render(const f3v_inputs_t *inputs, uint32_t *rgba, int scale);

#ifdef __cplusplus
}
#endif

#endif
