#include "menu.h"
#include "f3_video.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

int MenuUI::item_count(int t) const {
    switch (t) {
    case 0: return 6; // VIDEO: HD Textures, Internal Res, Aspect, Filter, Fullscreen, FPS
    case 1: return 3; // AUDIO: Audio Mode (Original/Remaster), Volume, Boost
    case 2: return 4; // BEZEL: 16:9 Bezel, Animated Controls, Agent Status HUD, Scanlines
    case 3: return 3; // SYSTEM: Save & Close, Reset Defaults, Quit
    default: return 1;
    }
}

void MenuUI::next_tab() {
    tab = (tab + 1) % kNumTabs;
    if (sel >= item_count(tab)) sel = item_count(tab) - 1;
}

void MenuUI::prev_tab() {
    tab = (tab + kNumTabs - 1) % kNumTabs;
    if (sel >= item_count(tab)) sel = item_count(tab) - 1;
}

MenuAction MenuUI::handle_key(SDL_Keycode k, Settings& st) {
    MenuAction act;
    const int n = item_count(tab);

    if (k == SDLK_Q || k == SDLK_PAGEUP)   { prev_tab(); return act; }
    if (k == SDLK_E || k == SDLK_PAGEDOWN) { next_tab(); return act; }

    if (k == SDLK_UP) {
        if (sel <= -1) sel = n - 1;
        else sel--;
        return act;
    }
    if (k == SDLK_DOWN) {
        if (sel >= n - 1) sel = -1;
        else sel++;
        return act;
    }

    const int d = (k == SDLK_RIGHT) - (k == SDLK_LEFT);
    if (sel == -1) {
        if (d < 0) prev_tab();
        else if (d > 0) next_tab();
        else if (k == SDLK_RETURN) sel = 0;
        return act;
    }

    if (d == 0 && k != SDLK_RETURN) return act;
    const int step = d ? d : 1;

    if (tab == 0) { // VIDEO
        if (sel == 0) st.hd_textures = !st.hd_textures;
        else if (sel == 1) st.render_scale = (st.render_scale - 1 + step + 4) % 4 + 1;
        else if (sel == 2) st.aspect = (st.aspect + step + 3) % 3;
        else if (sel == 3) st.linear = !st.linear;
        else if (sel == 4) { st.fullscreen = !st.fullscreen; act.toggle_fullscreen = true; }
        else if (sel == 5) st.show_fps = !st.show_fps;
    } else if (tab == 1) { // AUDIO
        if (sel == 0) st.audio_remaster = !st.audio_remaster;
        else if (sel == 1) st.volume = SDL_clamp(st.volume + (k == SDLK_RETURN ? 0 : step * 10), 0, 100);
        else if (sel == 2) st.boost_db = SDL_clamp(st.boost_db + (k == SDLK_RETURN ? 0 : step * 3), 0, 24);
    } else if (tab == 2) { // BEZEL
        if (sel == 0) st.bezel = !st.bezel;
        else if (sel == 1) st.bezel_controls = !st.bezel_controls;
        else if (sel == 2) st.bezel_hud = !st.bezel_hud;
        else if (sel == 3) st.scanlines = (st.scanlines + step + 3) % 3;
    } else if (tab == 3) { // SYSTEM
        if (sel == 0 && k == SDLK_RETURN) { st.save("settings.ini"); act.close_menu = true; }
        else if (sel == 1 && k == SDLK_RETURN) { st.reset_defaults(); }
        else if (sel == 2 && k == SDLK_RETURN) { st.save("settings.ini"); act.quit_app = true; }
    }
    return act;
}

void MenuUI::render(SDL_Renderer* ren, int ow, int oh, const Settings& st, const char* version) const {
    const int k = SDL_max(1, SDL_min(ow / 420, oh / 240));
    const float lw = (float)ow / (float)k;
    const float lh = (float)oh / (float)k;

    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
    // Translucent backdrop
    SDL_SetRenderDrawColor(ren, 5, 8, 16, 232);
    SDL_FRect full{ 0, 0, (float)ow, (float)oh };
    SDL_RenderFillRect(ren, &full);

    SDL_SetRenderScale(ren, (float)k, (float)k);

    auto centered = [&](float y, const char* t) {
        SDL_RenderDebugText(ren, (lw - 8.0f * (float)std::strlen(t)) * 0.5f, y, t);
    };

    // Main modal panel
    const float pw = std::min(lw * 0.86f, 380.0f);
    const float ph = std::min(lh * 0.84f, 212.0f);
    const float px = (lw - pw) * 0.5f;
    const float py = (lh - ph) * 0.5f;

    SDL_SetRenderDrawColor(ren, 10, 16, 28, 248);
    SDL_FRect panel{ px, py, pw, ph };
    SDL_RenderFillRect(ren, &panel);

    // Cyan-left / Red-right top accent border
    SDL_SetRenderDrawColor(ren, 0, 220, 255, 255);
    SDL_FRect top_l{ px, py, pw * 0.5f, 2.0f }; SDL_RenderFillRect(ren, &top_l);
    SDL_SetRenderDrawColor(ren, 255, 52, 68, 255);
    SDL_FRect top_r{ px + pw * 0.5f, py, pw * 0.5f, 2.0f }; SDL_RenderFillRect(ren, &top_r);
    SDL_SetRenderDrawColor(ren, 40, 110, 145, 220);
    SDL_FRect bot_b{ px, py + ph - 2.0f, pw, 2.0f }; SDL_RenderFillRect(ren, &bot_b);

    // Title
    char title[64];
    std::snprintf(title, sizeof title, "PROJECT RED DOOR %s", version ? version : "");
    SDL_SetRenderDrawColor(ren, 225, 245, 255, 255);
    centered(py + 9.0f, title);

    // Sub-menu Tab Palette Bar
    static const char* const kTabs[kNumTabs] = { "VIDEO", "AUDIO", "BEZEL", "SYSTEM" };
    const float tab_y = py + 24.0f;
    const float tab_h = 16.0f;
    const float tab_w = (pw - 24.0f) / (float)kNumTabs;
    for (int t = 0; t < kNumTabs; ++t) {
        const float tx = px + 12.0f + (float)t * tab_w;
        const bool active = (t == tab);
        const bool focused = active && (sel == -1);
        if (focused)      SDL_SetRenderDrawColor(ren, 0, 145, 195, 255);
        else if (active)  SDL_SetRenderDrawColor(ren, 20, 62, 88, 255);
        else              SDL_SetRenderDrawColor(ren, 14, 22, 36, 220);
        SDL_FRect tr{ tx + 2.0f, tab_y, tab_w - 4.0f, tab_h };
        SDL_RenderFillRect(ren, &tr);

        if (active) {
            SDL_SetRenderDrawColor(ren, t == 2 ? 255 : 0, t == 2 ? 70 : 230, t == 2 ? 85 : 255, 255);
            SDL_FRect u{ tx + 2.0f, tab_y + tab_h - 2.0f, tab_w - 4.0f, 2.0f };
            SDL_RenderFillRect(ren, &u);
        }

        SDL_SetRenderDrawColor(ren, active ? 255 : 135, active ? 255 : 155, active ? 255 : 175, 255);
        const float tw = 8.0f * (float)std::strlen(kTabs[t]);
        SDL_RenderDebugText(ren, tx + (tab_w - tw) * 0.5f, tab_y + 4.0f, kTabs[t]);
    }

    // Build item lines & help text for the active submenu tab
    static const char* const kAspects[] = { "4:3 original", "Integer", "Stretch" };
    static const char* const kScanlines[] = { "Off", "Subtle", "Strong" };
    char lines[6][72];
    const char* help = "";
    const int n = item_count(tab);

    if (tab == 0) {
        const int eff_sc = st.hd_textures ? std::max(st.render_scale, 2) : st.render_scale;
        std::snprintf(lines[0], 72, "HD Textures       < %s >", st.hd_textures ? "ON (HD xBR)" : "Off (Original)");
        std::snprintf(lines[1], 72, "Resolution Scale  < %dx (%dx%d) >", eff_sc, F3V_WIDTH * eff_sc, F3V_HEIGHT * eff_sc);
        std::snprintf(lines[2], 72, "Aspect Ratio      < %s >", kAspects[st.aspect]);
        std::snprintf(lines[3], 72, "Texture Filter    < %s >", st.linear ? "Bilinear" : "Nearest");
        std::snprintf(lines[4], 72, "Fullscreen        < %s >", st.fullscreen ? "On" : "Off");
        std::snprintf(lines[5], 72, "FPS Overlay       < %s >", st.show_fps ? "On" : "Off");
        static const char* const kHelp[6] = {
            "Real-time HD xBR upscaling (live toggle)",
            "Internal / HD scale multiplier (1x-4x)",
            "Screen aspect when 16:9 bezel is off",
            "Output texture sampling filter",
            "Toggle fullscreen display mode (F11)",
            "Show live emulation FPS & renderer"
        };
        help = (sel >= 0 && sel < 6) ? kHelp[sel] : "Left/Right or Q/E (L1/R1) to switch tabs";
    } else if (tab == 1) {
        std::snprintf(lines[0], 72, "Audio Engine      < %s >", st.audio_remaster ? "REMASTER (HD DSP)" : "Original (Taito EN)");
        std::snprintf(lines[1], 72, "Master Volume     < %d%% >", st.volume);
        std::snprintf(lines[2], 72, "Audio Boost       < +%d dB >", st.boost_db);
        static const char* const kHelp[3] = {
            "Toggle Original arcade vs HD Remaster DSP",
            "Master output volume (0% - 100%)",
            "Pre-limiter gain boost (0 to +24 dB)"
        };
        help = (sel >= 0 && sel < 3) ? kHelp[sel] : "Left/Right or Q/E (L1/R1) to switch tabs";
    } else if (tab == 2) {
        std::snprintf(lines[0], 72, "16:9 Bezel Frame  < %s >", st.bezel ? "On" : "Off");
        std::snprintf(lines[1], 72, "Animated Controls < %s >", st.bezel_controls ? "On" : "Off");
        std::snprintf(lines[2], 72, "Agent Status HUD  < %s >", st.bezel_hud ? "On" : "Off");
        std::snprintf(lines[3], 72, "CRT Scanlines     < %s >", kScanlines[st.scanlines]);
        static const char* const kHelp[4] = {
            "16:9 bezel (auto-hides on 4:3)",
            "Animated joystick & buttons on left bezel",
            "Lives, life bar, bombs, score, credits",
            "Optional CRT scanlines on game viewport"
        };
        help = (sel >= 0 && sel < 4) ? kHelp[sel] : "Left/Right or Q/E (L1/R1) to switch tabs";
    } else {
        std::snprintf(lines[0], 72, "Save Settings & Resume");
        std::snprintf(lines[1], 72, "Reset Defaults");
        std::snprintf(lines[2], 72, "Quit ProjectRedDoor");
        static const char* const kHelp[3] = {
            "Save settings.ini and resume game",
            "Restore default Video/Audio/Bezel config",
            "Save settings and exit ProjectRedDoor"
        };
        help = (sel >= 0 && sel < 3) ? kHelp[sel] : "Left/Right or Q/E (L1/R1) to switch tabs";
    }

    const float row_h = 18.0f;
    const float y0 = tab_y + tab_h + 14.0f;
    for (int i = 0; i < n; ++i) {
        const float y = y0 + (float)i * row_h;
        if (i == sel) {
            SDL_SetRenderDrawColor(ren, 18, 66, 92, 245);
            SDL_FRect hl{ px + 14.0f, y - 4.0f, pw - 28.0f, 16.0f };
            SDL_RenderFillRect(ren, &hl);
            SDL_SetRenderDrawColor(ren, 0, 235, 255, 255);
            SDL_FRect ind{ px + 14.0f, y - 4.0f, 3.0f, 16.0f };
            SDL_RenderFillRect(ren, &ind);
        }
        SDL_SetRenderDrawColor(ren, i == sel ? 255 : 175, i == sel ? 235 : 190, i == sel ? 110 : 205, 255);
        SDL_RenderDebugText(ren, px + 24.0f, y, lines[i]);
    }

    // Help & controls footer
    SDL_SetRenderDrawColor(ren, 110, 200, 225, 255);
    centered(py + ph - 28.0f, help);
    SDL_SetRenderDrawColor(ren, 130, 145, 165, 255);
    centered(py + ph - 14.0f, "Q/E or L1/R1: Tabs  Arrows: Move  Esc: Close");

    SDL_SetRenderScale(ren, 1.0f, 1.0f);
}
