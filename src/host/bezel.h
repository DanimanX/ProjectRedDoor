#pragma once
#include "sdl_compat.h"
#include "telemetry.h"
#include <cstdint>
#include <vector>

struct BezelConfig {
    bool enabled = true;
    bool anim_controls = true;   // animated stick and buttons (left panel)
    bool agent_hud = true;       // live agent status: lives, life bar, bombs, score, credits
    int scanlines = 0;           // 0 = Off, 1 = Subtle, 2 = Strong
};

// 16:9 bezel for Elevator Action Returns. The 4:3 game picture keeps ~94 % of the screen height in the middle; the
// side panels show the live P1 controls, both agents' status read from the game's RAM (see telemetry.h), the credit
// counter and two animated set pieces (an elevator shaft and the red door). On a 4:3 output it draws nothing.
class BezelRenderer {
public:
    BezelRenderer() = default;
    ~BezelRenderer();

    BezelRenderer(const BezelRenderer&) = delete;
    BezelRenderer& operator=(const BezelRenderer&) = delete;

    // True if the bezel is enabled AND the output is wide enough (aspect >= 1.48).
    bool is_active(int out_w, int out_h, const BezelConfig& cfg) const;

    // The central 4:3 game rectangle in output pixels.
    SDL_FRect compute_game_rect(int out_w, int out_h, const BezelConfig& cfg) const;

    // Draws the optional scanlines over `game_rect`, then the frame and both panels around it.
    // Call AFTER drawing the game texture (the middle of the frame is transparent).
    void render(SDL_Renderer* ren, int out_w, int out_h,
                const SDL_FRect& game_rect,
                const GameTelemetry& tel,
                const BezelConfig& cfg,
                float time_s);

    void release();

private:
    static constexpr int kChassisW = 1280;
    static constexpr int kChassisH = 720;

    SDL_Texture* chassis_tex_ = nullptr;

    void ensure_textures(SDL_Renderer* ren);
    void bake_chassis(std::vector<uint32_t>& px, int w, int h) const;

    struct Tint { uint8_t r, g, b; };
    void draw_left_panel(SDL_Renderer* ren, float sx, float sy, float lx, float lw, float top_y, float bot_y,
                         const GameTelemetry& tel, const BezelConfig& cfg, float time_s) const;
    void draw_right_panel(SDL_Renderer* ren, float sx, float sy, float rx, float rw, float top_y, float bot_y,
                          const GameTelemetry& tel, const BezelConfig& cfg, float time_s) const;
    void draw_controls(SDL_Renderer* ren, float x, float y, float w, float h, float ts,
                       const GameTelemetry& tel) const;
    void draw_agent(SDL_Renderer* ren, float x, float y, float w, float h, float sx, float sy, float ts,
                    const PlayerTelemetry& pl, int player, Tint tint, bool hud, float time_s) const;
    void draw_elevator(SDL_Renderer* ren, float x, float y, float w, float h, float time_s) const;
    void draw_red_door(SDL_Renderer* ren, float x, float y, float w, float h, float time_s, bool alarm) const;
    void draw_7seg_char(SDL_Renderer* ren, float x, float y, float w, float h, char ch,
                        uint8_t r, uint8_t g, uint8_t b) const;
};
