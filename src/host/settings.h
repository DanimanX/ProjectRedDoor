#pragma once
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
// settings.ini: key=value lines, '#' comments.
struct Settings {
    std::string rom;
    int window_scale = 3;      // initial window height = 240 * window_scale (16:9 when bezel is on, 4:3 when off)
    int render_scale = 1;      // internal resolution multiplier 1..4
    int aspect = 0;            // 0 = 4:3, 1 = integer, 2 = stretch
    bool linear = false;
    bool show_fps = false;
    bool fullscreen = false;
    int volume = 100;          // 0..100
    int boost_db = 18;         // 0..24: output gain before the soft limiter (the board's own mix peaks around -21 dBFS)
    bool audio_remaster = true; // false = Original, true = Studio Remaster DSP
    bool hd_textures = false;   // false = Original pixels, true = Real-time HD xBR upscaling
    bool bezel = true;          // 16:9 bezel (draws nothing on a 4:3 output)
    bool bezel_controls = true; // animated joystick & buttons on left bezel
    bool bezel_hud = true;      // agent status on the bezel: lives, life bar, bombs, score, credits
    int scanlines = 0;          // 0 = Off, 1 = Subtle, 2 = Strong
    std::string renderer = "auto";   // auto | vulkan | opengles2 | opengl | gpu | software (comma list = preference order)

    void reset_defaults() {
        std::string saved_rom = rom;
        *this = Settings{};
        rom = saved_rom;
    }

    void load(const char* path) {
        FILE* f = std::fopen(path, "r");
        if (!f) return;
        char line[512];
        while (std::fgets(line, sizeof line, f)) {
            char* eq = std::strchr(line, '=');
            if (line[0] == '#' || !eq) continue;
            *eq = 0; char* v = eq + 1; v[std::strcspn(v, "\r\n")] = 0;
            std::string k = line;
            if (k == "rom") rom = v;
            else if (k == "window_scale") window_scale = std::atoi(v);
            else if (k == "render_scale") render_scale = std::atoi(v);
            else if (k == "aspect") aspect = std::atoi(v);
            else if (k == "linear") linear = std::atoi(v) != 0;
            else if (k == "show_fps") show_fps = std::atoi(v) != 0;
            else if (k == "volume") volume = std::atoi(v);
            else if (k == "boost_db") boost_db = std::atoi(v);
            else if (k == "audio_remaster") audio_remaster = std::atoi(v) != 0;
            else if (k == "hd_textures") hd_textures = std::atoi(v) != 0;
            else if (k == "bezel") bezel = std::atoi(v) != 0;
            else if (k == "bezel_controls") bezel_controls = std::atoi(v) != 0;
            else if (k == "bezel_hud") bezel_hud = std::atoi(v) != 0;
            else if (k == "scanlines") scanlines = std::atoi(v);
            else if (k == "renderer") renderer = v;
            else if (k == "fullscreen") fullscreen = std::atoi(v) != 0;
        }
        std::fclose(f);
        if (render_scale < 1 || render_scale > 4) render_scale = 1;
        if (window_scale < 1 || window_scale > 8) window_scale = 3;
        if (volume < 0 || volume > 100) volume = 100;
        if (boost_db < 0 || boost_db > 24) boost_db = 18;
        if (aspect < 0 || aspect > 2) aspect = 0;
        if (scanlines < 0 || scanlines > 2) scanlines = 0;
    }

    void save(const char* path) const {
        FILE* f = std::fopen(path, "w");
        if (!f) return;
        std::fprintf(f,
            "# ProjectRedDoor settings\n"
            "rom=%s\nwindow_scale=%d\nrender_scale=%d\naspect=%d\nlinear=%d\n"
            "show_fps=%d\nfullscreen=%d\nvolume=%d\nboost_db=%d\n"
            "audio_remaster=%d\nhd_textures=%d\nbezel=%d\nbezel_controls=%d\n"
            "bezel_hud=%d\nscanlines=%d\nrenderer=%s\n",
            rom.c_str(), window_scale, render_scale, aspect, linear,
            show_fps, fullscreen, volume, boost_db,
            audio_remaster, hd_textures, bezel, bezel_controls,
            bezel_hud, scanlines, renderer.c_str());
        std::fclose(f);
    }
};
