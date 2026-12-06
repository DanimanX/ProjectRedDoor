#pragma once
#include "sdl_compat.h"
#include "settings.h"

struct MenuAction {
    bool close_menu = false;
    bool quit_app = false;
    bool toggle_fullscreen = false;
};

// Tabbed in-game menu: [ VIDEO ] [ AUDIO ] [ BEZEL ] [ SYSTEM ]
class MenuUI {
public:
    static constexpr int kNumTabs = 4;

    int tab = 0;       // 0=VIDEO, 1=AUDIO, 2=BEZEL, 3=SYSTEM
    int sel = 0;       // -1 = tab bar focused, 0..N-1 = item in current tab

    void open() { sel = 0; }
    void next_tab();
    void prev_tab();

    MenuAction handle_key(SDL_Keycode k, Settings& st);
    void render(SDL_Renderer* ren, int ow, int oh, const Settings& st, const char* version) const;

private:
    int item_count(int t) const;
};
