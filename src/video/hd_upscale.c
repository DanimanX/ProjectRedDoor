// SPDX-License-Identifier: MIT
// Multi-threaded edge-directed HD pixel-art upscaler (xBR 2x / 3x / 4x).
// Pixels are packed 0xRRGGBBAA (matching f3v_render output).

#include "hd_upscale.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#if defined(_WIN32)
#include <windows.h>
#else
#include <unistd.h>
#endif

static inline int clamp_i(int v, int lo, int hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

/* Perceptual YCbCr weighted color distance (fast integer approximation of xBR's YUV metric). */
static inline unsigned color_dist(uint32_t a, uint32_t b) {
    if (a == b) return 0;
    int ra = (int)((a >> 24) & 0xFFu), ga = (int)((a >> 16) & 0xFFu), ba = (int)((a >> 8) & 0xFFu);
    int rb = (int)((b >> 24) & 0xFFu), gb = (int)((b >> 16) & 0xFFu), bb = (int)((b >> 8) & 0xFFu);
    int dr = ra - rb, dg = ga - gb, db = ba - bb;
    int dy = (dr * 299 + dg * 587 + db * 114) / 1000;
    int du = (-dr * 169 - dg * 331 + db * 500) / 1000;
    int dv = (dr * 500 - dg * 419 - db * 81) / 1000;
    if (dy < 0) dy = -dy;
    if (du < 0) du = -du;
    if (dv < 0) dv = -dv;
    return (unsigned)(dy * 48 + du * 7 + dv * 6);
}

static inline bool colors_close(uint32_t a, uint32_t b) {
    return color_dist(a, b) < 1150u;
}

/* Alpha-blend `src` into `dst` with weight `w` / 256 (0 = dst, 256 = src). */
static inline uint32_t blend_w(uint32_t dst, uint32_t src, unsigned w) {
    if (w == 0) return dst;
    if (w >= 256) return src;
    unsigned inv = 256u - w;
    unsigned r = (((dst >> 24) & 0xFFu) * inv + ((src >> 24) & 0xFFu) * w) >> 8;
    unsigned g = (((dst >> 16) & 0xFFu) * inv + ((src >> 16) & 0xFFu) * w) >> 8;
    unsigned b = (((dst >> 8)  & 0xFFu) * inv + ((src >> 8)  & 0xFFu) * w) >> 8;
    return (r << 24) | (g << 16) | (b << 8) | 0xFFu;
}

/* Subtle HD micro-contrast boost on blended edge pixels to preserve arcade crispness. */
static inline uint32_t hd_boost(uint32_t c, uint32_t ref) {
    int rc = (int)((c >> 24) & 0xFFu), gc = (int)((c >> 16) & 0xFFu), bc = (int)((c >> 8) & 0xFFu);
    int rr = (int)((ref >> 24) & 0xFFu), gr = (int)((ref >> 16) & 0xFFu), br = (int)((ref >> 8) & 0xFFu);
    /* Push slightly (+8%) away from local neighbor average for crisp HD vector look */
    rc = clamp_i(rc + ((rc - rr) >> 4), 0, 255);
    gc = clamp_i(gc + ((gc - gr) >> 4), 0, 255);
    bc = clamp_i(bc + ((bc - br) >> 4), 0, 255);
    return ((uint32_t)rc << 24) | ((uint32_t)gc << 16) | ((uint32_t)bc << 8) | 0xFFu;
}

/* Evaluate one corner of the xBR kernel (rotated into bottom-right corner orientation):
     .  b1 c1 .  .
     a0 a  b  c  c4
     d0 d  e  f  f4
     g0 g  h  i  i4
     .  g5 h5 i5 .
   Returns blend mode:
     0 = no blend
     1 = normal 45-deg corner
     2 = shallow 2:1 slope (horizontal)
     3 = steep 1:2 slope (vertical)
   and writes the chosen neighbor blend color into `*px_out`. */
static inline int xbr_corner(
    uint32_t pe, uint32_t pi, uint32_t ph, uint32_t pf,
    uint32_t pg, uint32_t pc, uint32_t pd, uint32_t pb,
    uint32_t f4, uint32_t i4, uint32_t h5, uint32_t i5,
    uint32_t *px_out)
{
    if (pe == ph || pe == pf) return 0;

    unsigned e = color_dist(pe, pc) + color_dist(pe, pg) + color_dist(pi, h5) + color_dist(pi, f4)
               + 4u * color_dist(ph, pf);
    unsigned i = color_dist(ph, pd) + color_dist(ph, i5) + color_dist(pf, i4) + color_dist(pf, pb)
               + 4u * color_dist(pe, pi);
    if (e >= i) return 0;

    /* Pick whichever of pf/ph is closer to pe for clean anti-aliased edge */
    *px_out = (color_dist(pe, pf) <= color_dist(pe, ph)) ? pf : ph;

    /* Check if this corner is a steep (1:2), shallow (2:1), or standard 45-degree edge */
    bool ex = (pe != pg && pe != pc);
    if (!ex) return 1;

    unsigned ke = color_dist(pf, pg);
    unsigned ki = color_dist(ph, pc);
    bool left  = (ke * 2u <= ki) && (pe != pg) && (pd != pg);
    bool up    = (ki * 2u <= ke) && (pe != pc) && (pb != pc);

    if (left && !up) return 2;   /* shallow horizontal slope */
    if (up && !left) return 3;   /* steep vertical slope */
    return 1;                    /* 45-degree diagonal */
}

/* Apply corner blend into a 2x2, 3x3, or 4x4 output block (indices already rotated for the corner). */
static inline void apply_2x(uint32_t *b00, uint32_t *b01, uint32_t *b10, uint32_t *b11,
                            int mode, uint32_t px) {
    (void)b00;
    if (mode == 1) {
        *b11 = blend_w(*b11, px, 128);
    } else if (mode == 2) {
        *b11 = blend_w(*b11, px, 192);
        *b10 = blend_w(*b10, px, 64);
    } else if (mode == 3) {
        *b11 = blend_w(*b11, px, 192);
        *b01 = blend_w(*b01, px, 64);
    }
}

static inline void apply_3x(uint32_t *p[9], int mode, uint32_t px) {
    /* 3x3 indices:
       0 1 2
       3 4 5
       6 7 8  (bottom-right is 8) */
    if (mode == 1) {
        *p[8] = blend_w(*p[8], px, 224);
        *p[7] = blend_w(*p[7], px, 64);
        *p[5] = blend_w(*p[5], px, 64);
    } else if (mode == 2) {
        *p[8] = px;
        *p[7] = blend_w(*p[7], px, 192);
        *p[6] = blend_w(*p[6], px, 64);
        *p[5] = blend_w(*p[5], px, 64);
    } else if (mode == 3) {
        *p[8] = px;
        *p[5] = blend_w(*p[5], px, 192);
        *p[2] = blend_w(*p[2], px, 64);
        *p[7] = blend_w(*p[7], px, 64);
    }
}

static inline void apply_4x(uint32_t *p[16], int mode, uint32_t px) {
    /* 4x4 indices:
        0  1  2  3
        4  5  6  7
        8  9 10 11
       12 13 14 15 (bottom-right is 15) */
    if (mode == 1) {
        *p[15] = px;
        *p[14] = blend_w(*p[14], px, 192);
        *p[11] = blend_w(*p[11], px, 192);
        *p[10] = blend_w(*p[10], px, 64);
    } else if (mode == 2) {
        *p[15] = px;
        *p[14] = px;
        *p[13] = blend_w(*p[13], px, 192);
        *p[12] = blend_w(*p[12], px, 64);
        *p[11] = blend_w(*p[11], px, 192);
        *p[10] = blend_w(*p[10], px, 64);
    } else if (mode == 3) {
        *p[15] = px;
        *p[11] = px;
        *p[7]  = blend_w(*p[7], px, 192);
        *p[3]  = blend_w(*p[3], px, 64);
        *p[14] = blend_w(*p[14], px, 192);
        *p[10] = blend_w(*p[10], px, 64);
    }
}

typedef struct {
    const uint32_t *src;
    uint32_t *dst;
    int src_w, src_h, scale;
    atomic_int next_row;
} hd_job_t;

static void upscale_rows(const hd_job_t *job, int y0, int y1) {
    const uint32_t *src = job->src;
    uint32_t *dst = job->dst;
    const int sw = job->src_w, sh = job->src_h, sc = job->scale;
    const int dw = sw * sc;

    for (int y = y0; y < y1; ++y) {
        const int ym2 = clamp_i(y - 2, 0, sh - 1);
        const int ym1 = clamp_i(y - 1, 0, sh - 1);
        const int yp1 = clamp_i(y + 1, 0, sh - 1);
        const int yp2 = clamp_i(y + 2, 0, sh - 1);

        const uint32_t *rm2 = src + (size_t)ym2 * sw;
        const uint32_t *rm1 = src + (size_t)ym1 * sw;
        const uint32_t *r0  = src + (size_t)y   * sw;
        const uint32_t *rp1 = src + (size_t)yp1 * sw;
        const uint32_t *rp2 = src + (size_t)yp2 * sw;

        for (int x = 0; x < sw; ++x) {
            const uint32_t e = r0[x];
            const int xm2 = clamp_i(x - 2, 0, sw - 1);
            const int xm1 = clamp_i(x - 1, 0, sw - 1);
            const int xp1 = clamp_i(x + 1, 0, sw - 1);
            const int xp2 = clamp_i(x + 2, 0, sw - 1);

            const uint32_t b = rm1[x], d = r0[xm1], f = r0[xp1], h = rp1[x];

            /* Fast path: solid flat interior pixel (very common in space backgrounds & UI) */
            if (e == b && e == d && e == f && e == h) {
                uint32_t *out = dst + (size_t)(y * sc) * dw + (size_t)(x * sc);
                for (int sy = 0; sy < sc; ++sy) {
                    uint32_t *row = out + (size_t)sy * dw;
                    for (int sx = 0; sx < sc; ++sx) row[sx] = e;
                }
                continue;
            }

            const uint32_t a1 = rm2[xm1], b1 = rm2[x], c1 = rm2[xp1];
            const uint32_t a0 = rm1[xm2], a  = rm1[xm1], c  = rm1[xp1], c4 = rm1[xp2];
            const uint32_t d0 = r0[xm2],                                f4 = r0[xp2];
            const uint32_t g0 = rp1[xm2], g  = rp1[xm1], i  = rp1[xp1], i4 = rp1[xp2];
            const uint32_t g5 = rp2[xm1], h5 = rp2[x],   i5 = rp2[xp1];

            uint32_t px_br = e, px_bl = e, px_tr = e, px_tl = e;
            int m_br = xbr_corner(e, i, h, f, g, c, d, b, f4, i4, h5, i5, &px_br);
            int m_bl = xbr_corner(e, g, d, h, a, i, b, f, h5, g5, d0, g0, &px_bl);
            int m_tr = xbr_corner(e, c, f, b, i, a, h, d, b1, c1, f4, c4, &px_tr);
            int m_tl = xbr_corner(e, a, b, d, c, g, f, h, d0, a0, b1, a1, &px_tl);

            uint32_t blk[16];
            for (int k = 0; k < sc * sc; ++k) blk[k] = e;

            if (sc == 2) {
                if (m_br) apply_2x(&blk[0], &blk[1], &blk[2], &blk[3], m_br, px_br);
                if (m_bl) apply_2x(&blk[1], &blk[3], &blk[0], &blk[2], m_bl, px_bl);
                if (m_tr) apply_2x(&blk[2], &blk[0], &blk[3], &blk[1], m_tr, px_tr);
                if (m_tl) apply_2x(&blk[3], &blk[2], &blk[1], &blk[0], m_tl, px_tl);
            } else if (sc == 3) {
                if (m_br) { uint32_t *p[9] = {&blk[0],&blk[1],&blk[2],&blk[3],&blk[4],&blk[5],&blk[6],&blk[7],&blk[8]}; apply_3x(p, m_br, px_br); }
                if (m_bl) { uint32_t *p[9] = {&blk[2],&blk[5],&blk[8],&blk[1],&blk[4],&blk[7],&blk[0],&blk[3],&blk[6]}; apply_3x(p, m_bl, px_bl); }
                if (m_tr) { uint32_t *p[9] = {&blk[6],&blk[3],&blk[0],&blk[7],&blk[4],&blk[1],&blk[8],&blk[5],&blk[2]}; apply_3x(p, m_tr, px_tr); }
                if (m_tl) { uint32_t *p[9] = {&blk[8],&blk[7],&blk[6],&blk[5],&blk[4],&blk[3],&blk[2],&blk[1],&blk[0]}; apply_3x(p, m_tl, px_tl); }
            } else {
                if (m_br) { uint32_t *p[16] = {&blk[0],&blk[1],&blk[2],&blk[3],&blk[4],&blk[5],&blk[6],&blk[7],&blk[8],&blk[9],&blk[10],&blk[11],&blk[12],&blk[13],&blk[14],&blk[15]}; apply_4x(p, m_br, px_br); }
                if (m_bl) { uint32_t *p[16] = {&blk[3],&blk[7],&blk[11],&blk[15],&blk[2],&blk[6],&blk[10],&blk[14],&blk[1],&blk[5],&blk[9],&blk[13],&blk[0],&blk[4],&blk[8],&blk[12]}; apply_4x(p, m_bl, px_bl); }
                if (m_tr) { uint32_t *p[16] = {&blk[12],&blk[8],&blk[4],&blk[0],&blk[13],&blk[9],&blk[5],&blk[1],&blk[14],&blk[10],&blk[6],&blk[2],&blk[15],&blk[11],&blk[7],&blk[3]}; apply_4x(p, m_tr, px_tr); }
                if (m_tl) { uint32_t *p[16] = {&blk[15],&blk[14],&blk[13],&blk[12],&blk[11],&blk[10],&blk[9],&blk[8],&blk[7],&blk[6],&blk[5],&blk[4],&blk[3],&blk[2],&blk[1],&blk[0]}; apply_4x(p, m_tl, px_tl); }
            }

            /* Subtle micro-contrast enhancement on active edge pixels */
            const bool any_edge = (m_br | m_bl | m_tr | m_tl) != 0;
            uint32_t *out = dst + (size_t)(y * sc) * dw + (size_t)(x * sc);
            for (int sy = 0; sy < sc; ++sy) {
                uint32_t *row = out + (size_t)sy * dw;
                for (int sx = 0; sx < sc; ++sx) {
                    uint32_t c_px = blk[sy * sc + sx];
                    row[sx] = any_edge ? hd_boost(c_px, e) : c_px;
                }
            }
        }
    }
}

static void *hd_worker(void *arg) {
    hd_job_t *job = (hd_job_t *)arg;
    const int band = 16;
    for (;;) {
        int y0 = atomic_fetch_add(&job->next_row, band);
        if (y0 >= job->src_h) break;
        int y1 = y0 + band;
        if (y1 > job->src_h) y1 = job->src_h;
        upscale_rows(job, y0, y1);
    }
    return NULL;
}

static int hd_threads(void) {
    static int n = 0;
    if (n == 0) {
#if defined(_WIN32)
        SYSTEM_INFO si; GetSystemInfo(&si); int c = (int)si.dwNumberOfProcessors;
#else
        int c = (int)sysconf(_SC_NPROCESSORS_ONLN);
#endif
        n = c > 8 ? 8 : (c < 1 ? 1 : c);
    }
    return n;
}

void rd_hd_upscale(const uint32_t *src, int src_w, int src_h, uint32_t *dst, int scale) {
    if (!src || !dst || src_w <= 0 || src_h <= 0) return;
    if (scale < 2) scale = 2;
    if (scale > 4) scale = 4;

    hd_job_t job = { .src = src, .dst = dst, .src_w = src_w, .src_h = src_h, .scale = scale };
    atomic_init(&job.next_row, 0);

    int nt = hd_threads();
    if (nt <= 1 || src_h < 32) {
        upscale_rows(&job, 0, src_h);
        return;
    }

    pthread_t tid[8];
    bool started[8] = { false };
    for (int t = 1; t < nt; ++t) {
        started[t] = (pthread_create(&tid[t], NULL, hd_worker, &job) == 0);
    }
    hd_worker(&job);
    for (int t = 1; t < nt; ++t) {
        if (started[t]) pthread_join(tid[t], NULL);
    }
}
