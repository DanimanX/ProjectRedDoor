// SPDX-License-Identifier: BSD-3-Clause
// Ported from MAME's taito_f3_v.cpp and taito_f3.cpp.
// Copyright holders: Bryan McPhail, ywy, 12Me21, and MAME contributors.
// See docs/VIDEO.md for the BSD-3-Clause notice.

#include "f3_video.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <stdatomic.h>
#if defined(_WIN32)
#include <windows.h>
#else
#include <unistd.h>
#endif

enum { H_START = 46, V_START = 24, SCREEN_LINES = 256, LAYERS = 9 };
enum { PF0, PF1, PF2, PF3, SP0, SP1, SP2, SP3, PIVOT };

typedef struct {
    int x, y, step_x, step_y;
    unsigned code, color;
    int flip_x, flip_y;
} sprite_t;

typedef struct {
    bool flip;
    unsigned pen_mask;
    size_t count;
    sprite_t sprites[0x400];
} sprite_list_t;

typedef struct {
    int pos, block_pos, step, global, subglobal;
} sprite_axis_t;

typedef struct {
    int scroll_x, accum_y, step_x, step_y, row_scroll;
    unsigned column_scroll, palette_add;
    bool alternate;
} playfield_t;

typedef struct {
    int left, right;
} span_t;

typedef struct {
    uint16_t mix;
    bool blend_select;
    bool mosaic;
} layer_t;

typedef struct {
    playfield_t pf[4];
    layer_t layer[LAYERS];
    span_t clip[4];
    unsigned alpha[4], background;
    unsigned mosaic_width;
    bool use_pivot;
} scanline_t;

typedef struct {
    unsigned src_pal, dst_pal;
    unsigned src_alpha, dst_alpha;
    unsigned src_prio, dst_prio, src_mode;
} pixel_mix_t;

typedef struct {
    unsigned palette;
    bool blend_select;
} sample_t;

typedef struct {
    const f3v_inputs_t *in;
    const uint16_t *sprites;
    size_t width;
    int scale;
    bool flip;
    int pivot_x, pivot_y, pivot_palette_y;
    bool pf_rows[6][32], text_rows[64];
    bool extend;
} video_t;

static unsigned be16(const uint8_t *p)
{
    return (unsigned)p[0] << 8 | p[1];
}

static unsigned field(unsigned value, unsigned shift, unsigned mask)
{
    return (value >> shift) & mask;
}

static int signed_word(unsigned value, unsigned sign)
{
    return (int)(value & (sign - 1)) - (int)(value & sign);
}

static int min_int(int a, int b)
{
    return a < b ? a : b;
}

static int max_int(int a, int b)
{
    return a > b ? a : b;
}

static unsigned packed_pen(const uint8_t *data, size_t addr, unsigned x)
{
    return field(data[addr + x / 2], (x & 1) * 4, 15);
}

static unsigned tile_pen(const f3v_inputs_t *in, unsigned code, unsigned x, unsigned y)
{
    const uint8_t *hi = in->tilemap_hi + code * 64 + y * 4 + (x / 8) * 2;
    return packed_pen(in->tilemap, code * 128 + y * 8, x)
         | field(hi[0], x & 7, 1) << 4
         | field(hi[1], x & 7, 1) << 5;
}

static unsigned sprite_pen(const f3v_inputs_t *in, unsigned code, unsigned x, unsigned y)
{
    unsigned hi = in->sprites_hi[code * 64 + y * 4 + x / 4];
    return packed_pen(in->sprites, code * 128 + y * 8, x)
         | field(hi, (x & 3) * 2, 3) << 4;
}

static unsigned ram_pen(const uint8_t *ram, unsigned code, unsigned x, unsigned y)
{
    /* MAME's RAM gfx layout addresses native u16 RAM. Convert to bus order. */
    return field(ram[code * 32 + y * 4 + 3 - x / 2], (x & 1) * 4, 15);
}

static void sprite_axis_update(sprite_axis_t *axis, unsigned scroll, unsigned raw,
                               bool multi, unsigned block, unsigned zoom)
{
    int pos = signed_word(raw, 0x800);
    if (scroll & 1)
        axis->subglobal = pos;
    if (scroll & 2)
        axis->global = pos;
    if (!(scroll & 8)) {
        pos += axis->global;
        if (!(scroll & 4))
            pos += axis->subglobal;
    }

    switch (block) {
    case 0:
        if (!multi) {
            axis->block_pos = pos * 256;
            axis->step = 256 - (int)zoom;
        }
        /* fall through */
    case 2:
        axis->pos = axis->block_pos;
        break;
    case 3:
        axis->pos += axis->step * 16;
        break;
    }
}

static void read_sprites(const uint8_t *ram, sprite_list_t *list, int scale)
{
    sprite_axis_t x = {.step = 256}, y = {.step = 256};
    unsigned color = 0, bank = 0;
    bool multi = false;
    /* MAME culls sprite origins against the last native pixel at 1x. */
    int edge_bias = scale == 1 ? 256 : 1;
    int right = (H_START + F3V_WIDTH) * 256 - edge_bias;
    int bottom = (V_START + F3V_HEIGHT) * 256 - edge_bias;

    list->pen_mask = 15;
    for (int slot = 0, visited = 0; slot < 0x400 && visited < 0x400; ++slot, ++visited) {
        const uint8_t *entry = ram + bank + slot * 16;
        unsigned zoom = be16(entry + 2);
        unsigned xword = be16(entry + 4);
        unsigned yword = be16(entry + 6);
        unsigned attr = be16(entry + 8);
        unsigned command = be16(entry + 10);
        unsigned jump = be16(entry + 12);

        if (yword & 0x8000) {
            list->flip = (command & 0x2000) != 0;
            list->pen_mask = 15 | field(command, 8, 3) << 4;
            bank = (command & 1) * 0x8000;
        }
        if (jump & 0x8000) {
            int target = (int)(jump & 0x3ff);
            if (target == slot)
                break;
            slot = target - 1;
        }

        if (!(attr & 0x0400))
            color = attr & 255;
        sprite_axis_update(&x, xword >> 12, xword, multi, field(attr, 14, 3), zoom & 255);
        sprite_axis_update(&y, xword >> 12, yword, multi, field(attr, 12, 3), zoom >> 8);
        multi = (attr & 0x0800) != 0;
        unsigned tile = be16(entry) | (command & 1) << 16;
        if (!tile)
            continue;

        int tx = list->flip ? 512 * 256 - x.step * 16 - x.pos : x.pos;
        int ty = list->flip ? 256 * 256 - y.step * 16 - y.pos : y.pos;
        if (tx + x.step * 16 <= H_START * 256 || tx > right ||
            ty + y.step * 16 <= V_START * 256 || ty > bottom)
            continue;
        list->sprites[list->count++] = (sprite_t){
            .x = tx, .y = ty, .step_x = x.step, .step_y = y.step,
            .code = tile & 0x7fff, .color = color,
            .flip_x = ((bool)(attr & 0x0100) != list->flip) ? 15 : 0,
            .flip_y = ((bool)(attr & 0x0200) != list->flip) ? 15 : 0,
        };
    }
}

static void rasterize_sprites(const f3v_inputs_t *in, const sprite_list_t *list,
                              uint16_t *pixels, int scale, int width, int height)
{
    for (size_t i = list->count; i > 0; --i) {
        const sprite_t *sprite = &list->sprites[i - 1];
        int base_x = sprite->x - H_START * 256;
        int base_y = sprite->y - V_START * 256;
        for (int y = 0; y < 16; ++y) {
            int64_t y_edge = (int64_t)(base_y + y * sprite->step_y) * scale;
            int y_bias = list->flip ? 0 : 255;
            int top = (int)((y_edge + y_bias) >> 8);
            int bottom = scale == 1 ? top + 1 :
                (int)((y_edge + (int64_t)sprite->step_y * scale + y_bias) >> 8);
            top = max_int(top, 0);
            bottom = min_int(bottom, height);
            if (top >= bottom)
                continue;

            for (int x = 0; x < 16; ++x) {
                int64_t x_edge = (int64_t)(base_x + x * sprite->step_x) * scale;
                int left = max_int((int)((x_edge + 128) >> 8), 0);
                int right = min_int((int)((x_edge + (int64_t)sprite->step_x * scale + 128) >> 8), width);
                if (left >= right)
                    continue;

                unsigned pen = sprite_pen(in, sprite->code, x ^ sprite->flip_x, y ^ sprite->flip_y);
                pen &= list->pen_mask;
                if (!pen)
                    continue;
                unsigned palette = 0x1000 + ((sprite->color << 4) | pen);
                for (int dy = top; dy < bottom; ++dy) {
                    uint16_t *row = pixels + (size_t)dy * width;
                    for (int dx = left; dx < right; ++dx) {
                        if (!row[dx])
                            row[dx] = palette;
                    }
                }
            }
        }
    }
}

/* Latches retain their last value when a line omits an update. */
static const uint8_t *latched(const uint8_t *ram, unsigned y,
                              unsigned section, unsigned subsection)
{
    unsigned enable = be16(ram + section * 0x200 + y * 2) >> subsection;
    if (!(enable & 0x11))
        return NULL;
    return ram + 0x4000 + section * 0x1000 + subsection * 0x200 + y * 2
         + ((enable & 0x10) ? 0x800 : 0);
}

static void read_line(const uint8_t *ram, scanline_t *line, unsigned y, bool extend)
{
    const uint8_t *p;
    for (unsigned i = 2; i < 4; ++i) {
        if ((p = latched(ram, y, 0, i))) {
            unsigned value = be16(p);
            line->pf[i].column_scroll = value & 511;
            line->pf[i].alternate = !extend && (value & 0x200) != 0;
            for (unsigned j = 0; j < 2; ++j) {
                span_t *plane = &line->clip[2 * (i - 2) + j];
                plane->left = (plane->left & 255) | field(value, 12 + j * 2, 1) << 8;
                plane->right = (plane->right & 255) | field(value, 13 + j * 2, 1) << 8;
            }
        }
    }
    for (unsigned i = 0; i < 4; ++i) {
        if ((p = latched(ram, y, 1, i))) {
            line->clip[i].left = (line->clip[i].left & 256) | p[1];
            line->clip[i].right = (line->clip[i].right & 256) | p[0];
        }
    }

    if ((p = latched(ram, y, 2, 0))) {
        line->use_pivot = (p[0] & 0xa0) != 0;
        line->layer[PIVOT].blend_select = (p[0] & 2) != 0;
        for (unsigned i = 0; i < 4; ++i) {
            layer_t *sprite = &line->layer[SP0 + i];
            sprite->mix = (sprite->mix & 0x3fff) | field(p[1], 2 * i, 3) << 14;
        }
    }
    if ((p = latched(ram, y, 2, 1))) {
        unsigned value = be16(p);
        for (unsigned i = 0; i < 4; ++i)
            line->alpha[i] = min_int(8, 15 - (int)field(value, i * 4, 15));
    }
    if ((p = latched(ram, y, 2, 2))) {
        unsigned value = be16(p);
        line->mosaic_width = 16 - field(value, 4, 15);
        for (unsigned i = 0; i < 4; ++i) {
            line->layer[PF0 + i].mosaic = field(value, i, 1);
            line->layer[SP0 + i].mosaic = field(value, 8, 1);
        }
        line->layer[PIVOT].mosaic = field(value, 9, 1);
    }
    if ((p = latched(ram, y, 2, 3)))
        line->background = be16(p);

    if ((p = latched(ram, y, 3, 1)))
        line->layer[PIVOT].mix = be16(p);
    if ((p = latched(ram, y, 3, 2))) {
        unsigned value = be16(p);
        for (unsigned i = 0; i < 4; ++i) {
            layer_t *sprite = &line->layer[SP0 + i];
            sprite->mix = (sprite->mix & 0xc00f) | (value & 0x3ff) << 4;
            sprite->blend_select = field(value, 12 + i, 1);
        }
    }
    if ((p = latched(ram, y, 3, 3))) {
        unsigned value = be16(p);
        for (unsigned i = 0; i < 4; ++i) {
            layer_t *sprite = &line->layer[SP0 + i];
            sprite->mix = (sprite->mix & 0xfff0) | field(value, i * 4, 15);
        }
    }

    static const unsigned y_order[4] = {0, 3, 2, 1};
    for (unsigned i = 0; i < 4; ++i) {
        if ((p = latched(ram, y, 4, i))) {
            line->pf[i].step_x = 256 - p[0];
            line->pf[y_order[i]].step_y = p[1] * 2;
        }
        if ((p = latched(ram, y, 5, i)))
            line->pf[i].palette_add = be16(p) * 16;
        if ((p = latched(ram, y, 6, i))) {
            unsigned value = be16(p) * 4;
            line->pf[i].row_scroll = (int)(value & ~255u) - (int)(value & 255);
        }
        if ((p = latched(ram, y, 7, i)))
            line->layer[PF0 + i].mix = be16(p);
    }
}

static int clip_spans(const scanline_t *line, unsigned mix, span_t spans[16])
{
    int count = 1;
    spans[0] = (span_t){H_START, H_START + F3V_WIDTH};
    for (unsigned i = 0; i < 4 && count; ++i) {
        if (!field(mix, 8 + i, 1))
            continue;
        int left = line->clip[i].left - 1;
        int right = line->clip[i].right - 2;
        bool inverted = field(mix, 4 + i, 1) == field(mix, 12, 1);
        int kept = 0;
        if (!inverted) {
            for (int j = 0; j < count; ++j) {
                span_t span = {max_int(spans[j].left, left), min_int(spans[j].right, right)};
                if (span.left <= span.right)
                    spans[kept++] = span;
            }
        } else {
            if (left > right)
                continue;
            /* Preserve MAME's inverted-plane range construction. */
            span_t outside[2] = {{H_START, left}, {right, H_START + F3V_WIDTH}};
            for (int side = 0; side < 2; ++side) {
                span_t span = outside[side];
                for (int j = 0; j < count && span.left < span.right; ++j) {
                    span.left = max_int(spans[j].left, span.left);
                    span.right = max_int(spans[j].left, span.right);
                }
                if (span.left < span.right)
                    outside[kept++] = span;
            }
            int previous = count;
            count = 0;
            for (int j = 0; j < kept; ++j) {
                for (int repeat = 0; repeat < previous; ++repeat)
                    spans[count++] = outside[j];
            }
            continue;
        }
        count = kept;
    }
    return count;
}

static sample_t playfield_pixel(const video_t *video, const playfield_t *pf,
                                unsigned layer, int64_t x, int sub_y)
{
    int fx = pf->scroll_x + pf->row_scroll + 10 * (pf->step_x - 256);
    int sx = ((fx + x * pf->step_x / video->scale) >> 8) + H_START;
    int sy = ((pf->accum_y + (int64_t)sub_y * pf->step_y / video->scale) >> 8)
           + pf->column_scroll;
    const unsigned width_mask = video->extend ? 1023u : 511u;
    sx &= (int)width_mask;
    sy &= 511;
    if (video->flip) {
        sx ^= (int)width_mask;
        sy ^= 511;
    }

    unsigned map = layer + (pf->alternate ? 2 : 0);
    if (!video->pf_rows[map][sy >> 4])
        return (sample_t){0};
    const uint8_t *tile = video->in->pf + map * (video->extend ? 0x2000 : 0x1000)
                        + ((sy >> 4) * (video->extend ? 64 : 32) + (sx >> 4)) * 4;
    unsigned attr = be16(tile);
    unsigned code = be16(tile + 2) & 0x7fff;
    unsigned tx = (sx & 15) ^ ((attr & 0x4000) ? 15 : 0);
    unsigned ty = (sy & 15) ^ ((attr & 0x8000) ? 15 : 0);
    unsigned color = attr & 511;
    unsigned pen_mask = 15 | ((field(attr, 10, 3) & ~color) << 4);
    unsigned pen = tile_pen(video->in, code, tx, ty) & pen_mask;
    return (sample_t){pen ? (color << 4) + pen + pf->palette_add : 0,
                      field(attr, 9, 1)};
}

static sample_t pivot_pixel(const video_t *video, const scanline_t *line, int x, int y)
{
    unsigned height_mask = line->use_pivot ? 255 : 511;
    unsigned sx = (x + H_START + video->pivot_x) & 511;
    unsigned sy = (y + video->pivot_y) & height_mask;
    if (video->flip) {
        sx ^= 511;
        sy ^= height_mask;
    }

    unsigned tx = sx >> 3, ty = sy >> 3;
    unsigned text_y = ty;
    if (line->use_pivot)
        text_y += (((ty * 8 + video->pivot_palette_y) & 256) ? 32 : 0);
    else if (!video->text_rows[text_y])
        return (sample_t){0};

    unsigned attr = be16(video->in->text + (text_y * 64 + tx) * 2);
    unsigned code = line->use_pivot ? tx * 32 + ty : attr & 255;
    unsigned px = (sx & 7) ^ ((attr & 0x0100) ? 7 : 0);
    unsigned py = (sy & 7) ^ ((attr & 0x8000) ? 7 : 0);
    unsigned pen = ram_pen(line->use_pivot ? video->in->pivot : video->in->chr, code, px, py);
    return (sample_t){pen ? field(attr, 9, 63) * 16 + pen : 0,
                      line->layer[PIVOT].blend_select};
}

static void mix_pixel(pixel_mix_t *pixel, unsigned mix, sample_t sample,
                      const unsigned alpha[4])
{
    unsigned priority = mix & 15;
    unsigned mode = mix >> 14;
    unsigned sel = sample.blend_select;
    if (priority > pixel->src_prio) {
        if (mode == 1 || mode == 2) {
            unsigned contribution = alpha[(mode == 1 ? 2 : 0) + sel];
            if (!contribution)
                return;
            pixel->src_alpha = contribution;
        } else {
            if (!alpha[sel] && !alpha[2 + sel])
                return;
            pixel->src_alpha = alpha[2 + sel];
            pixel->dst_alpha = alpha[sel];
            pixel->dst_prio = priority;
            pixel->dst_pal = sample.palette;
        }
        pixel->src_pal = sample.palette;
        pixel->src_mode = mode;
        pixel->src_prio = priority;
    } else if (priority >= pixel->dst_prio) {
        /* A priority collision clears the palette index on the destination bus. */
        pixel->dst_pal = priority == pixel->dst_prio ? 0 : sample.palette;
        pixel->dst_prio = priority;
        pixel->dst_alpha = alpha[(pixel->src_mode == 1 ? 0 : 2) + sel];
    }
}

static uint32_t rgb_pixel(const uint8_t *palette, const pixel_mix_t *pixel)
{
    const uint8_t *src = palette + (pixel->src_pal & 0x1fff) * 4;
    const uint8_t *dst = palette + (pixel->dst_pal & 0x1fff) * 4;
    uint32_t result = 0;
    for (int channel = 1; channel <= 3; ++channel) {
        unsigned value = (src[channel] * pixel->src_alpha + dst[channel] * pixel->dst_alpha) >> 3;
        result = (result << 8) | (uint32_t)min_int(value, 255);
    }
    return (result << 8) | 255;
}

static void draw_scanline(const video_t *video, const scanline_t *line,
                           pixel_mix_t *pixels, uint32_t *out, int y)
{
    static const unsigned tie_order[LAYERS] = {PIVOT, SP0, PF0, SP3, PF3, SP2, PF2, SP1, PF1};
    unsigned order[LAYERS];
    span_t clips[LAYERS][16];
    int clip_counts[LAYERS];
    int active = 0;
    for (unsigned i = 0; i < LAYERS; ++i) {
        unsigned id = tie_order[i];
        unsigned mix = line->layer[id].mix;
        bool sprite = id >= SP0 && id <= SP3;
        if (!(mix & 0x2000) || (mix >> 14) == (sprite ? 0u : 3u))
            continue;
        clip_counts[id] = clip_spans(line, mix, clips[id]);
        int j = active++;
        while (j > 0 && (line->layer[order[j - 1]].mix & 15) < (mix & 15)) {
            order[j] = order[j - 1];
            --j;
        }
        order[j] = id;
    }

    int scale = video->scale;
    for (int sub_y = 0; sub_y < scale; ++sub_y) {
        for (size_t x = 0; x < video->width; ++x)
            pixels[x] = (pixel_mix_t){.dst_pal = line->background, .dst_alpha = 8, .src_mode = 255};

        size_t row = (size_t)(y - V_START) * scale + sub_y;
        const uint16_t *sprite_row = video->sprites + row * video->width;
        for (int i = 0; i < active; ++i) {
            unsigned id = order[i];
            const layer_t *layer = &line->layer[id];
            for (int span = 0; span < clip_counts[id]; ++span) {
                int left = max_int(clips[id][span].left, H_START) - H_START;
                int right = min_int(clips[id][span].right, H_START + F3V_WIDTH) - H_START;
                for (int x = left * scale; x < right * scale; ++x) {
                    pixel_mix_t *pixel = &pixels[x];
                    if (pixel->src_mode == layer->mix >> 14)
                        continue;

                    int sample_x = x;
                    if (layer->mosaic) {
                        int counter = (x / scale + 114) % 432;
                        sample_x -= (counter % (int)line->mosaic_width) * scale + x % scale;
                    }
                    sample_t sample;
                    if (id < SP0)
                        sample = playfield_pixel(video, &line->pf[id], id, sample_x,
                                                 y ? sub_y : 0);
                    else if (id == PIVOT) {
                        int native_x = sample_x >= 0 ? sample_x / scale : (sample_x + 1) / scale - 1;
                        sample = pivot_pixel(video, line, native_x, y);
                    } else {
                        if (sample_x < 0)
                            continue;
                        sample = (sample_t){sprite_row[sample_x], layer->blend_select};
                        if (field(sample.palette, 10, 3) != id - SP0)
                            continue;
                    }
                    if (sample.palette)
                        mix_pixel(pixel, layer->mix, sample, line->alpha);
                }
            }
        }
        for (size_t x = 0; x < video->width; ++x)
            out[row * video->width + x] = rgb_pixel(video->in->pal, &pixels[x]);
    }
}

static unsigned control_half(const f3v_inputs_t *in, unsigned index)
{
    return field(in->ctrl[index / 2], (index & 1) ? 0 : 16, 65535);
}

enum { MAX_BANDS = 16, TASKS_PER_THREAD = 4, MAX_TASKS = MAX_BANDS * TASKS_PER_THREAD };
typedef struct {
    const video_t *video;
    const scanline_t *line0;
    const f3v_inputs_t *in;
    uint32_t *rgba;
    atomic_int next;                 /* next task (band of lines) to take */
    int ntasks, width;
    bool flip;
} bands_t;

/* Worker: takes bands of lines until none are left. Each band replays the per-line state from line 0 without drawing,
   then draws its own lines into this worker's scratch row. Hybrid CPUs (P+E cores) balance themselves this way. */
static void *band_main(void *arg)
{
    bands_t *b = arg;
    pixel_mix_t *pixels = malloc((size_t)b->width * sizeof(*pixels));
    if (!pixels)
        return NULL;
    int visible = SCREEN_LINES - V_START;
    for (;;) {
        int task = atomic_fetch_add(&b->next, 1);
        if (task >= b->ntasks)
            break;
        int y0 = V_START + visible * task / b->ntasks, y1 = V_START + visible * (task + 1) / b->ntasks;
        scanline_t line = *b->line0;
        for (int y = 0; y < y1; ++y) {
            read_line(b->in->line, &line, b->flip ? 255 - y : y, b->video->extend);
            if (y >= y0)
                draw_scanline(b->video, &line, pixels, b->rgba, y);
            if (y != 0) {
                for (unsigned i = 0; i < 4; ++i)
                    line.pf[i].accum_y += line.pf[i].step_y;
            }
        }
    }
    free(pixels);
    return NULL;
}

/* Threads used for one frame: RD_VIDEO_THREADS overrides. By default scale >= 2 uses up to 8 cores; 1x stays serial except on
   2..4-core CPUs (handhelds), where one thread cannot draw a frame inside its 16.7 ms budget (A53: 18 ms) and cores-1 are used. */
static int video_threads(int scale)
{
    static int override_n = -1, cores_n = 0;
    if (override_n < 0) {
        const char *e = getenv("RD_VIDEO_THREADS");
        override_n = e ? atoi(e) : 0;
#if defined(_WIN32)
        SYSTEM_INFO si; GetSystemInfo(&si); int cores = (int)si.dwNumberOfProcessors;
#else
        int cores = (int)sysconf(_SC_NPROCESSORS_ONLN);
#endif
        cores_n = cores > 8 ? 8 : (cores < 1 ? 1 : cores);
    }
    if (override_n > 0)
        return override_n > MAX_BANDS ? MAX_BANDS : override_n;
    if (scale >= 2)
        return cores_n;
    return (cores_n >= 2 && cores_n <= 4) ? cores_n - 1 : 1;
}

void f3v_render(const f3v_inputs_t *in, uint32_t *rgba, int scale)
{
    if (scale < 1 || scale > INT32_MAX / (F3V_WIDTH + 16))
        return;
    int width = F3V_WIDTH * scale, height = F3V_HEIGHT * scale;
    if ((size_t)width > SIZE_MAX / sizeof(uint32_t) / (size_t)height ||
        (size_t)width > SIZE_MAX / sizeof(pixel_mix_t))
        return;

    uint16_t *sprites = calloc((size_t)width * height, sizeof(*sprites));
    if (!sprites)
        return;

    sprite_list_t list = {0};
    read_sprites(in->spr, &list, scale);
    rasterize_sprites(in, &list, sprites, scale, width, height);

    int pivot_x = control_half(in, 12);
    int pivot_y = control_half(in, 13);
    video_t video = {
        .in = in, .sprites = sprites, .width = width, .scale = scale, .flip = list.flip,
        .pivot_x = list.flip ? pivot_x - 12 : -pivot_x - 5,
        .pivot_y = list.flip ? pivot_y : -pivot_y,
        .pivot_palette_y = pivot_y + (list.flip ? 256 : 0),
        .extend = in->playfield_extend != 0
    };
    if (video.extend) {
        for (int map = 0; map < 4; ++map) {
            for (int row = 0; row < 32; ++row) {
                const uint8_t *tiles = in->pf + map * 0x2000 + row * 256;
                for (int x = 0; x < 64; ++x)
                    video.pf_rows[map][row] |= be16(tiles + x * 4 + 2) != 0;
            }
        }
    } else {
        for (int map = 0; map < 6; ++map) {
            for (int row = 0; row < 32; ++row) {
                const uint8_t *tiles = in->pf + map * 0x1000 + row * 128;
                for (int x = 0; x < 32; ++x)
                    video.pf_rows[map][row] |= be16(tiles + x * 4 + 2) != 0;
            }
        }
    }
    for (int row = 0; row < 64; ++row) {
        const uint8_t *tiles = in->text + row * 128;
        for (int x = 0; x < 64; ++x)
            video.text_rows[row] |= tiles[x * 2 + 1] != 0;
    }

    scanline_t line0 = {.mosaic_width = 16};
    for (unsigned i = 0; i < 4; ++i) {
        unsigned raw_x = control_half(in, i) + (40 - i * 4) * 64;
        /* The extra flipped X offset wraps by exactly 1024 pixels. */
        line0.pf[i].scroll_x = ((signed_word(raw_x, 32768) * 4) ^ 252) - H_START * 256;
        line0.pf[i].accum_y = signed_word(control_half(in, i + 4) + 128, 32768) * 2;
        line0.pf[i].step_x = 128;
    }

    /* Scanlines only depend on each other through the per-line state in scanline_t, which is cheap to advance, so
       the visible lines are split into bands: every band replays the state from line 0 without drawing, then draws its
       own lines with its own scratch row. Output is bit-identical to rendering the lines in order. */
    int nthreads = video_threads(scale);
    bands_t bands = {.video = &video, .line0 = &line0, .in = in, .rgba = rgba, .ntasks = nthreads == 1 ? 1 : nthreads * TASKS_PER_THREAD,
                     .width = width, .flip = list.flip};
    if (bands.ntasks > MAX_TASKS)
        bands.ntasks = MAX_TASKS;
    atomic_init(&bands.next, 0);
    pthread_t tid[MAX_BANDS];
    bool started[MAX_BANDS] = {false};
    for (int t = 1; t < nthreads; ++t)
        started[t] = pthread_create(&tid[t], NULL, band_main, &bands) == 0;
    band_main(&bands);                           /* the calling thread works too; it also finishes any band a failed thread left */
    for (int t = 1; t < nthreads; ++t)
        if (started[t])
            pthread_join(tid[t], NULL);
    free(sprites);
}
