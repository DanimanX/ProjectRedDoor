#include "bezel.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

static constexpr float kPi = 3.14159265358979323846f;

BezelRenderer::~BezelRenderer() {
    release();
}

void BezelRenderer::release() {
    if (chassis_tex_) { SDL_DestroyTexture(chassis_tex_); chassis_tex_ = nullptr; }
}

bool BezelRenderer::is_active(int out_w, int out_h, const BezelConfig& cfg) const {
    if (!cfg.enabled || out_w <= 0 || out_h <= 0) return false;
    return ((float)out_w / (float)out_h) >= 1.48f;
}

SDL_FRect BezelRenderer::compute_game_rect(int out_w, int out_h, const BezelConfig& cfg) const {
    if (!is_active(out_w, out_h, cfg)) {
        return SDL_FRect{0, 0, (float)out_w, (float)out_h};
    }
    // The 4:3 picture takes ~94 % of the height; thin LED strips above and below, the panels left and right.
    const float margin = (float)out_h * 0.030f;
    float gh = (float)out_h - margin * 2.0f;
    float gw = gh * (4.0f / 3.0f);
    const float max_gw = (float)out_w * 0.76f;        // at least 12 % of the width for each side panel
    if (gw > max_gw) {
        gw = max_gw;
        gh = gw * (3.0f / 4.0f);
    }
    return SDL_FRect{ ((float)out_w - gw) * 0.5f, ((float)out_h - gh) * 0.5f, gw, gh };
}

static inline uint32_t pack_rgba(int r, int g, int b, int a) {
    return ((uint32_t)std::clamp(r, 0, 255) << 24)
         | ((uint32_t)std::clamp(g, 0, 255) << 16)
         | ((uint32_t)std::clamp(b, 0, 255) << 8)
         | (uint32_t)std::clamp(a, 0, 255);
}

void BezelRenderer::bake_chassis(std::vector<uint32_t>& px, int w, int h) const {
    px.assign((size_t)w * h, 0);

    // The cut-out matches compute_game_rect at 16:9.
    const int top_m = (int)(h * 0.030f);
    const int bot_m = h - top_m;
    const int gh = bot_m - top_m;
    const int gw = (int)(gh * (4.0f / 3.0f));
    const int gx0 = (w - gw) / 2;
    const int gx1 = gx0 + gw;
    const int rim = 10;

    for (int y = 0; y < h; ++y) {
        const bool in_y = (y >= top_m && y < bot_m);
        const float yn = (float)y / (float)h;
        for (int x = 0; x < w; ++x) {
            if (in_y && x >= gx0 && x < gx1) {         // transparent game aperture
                px[(size_t)y * w + x] = 0x00000000u;
                continue;
            }
            const float xn = (float)x / (float)w;

            // Brushed gunmetal with a vertical vignette
            const float v = 1.0f - std::fabs(yn - 0.5f) * 2.0f;
            int base_r = 14 + (int)(6.0f * v);
            int base_g = 18 + (int)(7.0f * v);
            int base_b = 26 + (int)(9.0f * v);
            if ((y & 3) == 0) { base_r -= 2; base_g -= 2; base_b -= 2; }

            // Cyan ambient light on the 1P side, red on the 2P side
            if (xn < 0.25f) {
                const float t = 1.0f - xn / 0.25f;
                base_g += (int)(12.0f * t);
                base_b += (int)(22.0f * t);
            } else if (xn > 0.75f) {
                const float t = (xn - 0.75f) / 0.25f;
                base_r += (int)(22.0f * t);
                base_g += (int)(4.0f * t);
            }

            // Bevelled steel rim around the aperture, with a light strip on each side
            const bool near_rim = (x >= gx0 - rim && x < gx1 + rim && y >= top_m - rim && y < bot_m + rim);
            if (near_rim) {
                const int dx_l = gx0 - x, dx_r = x - (gx1 - 1);
                const int dy_t = top_m - y, dy_b = y - (bot_m - 1);
                const int d = std::max(std::max(dx_l, dx_r), std::max(dy_t, dy_b));
                const float bevel = 1.0f - (float)std::clamp(d, 0, rim) / (float)rim;
                base_r = 38 + (int)(54.0f * bevel);
                base_g = 44 + (int)(58.0f * bevel);
                base_b = 56 + (int)(64.0f * bevel);
                if (dx_l >= 1 && dx_l <= 4 && yn > 0.25f && yn < 0.75f) {
                    base_r = 20; base_g = 225; base_b = 255;
                } else if (dx_r >= 1 && dx_r <= 4 && yn > 0.25f && yn < 0.75f) {
                    base_r = 255; base_g = 48; base_b = 64;
                }
            }

            // Hazard chevrons above and below the picture (cyan on the left, running to red on the right)
            const bool in_top_bar = (y >= 6 && y <= top_m - 6 && x >= gx0 - 20 && x <= gx1 + 20);
            const bool in_bot_bar = (y >= bot_m + 6 && y <= h - 7 && x >= gx0 - 20 && x <= gx1 + 20);
            if (in_top_bar || in_bot_bar) {
                int stripe = (x + (in_top_bar ? y : -y)) % 18;
                if (stripe < 0) stripe += 18;
                if (stripe < 9) {
                    const float mix = std::clamp((xn - 0.20f) / 0.60f, 0.0f, 1.0f);
                    base_r = (int)(10.0f * (1.0f - mix) + 255.0f * mix);
                    base_g = (int)(225.0f * (1.0f - mix) + 46.0f * mix);
                    base_b = (int)(255.0f * (1.0f - mix) + 64.0f * mix);
                } else {
                    base_r = 12; base_g = 15; base_b = 22;
                }
            }

            // Outer edge
            if (x <= 3 || x >= w - 4 || y <= 2 || y >= h - 3) {
                if (xn < 0.5f) { base_r = 20; base_g = 155; base_b = 195; }
                else           { base_r = 205; base_g = 38;  base_b = 52;  }
            }

            px[(size_t)y * w + x] = pack_rgba(base_r, base_g, base_b, 255);
        }
    }
}

void BezelRenderer::ensure_textures(SDL_Renderer* ren) {
    if (chassis_tex_) return;
    chassis_tex_ = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_STATIC, kChassisW, kChassisH);
    if (!chassis_tex_) return;
    std::vector<uint32_t> px;
    bake_chassis(px, kChassisW, kChassisH);
    SDL_UpdateTexture(chassis_tex_, nullptr, px.data(), kChassisW * 4);
    SDL_SetTextureBlendMode(chassis_tex_, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(chassis_tex_, SDL_SCALEMODE_LINEAR);
}

namespace {

void fill_rect(SDL_Renderer* ren, float x, float y, float w, float h,
               uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    if (w <= 0.0f || h <= 0.0f) return;
    SDL_SetRenderDrawColor(ren, r, g, b, a);
    SDL_FRect rc{ x, y, w, h };
    SDL_RenderFillRect(ren, &rc);
}

void draw_frame(SDL_Renderer* ren, float x, float y, float w, float h, float t,
                uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    fill_rect(ren, x, y, w, t, r, g, b, a);
    fill_rect(ren, x, y + h - t, w, t, r, g, b, a);
    fill_rect(ren, x, y, t, h, r, g, b, a);
    fill_rect(ren, x + w - t, y, t, h, r, g, b, a);
}

void draw_box(SDL_Renderer* ren, float x, float y, float w, float h,
              uint8_t br, uint8_t bg, uint8_t bb,
              uint8_t fr, uint8_t fg, uint8_t fb, uint8_t fa = 225) {
    fill_rect(ren, x, y, w, h, fr, fg, fb, fa);
    draw_frame(ren, x, y, w, h, 2.0f, br, bg, bb, 235);
    fill_rect(ren, x, y, 14.0f, 3.0f, br, bg, bb, 255);                     // corner ticks
    fill_rect(ren, x + w - 14.0f, y + h - 3.0f, 14.0f, 3.0f, br, bg, bb, 255);
}

void draw_circle_outline(SDL_Renderer* ren, float cx, float cy, float r, int segs,
                         uint8_t cr, uint8_t cg, uint8_t cb, uint8_t ca = 255) {
    SDL_SetRenderDrawColor(ren, cr, cg, cb, ca);
    float px = cx + r, py = cy;
    for (int i = 1; i <= segs; ++i) {
        const float a = (float)i * 2.0f * kPi / (float)segs;
        const float nx = cx + std::cos(a) * r;
        const float ny = cy + std::sin(a) * r;
        SDL_RenderLine(ren, px, py, nx, ny);
        px = nx; py = ny;
    }
}

void fill_disc(SDL_Renderer* ren, float cx, float cy, float r,
               uint8_t cr, uint8_t cg, uint8_t cb, uint8_t ca = 255) {
    SDL_SetRenderDrawColor(ren, cr, cg, cb, ca);
    const int ir = (int)std::ceil(r);
    for (int dy = -ir; dy <= ir; ++dy) {
        const float dx = std::sqrt(std::max(0.0f, r * r - (float)(dy * dy)));
        SDL_FRect row{ cx - dx, cy + (float)dy, dx * 2.0f, 1.0f };
        SDL_RenderFillRect(ren, &row);
    }
}

void draw_text(SDL_Renderer* ren, float x, float y, float scale,
               uint8_t r, uint8_t g, uint8_t b, const char* txt) {
    if (!txt || !*txt || scale <= 0.01f) return;
    SDL_SetRenderScale(ren, scale, scale);
    SDL_SetRenderDrawColor(ren, r, g, b, 255);
    SDL_RenderDebugText(ren, x / scale, y / scale, txt);
    SDL_SetRenderScale(ren, 1.0f, 1.0f);
}

void draw_text_centered(SDL_Renderer* ren, float cx, float y, float scale,
                        uint8_t r, uint8_t g, uint8_t b, const char* txt) {
    draw_text(ren, cx - (float)std::strlen(txt) * 4.0f * scale, y, scale, r, g, b, txt);
}

// Integer text scale for a panel `w` pixels wide on an output whose height is 1080 * sy.
float text_scale(float w, float sy) {
    return std::max(1.0f, std::floor(std::min(w / 130.0f, sy * 2.2f)));
}

} // namespace

void BezelRenderer::draw_7seg_char(SDL_Renderer* ren, float x, float y, float w, float h, char ch,
                                   uint8_t r, uint8_t g, uint8_t b) const {
    // bit0 = top, 1 = top right, 2 = bottom right, 3 = bottom, 4 = bottom left, 5 = top left, 6 = middle
    uint8_t mask = 0;
    switch (ch) {
    case '0': mask = 0x3F; break; case '1': mask = 0x06; break; case '2': mask = 0x5B; break;
    case '3': mask = 0x4F; break; case '4': mask = 0x66; break; case '5': mask = 0x6D; break;
    case '6': mask = 0x7D; break; case '7': mask = 0x07; break; case '8': mask = 0x7F; break;
    case '9': mask = 0x6F; break; case '-': mask = 0x40; break;
    default:  mask = 0x00; break;
    }
    const float t = std::max(2.0f, w * 0.17f);
    const float mh = h * 0.5f;
    auto seg = [&](int bit, float sx, float sy, float sw, float sh) {
        if (mask & (1u << bit)) fill_rect(ren, sx, sy, sw, sh, r, g, b, 255);
        else                    fill_rect(ren, sx, sy, sw, sh, (uint8_t)(r / 9), (uint8_t)(g / 9), (uint8_t)(b / 9), 150);
    };
    seg(0, x + t, y, w - 2 * t, t);
    seg(1, x + w - t, y + t, t, mh - 1.5f * t);
    seg(2, x + w - t, y + mh + 0.5f * t, t, mh - 1.5f * t);
    seg(3, x + t, y + h - t, w - 2 * t, t);
    seg(4, x, y + mh + 0.5f * t, t, mh - 1.5f * t);
    seg(5, x, y + t, t, mh - 1.5f * t);
    seg(6, x + t, y + mh - 0.5f * t, w - 2 * t, t);
}

// Live P1 stick and buttons.
void BezelRenderer::draw_controls(SDL_Renderer* ren, float x, float y, float w, float h, float ts,
                                  const GameTelemetry& tel) const {
    const float jcx = x + w * 0.25f;
    const float jcy = y + h * 0.57f;
    const float jr  = std::min(w * 0.165f, h * 0.29f);

    // 8-way gate
    draw_circle_outline(ren, jcx, jcy, jr, 20, 25, 110, 140, 180);
    SDL_SetRenderDrawColor(ren, 25, 100, 130, 140);
    SDL_RenderLine(ren, jcx - jr, jcy, jcx + jr, jcy);
    SDL_RenderLine(ren, jcx, jcy - jr, jcx, jcy + jr);
    SDL_RenderLine(ren, jcx - jr * 0.7f, jcy - jr * 0.7f, jcx + jr * 0.7f, jcy + jr * 0.7f);
    SDL_RenderLine(ren, jcx - jr * 0.7f, jcy + jr * 0.7f, jcx + jr * 0.7f, jcy - jr * 0.7f);

    float dx = (tel.right ? 1.0f : 0.0f) - (tel.left ? 1.0f : 0.0f);
    float dy = (tel.down  ? 1.0f : 0.0f) - (tel.up   ? 1.0f : 0.0f);
    const float len = std::hypot(dx, dy);
    const bool moved = len > 0.01f;
    if (moved) { dx /= len; dy /= len; }
    if (moved) fill_disc(ren, jcx + dx * jr, jcy + dy * jr, std::max(3.0f, jr * 0.16f), 0, 245, 255, 245);

    // Shaft and ball top
    const float bx = jcx + dx * jr * 0.62f;
    const float by = jcy + dy * jr * 0.62f;
    SDL_SetRenderDrawColor(ren, 110, 225, 255, 255);
    SDL_RenderLine(ren, jcx, jcy, bx, by);
    SDL_RenderLine(ren, jcx + 1, jcy, bx + 1, by);
    const float ball_r = std::max(5.0f, jr * 0.34f);
    fill_disc(ren, bx, by, ball_r + 2.5f, 0, 220, 255, moved ? 140 : 55);
    fill_disc(ren, bx, by, ball_r, moved ? 110 : 35, moved ? 250 : 180, 255, 255);
    fill_disc(ren, bx - ball_r * 0.25f, by - ball_r * 0.25f, ball_r * 0.35f, 225, 255, 255, 230);

    // Buttons: shot and jump (pressed together they throw a bomb), then start and coin
    const float bx0 = x + w * 0.71f;
    const float br = std::min(w * 0.085f, h * 0.130f);
    const bool bomb = tel.btn_shot && tel.btn_jump;
    struct BtnSpec { float ox, oy, rad; bool on; const char* lbl; };
    const BtnSpec btns[4] = {
        { -br * 1.35f, -br * 0.55f, br,          tel.btn_shot,  "S" },
        {  br * 1.35f, -br * 0.55f, br,          tel.btn_jump,  "J" },
        { -br * 1.35f,  br * 2.25f, br * 0.72f,  tel.btn_start, "1P" },
        {  br * 1.35f,  br * 2.25f, br * 0.72f,  tel.btn_coin,  "C" },
    };
    for (const BtnSpec& bt : btns) {
        const float cx = bx0 + bt.ox;
        const float cy = y + h * 0.44f + bt.oy;
        if (bt.on) {
            if (bomb && bt.rad == br) fill_disc(ren, cx, cy, bt.rad * 1.5f, 255, 170, 40, 130);
            else                      fill_disc(ren, cx, cy, bt.rad * 1.45f, 0, 230, 255, 110);
            fill_disc(ren, cx, cy, bt.rad, 130, 255, 255, 255);
        } else {
            fill_disc(ren, cx, cy, bt.rad, 18, 42, 58, 240);
            draw_circle_outline(ren, cx, cy, bt.rad, 16, 40, 175, 210, 220);
        }
        draw_text_centered(ren, cx, cy - 4.0f * ts, ts, bt.on ? 10 : 120, bt.on ? 20 : 215, bt.on ? 30 : 240, bt.lbl);
    }
    if (bomb) draw_text_centered(ren, bx0, y + h - 12.0f * ts, ts, 255, 190, 70, "BOMB");
}

// One agent's status: who it is, lives, bombs, the life bar and the score, all from the game's RAM.
void BezelRenderer::draw_agent(SDL_Renderer* ren, float x, float y, float w, float h, float sx, float sy, float ts,
                               const PlayerTelemetry& pl, int player, Tint tint, bool hud, float time_s) const {
    const bool hit = pl.active && pl.hit_flash > 0 && ((pl.hit_flash / 3) & 1);
    if (hit) draw_box(ren, x, y, w, h, 255, 255, 255, 60, 12, 14, 240);
    else     draw_box(ren, x, y, w, h, tint.r, tint.g, tint.b, 8, 13, 22, 232);

    const float ix = x + 8.0f * sx;
    const float iw = w - 16.0f * sx;
    const float line = 10.0f * ts;
    float cy = y + 7.0f * sy;

    char buf[48];
    std::snprintf(buf, sizeof buf, "AGENT %dP", player + 1);
    draw_text(ren, ix, cy, ts, tint.r, tint.g, tint.b, buf);
    cy += line;
    if (!hud) return;

    const uint8_t dim = pl.active ? 255 : 90;
    auto sc = [&](uint8_t c) { return (uint8_t)((int)c * dim / 255); };
    draw_text(ren, ix, cy, ts, sc(225), sc(235), sc(245), pl.active ? GameTelemetry::character_name(pl.character) : "NO AGENT");
    cy += line + 4.0f * sy;

    const float rest = (y + h - 6.0f * sy) - cy;
    if (rest < 30.0f) return;

    // LED panel: lives and bombs on 7-segment digits
    const float led_h = rest * 0.36f;
    draw_box(ren, ix, cy, iw, led_h, sc(tint.r) / 2, sc(tint.g) / 2, sc(tint.b) / 2, 4, 8, 12, 255);
    const float seg_h = std::min(led_h * 0.62f, iw * 0.30f);
    const float seg_w = seg_h * 0.56f;
    const float seg_y = cy + led_h - seg_h - 5.0f * sy;
    draw_text(ren, ix + 6.0f * sx, cy + 4.0f * sy, ts, sc(150), sc(175), sc(190), "LIVES");
    draw_text(ren, ix + iw * 0.52f, cy + 4.0f * sy, ts, sc(150), sc(175), sc(190), "BOMB");
    const int lives = std::min(pl.lives, 9), bombs = std::min(pl.bombs, 99);
    draw_7seg_char(ren, ix + iw * 0.16f, seg_y, seg_w, seg_h, pl.active ? (char)('0' + lives) : '-',
                   sc(tint.r), sc(tint.g), sc(tint.b));
    const float bx = ix + iw * 0.56f;
    draw_7seg_char(ren, bx, seg_y, seg_w, seg_h, pl.active ? (bombs >= 10 ? (char)('0' + bombs / 10) : ' ') : '-',
                   sc(255), sc(150), sc(60));
    draw_7seg_char(ren, bx + seg_w * 1.35f, seg_y, seg_w, seg_h, pl.active ? (char)('0' + bombs % 10) : '-',
                   sc(255), sc(150), sc(60));
    cy += led_h + 8.0f * sy;

    // Life bar: one cell per half unit, as on the game's own bar
    draw_text(ren, ix, cy, ts, sc(150), sc(175), sc(190), "LIFE");
    cy += line;
    const int cells = std::clamp((int)std::lrint(pl.health_max * 2.0f), 4, 16);
    const int lit = pl.active ? std::clamp((int)std::ceil(pl.health * 2.0f - 0.01f), 0, cells) : 0;
    const float bar_h = std::max(6.0f, rest * 0.11f);
    const float cw = (iw - (float)(cells - 1) * 2.0f) / (float)cells;
    const float ratio = cells > 0 ? (float)lit / (float)cells : 0.0f;
    uint8_t lr = 240, lg = 225, lb = 60;                                    // the game's yellow
    if (ratio <= 0.34f) { lr = 255; lg = 60; lb = 50; }
    else if (ratio <= 0.67f) { lr = 255; lg = 160; lb = 45; }
    const bool low_blink = pl.active && ratio <= 0.34f && std::sin(time_s * 9.0f) > 0.0f;
    for (int i = 0; i < cells; ++i) {
        const float cx0 = ix + (float)i * (cw + 2.0f);
        if (i < lit) {
            if (hit) fill_rect(ren, cx0, cy, cw, bar_h, 255, 255, 255, 255);
            else     fill_rect(ren, cx0, cy, cw, bar_h, lr, lg, lb, low_blink ? 150 : 255);
        } else {
            fill_rect(ren, cx0, cy, cw, bar_h, 40, 42, 44, 210);
        }
    }
    cy += bar_h + 8.0f * sy;

    // Score
    draw_text(ren, ix, cy, ts, sc(150), sc(175), sc(190), "SCORE");
    cy += line;
    if (pl.active) std::snprintf(buf, sizeof buf, "%07u", (unsigned)std::min<uint32_t>(pl.score, 9999999u));
    else           std::snprintf(buf, sizeof buf, "-------");
    const bool flash = pl.active && pl.score_flash > 0;
    const float ss = std::max(ts, std::floor(iw / 60.0f));                  // as large as seven digits fit
    draw_text(ren, ix, cy, ss, flash ? 255 : sc(235), flash ? 255 : sc(240), flash ? 150 : sc(245), buf);
}

// Set piece: an elevator car riding a five-floor shaft, stopping at each landing.
void BezelRenderer::draw_elevator(SDL_Renderer* ren, float x, float y, float w, float h, float time_s) const {
    const int floors = 5;
    const float sh_w = std::min(w * 0.34f, h * 0.36f);
    const float sh_x = x + (w - sh_w) * 0.5f;
    const float fl_h = h / (float)floors;

    // Building floors and the doors on each landing (one of them red)
    for (int f = 0; f < floors; ++f) {
        const float fy = y + (float)f * fl_h;
        fill_rect(ren, x, fy + fl_h - 2.0f, w, 2.0f, 30, 110, 140, 200);
        const float dw = std::min(fl_h * 0.42f, (w - sh_w) * 0.22f), dh = fl_h * 0.62f;
        for (int side = 0; side < 2; ++side) {
            const float dx = side == 0 ? x + (sh_x - x) * 0.5f - dw * 0.5f : sh_x + sh_w + (x + w - sh_x - sh_w) * 0.5f - dw * 0.5f;
            const bool red = (f == 1 && side == 1) || (f == 3 && side == 0);
            if (red) fill_rect(ren, dx, fy + fl_h - 2.0f - dh, dw, dh, 190, 40, 44, 255);
            else     fill_rect(ren, dx, fy + fl_h - 2.0f - dh, dw, dh, 22, 70, 86, 255);
            draw_frame(ren, dx, fy + fl_h - 2.0f - dh, dw, dh, 1.0f, red ? 255 : 60, red ? 120 : 170, red ? 110 : 200, 255);
        }
    }

    // Shaft
    fill_rect(ren, sh_x, y, sh_w, h, 5, 10, 16, 255);
    draw_frame(ren, sh_x, y, sh_w, h, 2.0f, 40, 150, 185, 255);

    // The car visits the floors in a fixed tour: 2.2 s per leg, the last third of each leg spent standing.
    static const int kTour[8] = { 4, 2, 0, 1, 3, 0, 2, 4 };
    const float leg = 2.2f;
    const float tt = std::fmod(time_s, leg * 8.0f) / leg;
    const int i0 = (int)tt % 8, i1 = (i0 + 1) % 8;
    float u = std::clamp((tt - std::floor(tt)) / 0.67f, 0.0f, 1.0f);
    u = u * u * (3.0f - 2.0f * u);                                          // ease in and out
    const bool stopped = (tt - std::floor(tt)) >= 0.67f;
    const float pos = (float)kTour[i0] + ((float)kTour[i1] - (float)kTour[i0]) * u;
    const float car_h = fl_h * 0.72f;
    const float car_y = y + pos * fl_h + (fl_h - 2.0f - car_h);
    const float car_x = sh_x + 4.0f, car_w = sh_w - 8.0f;

    SDL_SetRenderDrawColor(ren, 90, 110, 125, 255);                         // cables
    SDL_RenderLine(ren, sh_x + sh_w * 0.38f, y + 2.0f, sh_x + sh_w * 0.38f, car_y);
    SDL_RenderLine(ren, sh_x + sh_w * 0.62f, y + 2.0f, sh_x + sh_w * 0.62f, car_y);

    fill_rect(ren, car_x, car_y, car_w, car_h, 60, 78, 92, 255);
    draw_frame(ren, car_x, car_y, car_w, car_h, 2.0f, 150, 215, 235, 255);
    const float open = stopped ? std::clamp(((tt - std::floor(tt)) - 0.67f) / 0.10f, 0.0f, 1.0f) : 0.0f;
    const float gap = (car_w - 6.0f) * 0.5f * open;                         // doors part while it stands
    fill_rect(ren, car_x + car_w * 0.5f - gap, car_y + 3.0f, gap * 2.0f, car_h - 6.0f, 255, 235, 150, 255);
    if (open <= 0.05f) fill_rect(ren, car_x + car_w * 0.5f - 0.5f, car_y + 3.0f, 1.0f, car_h - 6.0f, 20, 30, 38, 255);
    fill_rect(ren, car_x + car_w * 0.5f - 5.0f, car_y - 4.0f, 10.0f, 3.0f, stopped ? 60 : 255, stopped ? 255 : 190, 70, 255);
}

// Set piece: the red door. It swings open on a slow cycle; `alarm` (an agent just took a hit) makes its lamp flash.
void BezelRenderer::draw_red_door(SDL_Renderer* ren, float x, float y, float w, float h, float time_s, bool alarm) const {
    const float dh = h * 0.86f;
    const float dw = std::min(w * 0.46f, dh * 0.52f);
    const float dx = x + (w - dw) * 0.5f;
    const float dy = y + h - dh;

    // Wall, floor line and the lamp over the frame
    fill_rect(ren, x, y + h - 2.0f, w, 2.0f, 150, 40, 48, 220);
    const float pulse = 0.5f + 0.5f * std::sin(time_s * (alarm ? 20.0f : 2.4f));
    const uint8_t lamp = (uint8_t)(110.0f + 145.0f * pulse);
    fill_rect(ren, dx + dw * 0.5f - 7.0f, dy - 9.0f, 14.0f, 5.0f, lamp, alarm ? lamp : 30, 34, 255);

    // Frame and the lit room behind the door
    fill_rect(ren, dx - 4.0f, dy - 4.0f, dw + 8.0f, dh + 4.0f, 70, 74, 82, 255);
    fill_rect(ren, dx, dy, dw, dh, 255, 232, 150, 255);
    fill_rect(ren, dx, dy + dh * 0.72f, dw, dh * 0.28f, 205, 170, 100, 255);

    // The leaf is hinged on the left: 9 s closed, then it opens, holds and shuts.
    const float c = std::fmod(time_s, 12.0f);
    float open = 0.0f;
    if (c > 9.0f && c <= 9.6f) open = (c - 9.0f) / 0.6f;
    else if (c > 9.6f && c <= 11.3f) open = 1.0f;
    else if (c > 11.3f) open = 1.0f - (c - 11.3f) / 0.7f;
    open = open * open * (3.0f - 2.0f * open);
    const float lw = dw * (1.0f - 0.82f * open);
    const int shade = (int)(40.0f * open);
    fill_rect(ren, dx, dy, lw, dh, (uint8_t)(200 - shade), (uint8_t)(38 - shade / 2), (uint8_t)(42 - shade / 2), 255);
    draw_frame(ren, dx, dy, lw, dh, 2.0f, 255, 110, 100, 255);
    if (lw > 16.0f) {                                                       // panels and handle
        draw_frame(ren, dx + lw * 0.16f, dy + dh * 0.08f, lw * 0.68f, dh * 0.34f, 1.0f, 120, 20, 26, 255);
        draw_frame(ren, dx + lw * 0.16f, dy + dh * 0.52f, lw * 0.68f, dh * 0.38f, 1.0f, 120, 20, 26, 255);
    }
    fill_rect(ren, dx + lw - std::max(4.0f, lw * 0.14f), dy + dh * 0.47f, std::max(2.0f, lw * 0.07f), dh * 0.05f, 255, 220, 120, 255);
}

void BezelRenderer::draw_left_panel(SDL_Renderer* ren, float sx, float sy, float lx, float lw, float top_y, float bot_y,
                                    const GameTelemetry& tel, const BezelConfig& cfg, float time_s) const {
    const float pad = std::max(4.0f, 8.0f * sx);
    const float x = lx + pad;
    const float w = lw - pad * 2.0f;
    const float avail_h = bot_y - top_y;
    const float gap = std::max(5.0f, 10.0f * sy);
    const float ts = text_scale(w, sy);

    // Box 1: live P1 controls
    const float h1 = avail_h * 0.25f;
    const float y1 = top_y;
    draw_box(ren, x, y1, w, h1, 0, 210, 255, 8, 16, 26, 232);
    draw_text(ren, x + 8 * sx, y1 + 7 * sy, ts, 90, 235, 255, "CTRL LINK");
    if (cfg.anim_controls) draw_controls(ren, x, y1, w, h1, ts, tel);

    // Box 2: agent 1P
    const float h2 = avail_h * 0.35f;
    const float y2 = y1 + h1 + gap;
    draw_agent(ren, x, y2, w, h2, sx, sy, ts, tel.p[0], 0, Tint{0, 210, 255}, cfg.agent_hud, time_s);

    // Box 3: the elevator
    const float y3 = y2 + h2 + gap;
    const float h3 = bot_y - y3;
    draw_box(ren, x, y3, w, h3, 0, 200, 255, 6, 14, 24, 232);
    draw_text(ren, x + 8 * sx, y3 + 7 * sy, ts, 80, 225, 255, "ELEVATOR");
    const float top = 9 * sy + 11 * ts;
    if (h3 - top - 8 * sy > 40.0f) draw_elevator(ren, x + 8 * sx, y3 + top, w - 16 * sx, h3 - top - 8 * sy, time_s);
}

void BezelRenderer::draw_right_panel(SDL_Renderer* ren, float sx, float sy, float rx, float rw, float top_y, float bot_y,
                                     const GameTelemetry& tel, const BezelConfig& cfg, float time_s) const {
    const float pad = std::max(4.0f, 8.0f * sx);
    const float x = rx + pad;
    const float w = rw - pad * 2.0f;
    const float avail_h = bot_y - top_y;
    const float gap = std::max(5.0f, 10.0f * sy);
    const float ts = text_scale(w, sy);

    // Box 1: credits and what the cabinet is waiting for
    const float h1 = avail_h * 0.25f;
    const float y1 = top_y;
    draw_box(ren, x, y1, w, h1, 255, 52, 68, 20, 10, 16, 232);
    draw_text(ren, x + 8 * sx, y1 + 7 * sy, ts, 255, 110, 110, "CREDIT");
    if (cfg.agent_hud) {
        const float seg_h = std::min(h1 * 0.46f, w * 0.36f);
        const float seg_w = seg_h * 0.56f;
        const float seg_y = y1 + h1 * 0.25f;
        const float cx = x + w * 0.5f;
        const int cr = std::clamp(tel.credits, 0, 99);
        draw_7seg_char(ren, cx - seg_w * 1.2f, seg_y, seg_w, seg_h, (char)('0' + cr / 10), 255, 70, 70);
        draw_7seg_char(ren, cx + seg_w * 0.2f, seg_y, seg_w, seg_h, (char)('0' + cr % 10), 255, 70, 70);
        const bool anyone = tel.p[0].active || tel.p[1].active;
        const bool free_slot = !tel.p[0].active || !tel.p[1].active;
        const char* msg = "ON MISSION";
        if (free_slot) msg = cr > 0 ? "PUSH START" : (anyone ? "JOIN IN: COIN" : "INSERT COIN");
        if (!free_slot || std::fmod(time_s, 1.0f) < 0.62f)
            draw_text_centered(ren, cx, y1 + h1 - 8 * sy - 8 * ts, ts, 255, 205, 120, msg);
    }

    // Box 2: agent 2P
    const float h2 = avail_h * 0.35f;
    const float y2 = y1 + h1 + gap;
    draw_agent(ren, x, y2, w, h2, sx, sy, ts, tel.p[1], 1, Tint{255, 70, 80}, cfg.agent_hud, time_s);

    // Box 3: the red door
    const float y3 = y2 + h2 + gap;
    const float h3 = bot_y - y3;
    draw_box(ren, x, y3, w, h3, 255, 44, 62, 16, 9, 14, 235);
    draw_text(ren, x + 8 * sx, y3 + 7 * sy, ts, 255, 95, 105, "RED DOOR");
    const float top = 9 * sy + 11 * ts + 10.0f;
    const bool alarm = (tel.p[0].active && tel.p[0].hit_flash > 0) || (tel.p[1].active && tel.p[1].hit_flash > 0);
    if (h3 - top - 8 * sy > 40.0f) draw_red_door(ren, x + 8 * sx, y3 + top, w - 16 * sx, h3 - top - 8 * sy, time_s, alarm);
}

void BezelRenderer::render(SDL_Renderer* ren, int out_w, int out_h,
                           const SDL_FRect& game_rect,
                           const GameTelemetry& tel,
                           const BezelConfig& cfg,
                           float time_s)
{
    if (!ren) return;
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);

    // Optional scanlines over the game picture (they work without the bezel too): one dark band per source line.
    if (cfg.scanlines > 0) {
        const uint8_t alpha = (cfg.scanlines == 1) ? 45 : 95;
        SDL_SetRenderDrawColor(ren, 0, 0, 0, alpha);
        const float step = std::max(2.0f, game_rect.h / 232.0f);
        for (float ly = game_rect.y; ly < game_rect.y + game_rect.h; ly += step) {
            SDL_FRect line{ game_rect.x, ly, game_rect.w, std::max(1.0f, step * 0.42f) };
            SDL_RenderFillRect(ren, &line);
        }
    }

    if (!is_active(out_w, out_h, cfg)) return;
    ensure_textures(ren);

    if (chassis_tex_) {
        SDL_FRect full{ 0, 0, (float)out_w, (float)out_h };
        SDL_RenderTexture(ren, chassis_tex_, nullptr, &full);
    }

    // Side panels in a virtual 1920x1080 layout scaled to the output
    const float sx = (float)out_w / 1920.0f;
    const float sy = (float)out_h / 1080.0f;
    const float top_y = (float)out_h * 0.032f;
    const float bot_y = (float)out_h * 0.968f;
    const float left_w  = game_rect.x - 10.0f * sx;
    const float right_x = game_rect.x + game_rect.w + 10.0f * sx;
    const float right_w = (float)out_w - right_x;

    if (left_w > 48.0f)  draw_left_panel(ren, sx, sy, 0.0f, left_w, top_y, bot_y, tel, cfg, time_s);
    if (right_w > 48.0f) draw_right_panel(ren, sx, sy, right_x, right_w, top_y, bot_y, tel, cfg, time_s);
}
