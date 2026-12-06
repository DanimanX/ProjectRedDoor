#pragma once
#include <algorithm>
#include <cstdint>

// Live gameplay telemetry read from Elevator Action Returns' Work RAM (0x400000..0x41FFFF) and the host's input
// state. It drives the 16:9 bezel and never writes to the machine.
//
// Every address below was located by diffing per-frame RAM dumps (RD_RAMDUMP) of scripted headless runs against the
// game's own HUD in the rendered frames:
//   0x400090.w            credit counter                 (0 -> 1 -> 2 on two coins, back to 0 on start)
//   player block          P1 = 0x4077C0, P2 = P1 + 0x8DC = 0x40809C
//     +0x04C.w            character: 0 Jad the Taff, 1 Edie Burret, 2 Kart Bradfield
//     +0x04E.w            lives left, the "x N" of the HUD
//     +0x050.l            life bar, 16.16 fixed point    (Kart starts at 3.0, Edie at 2.5)
//     +0x05C.l            score, binary                  (900 and 1300 matched the screen)
//     +0x850.w            bombs, the "B N" of the HUD    (0xFFFF while the player is not on the stage)
// Nothing else is shown: a value that was not checked against the screen does not get a gauge.
struct PlayerTelemetry {
    bool active = false;         // on the stage (kept through the short respawn gap)
    int character = -1;          // 0 Jad, 1 Edie, 2 Kart, -1 unknown
    int lives = 0;
    float health = 0.0f;         // life units
    float health_max = 0.0f;     // highest value seen since the player came on (the bar is full at every spawn)
    int bombs = 0;
    uint32_t score = 0;
    int hit_flash = 0;           // frames left of the "took damage" flash
    int score_flash = 0;         // frames left of the "scored" flash

    int gone_ = 1 << 20;         // frames since the bomb counter was last valid
    float prev_health_ = 0.0f;
    uint32_t prev_score_ = 0;
};

struct GameTelemetry {
    // Live P1 controls (true = pressed)
    bool up = false, down = false, left = false, right = false;
    bool btn_shot = false, btn_jump = false, btn_c = false, btn_d = false;
    bool btn_start = false, btn_start2 = false, btn_coin = false;

    int credits = 0;
    PlayerTelemetry p[2];

    static constexpr uint32_t kP1 = 0x077C0u, kPlayerStride = 0x8DCu;   // offsets into Work RAM (base 0x400000)
    static constexpr int kRespawnGrace = 150;                           // frames the HUD survives a respawn

    static inline uint16_t rd16(const uint8_t* w, uint32_t off) { return (uint16_t)((uint16_t)w[off] << 8 | w[off + 1]); }
    static inline uint32_t rd32(const uint8_t* w, uint32_t off) {
        return ((uint32_t)w[off] << 24) | ((uint32_t)w[off + 1] << 16) | ((uint32_t)w[off + 2] << 8) | (uint32_t)w[off + 3];
    }

    static const char* character_name(int c) {
        static const char* const kNames[3] = { "JAD THE TAFF", "EDIE BURRET", "KART BRADFIELD" };
        return (c >= 0 && c < 3) ? kNames[c] : "NO AGENT";
    }

    // Controls from the active-low hardware input registers (IN.0 buttons/start, IN.1 sticks, coin pins).
    void update_inputs(uint16_t in0, uint16_t in1, uint8_t coin_pins) {
        up         = (in1 & (1u << 0)) == 0;
        down       = (in1 & (1u << 1)) == 0;
        left       = (in1 & (1u << 2)) == 0;
        right      = (in1 & (1u << 3)) == 0;
        btn_shot   = (in0 & (1u << 0)) == 0;
        btn_jump   = (in0 & (1u << 1)) == 0;
        btn_c      = (in0 & (1u << 2)) == 0;
        btn_d      = (in0 & (1u << 3)) == 0;
        btn_start  = (in0 & (1u << 12)) == 0;
        btn_start2 = (in0 & (1u << 13)) == 0;
        btn_coin   = (coin_pins & 0x10u) == 0;
    }

    // One sample per emulated frame. `wram` is the 0x20000-byte Work RAM.
    void sample_wram(const uint8_t* wram) {
        if (!wram) return;
        credits = std::clamp((int)rd16(wram, 0x00090u), 0, 99);
        for (int i = 0; i < 2; ++i) {
            PlayerTelemetry& pl = p[i];
            const uint32_t b = kP1 + (uint32_t)i * kPlayerStride;
            if (pl.hit_flash > 0) pl.hit_flash--;
            if (pl.score_flash > 0) pl.score_flash--;
            const uint16_t bombs = rd16(wram, b + 0x850u);
            if (bombs == 0xFFFFu || bombs > 99u) {             // not on the stage (or mid-respawn)
                if (pl.gone_ < (1 << 20)) pl.gone_++;
                if (pl.gone_ > kRespawnGrace) { pl.active = false; pl.health = 0.0f; pl.prev_health_ = 0.0f; }
                continue;
            }
            const bool came_on = !pl.active;
            pl.gone_ = 0;
            pl.active = true;
            pl.bombs = (int)bombs;
            const int ch = (int)rd16(wram, b + 0x4Cu);
            pl.character = (ch >= 0 && ch <= 2) ? ch : -1;
            pl.lives = std::clamp((int)rd16(wram, b + 0x4Eu), 0, 99);
            const uint32_t hp_raw = rd32(wram, b + 0x50u);
            pl.health = (hp_raw < (16u << 16)) ? (float)hp_raw / 65536.0f : 0.0f;
            pl.score = rd32(wram, b + 0x5Cu);
            if (came_on) { pl.health_max = pl.health; pl.prev_health_ = pl.health; pl.prev_score_ = pl.score; }
            if (pl.health > pl.health_max) pl.health_max = pl.health;
            if (pl.health < pl.prev_health_ - 0.01f) pl.hit_flash = 24;
            if (pl.score > pl.prev_score_) pl.score_flash = 30;
            pl.prev_health_ = pl.health;
            pl.prev_score_ = pl.score;
        }
    }
};
