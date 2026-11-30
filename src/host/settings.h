#pragma once
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
// settings.ini: key=value lines, '#' comments.
struct Settings {
    std::string rom;
    int window_scale = 3;   // initial window size = 4:3 * window_scale
    int render_scale = 1;   // internal resolution multiplier 1..4
    int aspect = 0;         // 0 = 4:3, 1 = integer, 2 = stretch
    bool linear = false;
    bool show_fps = false;
    bool fullscreen = false;
    int volume = 100;       // 0..100
    int boost_db = 18;      // 0..24: output gain before the soft limiter (the board's own mix peaks around -21 dBFS)
    std::string renderer = "auto";   // auto | vulkan | opengles2 | opengl | gpu | software (comma list = preference order)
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
            else if (k == "renderer") renderer = v;
            else if (k == "fullscreen") fullscreen = std::atoi(v) != 0;
        }
        std::fclose(f);
        if (render_scale < 1 || render_scale > 4) render_scale = 1;
        if (window_scale < 1 || window_scale > 8) window_scale = 3;
        if (volume < 0 || volume > 100) volume = 100;
        if (boost_db < 0 || boost_db > 24) boost_db = 18;
        if (aspect < 0 || aspect > 2) aspect = 0;
    }
    void save(const char* path) const {
        FILE* f = std::fopen(path, "w");
        if (!f) return;
        std::fprintf(f, "# ProjectRedDoor settings\nrom=%s\nwindow_scale=%d\nrender_scale=%d\naspect=%d\nlinear=%d\nshow_fps=%d\nfullscreen=%d\nvolume=%d\nboost_db=%d\nrenderer=%s\n",
                     rom.c_str(), window_scale, render_scale, aspect, linear, show_fps, fullscreen, volume, boost_db, renderer.c_str());
        std::fclose(f);
    }
};
