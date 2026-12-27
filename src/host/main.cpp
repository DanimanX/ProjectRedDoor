// ProjectRedDoor host: window, input, pacing, settings, in-game menu.
#define RD_SDL_MAIN 1
#include "sdl_compat.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <condition_variable>
#include <cstring>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
extern "C" {
#include "f3.h"
#include "f3_video.h"
#include "hd_upscale.h"
#ifdef RD_NATIVE
#include "f3_native.h"
#endif
}
#include "settings.h"
#include "audio_remaster.h"
#include "telemetry.h"
#include "bezel.h"
#include "menu.h"
#ifndef RD_VERSION
#define RD_VERSION "dev"
#endif

#ifdef __linux__
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
// Per-thread nice value (Linux threads are schedulable entities with their own nice). Emulation must never lose CPU to the
// renderer: a dropped video frame costs one picture, a late emulation frame slows the game and starves the audio.
static void rd_thread_nice(int n) {
    const char* e = std::getenv("RD_NICE");
    if (e && std::atoi(e) == 0) return;               // RD_NICE=0: leave priorities alone
    setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), n);   // raising priority needs root/CAP_SYS_NICE; failure is harmless
}
#else
static void rd_thread_nice(int) {}
#endif

// The soft limiter lives in AudioRemaster::process(), for both the Original and the Remaster path.

static f3_machine_t M;

// MAME's f3_config for Elevator Action Returns (EACTION2): extend 1, sprite_lag 2. The extend
// flag selects the 64x32/0x2000-byte playfield layout, not the 32x32 layout of Darius Gaiden.
static constexpr int kPlayfieldExtend = 1;

// MAME draws sprites from the list captured at the previous screen update (Elevator Action Returns: sprite_lag 2),
// so keep a short history of sprite RAM, one entry per emulated frame.
struct SpriteHistory {
    static constexpr int N = 4;
    uint8_t buf[N][0x10000];
    int head = 0;
    bool primed = false;
    void push(const uint8_t* cur) {
        head = (head + 1) % N;
        std::memcpy(buf[head], cur, 0x10000);
        if (!primed) { for (int i = 0; i < N; i++) std::memcpy(buf[i], cur, 0x10000); primed = true; }
    }
    const uint8_t* lagged(int lag) const { return buf[(head - lag + N * 4) % N]; }
};
static SpriteHistory SH;
static int sprite_lag() { const char* e = getenv("RD_SPRLAG"); return e ? atoi(e) : 2; }  // Elevator Action Returns: sprite_lag 2


// Video runs on its own thread: the emulation thread hands over a copy of the video state (about 270 KB) after each
// frame and goes on; the render thread (which itself fans out over several cores) fills a pixel buffer that the main
// thread uploads when it is ready. A slow x3/x4 render therefore lowers the displayed fps, never the game speed or audio.
struct VideoSnap {
    uint8_t pal[0x8000], spr[0x10000], pf[0xC000], text[0x2000], chr[0x2000], line[0x10000], pivot[0x10000];
    uint32_t vc[8];
};
class AsyncRender {
public:
    AsyncRender(const f3_machine_t& m) : m_(m), th_([this] { run(); }) {}
    ~AsyncRender() { { std::lock_guard<std::mutex> l(mu_); quit_ = true; } cv_.notify_all(); th_.join(); }
    // Non-blocking: returns false (frame not rendered) while the previous one is still being drawn.
    bool submit(const uint8_t* lagged_sprites, int scale, bool hd) {
        std::lock_guard<std::mutex> l(mu_);
        if (busy_) return false;
        std::memcpy(snap_.pal, m_.pal, sizeof snap_.pal); std::memcpy(snap_.spr, lagged_sprites, sizeof snap_.spr);
        std::memcpy(snap_.pf, m_.pf, sizeof snap_.pf); std::memcpy(snap_.text, m_.text, sizeof snap_.text);
        std::memcpy(snap_.chr, m_.chr, sizeof snap_.chr); std::memcpy(snap_.line, m_.line, sizeof snap_.line);
        std::memcpy(snap_.pivot, m_.pivot, sizeof snap_.pivot); std::memcpy(snap_.vc, m_.vc, sizeof snap_.vc);
        scale_ = scale; hd_ = hd; busy_ = true; job_ = true;
        cv_.notify_all();
        return true;
    }
    // Takes the newest finished frame, if any.
    bool poll(std::vector<uint32_t>& dst, int& scale) {
        std::lock_guard<std::mutex> l(mu_);
        if (!done_) return false;
        dst.swap(out_); scale = out_scale_; done_ = false;
        return true;
    }
    double last_render_ms() { std::lock_guard<std::mutex> l(mu_); return last_ms_; }
private:
    void run() {
        rd_thread_nice(5);                            // the renderer yields to emulation; its band threads inherit this
        std::vector<uint32_t> back;
        std::vector<uint32_t> native1x((size_t)F3V_WIDTH * F3V_HEIGHT);
        for (;;) {
            int scale; bool hd;
            {
                std::unique_lock<std::mutex> l(mu_);
                cv_.wait(l, [this] { return job_ || quit_; });
                if (quit_) return;
                job_ = false; scale = scale_; hd = hd_;
            }
            const int eff_scale = hd ? std::max(scale, 2) : scale;
            back.resize((size_t)F3V_WIDTH * F3V_HEIGHT * eff_scale * eff_scale);
            f3v_inputs_t in = {};
            in.tilemap = m_.rs.tilemap; in.tilemap_hi = m_.rs.tilemap_hi;
            in.sprites = m_.rs.sprites; in.sprites_hi = m_.rs.sprites_hi;
            in.pal = snap_.pal; in.spr = snap_.spr; in.pf = snap_.pf; in.text = snap_.text; in.chr = snap_.chr;
            in.line = snap_.line; in.pivot = snap_.pivot; in.ctrl = snap_.vc;
            in.playfield_extend = kPlayfieldExtend;
            Uint64 t0 = SDL_GetTicksNS();
            if (hd) {                                  // HD textures: native frame, then edge-directed upscale
                f3v_render(&in, native1x.data(), 1);
                rd_hd_upscale(native1x.data(), F3V_WIDTH, F3V_HEIGHT, back.data(), eff_scale);
            } else {
                f3v_render(&in, back.data(), eff_scale);   // snap_ is not touched by submit() while busy_
            }
            double ms = (double)(SDL_GetTicksNS() - t0) / 1e6;
            std::lock_guard<std::mutex> l(mu_);
            out_.swap(back); out_scale_ = eff_scale; done_ = true; busy_ = false; last_ms_ = ms;
        }
    }
    const f3_machine_t& m_;
    VideoSnap snap_{};
    std::mutex mu_; std::condition_variable cv_;
    bool job_ = false, busy_ = false, done_ = false, quit_ = false, hd_ = false;
    int scale_ = 1, out_scale_ = 1; double last_ms_ = 0;
    std::vector<uint32_t> out_;
    std::thread th_;                                   // declared last: starts after everything above is initialised
};

// Renderer inputs for the current machine state (the caller owns the sprite history).
static f3v_inputs_t video_inputs(f3_machine_t& m, const uint8_t* sprites) {
    f3v_inputs_t in = {};
    in.tilemap = m.rs.tilemap; in.tilemap_hi = m.rs.tilemap_hi;
    in.sprites = m.rs.sprites; in.sprites_hi = m.rs.sprites_hi;
    in.pal = m.pal; in.spr = sprites; in.pf = m.pf; in.text = m.text; in.chr = m.chr;
    in.line = m.line; in.pivot = m.pivot; in.ctrl = m.vc;
    in.playfield_extend = kPlayfieldExtend;
    return in;
}

// Writes one binary PPM (P6). Used by --headless and by the --movie frame dump.
static bool write_ppm(const std::string& path, const std::vector<uint32_t>& img, int w, int h) {
    FILE* o = std::fopen(path.c_str(), "wb");
    if (!o) return false;
    std::fprintf(o, "P6\n%d %d\n255\n", w, h);
    for (uint32_t px : img) {
        unsigned char c[3] = {(unsigned char)(px >> 24), (unsigned char)(px >> 16), (unsigned char)(px >> 8)};
        std::fwrite(c, 1, 3, o);
    }
    std::fclose(o);
    return true;
}

// A scripted input window. `in0_bit` / `in1_bit` name a single pad bit; -1 means the named
// convenience key (coin, start, buttons, stick) is used instead.
struct PressKey {
    char key = 0;      // '5','1','2','z','x','c','v','u','d','l','r' or 0 for a raw bit
    int in0_bit = -1;  // raw IN.0 bit when key == 0 and in1_bit < 0
    int in1_bit = -1;  // raw IN.1 bit
};

// "KEY:FROM-TO". KEY is a convenience key or i<N> / j<N> for IN.0 / IN.1 bit N, so a test can
// reach bits the keyboard layout does not expose (service, test, tilt, P3/P4).
static bool parse_press(const char* spec, PressKey* key, int* from, int* to) {
    const char* colon = std::strchr(spec, ':');
    if (!colon) return false;
    if (std::sscanf(colon + 1, "%d-%d", from, to) != 2) return false;
    std::string name(spec, (size_t)(colon - spec));
    if (name.size() >= 2 && (name[0] == 'i' || name[0] == 'j')) {
        char* end = nullptr;
        long bit = std::strtol(name.c_str() + 1, &end, 10);
        if (!end || *end || bit < 0 || bit > 15) return false;
        key->key = 0;
        (name[0] == 'i' ? key->in0_bit : key->in1_bit) = (int)bit;
        return true;
    }
    if (name.size() != 1) return false;
    key->key = name[0];
    return std::strchr("512zxcvlrud", key->key) != nullptr;
}

static bool file_exists(const std::string& p) {
    if (p.empty()) return false;
    FILE* f = std::fopen(p.c_str(), "rb");
    if (!f) return false;
    std::fclose(f);
    return true;
}

static std::string exe_dir() {
#ifndef RD_SDL2
    const char* base = SDL_GetBasePath();
    return base ? std::string(base) : std::string();
#else
    char* base = SDL_GetBasePath();
    if (!base) return "";
    std::string out(base);
    SDL_free(base);
    return out;
#endif
}

static std::string find_rom(const Settings& s, int argc, char** argv) {
    for (int i = 1; i < argc; i++)
        if (argv[i][0] != '-' && std::strstr(argv[i], ".zip")) return argv[i];
    if (!s.rom.empty() && file_exists(s.rom)) return s.rom;
    for (const char* p : {"elvactr.zip", "roms/elvactr.zip"}) {
        if (file_exists(p)) return p;
    }
    const std::string base = exe_dir();
    if (!base.empty()) {
        for (const char* p : {"elvactr.zip", "roms/elvactr.zip"}) {
            std::string full = base + p;
            if (file_exists(full)) return full;
        }
    }
    return "";
}

static bool can_show_dialog(int argc, char** argv) {
    for (int i = 1; i < argc; i++) {
        if (!std::strcmp(argv[i], "--headless") || !std::strcmp(argv[i], "--no-dialog") ||
            !std::strcmp(argv[i], "--handheld"))
            return false;
    }
    if (const char* e = std::getenv("RD_NO_DIALOG"); e && *e && std::strcmp(e, "0") != 0) return false;
    if (const char* e = std::getenv("CI"); e && *e && std::strcmp(e, "0") != 0) return false;
    if (const char* v = std::getenv("SDL_VIDEODRIVER")) {
        if (!std::strcmp(v, "dummy") || !std::strcmp(v, "offscreen")) return false;
    }
    return true;
}

#ifndef RD_SDL2
enum class RomPickResult { Picked, Cancelled, Error };

struct RomPickState {
    std::mutex mu;
    std::atomic<bool> done{false};
    std::string path;
    bool error = false;
};

static void SDLCALL on_rom_picked(void* userdata, const char* const* filelist, int /*filter*/) {
    auto* st = static_cast<RomPickState*>(userdata);
    {
        std::lock_guard<std::mutex> lk(st->mu);
        if (!filelist) st->error = true;
        else if (filelist[0] && filelist[0][0]) st->path = filelist[0];
    }
    st->done.store(true, std::memory_order_release);
}

static RomPickResult pick_rom_file(std::string& out_path, const std::string& default_dir) {
    static const SDL_DialogFileFilter filters[] = {
        {"Elevator Action Returns ROM (*.zip)", "zip"},
        {"All files", "*"},
    };
    RomPickState state;
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_FILE_DIALOG_FILTERS_POINTER, (void*)filters);
    SDL_SetNumberProperty(props, SDL_PROP_FILE_DIALOG_NFILTERS_NUMBER, 2);
    SDL_SetBooleanProperty(props, SDL_PROP_FILE_DIALOG_MANY_BOOLEAN, false);
    SDL_SetStringProperty(props, SDL_PROP_FILE_DIALOG_TITLE_STRING, "Select elvactr.zip ROM");
    SDL_SetStringProperty(props, SDL_PROP_FILE_DIALOG_ACCEPT_STRING, "Select ROM");
    if (!default_dir.empty())
        SDL_SetStringProperty(props, SDL_PROP_FILE_DIALOG_LOCATION_STRING, default_dir.c_str());
    SDL_ShowFileDialogWithProperties(SDL_FILEDIALOG_OPENFILE, on_rom_picked, &state, props);
    SDL_DestroyProperties(props);
    while (!state.done.load(std::memory_order_acquire)) {
        SDL_PumpEvents();
        SDL_Delay(15);
    }
    std::lock_guard<std::mutex> lk(state.mu);
    if (state.error) return RomPickResult::Error;
    if (state.path.empty()) return RomPickResult::Cancelled;
    out_path = state.path;
    return RomPickResult::Picked;
}
#endif

// Interactive missing/invalid ROM prompt for desktop launches (e.g. Explorer or launchers like RecompLauncher).
// Returns: 1 = ROM loaded into M (caller continues), 0 = user dismissed/cancelled cleanly, -1 = no dialog available.
static int prompt_for_rom(f3_machine_t& m, Settings& st, std::string& rom, const std::string& initial_error) {
    const std::string instructions =
        "ProjectRedDoor does not include any copyrighted game assets.\n"
        "You must supply your own legally obtained elvactr.zip ROM set.\n\n"
        "Place elvactr.zip next to the executable, inside a roms/ folder, "
        "or select it now (the path will be saved to settings.ini).";
    std::string detail = initial_error;
#ifndef RD_SDL2
    if (!SDL_Init(SDL_INIT_VIDEO)) return -1;
    for (;;) {
        const bool had_error = !detail.empty();
        const std::string msg = had_error
            ? ("Could not load ROM:\n" + detail + "\n\n" + instructions)
            : ("Elevator Action Returns ROM (elvactr.zip) was not found.\n\n" + instructions);
        const SDL_MessageBoxButtonData buttons[2] = {
            {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "Quit"},
            {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, had_error ? "Select Another..." : "Select elvactr.zip..."},
        };
        SDL_MessageBoxData mb{};
        mb.flags = had_error ? SDL_MESSAGEBOX_ERROR : SDL_MESSAGEBOX_WARNING;
        mb.window = nullptr;
        mb.title = "ProjectRedDoor — ROM Required";
        mb.message = msg.c_str();
        mb.numbuttons = 2;
        mb.buttons = buttons;
        int btn = 0;
        if (!SDL_ShowMessageBox(&mb, &btn)) { SDL_Quit(); return -1; }
        if (btn != 1) { SDL_Quit(); return 0; }
        std::string picked;
        RomPickResult res = pick_rom_file(picked, exe_dir());
        if (res == RomPickResult::Cancelled) { SDL_Quit(); return 0; }
        if (res == RomPickResult::Error) {
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, "ProjectRedDoor — ROM Required",
                                     ("File picker is unavailable on this system.\n\n" + instructions).c_str(), nullptr);
            SDL_Quit();
            return 0;
        }
        char err[256];
        if (f3_init(&m, picked.c_str(), err, sizeof err) == 0) {
            rom = picked;
            st.rom = rom;
            st.save("settings.ini");
            SDL_Quit();
            return 1;
        }
        std::fprintf(stderr, "ProjectRedDoor: %s\n", err);
        detail = err;
    }
#else
    (void)m; (void)st; (void)rom;
    const std::string msg = detail.empty()
        ? ("Elevator Action Returns ROM (elvactr.zip) was not found.\n\n" + instructions)
        : ("Could not load ROM:\n" + detail + "\n\n" + instructions);
    return SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "ProjectRedDoor — ROM Required",
                                    msg.c_str(), nullptr) == 0 ? 0 : -1;
#endif
}

static const char* const kNotice =
    "ProjectRedDoor recompiles the game code of Elevator Action Returns. It does NOT include the game: you must own an original\n"
    "copy (the elvactr.zip ROM set from your own arcade board or a legally obtained dump) and supply it yourself.\n"
    "The recompiled routines are derived from that game's program; do not redistribute them or the ROM.\n";

int main(int argc, char** argv) {
    for (int i = 1; i < argc; i++) if (!std::strcmp(argv[i], "--list-renderers")) {
        if (!SDL_Init(SDL_INIT_VIDEO)) { std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError()); return 1; }
        std::printf("video driver: %s\nrender drivers:", SDL_GetCurrentVideoDriver());
        for (int k = 0; k < SDL_GetNumRenderDrivers(); k++) std::printf(" %s", SDL_GetRenderDriver(k));
        std::printf("\n");
        return 0;
    }
    // --bezel-preview out.bmp [--with-menu]: draw the 16:9 bezel with sample telemetry on a software renderer and
    // save it (dev aid and CI smoke test: needs no ROM and no display).
    for (int i = 1; i + 1 < argc; i++) if (!std::strcmp(argv[i], "--bezel-preview")) {
        const char* out_bmp = argv[i + 1];
        bool show_menu = false;
        for (int j = 1; j < argc; j++) if (!std::strcmp(argv[j], "--with-menu")) show_menu = true;
        if (!SDL_Init(SDL_INIT_VIDEO)) { std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError()); return 1; }
        SDL_Window* pw = SDL_CreateWindow("BezelPreview", 1280, 720, 0);
        SDL_Renderer* pr = pw ? SDL_CreateRenderer(pw, "software") : nullptr;
        if (!pr) { std::fprintf(stderr, "preview renderer failed: %s\n", SDL_GetError()); return 1; }
        BezelRenderer bz;
        BezelConfig bcfg; bcfg.scanlines = 1;
        GameTelemetry tel;
        tel.credits = 2;
        tel.p[0].active = true; tel.p[0].character = 2; tel.p[0].lives = 2; tel.p[0].health = 2.0f; tel.p[0].health_max = 3.0f;
        tel.p[0].bombs = 7; tel.p[0].score = 1300;
        tel.p[1].active = true; tel.p[1].character = 1; tel.p[1].lives = 1; tel.p[1].health = 0.5f; tel.p[1].health_max = 2.5f;
        tel.p[1].bombs = 10; tel.p[1].score = 900;
        tel.right = true; tel.up = true; tel.btn_shot = true;
        SDL_SetRenderDrawColor(pr, 4, 8, 18, 255); SDL_RenderClear(pr);
        SDL_FRect gr = bz.compute_game_rect(1280, 720, bcfg);
        SDL_SetRenderDrawColor(pr, 8, 16, 36, 255); SDL_RenderFillRect(pr, &gr);
        bz.render(pr, 1280, 720, gr, tel, bcfg, 10.2f);
        if (show_menu) { Settings mst; MenuUI mui; mui.tab = 1; mui.sel = 0; mui.render(pr, 1280, 720, mst, RD_VERSION); }
        SDL_RenderPresent(pr);
        if (SDL_Surface* sf = SDL_RenderReadPixels(pr, nullptr)) { SDL_SaveBMP(sf, out_bmp); SDL_DestroySurface(sf); }
        bz.release(); SDL_DestroyRenderer(pr); SDL_DestroyWindow(pw); SDL_Quit();
        return 0;
    }
    Settings st;
    st.load("settings.ini");
    std::fprintf(stderr, "%s", kNotice);
    std::string rom = find_rom(st, argc, argv);
    bool rom_loaded = false;
    std::string rom_err;
    if (rom.empty()) {
        std::fprintf(stderr, "ProjectRedDoor: ROM not found. Put your elvactr.zip next to the executable, "
                             "in roms/, or pass it as an argument (or rom= in settings.ini).\n"
                             "You need your own original copy of the game; it is not provided.\n");
    } else {
        char err[256];
        if (f3_init(&M, rom.c_str(), err, sizeof err) == 0) {
            rom_loaded = true;
        } else {
            std::fprintf(stderr, "ProjectRedDoor: %s\n", err);
            rom_err = err;
        }
    }
    if (!rom_loaded) {
        if (!can_show_dialog(argc, argv)) return 1;
        const int pr = prompt_for_rom(M, st, rom, rom_err);
        if (pr <= 0) return pr == 0 ? 0 : 1;
    }
    f3_eeprom_load(&M, "eeprom.nv");
#ifdef RD_NATIVE
    bool native_report = false;
    const char* profile_in = nullptr; const char* profile_out = nullptr;
    {
        // Recompiled code is the default. --interpreter runs the whole game in the 68k interpreter (reference).
        bool nat = true, ver = false;
        std::vector<uint32_t> only, skip;
        for (int i = 1; i < argc; i++) {
            if (!std::strcmp(argv[i], "--interpreter")) nat = false;
            else if (!std::strcmp(argv[i], "--native")) nat = true;
            else if (!std::strcmp(argv[i], "--native-verify")) { nat = true; ver = true; }
            else if (!std::strcmp(argv[i], "--native-report")) native_report = true;
            else if (!std::strcmp(argv[i], "--native-profile") && i + 1 < argc) profile_in = argv[++i];
            else if (!std::strcmp(argv[i], "--native-profile-out") && i + 1 < argc) profile_out = argv[++i];
            else if (!std::strcmp(argv[i], "--native-only") && i + 1 < argc) for (char* p = argv[++i]; *p;) { only.push_back((uint32_t)std::strtoul(p, &p, 16)); if (*p == ',') p++; }
            else if (!std::strcmp(argv[i], "--native-skip") && i + 1 < argc) for (char* p = argv[++i]; *p;) { skip.push_back((uint32_t)std::strtoul(p, &p, 16)); if (*p == ',') p++; }
        }
        if (nat) {
            f3_native_set_filter(only.data(), (unsigned)only.size(), skip.data(), (unsigned)skip.size());
            f3_native_enable(&M, ver);
            if (ver) { /* verification measures every routine: no profile */ }
            else if (profile_in) { if (f3_native_profile_load(profile_in)) std::fprintf(stderr, "cannot read profile %s\n", profile_in); }
            else f3_native_profile_load_string(rd_native_profile_text);
            std::fprintf(stderr, "recompiled game code enabled%s\n", ver ? " (verify)" : "");
        } else std::fprintf(stderr, "interpreter mode (reference)\n");
        if (std::getenv("RD_CALLTRACE")) f3_native_trace_enable(&M);   /* per-frame entry counts */
    }
#endif

    // --headless N out.ppm [scale]: run N frames without a window, write the last frame (CI smoke test)
    for (int i = 1; i + 2 < argc; i++) {
        if (std::strcmp(argv[i], "--headless") != 0) continue;
        int n = std::atoi(argv[i + 1]);
        int sc = (i + 3 < argc && argv[i + 3][0] != '-') ? std::atoi(argv[i + 3]) : 1;
        if (sc < 1 || sc > 4) sc = 1;
        // --press KEY:from-to (frames); KEY = 5 coin, 1/2 start, u/d/l/r stick, z/x/c/v buttons,
        // or i<N>/j<N> for IN.0 / IN.1 bit N.
        struct Press { PressKey k; int a, b; };
        std::vector<Press> presses;
        for (int j = 1; j + 1 < argc; j++) {
            Press pr;
            if (std::strcmp(argv[j], "--press") == 0 && parse_press(argv[j + 1], &pr.k, &pr.a, &pr.b)) presses.push_back(pr);
        }
        const char* wavpath = nullptr;
        for (int j = 1; j + 1 < argc; j++) if (std::strcmp(argv[j], "--wav") == 0) wavpath = argv[j + 1];
        // --movie DIR[:STEP]: write DIR/f%05d.ppm every STEP-th emulated frame (1 = every frame).
        std::string movie_dir;
        int movie_step = 1;
        for (int j = 1; j + 1 < argc; j++) if (std::strcmp(argv[j], "--movie") == 0) {
            std::string spec = argv[j + 1];
            size_t colon = spec.rfind(':');
            if (colon != std::string::npos) { movie_step = std::max(1, std::atoi(spec.c_str() + colon + 1)); spec.resize(colon); }
            movie_dir = spec;
        }
        std::vector<uint32_t> mimg;
        if (!movie_dir.empty()) mimg.resize((size_t)F3V_WIDTH * F3V_HEIGHT * sc * sc);
        // RD_RAMDUMP="prefix[:from:to]": Work RAM after every frame in [from, to) (debugging aid).
        std::string ram_prefix; int ram_from = 0, ram_to = INT32_MAX;
        if (const char* e = std::getenv("RD_RAMDUMP")) {
            std::string spec = e;
            size_t c1 = spec.find(':');
            if (c1 == std::string::npos) ram_prefix = spec;
            else {
                ram_prefix = spec.substr(0, c1);
                size_t c2 = spec.find(':', c1 + 1);
                ram_from = std::atoi(spec.c_str() + c1 + 1);
                if (c2 != std::string::npos) ram_to = std::atoi(spec.c_str() + c2 + 1);
            }
        }
        std::vector<int16_t> wav; double aacc = 0;
        const bool bench = std::getenv("RD_BENCH") != nullptr;   // time f3v_render every frame at this scale
        std::vector<uint32_t> bimg; double bsum = 0, bmax = 0; int bn = 0;
        if (bench) bimg.resize((size_t)F3V_WIDTH * F3V_HEIGHT * sc * sc);
        rd_prof_on = std::getenv("RD_PROF") != nullptr;
        // RD_PRESS_GAME=1: --press windows count the game's own frame counter (0x400142) instead
        // of host frames, so a scripted run reproduces the same game phase whatever the boot cost.
        const bool press_game = std::getenv("RD_PRESS_GAME") != nullptr;
        auto press_clock = [&](int host_frame) -> int {
            if (!press_game) return host_frame;
            return (int)((M.wram[0x142] << 8) | M.wram[0x143]);
        };
        // RD_POKE="frame:addr:hexbytes[,...]" (debug aid): write bytes into Work RAM (0x400000..0x41FFFF) before
        // the given host frame runs, e.g. RD_POKE=5400:401F04:0001 raises the mission-complete flag.
        struct Poke { int f; uint32_t a; std::vector<uint8_t> v; };
        std::vector<Poke> pokes;
        if (const char* e = std::getenv("RD_POKE")) {
            std::string all = e;
            size_t s = 0;
            while (s < all.size()) {
                size_t c = all.find(',', s); if (c == std::string::npos) c = all.size();
                std::string item = all.substr(s, c - s);
                unsigned fr = 0, ad = 0; char hex[256] = {};
                if (std::sscanf(item.c_str(), "%u:%x:%255s", &fr, &ad, hex) == 3) {
                    Poke p; p.f = (int)fr; p.a = ad;
                    for (size_t k = 0; hex[k] && hex[k + 1]; k += 2) { unsigned byte; std::sscanf(hex + k, "%2x", &byte); p.v.push_back((uint8_t)byte); }
                    pokes.push_back(p);
                }
                s = c + 1;
            }
        }
        const unsigned long long prof_t0 = rd_prof_now();
        for (int f = 0; f < n; f++) {
            for (auto& p : pokes) if (p.f == f) {
                for (size_t k = 0; k < p.v.size(); k++) M.wram[(p.a + k) & 0x1FFFFu] = p.v[k];
                std::fprintf(stderr, "poke frame %d: %06X <- %zu bytes\n", f, p.a, p.v.size());
            }
            M.in0 = 0xFFFF; M.in1 = 0xFFFF; M.coin_pins = 0xFE;
            const int pclock = press_clock(f);
            for (auto& pr : presses) {
                if (pclock < pr.a || pclock > pr.b) continue;
                if (pr.k.in0_bit >= 0) { M.in0 &= (uint16_t)~(1u << pr.k.in0_bit); continue; }
                if (pr.k.in1_bit >= 0) { M.in1 &= (uint16_t)~(1u << pr.k.in1_bit); continue; }
                switch (pr.k.key) {
                case '5': M.coin_pins &= (uint8_t)~0x10; break;
                case '1': M.in0 &= (uint16_t)~(1u << 12); break;
                case '2': M.in0 &= (uint16_t)~(1u << 13); break;
                case 'z': M.in0 &= (uint16_t)~(1u << 0); break;
                case 'x': M.in0 &= (uint16_t)~(1u << 1); break;
                case 'c': M.in0 &= (uint16_t)~(1u << 2); break;
                case 'v': M.in0 &= (uint16_t)~(1u << 3); break;
                case 'u': M.in1 &= (uint16_t)~(1u << 0); break;
                case 'd': M.in1 &= (uint16_t)~(1u << 1); break;
                case 'l': M.in1 &= (uint16_t)~(1u << 2); break;
                case 'r': M.in1 &= (uint16_t)~(1u << 3); break;
                }
            }
            f3_run_frame(&M);
            SH.push(M.spr);
            // RD_RAMDUMP_EVERY=N: keep only every N-th dump (small footprint on a handheld).
            static int ram_every = 0;
            if (!ram_every) { const char* e2 = std::getenv("RD_RAMDUMP_EVERY"); ram_every = e2 ? std::atoi(e2) : 1; }
            if (!ram_prefix.empty() && f >= ram_from && f < ram_to && (ram_every <= 1 || f % ram_every == 0)) {
                char name[1024];
                std::snprintf(name, sizeof name, "%s_%05d.bin", ram_prefix.c_str(), f);
                if (FILE* r = std::fopen(name, "wb")) { std::fwrite(M.wram, 1, sizeof M.wram, r); std::fclose(r); }
            }
            if (!movie_dir.empty() && f % movie_step == 0) {
                f3v_inputs_t min = video_inputs(M, SH.lagged(sprite_lag()));
                f3v_render(&min, mimg.data(), sc);
                char name[1024];
                std::snprintf(name, sizeof name, "%s/f%05d.ppm", movie_dir.c_str(), f);
                if (!write_ppm(name, mimg, F3V_WIDTH * sc, F3V_HEIGHT * sc)) {
                    std::perror(name);
                    return 1;
                }
            }
            if (bench && f >= 300) {
                f3v_inputs_t bin = {};
                bin.tilemap = M.rs.tilemap; bin.tilemap_hi = M.rs.tilemap_hi; bin.sprites = M.rs.sprites; bin.sprites_hi = M.rs.sprites_hi;
                bin.pal = M.pal; bin.spr = SH.lagged(sprite_lag()); bin.pf = M.pf; bin.text = M.text; bin.chr = M.chr;
                bin.line = M.line; bin.pivot = M.pivot; bin.ctrl = M.vc; bin.playfield_extend = kPlayfieldExtend;
                Uint64 t0 = SDL_GetTicksNS();
                f3v_render(&bin, bimg.data(), sc);
                double ms = (double)(SDL_GetTicksNS() - t0) / 1e6;
                bsum += ms; bmax = std::max(bmax, ms); bn++;
            }
            if (std::getenv("RD_AUDIO_PENDING") && f % 3600 == 3599) std::fprintf(stderr, "frame %d: sound ring pending %d, cycles/frame %.1f\n", f + 1, f3_audio_pending(&M), (double)M.cycles_total / (f + 1));
            if (wavpath) {
                aacc += (double)(int)EN_OUTPUT_HZ / 58.94;
                int want = (int)aacc; aacc -= want;
                size_t at = wav.size(); wav.resize(at + (size_t)want * 2);
                int got = f3_audio_render(&M, wav.data() + at, want);
                wav.resize(at + (size_t)got * 2);
                if (got < want) wav.resize(at + (size_t)want * 2, 0);
            }
        }
        if (wavpath) {
            FILE* w = std::fopen(wavpath, "wb");
            if (w) {
                uint32_t dlen = (uint32_t)(wav.size() * 2), rate = EN_OUTPUT_HZ, br = rate * 4, riff = 36 + dlen;
                uint16_t fmt = 1, ch = 2, ba = 4, bits = 16; uint32_t fl = 16;
                std::fwrite("RIFF", 1, 4, w); std::fwrite(&riff, 4, 1, w); std::fwrite("WAVEfmt ", 1, 8, w);
                std::fwrite(&fl, 4, 1, w); std::fwrite(&fmt, 2, 1, w); std::fwrite(&ch, 2, 1, w);
                std::fwrite(&rate, 4, 1, w); std::fwrite(&br, 4, 1, w); std::fwrite(&ba, 2, 1, w); std::fwrite(&bits, 2, 1, w);
                std::fwrite("data", 1, 4, w); std::fwrite(&dlen, 4, 1, w); std::fwrite(wav.data(), 2, wav.size(), w);
                std::fclose(w);
            }
        }
        if (rd_prof_on) {
            const double fr = (double)n;
            std::fprintf(stderr, "prof per frame (ms): main CPU %.2f | en_run %.2f (sound CPU %.2f, sync_audio %.2f = ES5505 %.2f + ES5510 %.2f) | total frame loop %.2f\n",
                         (double)rd_prof_ns[0] / 1e6 / fr, (double)rd_prof_ns[1] / 1e6 / fr, (double)rd_prof_ns[2] / 1e6 / fr,
                         (double)rd_prof_ns[3] / 1e6 / fr, (double)rd_prof_ns[4] / 1e6 / fr, (double)rd_prof_ns[5] / 1e6 / fr,
                         (double)(rd_prof_now() - prof_t0) / 1e6 / fr);
        }
        if (bench && bn) std::fprintf(stderr, "render x%d: %d frames, avg %.2f ms, max %.2f ms\n", sc, bn, bsum / bn, bmax);
        std::vector<uint32_t> img((size_t)F3V_WIDTH * F3V_HEIGHT * sc * sc);
        f3v_inputs_t in = video_inputs(M, SH.lagged(sprite_lag()));
        f3v_render(&in, img.data(), sc);
        if (!write_ppm(argv[i + 2], img, F3V_WIDTH * sc, F3V_HEIGHT * sc)) { std::perror(argv[i + 2]); return 1; }
#ifdef RD_NATIVE
        if (native_report) f3_native_report(stdout);
        if (profile_out) f3_native_profile_save(profile_out);
#endif
        f3_free(&M);
        return 0;
    }

    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)) {
        std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }
    // Renderer preference: --renderer a,b,c > RD_RENDERER > settings.ini; "auto" lets SDL pick. --handheld is the
    // profile for ARM handhelds (Mali/Panfrost/libmali on KMSDRM): fullscreen, GLES2 first, then Vulkan.
    bool handheld = false;
    std::string renderer_pref = st.renderer;
    if (const char* e = std::getenv("RD_RENDERER")) renderer_pref = e;
    for (int i = 1; i < argc; i++) {
        if (!std::strcmp(argv[i], "--handheld")) handheld = true;
        else if (!std::strcmp(argv[i], "--renderer") && i + 1 < argc) renderer_pref = argv[++i];
    }
    if (handheld) { st.fullscreen = true; if (renderer_pref == "auto") renderer_pref = "opengles2,vulkan,software"; }
    // Fullscreen from the start (not after the fact): on fbdev/Mali handhelds a window bigger than the panel makes every
    // swap pay for a scaled surface.
    const int init_h = 240 * st.window_scale;
    const int init_w = st.bezel ? (init_h * 16 / 9) : (320 * st.window_scale * 4 / 3);
    SDL_Window* win = SDL_CreateWindow("ProjectRedDoor " RD_VERSION, init_w, init_h,
                                       SDL_WINDOW_RESIZABLE | (st.fullscreen ? RD_WINDOW_FULLSCREEN : 0));
    SDL_Renderer* ren = nullptr;
    if (win) {
        // Try each requested driver in order; a driver the build/GPU lacks just falls through to the next.
        std::string list = renderer_pref == "auto" ? "" : renderer_pref;
        size_t pos = 0;
        while (!ren && pos <= list.size() && !list.empty()) {
            size_t c = list.find(',', pos);
            std::string name = list.substr(pos, c == std::string::npos ? std::string::npos : c - pos);
            pos = c == std::string::npos ? list.size() + 1 : c + 1;
            if (!name.empty() && name != "auto") ren = SDL_CreateRenderer(win, name.c_str());
            if (!ren && !name.empty()) std::fprintf(stderr, "renderer '%s' unavailable: %s\n", name.c_str(), SDL_GetError());
        }
        if (!ren) ren = SDL_CreateRenderer(win, nullptr);
        if (!ren) ren = SDL_CreateRenderer(win, "software");
    }
    if (!ren) { std::fprintf(stderr, "window failed: %s\n", SDL_GetError()); return 1; }
    const char* renderer_name = SDL_GetRendererName(ren);
    {
        int cw = 0, ch = 0, ow0 = 0, oh0 = 0;
        SDL_GetWindowSize(win, &cw, &ch); SDL_GetCurrentRenderOutputSize(ren, &ow0, &oh0);
        std::fprintf(stderr, "video driver %s, renderer %s, window %dx%d, output %dx%d\n", SDL_GetCurrentVideoDriver(),
                     renderer_name ? renderer_name : "?", cw, ch, ow0, oh0);
    }
    SDL_SetRenderVSync(ren, handheld ? 1 : 0);
    if (st.fullscreen) SDL_SetWindowFullscreen(win, true);

    SDL_AudioStream* astream = rd_audio_open((int)EN_OUTPUT_HZ);
    if (!astream) std::fprintf(stderr, "audio unavailable: %s\n", SDL_GetError());
    double audio_acc = 0;
    std::vector<int16_t> abuf;

    std::vector<SDL_Gamepad*> pads;
    int tex_scale = 0;
    bool tex_hd = false;
    SDL_Texture* tex = nullptr;
    std::vector<uint32_t> pix;
    AsyncRender* avideo = nullptr;
    BezelRenderer bezel;
    MenuUI menu_ui;
    bool menu = false;
    bool running = true, paused = false;
    const double frame_ns = 1e9 / 58.94;
    double fps = 0; Uint64 fps_t = SDL_GetTicksNS();
    int notice_frames = 480;
    struct AudioStats {
        bool ctrl = true, started = false;
        double target_ms = 80, cap_ms = 300, ratio = 1.0, sum_ms = 0, min_ms = 1e9, max_ms = 0;
        unsigned long long n = 0, drops = 0, underruns = 0, drops_total = 0, underruns_total = 0;
    } as;
    if (const char* c = std::getenv("RD_AUDIO_CTRL")) as.ctrl = std::atoi(c) != 0;
    if (!as.ctrl) { as.cap_ms = 200; }                                     // previous behaviour: fixed ~200 ms cap, no rate control
    if (const char* c = std::getenv("RD_AUDIO_TARGET_MS")) as.target_ms = std::atof(c);
    struct PhaseStats { double sum = 0, max = 0; unsigned long long n = 0;
        void add(double ms) { sum += ms; max = std::max(max, ms); n++; }
        void reset() { sum = 0; max = 0; n = 0; } } ph_emu, ph_render, ph_upload, ph_present;
    unsigned long long presented = 0;
    auto lap = [](Uint64& t) { Uint64 n = SDL_GetTicksNS(); double ms = (double)(n - t) / 1e6; t = n; return ms; };
    Uint64 stat_t = SDL_GetTicksNS(), t_start = stat_t;
    std::fprintf(stderr, "audio: driver %s, rate control %s, target %.0f ms, cap %.0f ms\n",
                 SDL_GetCurrentAudioDriver() ? SDL_GetCurrentAudioDriver() : "?", as.ctrl ? "on" : "off", as.target_ms, as.cap_ms);
    auto menu_key = [&](SDL_Keycode k) {
        MenuAction act = menu_ui.handle_key(k, st);
        if (act.toggle_fullscreen) SDL_SetWindowFullscreen(win, st.fullscreen);
        if (act.close_menu) menu = false;
        if (act.quit_app) running = false;
    };
    // Gamepad menu: Select+Start toggles it (Guide is captured by Steam). Back alone = coin, but only on release and only if
    // it was not part of the combo, so opening the menu never inserts a coin; Start is masked while Back is held.
    bool back_used[2] = {false, false};
    Uint64 coin_until[2] = {0, 0};
    auto pad_index = [&](SDL_JoystickID id) -> int {
        for (size_t i = 0; i < pads.size() && i < 2; i++) if (SDL_GetGamepadID(pads[i]) == id) return (int)i;
        return -1;
    };

    if (std::getenv("RD_PRESENT_BENCH")) {   // dev aid: how long does present() take on this GPU/driver stack, per configuration?
        SDL_Texture* bt = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_STREAMING, F3V_WIDTH, F3V_HEIGHT);
        std::vector<uint32_t> bp((size_t)F3V_WIDTH * F3V_HEIGHT, 0xFF8040FFu);
        // present() timing for a few phase offsets: sleep `dly` ms after each present before drawing the next frame
        for (int cfg = 0; cfg < 10; cfg++) {
            const bool vs = cfg < 8 ? true : false;
            const double dly = cfg < 8 ? cfg * 2.0 : (cfg == 8 ? 0.0 : 8.0);
            SDL_SetRenderVSync(ren, vs ? 1 : 0);
            double sum = 0, mx = 0; int slow = 0; const int N = 240;
            Uint64 t0 = SDL_GetTicksNS();
            for (int i = 0; i < N; i++) {
                SDL_Event be; while (SDL_PollEvent(&be)) {}
                bp[(size_t)(i * 7) % bp.size()] ^= 0xFFFFFF00u; SDL_UpdateTexture(bt, nullptr, bp.data(), F3V_WIDTH * 4);
                SDL_SetRenderDrawColor(ren, 0, 0, 0, 255); SDL_RenderClear(ren);
                SDL_FRect d{0, 0, 720, 480};
                SDL_RenderTexture(ren, bt, nullptr, &d);
                Uint64 tp0 = SDL_GetTicksNS();
                SDL_RenderPresent(ren);
                double ms = (double)(SDL_GetTicksNS() - tp0) / 1e6;
                sum += ms; mx = std::max(mx, ms); if (ms > 25.0) slow++;
                if (dly > 0) SDL_DelayNS((Uint64)(dly * 1e6));
            }
            double tot = (double)(SDL_GetTicksNS() - t0) / 1e6;
            std::fprintf(stderr, "present bench: vsync %d delay-after-present %.0f ms -> %.1f fps, present avg %.1f ms max %.1f, >25ms: %d/%d\n",
                         vs, dly, N * 1000.0 / tot, sum / N, mx, slow, N);
        }
        SDL_DestroyTexture(bt);
        return 0;
    }
    // Emulation runs on its own thread, paced by the wall clock (58.94 Hz), so a vsync-blocked present() on the main thread
    // can never stall it. The main thread owns SDL events/input/presentation; they meet through the atomics below, the
    // audio device (thread-safe) and AsyncRender (mutex). `M` and the sprite history belong to the emulation thread.
    std::atomic<uint32_t> in_a{0xFFFFFFFFu};          // in0 | in1 << 16 (active low), already masked while the menu is open
    std::atomic<int> coin_a{0xFE}, vol_a{st.volume}, boost_a{st.boost_db}, scale_a{st.render_scale}, ring_a{0}, fps_frames_a{0};
    std::atomic<bool> emu_idle{false}, emu_quit{false}, resubmit_a{true}, remaster_a{st.audio_remaster}, hd_a{st.hd_textures};
    std::mutex smu;                                  // guards `as` and ph_emu, which the main thread reads for the log line
    std::mutex tel_mu;
    GameTelemetry tel_shared, tel_emu;
    avideo = new AsyncRender(M);
    // RD_PRESS="5:100-110,1:300-310,z:400-4000": scripted input by emulated frame number (device tests without a pad)
    struct AutoPress { PressKey k; int a, b; };
    std::vector<AutoPress> autopress;
    if (const char* ap = std::getenv("RD_PRESS")) {
        std::string spec = ap; size_t pos = 0;
        while (pos < spec.size()) {
            size_t c = spec.find(',', pos);
            std::string item = spec.substr(pos, c == std::string::npos ? std::string::npos : c - pos);
            pos = c == std::string::npos ? spec.size() : c + 1;
            AutoPress pr;
            if (parse_press(item.c_str(), &pr.k, &pr.a, &pr.b)) autopress.push_back(pr);
        }
    }
    std::thread emu_th([&] {
        rd_thread_nice(-8);
        AudioRemaster remaster((int)EN_OUTPUT_HZ);
        Uint64 last = SDL_GetTicksNS();
        double acc = 0;
        bool pending = true;                          // a video snapshot still has to be handed to the render thread
        bool audio_paused = false;
        while (!emu_quit.load()) {
            const Uint64 now = SDL_GetTicksNS();
            acc += (double)(now - last); last = now;
            if (acc > frame_ns * 5) acc = frame_ns * 5;
            const bool idle = emu_idle.load();
            if (idle) acc = 0;                        // menu / pause: nothing runs, nothing to catch up on
            if (astream && idle != audio_paused) {    // keep the queued audio while idle instead of letting it underrun
                rd_audio_pause(astream, idle);
                audio_paused = idle;
            }
            bool ran = false;
            while (acc >= frame_ns) {
                acc -= frame_ns;
                const uint32_t iv = in_a.load();
                M.in0 = (uint16_t)iv; M.in1 = (uint16_t)(iv >> 16); M.coin_pins = (uint8_t)coin_a.load();
                for (const AutoPress& pr : autopress) {
                    if ((int)M.frame < pr.a || (int)M.frame > pr.b) continue;
                    if (pr.k.in0_bit >= 0) { M.in0 &= (uint16_t)~(1u << pr.k.in0_bit); continue; }
                    if (pr.k.in1_bit >= 0) { M.in1 &= (uint16_t)~(1u << pr.k.in1_bit); continue; }
                    switch (pr.k.key) {
                    case '5': M.coin_pins &= (uint8_t)~0x10; break;
                    case '1': M.in0 &= (uint16_t)~(1u << 12); break;
                    case '2': M.in0 &= (uint16_t)~(1u << 13); break;
                    case 'z': M.in0 &= (uint16_t)~(1u << 0); break;
                    case 'x': M.in0 &= (uint16_t)~(1u << 1); break;
                    case 'c': M.in0 &= (uint16_t)~(1u << 2); break;
                    case 'v': M.in0 &= (uint16_t)~(1u << 3); break;
                    case 'u': M.in1 &= (uint16_t)~(1u << 0); break;
                    case 'd': M.in1 &= (uint16_t)~(1u << 1); break;
                    case 'l': M.in1 &= (uint16_t)~(1u << 2); break;
                    case 'r': M.in1 &= (uint16_t)~(1u << 3); break;
                    }
                }
                f3_run_frame(&M); SH.push(M.spr); ran = true; fps_frames_a.fetch_add(1);
                tel_emu.sample_wram(M.wram);
                { std::lock_guard<std::mutex> tl(tel_mu); tel_shared = tel_emu; }
                audio_acc += (double)(int)EN_OUTPUT_HZ / 58.94;
                int want = (int)audio_acc; audio_acc -= want;
                abuf.assign((size_t)want * 2, 0);
                int got = f3_audio_render(&M, abuf.data(), want);
                if (astream && got > 0) {
                    // The Taito EN mix is quiet (peaks ~-21 dBFS, RMS ~-41 dBFS in play): apply boost, volume,
                    // optional Studio Remaster DSP chain (live-switchable), and soft limiter.
                    const float g = std::pow(10.0f, (float)boost_a.load() / 20.0f) * (float)vol_a.load() / 100.0f;
                    remaster.process(abuf.data(), (size_t)got, remaster_a.load(), g);
                    const int queued = SDL_GetAudioStreamQueued(astream);      // bytes, 4 per stereo frame
                    const double q_ms = queued / 4.0 * 1000.0 / (double)(int)EN_OUTPUT_HZ;
                    std::lock_guard<std::mutex> l(smu);
                    if (as.ctrl) {
                        // The emulation clock (system timer) and the audio device clock drift apart. Instead of dropping or
                        // starving, nudge the playback rate (+-1 %, inaudible) so the queue stays near the target.
                        double want_ratio = 1.0 + 0.02 * ((q_ms - as.target_ms) / as.target_ms);
                        want_ratio = SDL_clamp(want_ratio, 0.99, 1.01);
                        as.ratio += (want_ratio - as.ratio) * 0.05;
                        SDL_SetAudioStreamFrequencyRatio(astream, (float)as.ratio);
                    }
                    if (queued == 0 && as.started) as.underruns++;
                    if (q_ms > as.cap_ms) as.drops++;
                    else { SDL_PutAudioStreamData(astream, abuf.data(), got * 4); as.started = true; }
                    as.sum_ms += q_ms; as.n++; as.min_ms = std::min(as.min_ms, q_ms); as.max_ms = std::max(as.max_ms, q_ms);
                }
                // Hand the picture over after every frame, not once per loop pass: when a frame costs more than its period the
                // thread emulates 2-3 in a row, and showing only the last would cut the displayed rate to a third.
                pending = !avideo->submit(SH.lagged(sprite_lag()), scale_a.load(), hd_a.load());
            }
            if (ran) {
                { std::lock_guard<std::mutex> l(smu); ph_emu.add((double)(SDL_GetTicksNS() - now) / 1e6); }
                ring_a.store(f3_audio_pending(&M));
            }
            if (pending || resubmit_a.exchange(false))
                pending = !avideo->submit(SH.lagged(sprite_lag()), scale_a.load(), hd_a.load());   // dropped (and retried) while the render thread is busy
            // Time left until the next frame is due: what is still in `acc` minus the time this iteration already spent.
            const double rem = frame_ns - acc - (double)(SDL_GetTicksNS() - now);
            SDL_DelayNS(rem > 2.0e6 ? (Uint64)(rem - 1.0e6) : (Uint64)2.0e5);
        }
    });

    bool first_draw = true;
    while (running) {
        SDL_Event e;
        bool had_event = false;
        if (const char* keys = std::getenv("RD_KEYS")) {   // dev aid: "SEC:key,..." presses host keys (esc q e up down left right enter)
            static size_t done = 0;                         // by wall time, so the menu can be driven in recordings
            const double t = (double)(SDL_GetTicksNS() - t_start) / 1e9;
            size_t idx = 0;
            for (const char* q = keys; *q; idx++) {
                char name[16] = {0}; double at = 0; int used = 0;
                if (std::sscanf(q, "%lf:%15[a-z]%n", &at, name, &used) < 2) break;
                if (idx >= done && t >= at) {
                    static const struct { const char* n; SDL_Keycode k; } kMap[] = {
                        {"esc", SDLK_ESCAPE}, {"q", SDLK_Q}, {"e", SDLK_E}, {"up", SDLK_UP}, {"down", SDLK_DOWN},
                        {"left", SDLK_LEFT}, {"right", SDLK_RIGHT}, {"enter", SDLK_RETURN} };
                    for (const auto& m : kMap) if (!std::strcmp(m.n, name)) {
                        SDL_Event ev{}; ev.type = SDL_EVENT_KEY_DOWN; RD_EV_KEY(ev) = m.k; SDL_PushEvent(&ev);
                    }
                    done = idx + 1;
                }
                q += used; if (*q == ',') q++;
            }
        }
        while (SDL_PollEvent(&e)) {
            had_event = true;
            if (e.type == SDL_EVENT_QUIT) running = false;
            if (e.type == SDL_EVENT_GAMEPAD_ADDED) { if (SDL_Gamepad* g = SDL_OpenGamepad(RD_EV_PAD_WHICH(e))) { pads.push_back(g); std::fprintf(stderr, "gamepad %zu: %s\n", pads.size(), SDL_GetGamepadName(g) ? SDL_GetGamepadName(g) : "?"); } }
            if (e.type == SDL_EVENT_GAMEPAD_REMOVED) {
                for (size_t i = 0; i < pads.size(); i++)
                    if (SDL_GetGamepadID(pads[i]) == RD_EV_PAD_WHICH(e)) { SDL_CloseGamepad(pads[i]); pads.erase(pads.begin() + (long)i); break; }
            }
            if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || e.type == SDL_EVENT_GAMEPAD_BUTTON_UP) {
                const bool down = e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
                const int bi = RD_EV_BTN(e);
                const int pi = pad_index(RD_EV_BTN_WHICH(e));
                SDL_Gamepad* g = pi >= 0 ? pads[(size_t)pi] : nullptr;
                if (down && bi == SDL_GAMEPAD_BUTTON_GUIDE) { menu = !menu; if (menu) menu_ui.open(); }
                if (g && down && (bi == SDL_GAMEPAD_BUTTON_START || bi == SDL_GAMEPAD_BUTTON_BACK) &&
                    SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_START) && SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_BACK)) {
                    menu = !menu;
                    if (menu) menu_ui.open();
                    back_used[pi] = true;
                }
                if (g && !down && bi == SDL_GAMEPAD_BUTTON_BACK) {
                    if (!back_used[pi]) coin_until[pi] = SDL_GetTicksNS() + 120000000ull;   // coin pulse on release
                    back_used[pi] = false;
                }
                if (down && menu && bi != SDL_GAMEPAD_BUTTON_START && bi != SDL_GAMEPAD_BUTTON_BACK) {
                    if (bi == SDL_GAMEPAD_BUTTON_DPAD_UP) menu_key(SDLK_UP);
                    else if (bi == SDL_GAMEPAD_BUTTON_DPAD_DOWN) menu_key(SDLK_DOWN);
                    else if (bi == SDL_GAMEPAD_BUTTON_DPAD_LEFT) menu_key(SDLK_LEFT);
                    else if (bi == SDL_GAMEPAD_BUTTON_DPAD_RIGHT) menu_key(SDLK_RIGHT);
                    else if (bi == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER) menu_ui.prev_tab();
                    else if (bi == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER) menu_ui.next_tab();
                    else if (bi == SDL_GAMEPAD_BUTTON_SOUTH) menu_key(SDLK_RETURN);
                    else if (bi == SDL_GAMEPAD_BUTTON_EAST) menu = false;
                }
            }
            if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) {
                SDL_Keycode k = RD_EV_KEY(e);
                if (k == SDLK_ESCAPE || k == SDLK_TAB) { menu = !menu; if (menu) menu_ui.open(); }
                else if (k == SDLK_F11) { st.fullscreen = !st.fullscreen; SDL_SetWindowFullscreen(win, st.fullscreen); }
                else if (k == SDLK_P) paused = !paused;
                else if (menu) menu_key(k);
            }
        }
        // input (active low)
        const auto* ks = SDL_GetKeyboardState(nullptr);
        uint16_t in0 = 0xFFFF, in1 = 0xFFFF;
        auto hold = [&](uint16_t& r, int bit, bool on) { if (on && !menu) r &= (uint16_t)~(1u << bit); };
        hold(in0, 0, ks[SDL_SCANCODE_Z]);  hold(in0, 1, ks[SDL_SCANCODE_X]);
        hold(in0, 2, ks[SDL_SCANCODE_C]);  hold(in0, 3, ks[SDL_SCANCODE_V]);
        hold(in0, 12, ks[SDL_SCANCODE_1]); hold(in0, 13, ks[SDL_SCANCODE_2]);
        hold(in0, 9, ks[SDL_SCANCODE_F1]); hold(in0, 8, ks[SDL_SCANCODE_F2]);
        hold(in1, 0, ks[SDL_SCANCODE_UP]); hold(in1, 1, ks[SDL_SCANCODE_DOWN]);
        hold(in1, 2, ks[SDL_SCANCODE_LEFT]); hold(in1, 3, ks[SDL_SCANCODE_RIGHT]);
        uint8_t coin = 0xFE;
        for (size_t pi = 0; pi < pads.size() && pi < 2; pi++) {
            SDL_Gamepad* g = pads[pi];
            const int jb = (int)pi * 4, bb = (int)pi * 4;
            auto b = [&](SDL_GamepadButton x) { return SDL_GetGamepadButton(g, x); };
            auto ax = [&](SDL_GamepadAxis a) { return (int)SDL_GetGamepadAxis(g, a); };
            hold(in1, jb + 0, b(SDL_GAMEPAD_BUTTON_DPAD_UP) || ax(SDL_GAMEPAD_AXIS_LEFTY) < -12000);
            hold(in1, jb + 1, b(SDL_GAMEPAD_BUTTON_DPAD_DOWN) || ax(SDL_GAMEPAD_AXIS_LEFTY) > 12000);
            hold(in1, jb + 2, b(SDL_GAMEPAD_BUTTON_DPAD_LEFT) || ax(SDL_GAMEPAD_AXIS_LEFTX) < -12000);
            hold(in1, jb + 3, b(SDL_GAMEPAD_BUTTON_DPAD_RIGHT) || ax(SDL_GAMEPAD_AXIS_LEFTX) > 12000);
            hold(in0, bb + 0, b(SDL_GAMEPAD_BUTTON_SOUTH)); hold(in0, bb + 1, b(SDL_GAMEPAD_BUTTON_EAST));
            hold(in0, bb + 2, b(SDL_GAMEPAD_BUTTON_WEST));  hold(in0, bb + 3, b(SDL_GAMEPAD_BUTTON_NORTH));
            hold(in0, 12 + (int)pi, b(SDL_GAMEPAD_BUTTON_START) && !b(SDL_GAMEPAD_BUTTON_BACK) && !back_used[pi]);
            if (!menu && SDL_GetTicksNS() < coin_until[pi]) coin &= (uint8_t)~(0x10 << pi);
            if (std::getenv("RD_PAD_TRACE")) {
                static Uint64 next;
                const Uint64 t = SDL_GetTicksNS();
                if (t >= next) {
                    next = t + 1000000000ull;
                    std::fprintf(stderr, "pad%zu lx=%6d ly=%6d dpad u%dd%dl%dr%d in0=%04x in1=%04x\n", pi,
                                 ax(SDL_GAMEPAD_AXIS_LEFTX), ax(SDL_GAMEPAD_AXIS_LEFTY),
                                 (int)b(SDL_GAMEPAD_BUTTON_DPAD_UP), (int)b(SDL_GAMEPAD_BUTTON_DPAD_DOWN),
                                 (int)b(SDL_GAMEPAD_BUTTON_DPAD_LEFT), (int)b(SDL_GAMEPAD_BUTTON_DPAD_RIGHT),
                                 in0, in1);
                }
            }
        }
        const uint8_t coin_live = (uint8_t)(coin & ~((!menu && ks[SDL_SCANCODE_5]) ? 0x10 : 0));
        in_a.store((uint32_t)in0 | ((uint32_t)in1 << 16));
        coin_a.store(coin_live);
        emu_idle.store(paused || menu);
        vol_a.store(st.volume); boost_a.store(st.boost_db);
        remaster_a.store(st.audio_remaster);
        hd_a.store(st.hd_textures);

        const Uint64 now = SDL_GetTicksNS();
        if (now - fps_t > 1000000000ull) { fps = fps_frames_a.exchange(0) * 1e9 / (double)(now - fps_t); fps_t = now; }
        if (now - stat_t >= 10000000000ull) {        // one line every 10 s into the log
            std::lock_guard<std::mutex> sl(smu);
            as.drops_total += as.drops; as.underruns_total += as.underruns;
            std::fprintf(stderr, "[%6.0fs] fps %.1f | audio queue ms min/avg/max %.0f/%.0f/%.0f ratio %.4f drops %llu underruns %llu (total %llu/%llu)",
                         (double)(now - t_start) / 1e9, fps, as.n ? as.min_ms : 0.0, as.n ? as.sum_ms / (double)as.n : 0.0, as.max_ms,
                         as.ratio, as.drops, as.underruns, as.drops_total, as.underruns_total);
            std::fprintf(stderr, " | sound ring %d", ring_a.load());
            std::fprintf(stderr, " | x%d shown %.1f/s ms avg/max emu %.1f/%.1f render %.1f/%.1f upload %.1f/%.1f present %.1f/%.1f",
                         st.render_scale, (double)presented * 1e9 / (double)(now - stat_t + 1),
                         ph_emu.n ? ph_emu.sum / (double)ph_emu.n : 0.0, ph_emu.max, ph_render.n ? ph_render.sum / (double)ph_render.n : 0.0, ph_render.max,
                         ph_upload.n ? ph_upload.sum / (double)ph_upload.n : 0.0, ph_upload.max, ph_present.n ? ph_present.sum / (double)ph_present.n : 0.0, ph_present.max);
            ph_emu.reset(); ph_render.reset(); ph_upload.reset(); ph_present.reset(); presented = 0;
#ifdef RD_NATIVE
            { f3_native_stats_t ns; f3_native_stats(&ns); std::fprintf(stderr, " | native calls %llu bail %llu", ns.calls, ns.bailouts); }
#endif
            std::fprintf(stderr, "\n");
            as.sum_ms = 0; as.n = 0; as.min_ms = 1e9; as.max_ms = 0; as.drops = 0; as.underruns = 0; stat_t = now;
        }

        const int want_tex_scale = st.hd_textures ? std::max(st.render_scale, 2) : st.render_scale;
        if (tex_scale != want_tex_scale || tex_hd != st.hd_textures) {
            if (tex_scale != want_tex_scale) {
                if (tex) SDL_DestroyTexture(tex);
                tex_scale = want_tex_scale;
                tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_STREAMING,
                                        F3V_WIDTH * tex_scale, F3V_HEIGHT * tex_scale);
                { std::vector<uint32_t> blank((size_t)F3V_WIDTH * F3V_HEIGHT * tex_scale * tex_scale, 0); SDL_UpdateTexture(tex, nullptr, blank.data(), F3V_WIDTH * tex_scale * 4); }
            }
            tex_hd = st.hd_textures;
            scale_a.store(st.render_scale);
            hd_a.store(st.hd_textures);
            resubmit_a.store(true);               // redraw at the new scale/HD mode even if emulation is paused (menu)
        }
        bool got_new = false;
        {
            int got_scale = 0;
            if (avideo->poll(pix, got_scale)) {
                got_new = true;
                Uint64 tu = SDL_GetTicksNS();
                if (got_scale == tex_scale) SDL_UpdateTexture(tex, nullptr, pix.data(), F3V_WIDTH * tex_scale * 4);
                ph_upload.add(lap(tu));
                ph_render.add(avideo->last_render_ms());
            }
        }
        // Present only when something changed (a new frame, the menu, a pause or a window event): with vsync on, present()
        // blocks until the next refresh, and with it off this keeps the main thread from spinning.
        if (!(got_new || menu || paused || had_event || first_draw)) { SDL_Delay(1); continue; }
        first_draw = false;
        SDL_SetTextureScaleMode(tex, st.linear ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST);
        SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
        SDL_RenderClear(ren);
        int ow = 0, oh = 0; SDL_GetCurrentRenderOutputSize(ren, &ow, &oh);
        if (ow <= 0 || oh <= 0) SDL_GetWindowSize(win, &ow, &oh);
        BezelConfig bcfg{ st.bezel, st.bezel_controls, st.bezel_hud, st.scanlines };
        SDL_FRect dst{};
        if (bezel.is_active(ow, oh, bcfg)) {
            dst = bezel.compute_game_rect(ow, oh, bcfg);
        } else {
            float w = (float)ow, h = (float)oh;
            float ar = st.aspect == 0 ? 4.0f / 3.0f : (float)(int)F3V_WIDTH / (float)(int)F3V_HEIGHT;
            if (st.aspect == 2) ar = w / h;               // stretch
            float dw = w, dh = w / ar;
            if (dh > h) { dh = h; dw = h * ar; }
            if (st.aspect == 1) {                          // integer scale
                int k = (int)SDL_min(w / (float)(int)F3V_WIDTH, h / (float)(int)F3V_HEIGHT);
                if (k >= 1) { dw = (float)((int)F3V_WIDTH * k); dh = (float)((int)F3V_HEIGHT * k); }
            }
            dst = SDL_FRect{(w - dw) / 2, (h - dh) / 2, dw, dh};
        }
        SDL_RenderTexture(ren, tex, nullptr, &dst);

        // Scanlines, then the 16:9 bezel with the live controls and the agents' status read from the game's RAM
        {
            GameTelemetry tel_ui;
            { std::lock_guard<std::mutex> tl(tel_mu); tel_ui = tel_shared; }
            tel_ui.update_inputs(in0, in1, coin_live);
            const float time_s = (float)((double)(now - t_start) / 1e9);
            bezel.render(ren, ow, oh, dst, tel_ui, bcfg, time_s);
        }

        // SDL's debug font is 8 px: scale every overlay with the real output size so text is readable at any resolution.
        const float ts = (float)SDL_max(1, oh / 360);
        if (notice_frames > 0) {   // first ~8 s: reminder that the user must own the original game
            notice_frames--;
            SDL_SetRenderScale(ren, ts, ts);
            SDL_SetRenderDrawColor(ren, 255, 255, 255, 255);
            SDL_RenderDebugText(ren, 4, (float)oh / ts - 12, "Requires your own original copy of the game (ROM not included)");
            SDL_SetRenderScale(ren, 1, 1);
        }
        if (st.show_fps) {
            SDL_SetRenderScale(ren, ts, ts);
            SDL_SetRenderDrawColor(ren, 255, 255, 0, 255);
            SDL_RenderDebugTextFormat(ren, 4, 4, "%.1f fps %s%s%s", fps, renderer_name ? renderer_name : "",
                                      st.hd_textures ? " HD" : "", st.audio_remaster ? " RMST" : "");
            SDL_SetRenderScale(ren, 1, 1);
        }
        if (menu) {
            menu_ui.render(ren, ow, oh, st, RD_VERSION);
        }
        if (const char* shot = std::getenv("RD_MENU_SHOT")) {   // dev aid: open the menu, save a BMP of the output, quit
            static int shot_frames = 0;
            if (++shot_frames == 90) menu = true;
            if (shot_frames == 100) {
                if (SDL_Surface* sf = SDL_RenderReadPixels(ren, nullptr)) { SDL_SaveBMP(sf, shot); SDL_DestroySurface(sf); }
                running = false;
            }
        }
        if (const char* rec = std::getenv("RD_REC")) {   // dev aid: "dir:from_s:to_s[:every]" saves the output as BMPs, then quits
            static int rec_n = 0, rec_tick = 0;
            char dir[512] = {0}; double from_s = 0, to_s = 10; int every = 4;
            if (std::sscanf(rec, "%511[^:]:%lf:%lf:%d", dir, &from_s, &to_s, &every) >= 3) {
                const double t = (double)(now - t_start) / 1e9;
                if (t >= to_s) running = false;
                else if (t >= from_s && rec_tick++ % SDL_max(1, every) == 0) {
                    char name[600]; std::snprintf(name, sizeof name, "%s/r%05d.bmp", dir, rec_n++);
                    if (SDL_Surface* sf = SDL_RenderReadPixels(ren, nullptr)) { SDL_SaveBMP(sf, name); SDL_DestroySurface(sf); }
                }
            }
        }
        if (const char* shot = std::getenv("RD_GAME_SHOT")) {   // dev aid: "file.bmp[:seconds]" saves the output (bezel included) and quits
            const char* colon = std::strrchr(shot, ':');
            const double after_s = colon ? std::atof(colon + 1) : 10.0;
            if ((double)(now - t_start) / 1e9 >= after_s) {
                const std::string path = colon ? std::string(shot, (size_t)(colon - shot)) : std::string(shot);
                if (SDL_Surface* sf = SDL_RenderReadPixels(ren, nullptr)) { SDL_SaveBMP(sf, path.c_str()); SDL_DestroySurface(sf); }
                running = false;
            }
        }
        Uint64 tq = SDL_GetTicksNS();
        SDL_RenderPresent(ren);
        ph_present.add(lap(tq)); presented++;
        if ((menu || paused) && !handheld) SDL_Delay(8);   // static screen and no vsync to block on
    }
    emu_quit.store(true);
    emu_th.join();
    f3_eeprom_save(&M, "eeprom.nv");
    delete avideo;
    if (astream) SDL_DestroyAudioStream(astream);
    st.fullscreen = (SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN) != 0;
    st.save("settings.ini");
    f3_free(&M);
    bezel.release();
    if (tex) SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(ren); SDL_DestroyWindow(win); SDL_Quit();
    return 0;
}
