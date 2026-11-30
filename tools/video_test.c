// SPDX-License-Identifier: MIT
#include "f3_video.h"
#include "romset.h"

#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct {
    uint8_t pal[0x8000], spr[0x10000], pf[0xc000], text[0x2000];
    uint8_t chr[0x2000], line[0x10000], pivot[0x10000];
    uint32_t ctrl[8];
} frame_t;

static bool read_region(const char *dir, int frame, const char *name,
                        uint8_t *bytes, size_t size, bool optional)
{
    char path[4096];
    int len = snprintf(path, sizeof(path), "%s/f%04d_%s.bin", dir, frame, name);
    if (len < 0 || (size_t)len >= sizeof(path)) {
        fprintf(stderr, "Reference path is too long\n");
        return false;
    }
    FILE *file = fopen(path, "rb");
    if (!file) {
        if (optional && errno == ENOENT)
            return true;
        perror(path);
        return false;
    }
    bool ok = fread(bytes, 1, size, file) == size && fgetc(file) == EOF && !ferror(file);
    if (!ok)
        fprintf(stderr, "%s: expected %zu bytes\n", path, size);
    fclose(file);
    return ok;
}

static bool read_frame(const char *dir, int frame, frame_t *ram)
{
    uint8_t ctrl[32];
    struct region {
        const char *name;
        uint8_t *data;
        size_t size;
    } regions[] = {
        {"pal", ram->pal, sizeof(ram->pal)}, {"spr", ram->spr, sizeof(ram->spr)},
        {"pf", ram->pf, sizeof(ram->pf)}, {"text", ram->text, sizeof(ram->text)},
        {"chr", ram->chr, sizeof(ram->chr)}, {"line", ram->line, sizeof(ram->line)},
        {"pivot", ram->pivot, sizeof(ram->pivot)}, {"ctrl", ctrl, sizeof(ctrl)}
    };

    for (size_t i = 0; i < sizeof(regions) / sizeof(regions[0]); ++i) {
        if (!read_region(dir, frame, regions[i].name, regions[i].data, regions[i].size, false))
            return false;
    }
    for (int i = 0; i < 8; ++i) {
        const uint8_t *p = ctrl + 4 * i;
        ram->ctrl[i] = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
    }
    /* MAME's displayed sprite list was captured two screen updates earlier. */
    return read_region(dir, frame, "spr_lag2", ram->spr, sizeof(ram->spr), true);
}

static bool write_ppm(const char *dir, int frame, const uint32_t *rgba, int scale)
{
    char path[4096];
    int len = scale == 1
        ? snprintf(path, sizeof(path), "%s/out_f%04d.ppm", dir, frame)
        : snprintf(path, sizeof(path), "%s/out_f%04d_%dx.ppm", dir, frame, scale);
    if (len < 0 || (size_t)len >= sizeof(path)) {
        fprintf(stderr, "Output path is too long\n");
        return false;
    }

    FILE *file = fopen(path, "wb");
    if (!file) {
        perror(path);
        return false;
    }

    int width = F3V_WIDTH * scale, height = F3V_HEIGHT * scale;
    bool ok = fprintf(file, "P6\n%d %d\n255\n", width, height) > 0;
    size_t count = (size_t)width * height;
    for (size_t i = 0; ok && i < count; ++i) {
        uint32_t color = rgba[i];
        uint8_t pixel[3] = {color >> 24, color >> 16, color >> 8};
        ok = fwrite(pixel, 1, sizeof(pixel), file) == sizeof(pixel);
    }
    if (fclose(file) != 0)
        ok = false;
    if (ok)
        puts(path);
    else
        fprintf(stderr, "%s: could not write image\n", path);
    return ok;
}

static int positive_int(const char *text)
{
    char *end;
    errno = 0;
    long value = strtol(text, &end, 10);
    return errno || *end || value < 1 || value > INT_MAX ? 0 : (int)value;
}

int main(int argc, char **argv)
{
    static const int default_frames[] = {300, 700, 1100, 1500};
    if (argc < 2) {
        fprintf(stderr, "Usage: %s elvactr.zip [ref-dir [scale [frame ...]]]\n", argv[0]);
        return 2;
    }
    const char *dir = argc > 2 ? argv[2] : "ref";
    int scale = argc > 3 ? positive_int(argv[3]) : 1;
    if (!scale || scale > INT_MAX / (F3V_WIDTH + 16) ||
        (size_t)(F3V_WIDTH * scale) > SIZE_MAX / sizeof(uint32_t) / (F3V_HEIGHT * scale)) {
        fprintf(stderr, "Invalid scale\n");
        return 2;
    }

    char err[256];
    rd_romset_t rom;
    if (rd_romset_load(&rom, argv[1], err, sizeof(err))) {
        fprintf(stderr, "%s\n", err);
        return 1;
    }

    frame_t *ram = malloc(sizeof(*ram));
    size_t pixels = (size_t)F3V_WIDTH * F3V_HEIGHT * scale * scale;
    uint32_t *rgba = malloc(pixels * sizeof(*rgba));
    int status = 0;
    if (!ram || !rgba) {
        fprintf(stderr, "Could not allocate frame buffers\n");
        status = 1;
    } else {
        const f3v_inputs_t inputs = {
            .tilemap = rom.tilemap, .tilemap_hi = rom.tilemap_hi,
            .sprites = rom.sprites, .sprites_hi = rom.sprites_hi,
            .pal = ram->pal, .spr = ram->spr, .pf = ram->pf, .text = ram->text,
            .chr = ram->chr, .line = ram->line, .pivot = ram->pivot, .ctrl = ram->ctrl,
            .playfield_extend = 1,   /* Elevator Action Returns' f3_config */
        };
        int frames = argc > 4 ? argc - 4 : 4;
        for (int i = 0; i < frames; ++i) {
            int frame = argc > 4 ? positive_int(argv[4 + i]) : default_frames[i];
            if (!frame) {
                fprintf(stderr, "Invalid frame: %s\n", argv[4 + i]);
                status = 2;
                continue;
            }
            if (!read_frame(dir, frame, ram)) {
                status = 1;
                continue;
            }
            rgba[0] = 0;
            f3v_render(&inputs, rgba, scale);
            if (!rgba[0]) {
                fprintf(stderr, "Could not render frame %d\n", frame);
                status = 1;
            } else if (!write_ppm(dir, frame, rgba, scale)) {
                status = 1;
            }
        }
    }
    free(rgba);
    free(ram);
    rd_romset_free(&rom);
    return status;
}
