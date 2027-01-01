// SPDX-License-Identifier: MIT
// desmm-ui: the desktop window of the Demon's Souls Mod Manager (RmlUi + SDL3).
//
//   desmm-ui.exe [--mods DIR] [--data DIR] [--program DIR] [--settings FILE] [--lang pt-BR|en] [nxm://...]
//   (an nxm:// link is what the Nexus website's "Mod Manager Download" button hands to the registered program; a second copy
//    passes it to the first through the mailbox in <settings folder>\nxm-inbox, or --inbox DIR)
//   desmm-ui.exe --snapshot out.png --screen <name> [--lang en] [--art DIR] [--size WxH] [--hero N] [--do act,act]
//
// The snapshot mode renders one screen of fixture data (nothing real is read or written) to a PNG and exits; it is how
// the screens are compared with the approved mockup. Adding --bench <seconds> runs the real loop on that screen in a hidden
// window instead and prints its idle cost as JSON (docs/performance.md, tools/bench_idle.py).
#include <RmlUi/Core.h>
#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdlib>
#include <atomic>
#include <cctype>
#include <cstring>
#include <cwchar>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>

#include "ui/window_fit.hpp"
#include "RmlUi_Platform_SDL.h"
#include "desmm/collection.hpp"
#include "desmm/no_dialogs.hpp"
#include "desmm/platform.hpp"
#include "desmm/ui_kit.hpp"
#include "desmm/util.hpp"
#include "ui/app.hpp"
#include "ui/backdrop_painter.hpp"
#include "ui/backend_core.hpp"
#include "ui/backend_fixture.hpp"
#include "ui/cmdline.hpp"
#include "ui/nexus_window_win32.hpp"
#include "ui/fake_net.hpp"
#include "ui/hero_painter.hpp"
#include "ui/platform_ui.hpp"
#include "ui/render_sdl.hpp"
#include "ui/text_check.hpp"
#include "ui/update_service.hpp"
#include "desmm/platform.hpp"
#include "desmm/updates.hpp"

#ifdef _WIN32
#  define WIN32_LEAN_AND_MEAN
#  define NOMINMAX
#  include <windows.h>
#  include <shellapi.h>
#endif

namespace fs = std::filesystem;
using namespace desmm;
using namespace desmm::ui;

namespace {

constexpr const char* kAppVersion = DESMM_VERSION;

// --- arguments (ui/cmdline.hpp) --------------------------------------------------------------------------------------------------------

std::vector<std::string> utf8_args(int argc, char** argv) {
    std::vector<std::string> out;
#ifdef _WIN32
    (void)argc;
    (void)argv;
    int n = 0;
    LPWSTR* w = CommandLineToArgvW(GetCommandLineW(), &n);
    for (int i = 1; i < n; ++i) {
        const int len = WideCharToMultiByte(CP_UTF8, 0, w[i], -1, nullptr, 0, nullptr, nullptr);
        std::string s(size_t(len > 0 ? len - 1 : 0), '\0');
        if (len > 1) WideCharToMultiByte(CP_UTF8, 0, w[i], -1, s.data(), len, nullptr, nullptr);
        out.push_back(s);
    }
    LocalFree(w);
#else
    for (int i = 1; i < argc; ++i) out.push_back(argv[i]);
#endif
    return out;
}

// --- settings file ----------------------------------------------------------------------------------------------------

AppSettings load_settings(const fs::path& file) {
    AppSettings s;
    auto text = read_text_file(file, 1u << 20);
    if (!text.ok()) return s;
    std::istringstream in(text.value());
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = line.substr(0, eq), v = line.substr(eq + 1);
        if (k == "lang" && (v == "pt-BR" || v == "en")) s.lang = v;
        else if (k == "program_dir") s.program_dir = v;
        else if (k == "setup_done") s.setup_done = v == "1";
        else if (k == "fog_paused") s.fog_paused = v == "1";
        else if (k == "play_ask") s.play_ask = v != "0";
        else if (k == "nexus_offered") s.nexus_offered = v == "1";
        else if (k == "fav") s.favs.push_back(v);
        else if (k == "clash_ok" && v.find('|') != std::string::npos) s.clash_ok.insert(v);
    }
    return s;
}

void save_settings(const fs::path& file, const AppSettings& s) {
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    std::string clash;
    for (const auto& c : s.clash_ok) clash += "clash_ok=" + c + "\n";
    for (const auto& f : s.favs) clash += "fav=" + f + "\n";
    write_file_atomic(file, "lang=" + s.lang + "\nprogram_dir=" + s.program_dir + "\nsetup_done=" + (s.setup_done ? "1" : "0") + "\nfog_paused=" + (s.fog_paused ? "1" : "0") + "\nplay_ask=" + (s.play_ask ? "1" : "0") + "\nnexus_offered=" + (s.nexus_offered ? "1" : "0") + "\n" + clash);
}

// --- assets -----------------------------------------------------------------------------------------------------------

fs::path find_assets(const Args& a) {
    if (a.has("--assets")) return path_from_utf8(a.get("--assets"));
    if (const std::string e = env_get("DESMM_ASSETS"); !e.empty()) return path_from_utf8(e);
    fs::path p = this_executable_dir();
    for (int i = 0; i < 4 && !p.empty(); ++i) {
        if (fs::is_directory(p / "assets" / "ui")) return p / "assets";
        if (p == p.parent_path()) break;
        p = p.parent_path();
    }
    return this_executable_dir() / "assets";
}

// --- the interface kit (pieces of the player's own game, or our look-alike; see docs/ui-kit.md) ------------------------------

/// Makes sure the kit folder holds a kit built from `usrdir` (or the look-alike when it is empty / `force_fallback`).
/// Quick (a fraction of a second) and cached: it only rebuilds when the game's menu pack changed.
void ensure_kit(const fs::path& usrdir, const fs::path& kit_dir, bool force_fallback) {
    if (kit_dir.empty()) return;
    if (art::ui_kit_current(kit_dir, usrdir, force_fallback)) return;
    auto r = art::build_ui_kit(usrdir, kit_dir, force_fallback);
    if (!r.ok()) std::fprintf(stderr, "the interface pictures could not be made: %s\n", r.error().message.c_str());
}

// --- the program's own update (docs/architecture.md, "Updates") ------------------------------------------------------------

/// The fixture's answers for the pictures and the navigation checks: "--updates soulbrandt=0.3,manager=0.2,installed=0.3,adapted,ptbr,hold,fail=space".
struct FakeUpdates {
    std::string installed;
    bool adapted = false, ptbr = false, hold = false, labels = false;
    void parse(const std::string& spec, FixtureUpdates& out) {
        std::stringstream ss(spec);
        std::string item;
        out.answer.game_ok = out.answer.manager_ok = true;
        while (std::getline(ss, item, ',')) {
            const size_t eq = item.find('=');
            const std::string key = item.substr(0, eq), value = eq == std::string::npos ? std::string() : item.substr(eq + 1);
            if (key == "soulbrandt") {
                out.answer.game_version = value;
                out.answer.game_page = "https://github.com/JonathanDC64/Soulbrandt/releases/tag/v" + value;
            } else if (key == "manager") {
                out.answer.manager_version = value;
                out.answer.manager_size = 14u << 20;
                out.answer.notes_pt = {"Better Archstones e Storm Ruler Anywhere funcionam juntos", "Unisex Armor instala com um clique"};
                out.answer.notes_en = {"Better Archstones and Storm Ruler Anywhere work together", "Unisex Armor installs in one click"};
                out.answer.manager_page = "https://github.com/StarKillerChief/demons-souls-mod-manager/releases/tag/v" + value;
            } else if (key == "installed") installed = value;
            else if (key == "adapted") adapted = true;
            else if (key == "ptbr") ptbr = true;
            else if (key == "labels") labels = true;
            else if (key == "hold") hold = out.hold = true;
            else if (key == "fail") {
                using F = updates::Fail;
                out.prepare_result.fail = value == "space" ? F::Space : value == "readonly" ? F::ReadOnly : value == "hash" ? F::Damaged : value == "busy" ? F::Busy : value == "package" ? F::Package : F::Network;
            }
        }
    }
};

// --- RmlUi system interface ---------------------------------------------------------------------------------------------

class LogSystem : public SystemInterface_SDL {
public:
    explicit LogSystem(SDL_Window* w) : SystemInterface_SDL(w) {}
    bool LogMessage(Rml::Log::Type type, const Rml::String& message) override {
        if (type <= Rml::Log::LT_WARNING) std::fprintf(stderr, "[rmlui] %s\n", message.c_str());
        return true;
    }
};

class HeadlessSystem : public Rml::SystemInterface {
public:
    double GetElapsedTime() override { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0_).count(); }
    bool LogMessage(Rml::Log::Type type, const Rml::String& message) override {
        if (type <= Rml::Log::LT_WARNING) std::fprintf(stderr, "[rmlui] %s\n", message.c_str());
        return true;
    }

private:
    std::chrono::steady_clock::time_point t0_ = std::chrono::steady_clock::now();
};

bool load_fonts(const fs::path& assets) {
    int n = 0;
    for (const char* f : {"OldStandard-Regular.ttf", "OldStandard-Bold.ttf"})
        if (Rml::LoadFontFace((assets / "fonts" / f).generic_string(), n == 0)) ++n;
    return n == 2;
}

// --- input translation ---------------------------------------------------------------------------------------------------

Key to_key(SDL_Keycode k) {
    switch (k) {
        case SDLK_UP: return Key::Up;
        case SDLK_DOWN: return Key::Down;
        case SDLK_LEFT: return Key::Left;
        case SDLK_RIGHT: return Key::Right;
        case SDLK_RETURN:
        case SDLK_KP_ENTER: return Key::Enter;
        case SDLK_SPACE: return Key::Space;
        case SDLK_ESCAPE: return Key::Escape;
        case SDLK_BACKSPACE: return Key::Backspace;
        case SDLK_TAB: return Key::Tab;
        case SDLK_PAGEUP: return Key::PageUp;
        case SDLK_PAGEDOWN: return Key::PageDown;
        case SDLK_HOME: return Key::Home;
        case SDLK_END: return Key::End;
        case SDLK_R: return Key::R;
        case SDLK_F: return Key::F;
        case SDLK_O: return Key::O;
        case SDLK_V: return Key::V;
        case SDLK_U: return Key::U;
        case SDLK_F5: return Key::F5;
        default: return Key::Other;
    }
}

PadFamily pad_family(SDL_Gamepad* g) {
    switch (SDL_GetGamepadType(g)) {
        case SDL_GAMEPAD_TYPE_PS3: return PadFamily::PS3;
        case SDL_GAMEPAD_TYPE_PS4: return PadFamily::PS4;
        case SDL_GAMEPAD_TYPE_PS5: return PadFamily::PS5;
        case SDL_GAMEPAD_TYPE_XBOX360:
        case SDL_GAMEPAD_TYPE_XBOXONE: return PadFamily::Xbox;
        case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
        case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
        case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
        case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR: return PadFamily::Nintendo;
        default: return PadFamily::Generic;
    }
}

/// The one road from an SDL input event to the window's controller, shared by the real window and the scripted input runs
/// (--input-script), so a scripted key press or controller button walks the same code a real one does. Returns false for
/// events that are not keyboard / mouse button / mouse motion / controller input (the caller hands those to RmlUi itself).
/// `only_pad` (scripted runs): controller events from any other joystick are dropped, so a real controller on the PC never
/// reaches a test run.
bool route_input(App& app, Rml::Context* ctx, SDL_Window* window, SDL_Renderer* renderer, std::vector<SDL_Gamepad*>& pads, SDL_Event& ev,
                 const std::function<bool(SDL_JoystickID)>& only_pad = {}) {
    if (app.nexus_window_open()) {   // the download window is above this one: a click here only shows it again (what was held may be let go)
        if (ev.type == SDL_EVENT_KEY_DOWN || ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN) return app.raise_nexus_window(), true;
        if (ev.type == SDL_EVENT_TEXT_INPUT || ev.type == SDL_EVENT_MOUSE_MOTION || ev.type == SDL_EVENT_MOUSE_WHEEL) return true;
    }
    switch (ev.type) {
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP: {
            const bool down = ev.type == SDL_EVENT_KEY_DOWN;
            const bool text = app.text_field_focused();
            if (ev.key.repeat && !text) return true;   // the router has its own repeat for held directions
            if (app.on_key(to_key(ev.key.key), down, (ev.key.mod & SDL_KMOD_SHIFT) != 0, (ev.key.mod & SDL_KMOD_CTRL) != 0)) return true;
            RmlSDL::InputEventHandler(ctx, window, ev);
            return true;
        }
        case SDL_EVENT_TEXT_INPUT: return app.on_text(ev.text.text ? ev.text.text : "");
        case SDL_EVENT_MOUSE_MOTION:
            SDL_ConvertEventToRenderCoordinates(renderer, &ev);
            app.on_mouse_move(int(ev.motion.x), int(ev.motion.y));
            RmlSDL::InputEventHandler(ctx, window, ev);
            return true;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:
            SDL_ConvertEventToRenderCoordinates(renderer, &ev);
            if (ev.button.button == SDL_BUTTON_LEFT) app.on_mouse_button(int(ev.button.x), int(ev.button.y), ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN);
            RmlSDL::InputEventHandler(ctx, window, ev);
            return true;
        case SDL_EVENT_GAMEPAD_ADDED:
            if (only_pad && !only_pad(ev.gdevice.which)) return true;
            if (SDL_Gamepad* g = SDL_OpenGamepad(ev.gdevice.which)) {
                pads.push_back(g);
                app.on_pad_connected(pad_family(g));
            }
            return true;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        case SDL_EVENT_GAMEPAD_BUTTON_UP: {
            if (only_pad && !only_pad(ev.gbutton.which)) return true;
            SDL_Gamepad* g = SDL_GetGamepadFromID(ev.gbutton.which);
            const PadFamily fam = g ? pad_family(g) : PadFamily::Generic;
            const bool down = ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
            switch (ev.gbutton.button) {
                case SDL_GAMEPAD_BUTTON_SOUTH: app.on_pad_button(PadButton::South, down, fam); break;
                case SDL_GAMEPAD_BUTTON_EAST: app.on_pad_button(PadButton::East, down, fam); break;
                case SDL_GAMEPAD_BUTTON_WEST: app.on_pad_button(PadButton::West, down, fam); break;
                case SDL_GAMEPAD_BUTTON_NORTH: app.on_pad_button(PadButton::North, down, fam); break;
                case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: app.on_pad_button(PadButton::LeftShoulder, down, fam); break;
                case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: app.on_pad_button(PadButton::RightShoulder, down, fam); break;
                case SDL_GAMEPAD_BUTTON_START: app.on_pad_button(PadButton::Start, down, fam); break;
                case SDL_GAMEPAD_BUTTON_LEFT_STICK: app.on_pad_button(PadButton::LeftStick, down, fam); break;
                case SDL_GAMEPAD_BUTTON_RIGHT_STICK: app.on_pad_button(PadButton::RightStick, down, fam); break;
                case SDL_GAMEPAD_BUTTON_BACK: app.on_pad_button(PadButton::Back, down, fam); break;
                case SDL_GAMEPAD_BUTTON_DPAD_UP: app.on_pad_button(PadButton::DpadUp, down, fam); break;
                case SDL_GAMEPAD_BUTTON_DPAD_DOWN: app.on_pad_button(PadButton::DpadDown, down, fam); break;
                case SDL_GAMEPAD_BUTTON_DPAD_LEFT: app.on_pad_button(PadButton::DpadLeft, down, fam); break;
                case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: app.on_pad_button(PadButton::DpadRight, down, fam); break;
                default: break;
            }
            return true;
        }
        case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
            if (only_pad && !only_pad(ev.gaxis.which)) return true;
            SDL_Gamepad* g = SDL_GetGamepadFromID(ev.gaxis.which);
            const PadFamily fam = g ? pad_family(g) : PadFamily::Generic;
            const float v = float(ev.gaxis.value) / 32767.f;
            if (ev.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTX) app.on_pad_axis(PadAxis::LeftX, v, fam);
            else if (ev.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTY) app.on_pad_axis(PadAxis::LeftY, v, fam);
            else if (ev.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHTY) app.on_pad_axis(PadAxis::RightY, v, fam);
            else if (ev.gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER) app.on_pad_axis(PadAxis::TriggerLeft, v, fam);
            else if (ev.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) app.on_pad_axis(PadAxis::TriggerRight, v, fam);
            return true;
        }
        default: return false;
    }
}

/// The program (its window or the video inside it) is the one in front: a controller used in another program is not ours.
bool program_in_front(SDL_Window* window) {
#ifdef _WIN32
    const HWND front = GetForegroundWindow(), ours = static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
    if (front == ours) return true;
    wchar_t name[64] = {};
    return front && GetWindow(front, GW_OWNER) == ours && GetClassNameW(front, name, 64) && std::wcscmp(name, kNexusWindowClass) == 0;
#else
    (void)window;
    return true;
#endif
}

/// A window over the program has closed. SDL may not have noticed that the program is in front again, so the controller stays
/// allowed until the program really loses the front (SDL_EVENT_WINDOW_FOCUS_LOST); program_in_front() still guards each press.
void pads_after_child(SDL_Window* window) { SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, program_in_front(window) ? "1" : "0"); }

/// While a video has the keyboard, SDL's window does not: the controller keeps answering only for that time.
class PadAwareVideo final : public IVideoPlayer {
public:
    PadAwareVideo(std::unique_ptr<IVideoPlayer> v, SDL_Window* window) : window_(window), v_(std::move(v)) { SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1"); }
    ~PadAwareVideo() override {
        v_.reset();
        pads_after_child(window_);
    }
    void set_bounds(int x, int y, int w, int h) override { v_->set_bounds(x, y, w, h); }
    void toggle_pause() override { v_->toggle_pause(); }

private:
    SDL_Window* window_;
    std::unique_ptr<IVideoPlayer> v_;
};

#ifdef _WIN32
/// The same for the Nexus window: while it is open the controller answers there.
class PadAwareNexus final : public INexusWindow {
public:
    PadAwareNexus(std::unique_ptr<INexusWindow> w, SDL_Window* window) : window_(window), w_(std::move(w)) {}
    ~PadAwareNexus() override {
        w_.reset();
        pads_after_child(window_);
    }
    bool open(const NexusView& view) override {
        const bool ok = w_->open(view);
        SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, ok ? "1" : "0");
        return ok;
    }
    void navigate(const std::string& url) override { w_->navigate(url); }
    void set_view(const NexusView& view) override { w_->set_view(view); }
    void close() override {
        w_->close();
        pads_after_child(window_);
    }
    bool is_open() const override { return w_->is_open(); }
    void pad_button(PadButton b, bool down, PadFamily f) override { w_->pad_button(b, down, f); }
    void pad_axis(PadAxis a, float v, PadFamily f) override { w_->pad_axis(a, v, f); }
    void activate() override { w_->activate(); }

private:
    SDL_Window* window_;
    std::unique_ptr<INexusWindow> w_;
};
#endif

// --- dialogs ----------------------------------------------------------------------------------------------------------

using Chosen = std::function<void(const std::string&)>;

void SDLCALL dialog_cb(void* user, const char* const* files, int) {
    std::unique_ptr<Chosen> cb(static_cast<Chosen*>(user));
    std::string path;
    if (files && files[0]) path = files[0];
    (*cb)(path);
}

// --- window hit test (borderless window: drag by the title bar, resize at the edges) ------------------------------------------

struct HitData {
    SDL_Window* win;
    float scale;
};

/// Limits of the window on the monitor it is on. A restored window larger than the free part of the screen (a high Windows zoom, another
/// monitor, a lower resolution) is brought back to a size that fits, in the middle.
void keep_window_on_screen(SDL_Window* win, float scale) {
    SDL_Rect free{};
    if (!SDL_GetDisplayUsableBounds(SDL_GetDisplayForWindow(win), &free) || free.w <= 0 || free.h <= 0) return;
    const WindowFit f = fit_window(scale, free.w, free.h);
    int min_w = 0, min_h = 0, w = 0, h = 0;
    SDL_GetWindowMinimumSize(win, &min_w, &min_h);
    if (min_w != f.min_w || min_h != f.min_h) SDL_SetWindowMinimumSize(win, f.min_w, f.min_h);
    if (SDL_GetWindowFlags(win) & (SDL_WINDOW_MAXIMIZED | SDL_WINDOW_MINIMIZED)) return;
    SDL_GetWindowSize(win, &w, &h);
    if (w <= free.w && h <= free.h) return;
    SDL_SetWindowSize(win, f.w, f.h);
    SDL_SetWindowPosition(win, free.x + (free.w - f.w) / 2, free.y + (free.h - f.h) / 2);
}

/// --window-check: a hidden window, larger than the screen as a high Windows zoom made it, must come back to a size that fits. Nothing is shown.
int run_window_check() {
    if (!SDL_Init(SDL_INIT_VIDEO)) return 3;
    float scale = SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay());
    if (scale <= 0.5f) scale = 1.f;
    SDL_Rect free{};
    SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &free);
    SDL_Window* win = SDL_CreateWindow("window check", free.w + 200, free.h + 200, SDL_WINDOW_HIDDEN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_BORDERLESS | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!win) return 3;
    SDL_SetWindowMinimumSize(win, free.w + 100, free.h + 100);   // what the older versions asked for on a small screen
    keep_window_on_screen(win, scale);
    SDL_SyncWindow(win);
    int x = 0, y = 0, w = 0, h = 0;
    SDL_GetWindowPosition(win, &x, &y);
    SDL_GetWindowSize(win, &w, &h);
    const bool ok = x >= free.x && y >= free.y && x + w <= free.x + free.w && y + h <= free.y + free.h;
    std::printf("screen %d,%d %dx%d at %.2f; window %d,%d %dx%d, interface at %.2f: %s\n", free.x, free.y, free.w, free.h, double(scale), x, y, w, h, double(fit_ui_scale(scale, w, h)), ok ? "fits" : "CUT");
    SDL_DestroyWindow(win);
    SDL_Quit();
    return ok ? 0 : 1;
}

SDL_HitTestResult SDLCALL hit_test(SDL_Window* win, const SDL_Point* pt, void* data) {
    const HitData* d = static_cast<HitData*>(data);
    int w = 0, h = 0;
    SDL_GetWindowSize(win, &w, &h);
    const int edge = int(6 * d->scale);
    const bool l = pt->x < edge, r = pt->x >= w - edge, t = pt->y < edge, b = pt->y >= h - edge;
    if (t && l) return SDL_HITTEST_RESIZE_TOPLEFT;
    if (t && r) return SDL_HITTEST_RESIZE_TOPRIGHT;
    if (b && l) return SDL_HITTEST_RESIZE_BOTTOMLEFT;
    if (b && r) return SDL_HITTEST_RESIZE_BOTTOMRIGHT;
    if (l) return SDL_HITTEST_RESIZE_LEFT;
    if (r) return SDL_HITTEST_RESIZE_RIGHT;
    if (t) return SDL_HITTEST_RESIZE_TOP;
    if (b) return SDL_HITTEST_RESIZE_BOTTOM;
    if (pt->y < int(32 * d->scale) && pt->x < w - int(100 * d->scale)) return SDL_HITTEST_DRAGGABLE;
    return SDL_HITTEST_NORMAL;
}

double now_seconds() {
    static const Uint64 t0 = SDL_GetPerformanceCounter();
    return double(SDL_GetPerformanceCounter() - t0) / double(SDL_GetPerformanceFrequency());
}

// --- one frame of the window (shared by the real loop and --bench, so the bench measures the code the player runs) ----

bool is_software(SDL_Renderer* r) {
    const char* name = SDL_GetRendererName(r);
    return name && std::strcmp(name, "software") == 0;
}

/// How long the loop may sleep: until an event, the next timed thing of the app or of the header art, or forever (-1).
int loop_wait_ms(const App& app, const HeroPainter& hero, double now) {
    int wait = app.next_wake_ms();
    const int hw = hero.next_wake_ms(now);
    if (hw >= 0) wait = wait < 0 ? hw : std::min(wait, hw);
    return wait;
}

/// Draws one frame onto the current target: the header art, the backdrop (window colour, smoke, drifting fog), then the
/// interface. The interface is drawn into its own texture only when it changed; a frame that only moves the fog or the
/// header art draws that texture as one quad instead of re-rendering every widget (the software renderer too: SDL's
/// surfaces blend premultiplied pixels; if the layer cannot be made, everything is drawn directly).
struct FramePainter {
    SDL_Renderer* r = nullptr;
    SdlRenderInterface* render = nullptr;
    Rml::Context* ctx = nullptr;
    HeroPainter* hero = nullptr;
    BackdropPainter* backdrop = nullptr;
    bool use_layer = false;
    SDL_Texture* ui_tex = nullptr;
    int ui_w = 0, ui_h = 0;
    long ui_renders = 0;   // how many times every widget was drawn (the costly part of a frame)

    FramePainter(SDL_Renderer* renderer, SdlRenderInterface& ri, Rml::Context* c, HeroPainter& h, BackdropPainter& b)
        : r(renderer), render(&ri), ctx(c), hero(&h), backdrop(&b), use_layer(true) {}
    void paint(int pw, int ph, float scale, bool& ui_dirty) {
        SDL_Texture* out = SDL_GetRenderTarget(r);
        if (use_layer && (!ui_tex || ui_w != pw || ui_h != ph)) {
            if (ui_tex) SDL_DestroyTexture(ui_tex);
            ui_tex = SDL_CreateTexture(r, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, pw, ph);
            if (ui_tex && !SDL_SetTextureBlendMode(ui_tex, SDL_BLENDMODE_BLEND_PREMULTIPLIED)) {
                SDL_DestroyTexture(ui_tex);
                ui_tex = nullptr;
            }
            if (!ui_tex) use_layer = false;   // draw directly from now on
            ui_w = pw;
            ui_h = ph;
            ui_dirty = true;
        }
        if (ui_tex) {
            if (ui_dirty) {
                SDL_SetRenderTarget(r, ui_tex);
                SDL_SetRenderDrawColor(r, 0, 0, 0, 0);
                SDL_RenderClear(r);
                render->begin_frame();
                ctx->Render();
                ++ui_renders;
                SDL_SetRenderTarget(r, out);
                ui_dirty = false;
            }
            SDL_SetRenderDrawColor(r, 11, 10, 8, 255);
            SDL_RenderClear(r);
            hero->draw(pw, scale, 32.f * scale);
            backdrop->draw(pw, ph);
            SDL_RenderTexture(r, ui_tex, nullptr, nullptr);
        } else {
            SDL_SetRenderDrawColor(r, 11, 10, 8, 255);
            SDL_RenderClear(r);
            hero->draw(pw, scale, 32.f * scale);
            backdrop->draw(pw, ph);
            render->begin_frame();
            ctx->Render();
            ++ui_renders;
            ui_dirty = false;
        }
    }
    void release() {
        if (ui_tex) SDL_DestroyTexture(ui_tex);
        ui_tex = nullptr;
    }
};

// =============================================================================================================================
// Snapshot mode
// =============================================================================================================================

bool save_surface(SDL_Surface* s, const std::string& path) { return SDL_SavePNG(s, path.c_str()); }

// --- scripted input (test tooling, never reachable by a player) ------------------------------------------------------------
//
//   desmm-ui.exe --snapshot <dir>\start.png --screen <name> --input-script <file> [--shots <dir>] [--shot-prefix P] [--pad xbox|ps5|ps4|ps3|generic]
//
// After the screen is set up as for a normal snapshot, every line of the script is one input. Keyboard and mouse inputs are
// built as SDL events and walk route_input(), the same function the real window uses; controller inputs come from an SDL
// virtual gamepad (SDL_AttachVirtualJoystick), so they arrive through SDL's own event queue like a real pad's. After each
// line the frame is drawn off screen to <shots>\<prefix>_NN_<what>.png and one JSON line describing the focus is written to
// <shots>\<prefix>.jsonl. Nothing is shown on screen; a file / folder dialog the program asks for is only logged (and answered
// with the path given by `dialog`, or "cancelled"); the clipboard and links are only logged.
//
// Script lines (a line starting with '#' is a comment):
//   pad up|down|left|right|a|b|x|y|lb|rb|start|back     tap a button of the virtual pad (press, let the UI settle, release)
//   pad lt|rt                                           pull and release a trigger
//   stick up|down|left|right                            push the left stick and let go
//   connect xbox|ps5|ps4|ps3|generic                    plug in another virtual pad; later `pad` lines use it
//   key Up|Down|Left|Right|Enter|Esc|Space|Backspace|Tab|Shift+Tab|PageUp|PageDown|Home|End|R|F
//   type <text>                                         text input (goes to the focused text field)
//   move X Y | click X Y | wheel N                      mouse in window pixels; wheel N > 0 scrolls down
//   move-id <nav id> | click-id <nav id>                mouse to / click on the centre of a focusable element
//   wait <seconds>                                      let timers run
//   dialog cancel | dialog <path>                       what the next file / folder dialogs answer (default: cancelled)
//   targets                                             log every clickable element smaller than 24x24 px
//   navdump                                             log every focusable element with its rectangle
//   edges                                               log where each d-pad direction leads from every focusable element
//                                                       (the probe puts the focus on each one directly, then presses for real)
//   focus-id <nav id>                                   put the focus ring on an element directly (ring survey only; not a
//                                                       navigation test)
//   probe <css selector>                                describe the elements the selector matches (e.g. ".toast")
//   note <text>                                         a label in the log (no input)

struct ScriptHooks {
    std::vector<std::string> events;   // dialogs asked for, clipboard, raise ... since the last step
    std::string answer;                // what a dialog answers ("" = cancelled)
    std::string clip;                  // what the clipboard holds (the script's "setclip")
    std::vector<std::pair<std::function<void(const std::string&)>, std::string>> pending;
};

std::string jesc(const std::string& s) {
    std::string o;
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') o += '\\', o += char(c);
        else if (c == '\n') o += "\\n";
        else if (c == '\r' || c == '\t') o += ' ';
        else if (c < 0x20) o += '?';
        else o += char(c);
    }
    return o;
}

/// The visible text of an element: its RML without tags, whitespace folded, cut at `max` bytes.
std::string element_label(Rml::Element* e, size_t max = 70) {
    if (!e) return {};
    const std::string rml = e->GetInnerRML();
    std::string t;
    bool tag = false, sp = false;
    for (char c : rml) {
        if (c == '<') { tag = true; continue; }
        if (c == '>') { tag = false; sp = true; continue; }
        if (tag) continue;
        if (c == ' ' || c == '\n' || c == '\r' || c == '\t') { sp = true; continue; }
        if (sp && !t.empty()) t += ' ';
        sp = false;
        t += c;
    }
    for (const char* ent : {"&amp;", "&lt;", "&gt;", "&quot;", "&#39;", "&nbsp;"}) {
        const std::string r = std::string(ent) == "&amp;" ? "&" : std::string(ent) == "&lt;" ? "<" : std::string(ent) == "&gt;" ? ">" : std::string(ent) == "&quot;" ? "\"" : std::string(ent) == "&#39;" ? "'" : " ";
        for (size_t p; (p = t.find(ent)) != std::string::npos;) t.replace(p, std::strlen(ent), r);
    }
    if (t.size() > max) {
        size_t cut = max;
        while (cut > 0 && (static_cast<unsigned char>(t[cut]) & 0xC0) == 0x80) --cut;   // never cut a UTF-8 character in half
        t = t.substr(0, cut) + "...";
    }
    return t;
}

struct BoxF { float x0, y0, x1, y1; };

/// Where the element's border box is now, and the part of it that is not clipped by a scrolling / hidden-overflow ancestor
/// or by the window.
void element_boxes(Rml::Element* e, int W, int H, BoxF& full, BoxF& seen) {
    const Rml::Vector2f off = e->GetAbsoluteOffset(Rml::BoxArea::Border);
    const Rml::Vector2f sz = e->GetBox().GetSize(Rml::BoxArea::Border);
    full = {off.x, off.y, off.x + sz.x, off.y + sz.y};
    seen = {std::max(full.x0, 0.f), std::max(full.y0, 0.f), std::min(full.x1, float(W)), std::min(full.y1, float(H))};
    for (Rml::Element* p = e->GetParentNode(); p; p = p->GetParentNode()) {
        const auto& cv = p->GetComputedValues();
        const bool cx = cv.overflow_x() != Rml::Style::Overflow::Visible, cy = cv.overflow_y() != Rml::Style::Overflow::Visible;
        if (!cx && !cy) continue;
        const Rml::Vector2f po = p->GetAbsoluteOffset(Rml::BoxArea::Padding);
        const Rml::Vector2f ps = p->GetBox().GetSize(Rml::BoxArea::Padding);
        if (cx) seen.x0 = std::max(seen.x0, po.x), seen.x1 = std::min(seen.x1, po.x + ps.x);
        if (cy) seen.y0 = std::max(seen.y0, po.y), seen.y1 = std::min(seen.y1, po.y + ps.y);
    }
}

float area(const BoxF& b) { return std::max(0.f, b.x1 - b.x0) * std::max(0.f, b.y1 - b.y0); }

Rml::Context* g_probe_ctx = nullptr;   // the scripted run's context, for the "is something drawn over it" test

/// Five points of the element (centre and four corners 3 px in): how many hit the element itself (or a child of it) and
/// not something drawn over it, like the footer bar. Points outside the visible part count as not hit.
int unobscured_points(Rml::Element* e, const BoxF& seen, std::string& by) {
    if (!g_probe_ctx || area(seen) <= 0) return 0;
    const float in = 3.f;
    const float xs[5] = {(seen.x0 + seen.x1) * 0.5f, seen.x0 + in, seen.x1 - in, seen.x0 + in, seen.x1 - in};
    const float ys[5] = {(seen.y0 + seen.y1) * 0.5f, seen.y0 + in, seen.y0 + in, seen.y1 - in, seen.y1 - in};
    int ok = 0;
    for (int i = 0; i < 5; ++i) {
        Rml::Element* h = g_probe_ctx->GetElementAtPoint(Rml::Vector2f(xs[i], ys[i]));
        bool mine = false;
        for (Rml::Element* c = h; c; c = c->GetParentNode())
            if (c == e) { mine = true; break; }
        if (mine) ++ok;
        else if (h && by.empty()) {
            Rml::Element* named = h;   // name the blocker by its nearest element with an id or a class
            while (named && named->GetId().empty() && named->GetClassNames().empty()) named = named->GetParentNode();
            by = named ? (named->GetTagName() + (named->GetId().empty() ? "" : "#" + named->GetId()) + (named->GetClassNames().empty() ? "" : "." + named->GetClassNames())) : h->GetTagName();
        }
    }
    return ok;
}

std::string describe_element(Rml::Element* e, int W, int H) {
    if (!e) return "null";
    BoxF full, seen;
    element_boxes(e, W, H, full, seen);
    const float fa = area(full), sa = area(seen);
    // inside = no side cut by more than 1 px (a scroll that stops a fraction of a pixel short is not a hidden button)
    const bool inside = fa > 0 && seen.x0 <= full.x0 + 1.f && seen.y0 <= full.y0 + 1.f && seen.x1 >= full.x1 - 1.f && seen.y1 >= full.y1 - 1.f;
    std::string by;
    const int hits = unobscured_points(e, seen, by);
    char rect[160];
    std::snprintf(rect, sizeof rect, "[%.0f,%.0f,%.0f,%.0f]", full.x0, full.y0, full.x1 - full.x0, full.y1 - full.y0);
    char frac[32];
    std::snprintf(frac, sizeof frac, "%.3f", fa > 0 ? sa / fa : 0.f);
    std::string o = "{\"tag\":\"" + jesc(e->GetTagName()) + "\",\"id\":\"" + jesc(e->GetId()) + "\",\"class\":\"" + jesc(e->GetClassNames()) +
                    "\",\"act\":\"" + jesc(e->GetAttribute<Rml::String>("data-act", "")) + "\",\"label\":\"" + jesc(element_label(e)) + "\",\"rect\":" + rect +
                    ",\"visible_frac\":" + frac + ",\"hit_points\":" + std::to_string(hits) + ",\"covered_by\":\"" + jesc(hits < 5 ? by : std::string()) +
                    "\",\"fully_visible\":" + (inside && hits == 5 && e->IsVisible(true) ? "true" : "false") + "}";
    return o;
}

/// Every piece of visible text with its box, colour, size and the opacity it is drawn with (for tools/contrast_check.py: the contrast of the
/// text against the brightest background it can get). `px` is in layout pixels (dp x scale).
std::string utf8_cut(const std::string& s, size_t n) {   // at most n bytes, never inside a character
    if (s.size() <= n) return s;
    size_t k = n;
    while (k > 0 && (static_cast<unsigned char>(s[k]) & 0xC0) == 0x80) --k;
    return s.substr(0, k);
}

std::string text_dump(Rml::Context* ctx, Rml::Element* root, int W, int H) {
    std::string out;
    int n = 0;
    std::function<void(Rml::Element*)> walk = [&](Rml::Element* e) {
        bool own = false;
        std::string text;
        Rml::ElementText* first_text = nullptr;
        for (int i = 0; i < e->GetNumChildren(true); ++i)
            if (auto* t = dynamic_cast<Rml::ElementText*>(e->GetChild(i))) {
                own = true;
                text += t->GetText();
                if (!first_text) first_text = t;
            }
        if (own && e->IsVisible(true)) {
            size_t b = text.find_first_not_of(" \t\r\n");
            if (b != std::string::npos) {
                BoxF full, seen;
                element_boxes(first_text ? static_cast<Rml::Element*>(first_text) : e, W, H, full, seen);   // the text's own box (its lines), not the block it sits in
                if (area(full) < 4.f) element_boxes(e, W, H, full, seen);
                {   // the content box: the element's own border and padding (a button's outline) are not the ground its letters are read on
                    const Rml::Vector2f co = e->GetAbsoluteOffset(Rml::BoxArea::Content), cs = e->GetBox().GetSize(Rml::BoxArea::Content);
                    BoxF c{std::max(co.x, seen.x0), std::max(co.y, seen.y0), std::min(co.x + cs.x, seen.x1), std::min(co.y + cs.y, seen.y1)};
                    if (area(c) >= 4.f) seen = c;
                    // an icon (a badge, an orb) in front of the words is not their ground: the words are measured to the right of the last such child
                    for (int i = 0; i < e->GetNumChildren(); ++i) {
                        Rml::Element* ch = e->GetChild(i);
                        if (dynamic_cast<Rml::ElementText*>(ch)) continue;
                        const Rml::Vector2f o = ch->GetAbsoluteOffset(Rml::BoxArea::Border), z = ch->GetBox().GetSize(Rml::BoxArea::Border);
                        if (z.x > 0 && o.x + z.x > seen.x0 && o.x + z.x < seen.x1 - 4.f && o.x < seen.x0 + (seen.x1 - seen.x0) * 0.5f) seen.x0 = o.x + z.x;
                    }
                }
                std::string by_;
                if (area(full) > 0 && area(seen) >= 0.9f * area(full) && unobscured_points(e, seen, by_) >= 3) {
                    const auto& cv = e->GetComputedValues();
                    const auto c = cv.color();
                    float op = 1.f;
                    for (Rml::Element* p = e; p; p = p->GetParentNode()) op *= p->GetComputedValues().opacity();
                    char buf[320];
                    std::snprintf(buf, sizeof buf, "{\"rect\":[%.0f,%.0f,%.0f,%.0f],\"color\":[%d,%d,%d,%d],\"px\":%.1f,\"bold\":%s,\"opacity\":%.2f,", seen.x0, seen.y0, seen.x1 - seen.x0, seen.y1 - seen.y0,
                                  int(c.red), int(c.green), int(c.blue), int(c.alpha), cv.font_size(), cv.font_weight() == Rml::Style::FontWeight::Bold ? "true" : "false", op);
                    std::string cls;
                    for (Rml::Element* p = e; p && cls.size() < 80; p = p->GetParentNode())
                        if (!p->GetClassNames().empty() || !p->GetId().empty()) cls += p->GetTagName() + (p->GetId().empty() ? "" : "#" + p->GetId()) + (p->GetClassNames().empty() ? "" : "." + p->GetClassNames()) + " < ";
                    out += std::string(n++ ? "," : "") + buf + "\"text\":\"" + jesc(utf8_cut(text.substr(b), 40)) + "\",\"cls\":\"" + jesc(cls) + "\"}";
                }
            }
        }
        for (int i = 0; i < e->GetNumChildren(); ++i) walk(e->GetChild(i));
    };
    (void)ctx;
    walk(root);
    return "[" + out + "]";
}

const char* screen_name(Screen s) {
    switch (s) {
        case Screen::Setup: return "setup";
        case Screen::Library: return "library";
        case Screen::Explore: return "explore";
        case Screen::Collections: return "collections";
        case Screen::Restore: return "restore";
    }
    return "?";
}

struct VirtualPad {
    SDL_JoystickID id = 0;
    SDL_Joystick* joy = nullptr;
    std::string kind;
};

bool attach_virtual_pad(const std::string& kind, VirtualPad& out) {
    SDL_VirtualJoystickDesc d;
    SDL_INIT_INTERFACE(&d);
    d.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    d.naxes = SDL_GAMEPAD_AXIS_COUNT;
    d.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    d.button_mask = (1u << SDL_GAMEPAD_BUTTON_COUNT) - 1;   // joystick button i is gamepad button i
    d.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1;
    // the vendor / product pair is what SDL reads the controller family (and so the button icons) from
    if (kind == "ps5") d.vendor_id = 0x054C, d.product_id = 0x0CE6;
    else if (kind == "ps4") d.vendor_id = 0x054C, d.product_id = 0x09CC;
    else if (kind == "ps3") d.vendor_id = 0x054C, d.product_id = 0x0268;
    else if (kind == "generic") d.vendor_id = 0x1234, d.product_id = 0x5678;
    else d.vendor_id = 0x045E, d.product_id = 0x02EA;   // Xbox One S
    static std::vector<std::string> names;                // SDL keeps the pointer
    names.push_back("desmm scripted pad (" + kind + ")");
    d.name = names.back().c_str();
    const SDL_JoystickID id = SDL_AttachVirtualJoystick(&d);
    if (!id) return false;
    out.id = id;
    out.joy = SDL_OpenJoystick(id);
    out.kind = kind;
    return out.joy != nullptr;
}

struct ScriptEnv {
    App& app;
    Rml::Context* ctx;
    SDL_Window* window;        // the hidden window the events name (never shown)
    SDL_Renderer* renderer;
    int W, H;
    std::function<void()> settle;
    std::function<SDL_Surface*()> grab;   // draws the frame off screen and returns a new surface (caller frees)
    ScriptHooks& hooks;
    std::function<std::string()> last_url;
    std::function<void(double)> fog_advance;   // moves the fog by so many seconds (the contrast check samples several positions)
};

int run_input_script(ScriptEnv& env, const std::string& script_file, const fs::path& shots, const std::string& prefix, const std::string& first_pad) {
    std::ifstream in(path_from_utf8(script_file), std::ios::binary);
    if (!in) {
        std::fprintf(stderr, "cannot read the input script %s\n", script_file.c_str());
        return 6;
    }
    std::vector<std::string> lines;
    for (std::string l; std::getline(in, l);) {
        if (!l.empty() && l.back() == '\r') l.pop_back();
        if (lines.empty() && l.size() >= 3 && static_cast<unsigned char>(l[0]) == 0xEF) l = l.substr(3);   // UTF-8 BOM
        lines.push_back(l);
    }
    std::error_code ec;
    fs::create_directories(shots, ec);
    std::ofstream log(shots / (prefix + ".jsonl"), std::ios::binary | std::ios::trunc);
    if (!log) {
        std::fprintf(stderr, "cannot write the step log in %s\n", path_to_utf8(shots).c_str());
        return 6;
    }

    App& app = env.app;
    g_probe_ctx = env.ctx;
    const SDL_WindowID wid = SDL_GetWindowID(env.window);
    std::vector<SDL_Gamepad*> pads;
    std::vector<VirtualPad> vpads;
    VirtualPad* cur_pad = nullptr;
    auto ours = [&vpads](SDL_JoystickID id) {
        for (const auto& v : vpads)
            if (v.id == id) return true;
        return false;
    };
    // controller events reach the app through SDL's own queue, like a real pad's
    auto pump = [&] {
        SDL_UpdateJoysticks();
        SDL_PumpEvents();
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type >= SDL_EVENT_GAMEPAD_AXIS_MOTION && ev.type <= SDL_EVENT_GAMEPAD_STEAM_HANDLE_UPDATED) route_input(app, env.ctx, env.window, env.renderer, pads, ev, ours);
        }
        env.settle();
    };
    auto connect = [&](const std::string& kind) {
        VirtualPad v;
        if (!attach_virtual_pad(kind, v)) {
            std::fprintf(stderr, "cannot attach a virtual pad: %s\n", SDL_GetError());
            return false;
        }
        vpads.push_back(v);
        cur_pad = &vpads.back();
        pump();
        return true;
    };
    vpads.reserve(16);
    if (!connect(first_pad.empty() ? "xbox" : first_pad)) return 6;

    auto send = [&](SDL_Event ev) {
        if (!route_input(app, env.ctx, env.window, env.renderer, pads, ev, ours)) RmlSDL::InputEventHandler(env.ctx, env.window, ev);
        env.settle();
    };
    auto key = [&](SDL_Keycode k, SDL_Keymod mod) {
        SDL_SetModState(mod);   // RmlUi reads the modifiers from SDL's keyboard state, as with a real key press
        for (bool down : {true, false}) {
            SDL_Event ev{};
            ev.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
            ev.key.windowID = wid;
            ev.key.key = k;
            ev.key.scancode = SDL_GetScancodeFromKey(k, nullptr);
            ev.key.mod = mod;
            ev.key.down = down;
            send(ev);
        }
        SDL_SetModState(SDL_KMOD_NONE);
    };
    float mx = -1, my = -1;
    auto mouse_move = [&](float x, float y) {
        SDL_Event ev{};
        ev.type = SDL_EVENT_MOUSE_MOTION;
        ev.motion.windowID = wid;
        ev.motion.x = x;
        ev.motion.y = y;
        ev.motion.xrel = mx < 0 ? 0 : x - mx;
        ev.motion.yrel = my < 0 ? 0 : y - my;
        mx = x;
        my = y;
        send(ev);
    };
    auto mouse_click = [&](float x, float y) {
        mouse_move(x, y);
        for (bool down : {true, false}) {
            SDL_Event ev{};
            ev.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
            ev.button.windowID = wid;
            ev.button.button = SDL_BUTTON_LEFT;
            ev.button.down = down;
            ev.button.clicks = 1;
            ev.button.x = x;
            ev.button.y = y;
            send(ev);
        }
    };
    auto pad_button = [&](SDL_GamepadButton b) {
        if (!cur_pad) return;
        SDL_SetJoystickVirtualButton(cur_pad->joy, int(b), true);
        pump();
        SDL_SetJoystickVirtualButton(cur_pad->joy, int(b), false);
        pump();
    };
    auto pad_axis = [&](SDL_GamepadAxis ax, Sint16 v) {
        if (!cur_pad) return;
        SDL_SetJoystickVirtualAxis(cur_pad->joy, int(ax), v);
        pump();
        SDL_SetJoystickVirtualAxis(cur_pad->joy, int(ax), 0);
        pump();
    };
    auto center_of = [&](const std::string& id, float& x, float& y) {
        Rml::Element* e = app.nav_element(id);
        if (!e) return false;
        BoxF full, seen;
        element_boxes(e, env.W, env.H, full, seen);
        if (area(seen) <= 0) return false;
        x = (seen.x0 + seen.x1) * 0.5f;
        y = (seen.y0 + seen.y1) * 0.5f;
        return true;
    };

    int step = 0;
    auto record = [&](const std::string& cmd, int line, const std::string& extra) {
        // a dialog the step asked for is answered now, the way the real one calls back later
        auto pending = std::move(env.hooks.pending);
        env.hooks.pending.clear();
        for (auto& [cb, answer] : pending) {
            cb(answer);
            env.settle();
        }
        env.settle();
        env.ctx->Update();
        std::string slug;
        for (char c : cmd) slug += (std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '+') ? c : '_';
        if (slug.size() > 40) slug.resize(40);
        char num[16];
        std::snprintf(num, sizeof num, "%02d", step);
        const std::string png = prefix + "_" + num + "_" + slug + ".png";
        bool saved = false;
        if (SDL_Surface* s = env.grab()) {
            saved = save_surface(s, path_to_utf8(shots / png));
            SDL_DestroySurface(s);
        }
        const AppState& st = app.state();
        const std::string& nf = app.nav().focused();
        Rml::Element* fe = nf.empty() ? nullptr : app.nav_element(nf);
        const bool ring = !app.kb_focus().empty() && fe && fe->IsClassSet("kb");
        Rml::Element* rf = env.ctx->GetFocusElement();
        Rml::Element* hv = env.ctx->GetHoverElement();
        const DeviceTracker& t = app.router_tracker();
        std::string ev;
        for (const auto& s : env.hooks.events) ev += std::string(ev.empty() ? "" : ",") + "\"" + jesc(s) + "\"";
        env.hooks.events.clear();
        std::string mods;
        for (size_t i = 0; i < st.lib.mods.size(); ++i)
            mods += std::string(i ? "," : "") + "{\"name\":\"" + jesc(st.lib.mods[i].name) + "\",\"on\":" + (st.lib.mods[i].on ? "true" : "false") + "}";
        std::string o = "{\"step\":" + std::to_string(step) + ",\"line\":" + std::to_string(line) + ",\"cmd\":\"" + jesc(cmd) + "\",\"shot\":\"" + (saved ? jesc(png) : "") +
                        "\",\"size\":[" + std::to_string(env.W) + "," + std::to_string(env.H) + "],\"screen\":\"" + screen_name(st.screen) +
                        "\",\"modal\":" + std::to_string(int(st.modal.kind)) + ",\"prompt\":\"" + jesc(st.prompt) + "\",\"device\":\"" +
                        (t.device() == Device::Controller ? "controller" : "kbm") + "\",\"pad_family\":" + std::to_string(int(t.family())) + ",\"focus\":\"" + jesc(nf) +
                        "\",\"ring\":" + (ring ? "true" : "false") + ",\"focus_el\":" + (fe ? describe_element(fe, env.W, env.H) : "null") +
                        ",\"rml_focus\":" + (rf && rf != app.document() ? describe_element(rf, env.W, env.H) : "null") + ",\"hover\":" +
                        (hv && hv != app.document() && mx >= 0 ? describe_element(hv, env.W, env.H) : "null") + ",\"toast\":\"" + jesc(st.toast) +
                        "\",\"url\":\"" + jesc(env.last_url ? env.last_url() : "") + "\",\"events\":[" + ev + "],\"mods\":[" + mods + "]" + extra + "}";
        log << o << "\n";
        log.flush();
        std::printf("step %02d %-24s focus=%s%s\n", step, cmd.c_str(), nf.empty() ? "(none)" : nf.c_str(), ring ? "" : " (no ring)");
        ++step;
    };

    record("start", 0, "");
    int line_no = 0;
    for (const std::string& raw : lines) {
        ++line_no;
        std::string l = raw;
        while (!l.empty() && (l.back() == ' ' || l.back() == '\t')) l.pop_back();
        size_t b = 0;
        while (b < l.size() && (l[b] == ' ' || l[b] == '\t')) ++b;
        l = l.substr(b);
        if (l.empty() || l[0] == '#') continue;   // a comment line ('#' elsewhere is text: CSS selectors use it)
        const auto sp = l.find(' ');
        const std::string verb = l.substr(0, sp);
        const std::string arg = sp == std::string::npos ? std::string() : l.substr(sp + 1);
        std::string extra;
        bool ok = true;
        if (verb == "pad") {
            static const std::map<std::string, SDL_GamepadButton> bt = {
                {"up", SDL_GAMEPAD_BUTTON_DPAD_UP}, {"down", SDL_GAMEPAD_BUTTON_DPAD_DOWN}, {"left", SDL_GAMEPAD_BUTTON_DPAD_LEFT}, {"right", SDL_GAMEPAD_BUTTON_DPAD_RIGHT},
                {"a", SDL_GAMEPAD_BUTTON_SOUTH}, {"b", SDL_GAMEPAD_BUTTON_EAST}, {"x", SDL_GAMEPAD_BUTTON_WEST}, {"y", SDL_GAMEPAD_BUTTON_NORTH},
                {"lb", SDL_GAMEPAD_BUTTON_LEFT_SHOULDER}, {"rb", SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER}, {"start", SDL_GAMEPAD_BUTTON_START}, {"back", SDL_GAMEPAD_BUTTON_BACK}, {"l3", SDL_GAMEPAD_BUTTON_LEFT_STICK}, {"r3", SDL_GAMEPAD_BUTTON_RIGHT_STICK}};
            auto it = bt.find(arg);
            if (it != bt.end()) pad_button(it->second);
            else if (arg == "lt") pad_axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 32767);
            else if (arg == "rt") pad_axis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 32767);
            else ok = false;
        } else if (verb == "hold") {   // hold start|back <ms>: the button kept down that long, then let go
            int ms = 0;
            const bool back = arg.rfind("back ", 0) == 0;
            const int button = int(back ? SDL_GAMEPAD_BUTTON_BACK : SDL_GAMEPAD_BUTTON_START);
            ok = cur_pad && std::sscanf(arg.c_str(), back ? "back %d" : "start %d", &ms) == 1 && ms > 0 && ms <= 5000;
            if (ok) {
                SDL_SetJoystickVirtualButton(cur_pad->joy, button, true);
                pump();
                for (int t = 0; t < ms; t += 16) app.update(0.016);
                SDL_SetJoystickVirtualButton(cur_pad->joy, button, false);
                pump();
            }
        } else if (verb == "stick") {
            if (arg == "up") pad_axis(SDL_GAMEPAD_AXIS_LEFTY, -32767);
            else if (arg == "down") pad_axis(SDL_GAMEPAD_AXIS_LEFTY, 32767);
            else if (arg == "left") pad_axis(SDL_GAMEPAD_AXIS_LEFTX, -32767);
            else if (arg == "right") pad_axis(SDL_GAMEPAD_AXIS_LEFTX, 32767);
            else ok = false;
        } else if (verb == "scroll") {   // scroll <push -100..100> <frames of 1/60 s>: the right stick held, then let go
            float push = 0;
            int frames = 0;
            ok = cur_pad && std::sscanf(arg.c_str(), "%f %d", &push, &frames) == 2 && frames > 0 && frames <= 600;
            if (ok) {
                SDL_SetJoystickVirtualAxis(cur_pad->joy, int(SDL_GAMEPAD_AXIS_RIGHTY), Sint16(std::clamp(push, -100.f, 100.f) * 327.67f));
                pump();
                for (int i = 0; i < frames; ++i) app.update(1.0 / 60.0);
                SDL_SetJoystickVirtualAxis(cur_pad->joy, int(SDL_GAMEPAD_AXIS_RIGHTY), 0);
                pump();
            }
        } else if (verb == "connect") {
            ok = connect(arg);
        } else if (verb == "key") {
            static const std::map<std::string, SDL_Keycode> kc = {
                {"Up", SDLK_UP}, {"Down", SDLK_DOWN}, {"Left", SDLK_LEFT}, {"Right", SDLK_RIGHT}, {"Enter", SDLK_RETURN}, {"Esc", SDLK_ESCAPE},
                {"Space", SDLK_SPACE}, {"Backspace", SDLK_BACKSPACE}, {"Tab", SDLK_TAB}, {"PageUp", SDLK_PAGEUP}, {"PageDown", SDLK_PAGEDOWN},
                {"Home", SDLK_HOME}, {"End", SDLK_END}, {"R", SDLK_R}, {"F", SDLK_F}, {"O", SDLK_O}, {"V", SDLK_V}, {"U", SDLK_U}, {"F5", SDLK_F5}, {"Delete", SDLK_DELETE}};
            std::string k = arg;
            SDL_Keymod mod = SDL_KMOD_NONE;
            if (k.rfind("Shift+", 0) == 0) mod = SDL_KMOD_LSHIFT, k = k.substr(6);
            else if (k.rfind("Ctrl+", 0) == 0) mod = SDL_KMOD_LCTRL, k = k.substr(5);
            auto it = kc.find(k);
            if (it != kc.end()) key(it->second, mod);
            else ok = false;
        } else if (verb == "type") {
            SDL_Event ev{};
            ev.type = SDL_EVENT_TEXT_INPUT;
            ev.text.windowID = wid;
            ev.text.text = arg.c_str();
            send(ev);
        } else if (verb == "move" || verb == "click") {
            float x = 0, y = 0;
            ok = std::sscanf(arg.c_str(), "%f %f", &x, &y) == 2;
            if (ok) verb == "move" ? mouse_move(x, y) : mouse_click(x, y);
        } else if (verb == "move-id" || verb == "click-id") {
            float x = 0, y = 0;
            if (center_of(arg, x, y)) {
                verb == "move-id" ? mouse_move(x, y) : mouse_click(x, y);
                char buf[64];
                std::snprintf(buf, sizeof buf, ",\"at\":[%.0f,%.0f]", x, y);
                extra += buf;
            } else {
                extra += ",\"offscreen\":true";   // not on screen (or unknown): a mouse cannot reach it, nothing is clicked
            }
        } else if (verb == "wheel") {
            SDL_Event ev{};
            ev.type = SDL_EVENT_MOUSE_WHEEL;
            ev.wheel.windowID = wid;
            ev.wheel.y = -std::strtof(arg.c_str(), nullptr);
            ev.wheel.mouse_x = mx;
            ev.wheel.mouse_y = my;
            send(ev);
        } else if (verb == "textdump") {
            extra += ",\"texts\":" + text_dump(env.ctx, env.app.document(), env.W, env.H);
        } else if (verb == "keycaps") {   // every key cap: its box, the box of its letters and the gaps (the automatic centring check)
            std::string list;
            std::function<void(Rml::Element*)> walk = [&](Rml::Element* e) {
                if ((e->IsClassSet("kc") || e->IsClassSet("ksel") || e->IsClassSet("ksh") || e->IsClassSet("xb")) && e->IsVisible(true)) {
                    const Rml::Vector2f bo = e->GetAbsoluteOffset(Rml::BoxArea::Border), bz = e->GetBox().GetSize(Rml::BoxArea::Border);
                    for (int i = 0; i < e->GetNumChildren(true); ++i)
                        if (auto* t = dynamic_cast<Rml::ElementText*>(e->GetChild(i))) {
                            BoxF full{0, 0, 0, 0};
                            if (!t->GetLines().empty()) {   // the first line: where the letters really are
                                const auto& ln = t->GetLines().front();
                                const Rml::Vector2f to = t->GetAbsoluteOffset(Rml::BoxArea::Border);
                                const float lh = t->GetComputedValues().font_size() * 0.7f;   // cap height: what the eye centres
                                full = {to.x + ln.position.x, to.y + ln.position.y - lh, to.x + ln.position.x + ln.width, to.y + ln.position.y};
                            }
                            char buf[256];
                            std::snprintf(buf, sizeof buf, "%s{\"text\":\"%s\",\"box\":[%.1f,%.1f,%.1f,%.1f],\"letters\":[%.1f,%.1f,%.1f,%.1f]}", list.empty() ? "" : ",", jesc(t->GetText()).c_str(),
                                          bo.x, bo.y, bz.x, bz.y, full.x0, full.y0, full.x1 - full.x0, full.y1 - full.y0);
                            list += buf;
                            break;
                        }
                }
                for (int i = 0; i < e->GetNumChildren(); ++i) walk(e->GetChild(i));
            };
            if (env.app.document()) walk(env.app.document());
            extra += ",\"keycaps\":[" + list + "]";
        } else if (verb == "hidetext") {   // the same screen without any glyph: what the text is drawn on
            std::function<void(Rml::Element*)> hide = [&](Rml::Element* e) {
                e->SetProperty("color", "#00000000");
                for (int i = 0; i < e->GetNumChildren(); ++i) hide(e->GetChild(i));
            };
            if (env.app.document()) hide(env.app.document());
            env.ctx->Update();
            env.settle();
        } else if (verb == "fogadv") {
            if (env.fog_advance) env.fog_advance(std::atof(arg.c_str()));
            env.settle();
        } else if (verb == "setclip") {   // what the clipboard holds from now on (a code to paste)
            env.hooks.clip = arg;
        } else if (verb == "wait") {
            const double secs = std::atof(arg.c_str());
            for (double t = 0; t < secs; t += 1.0 / 30.0) app.update(1.0 / 30.0);
            env.settle();
        } else if (verb == "dialog") {
            env.hooks.answer = arg == "cancel" ? std::string() : arg;
            continue;   // no step of its own
        } else if (verb == "note") {
            extra += ",\"note\":\"" + jesc(arg) + "\"";
        } else if (verb == "focus-id") {   // test shortcut (the focus-ring survey): put the ring on an element without moving to it
            ok = app.test_focus_nav(arg);
            env.settle();
        } else if (verb == "probe") {   // describe the elements a CSS selector matches (e.g. the toast)
            Rml::ElementList found;
            if (app.document()) app.document()->QuerySelectorAll(found, arg);
            std::string list;
            size_t shown = 0;
            for (size_t i = 0; i < found.size(); ++i) {
                bool hidden = false;   // display:none (itself or an ancestor) keeps a stale box: it is not on screen, so it is not described
                for (Rml::Element* e = found[i]; e; e = e->GetParentNode())
                    if (e->GetComputedValues().display() == Rml::Style::Display::None) hidden = true;
                if (hidden) continue;
                list += std::string(shown++ ? "," : "") + describe_element(found[i], env.W, env.H);
            }
            extra += ",\"probe\":[" + list + "]";
        } else if (verb == "tagcheck") {   // every visible label: its box in pixels and how many text lines it takes (tools/tag_check.py)
            Rml::ElementList found;
            if (app.document()) app.document()->QuerySelectorAll(found, ".tag, .net, .rsrc, .vr, .nm, .switch, .feat, .src");
            std::string list;
            for (Rml::Element* e : found) {
                bool hidden = false;
                for (Rml::Element* p = e; p; p = p->GetParentNode())
                    if (p->GetComputedValues().display() == Rml::Style::Display::None) hidden = true;
                const float height = e->GetLineHeight();
                const Rml::Vector2f at = e->GetAbsoluteOffset(Rml::BoxArea::Border), size = e->GetBox().GetSize(Rml::BoxArea::Border);
                if (hidden || size.x <= 0 || size.y <= 0) continue;
                const float content = e->GetBox().GetSize(Rml::BoxArea::Content).y;
                const int rows = height > 0 ? std::max(1, int(content / height + 0.5f)) : 1;
                int group = 0;   // labels only clash with labels of the same panel or dialog
                for (Rml::Element* p = e; p; p = p->GetParentNode())
                    if (p->IsClassSet("row") || p->IsClassSet("card") || p->IsClassSet("crow") || p->GetId() == "side" || p->IsClassSet("side")) {
                        group = int(reinterpret_cast<uintptr_t>(p) % 1000003);
                        break;
                    }
                char rec[256];
                std::snprintf(rec, sizeof rec, "%s{\"cls\":\"%s\",\"x\":%.1f,\"y\":%.1f,\"w\":%.1f,\"h\":%.1f,\"lines\":%d,\"group\":%d,", list.empty() ? "" : ",",
                              jesc(e->GetClassNames()).c_str(), at.x, at.y, size.x, size.y, rows, group);
                list += rec + std::string("\"text\":\"") + jesc(e->GetInnerRML().substr(0, 80)) + "\"}";
            }
            extra += ",\"tags\":[" + list + "]";
        } else if (verb == "textcheck") {   // names and other text that are in the document and never drawn (tools/names_check.py)
            const TextCheck r = check_drawn_text(app.document());
            std::string list;
            for (const std::string& m : r.problems) list += std::string(list.empty() ? "" : ",") + "\"" + jesc(m) + "\"";
            extra += ",\"names\":" + std::to_string(r.names) + ",\"undrawn\":[" + list + "]";
        } else if (verb == "edges") {
            // where each direction leads from every focusable element: the focus is put on the element (test shortcut), then a
            // real d-pad press of the virtual pad moves it; the focus the screen had is put back at the end
            const std::string before = app.nav().focused();
            app.test_hold_panel = true;
            std::vector<std::string> ids;
            for (const auto& [id, e] : app.nav_elements()) ids.push_back(id);
            std::string list;
            int n = 0;
            static const std::pair<const char*, SDL_GamepadButton> dirs[] = {
                {"up", SDL_GAMEPAD_BUTTON_DPAD_UP}, {"down", SDL_GAMEPAD_BUTTON_DPAD_DOWN}, {"left", SDL_GAMEPAD_BUTTON_DPAD_LEFT}, {"right", SDL_GAMEPAD_BUTTON_DPAD_RIGHT}};
            for (const std::string& id : ids) {
                std::string row = "{\"from\":\"" + jesc(id) + "\"";
                bool any = false;
                for (const auto& [dn, btn] : dirs) {
                    if (!app.test_focus_nav(id)) break;
                    env.settle();
                    any = true;
                    pad_button(btn);
                    row += std::string(",\"") + dn + "\":\"" + jesc(app.nav().focused()) + "\"";
                }
                if (!any) continue;
                list += std::string(n++ ? "," : "") + row + "}";
            }
            if (!before.empty()) app.test_focus_nav(before);
            app.test_hold_panel = false;
            env.settle();
            env.hooks.events.clear();   // the probe's own presses ask for nothing
            extra += ",\"edges\":[" + list + "]";
        } else if (verb == "targets" || verb == "navdump") {
            std::string list;
            int n = 0;
            if (verb == "navdump") {
                for (const auto& [id, e] : app.nav_elements()) {
                    list += std::string(n++ ? "," : "") + "{\"nav\":\"" + jesc(id) + "\",\"el\":" + describe_element(e, env.W, env.H) + "}";
                }
            } else {
                std::vector<Rml::Element*> stack{app.document()};
                while (!stack.empty()) {
                    Rml::Element* e = stack.back();
                    stack.pop_back();
                    if (!e || !e->IsVisible(true)) continue;
                    for (int i = e->GetNumChildren() - 1; i >= 0; --i) stack.push_back(e->GetChild(i));
                    const bool clickable = e->HasAttribute("data-act") || e->GetTagName() == "input" || e->GetTagName() == "textarea" || e->GetTagName() == "select";
                    if (!clickable) continue;
                    BoxF full, seen;
                    element_boxes(e, env.W, env.H, full, seen);
                    if (area(seen) <= 0) continue;
                    const float w = full.x1 - full.x0, h = full.y1 - full.y0;
                    if (w >= 23.99f && h >= 23.99f) continue;   // 24 px at a fractional position can come out as 23.9999
                    list += std::string(n++ ? "," : "") + describe_element(e, env.W, env.H);
                }
            }
            extra += ",\"" + verb + "\":[" + list + "]";
        } else {
            ok = false;
        }
        if (!ok) {
            std::fprintf(stderr, "input script line %d not understood: %s\n", line_no, raw.c_str());
            extra += ",\"error\":\"not understood\"";
        }
        record(l, line_no, extra);
    }
    for (SDL_Gamepad* g : pads) SDL_CloseGamepad(g);
    for (auto& v : vpads) {
        if (v.joy) SDL_CloseJoystick(v.joy);
        SDL_DetachVirtualJoystick(v.id);
    }
    std::printf("input script: %d steps, log %s\n", step, path_to_utf8(shots / (prefix + ".jsonl")).c_str());
    return 0;
}

// =============================================================================================================================
// Bench mode (test tooling): the idle cost of the window
// =============================================================================================================================
//
//   desmm-ui.exe --snapshot <dir>\bench.png --bench <seconds> [--size WxH] [--fog on|off] [--screen library|explore]
//                [--renderer software] [--kit fallback]
//
// The screen is set up from fixture data exactly as for a snapshot, then the real loop runs for <seconds>: the same sleep
// (loop_wait_ms), the same update and the same FramePainter, presented to a hidden window that is never shown. Nothing
// is written except the kit pictures next to the given PNG path (no PNG is saved). Prints one JSON line.

double process_cpu_seconds() {
#ifdef _WIN32
    FILETIME c, e, k, u;
    if (!GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u)) return 0;
    auto sec = [](const FILETIME& f) { return double((uint64_t(f.dwHighDateTime) << 32) | f.dwLowDateTime) / 1e7; };
    return sec(k) + sec(u);
#else
    return 0;
#endif
}

int run_bench(App& app, FramePainter& painter, SDL_Renderer* renderer, int W, int H, double seconds, const std::string& screen, const std::string& renderer_name) {
    app.set_live_motion(true);
    if (is_software(renderer)) app.set_fog_interval_ms(200);   // as the window
    SDL_SetRenderVSync(renderer, 1);   // as the window
    const double cpu0 = process_cpu_seconds();
    const double t0 = now_seconds();
    double last = t0, paint_s = 0, paint_max = 0;
    long frames = 0, wakes = 0, events = 0;
    bool repaint = true, ui_dirty = true;
    const long renders0 = painter.ui_renders;
    for (;;) {
        const double now0 = now_seconds();
        const double left = t0 + seconds - now0;
        if (left <= 0) break;
        int wait = loop_wait_ms(app, *painter.hero, now0);
        const int cap = int(left * 1000.0) + 1;
        wait = wait < 0 ? cap : std::min(wait, cap);
        SDL_Event ev;
        bool got = SDL_WaitEventTimeout(&ev, wait);
        ++wakes;
        while (got) {   // the hidden window gets almost nothing; whatever comes repaints, as in the real loop
            ++events;
            repaint = true;
            ui_dirty = true;
            got = SDL_PollEvent(&ev);
        }
        const double now = now_seconds();
        const double dt = std::min(0.25, now - last);
        last = now;
        const bool ui_changed = app.update(dt);
        repaint = ui_changed || repaint;
        ui_dirty = ui_dirty || ui_changed;
        repaint = painter.hero->update(now) || repaint;
        if (app.fog_running()) {   // the fog moves under the interface: a repaint, not a new interface picture
            painter.backdrop->advance(dt, true);
            repaint = true;
        }
        if (repaint) {
            const double p0 = now_seconds();
            painter.paint(W, H, 1.f, ui_dirty);
            SDL_RenderPresent(renderer);
            const double p = now_seconds() - p0;
            paint_s += p;
            paint_max = std::max(paint_max, p);
            ++frames;
            repaint = false;
        }
    }
    const double wall = now_seconds() - t0;
    const double cpu = process_cpu_seconds() - cpu0;
    size_t ws = 0, peak = 0;
    process_memory(&ws, &peak);
    int cpus = SDL_GetNumLogicalCPUCores();
    unsigned long long mask = 0;
#ifdef _WIN32
    DWORD_PTR pm = 0, sm = 0;
    if (GetProcessAffinityMask(GetCurrentProcess(), &pm, &sm)) mask = pm;
#endif
    int allowed = 0;   // the CPUs this process may use (4 when started with affinity 0xF: the weak-PC case)
    for (unsigned long long m = mask; m; m &= m - 1) ++allowed;
    const double core_pct = wall > 0 ? cpu / wall * 100.0 : 0;
    std::printf("{\"screen\":\"%s\",\"size\":\"%dx%d\",\"renderer\":\"%s\",\"fog_running\":%s,\"windows_animations\":%s,\"wall_s\":%.3f,\"cpu_s\":%.4f,"
                "\"cpu_pct_one_core\":%.3f,\"cpu_pct_machine\":%.3f,\"cpu_pct_allowed_cpus\":%.3f,\"logical_cpus\":%d,\"affinity_mask\":\"0x%llx\",\"frames\":%ld,\"fps\":%.2f,"
                "\"ui_renders\":%ld,\"wakeups\":%ld,\"events\":%ld,\"paint_ms_avg\":%.3f,\"paint_ms_max\":%.3f,\"working_set_mb\":%.1f,\"peak_working_set_mb\":%.1f}\n",
                screen.c_str(), W, H, renderer_name.c_str(), app.fog_running() ? "true" : "false", system_animations_enabled() ? "true" : "false", wall, cpu,
                core_pct, cpus > 0 ? core_pct / cpus : 0.0, allowed > 0 ? core_pct / allowed : 0.0, cpus, mask, frames, wall > 0 ? frames / wall : 0.0, painter.ui_renders - renders0, wakes, events,
                frames ? paint_s / frames * 1000.0 : 0.0, paint_max * 1000.0, double(ws) / 1048576.0, double(peak) / 1048576.0);
    std::fflush(stdout);
    return 0;
}

// --screen nexus-window-signin|waiting|downloading|next: the Nexus window's own parts, drawn with made-up data (the page area is
// a placeholder; no window, no browser).
int snapshot_nexus_window(const Args& a, const fs::path& assets, const std::string& screen, const std::string& out, int W, int H, float scale) {
    Localizer loc;
    loc.set_fallback("en");
    loc.load_dir(assets / "lang");
    loc.set_language(a.get("--lang", "pt-BR") == "en" ? "en" : "pt-BR");
    const bool pt = loc.language() == "pt-BR";
    const std::string state = screen.substr(std::string("nexus-window-").size());
    QueueState s;
    s.active = true;
    s.items.resize(2);
    s.items[0].mod_id = 8;
    s.items[0].mod_name = pt ? "Mod necessário B" : "Required mod B";
    s.items[1].mod_id = 179;
    s.items[1].mod_name = pt ? "Nome do mod" : "Mod name";
    s.items[1].is_main = true;
    for (QueueItem& i : s.items) i.state = QueueItemState::NeedsManualDownload;
    if (state == "next") s.items[0].state = QueueItemState::Done;
    s.total = 2;
    s.done = state == "next" ? 1 : 0;
    s.step = s.done + 1;
    NexusFlowDeps d;
    d.loc = &loc;
    d.pad = [&a](bool& options) { return options = a.get("--pad") == "ps5", a.get("--pad") == "xbox" ? "xbox" : a.has("--pad") ? "ps" : ""; };
    NexusFlow flow(std::move(d));
    flow.set_signing_in(state == "signin");
    if (state == "asking") flow.set_download(12u * 1048576u, 19 * 1048576), flow.set_asking(true);
    if (state == "asking-install") flow.set_asking(true, true);
    if (state == "downloading") flow.set_download(12u * 1048576u, 19 * 1048576);
    const std::string note = pt ? "(página do Nexus)\nAparece aqui como o Nexus envia. O Mod Manager não muda nem clica em nada."
                                : "(the Nexus page)\nShown here as Nexus sends it. The Mod Manager changes and clicks nothing.";
    const ChromeImage img = render_nexus_chrome(flow.view(s), state == "signin" ? "https://users.nexusmods.com" : "https://www.nexusmods.com", W, H, scale,
                                                assets / "fonts", note, state == "card");
    SDL_Surface* surf = img.rgba.empty() ? nullptr : SDL_CreateSurfaceFrom(img.width, img.height, SDL_PIXELFORMAT_RGBA32, const_cast<uint8_t*>(img.rgba.data()), img.width * 4);
    const bool saved = surf && save_surface(surf, out);
    if (surf) SDL_DestroySurface(surf);
    std::printf("{\"screen\": \"%s\", \"fits\": %s}\n", screen.c_str(), img.fits ? "true" : "false");
    return saved ? 0 : 3;
}

int run_snapshot(const Args& a, const fs::path& assets) {
    // "his-<screen>": the same screen on a library like the owner's (long names, conflicts, merged textures, many restore points)
    const bool his = a.get("--screen", "library").rfind("his-", 0) == 0;
    const std::string screen = his ? a.get("--screen").substr(4) : a.get("--screen", "library");
    const std::string out = a.get("--snapshot");
    int W = kDefaultW, H = kDefaultH;
    if (a.has("--size")) std::sscanf(a.get("--size").c_str(), "%dx%d", &W, &H);
    // --scale N: the Windows display scale (1, 1.25, 1.5 ...): the interface is laid out in W/N x H/N density-independent pixels, as in the real window
    const float snap_scale = std::max(0.5f, std::min(4.f, float(std::atof(a.get("--scale", "1").c_str()))));
    if (screen.rfind("nexus-window-", 0) == 0) return snapshot_nexus_window(a, assets, screen, out, W, H, snap_scale);

    // Rendering: a hidden window with the same SDL renderer the real window uses (Direct3D 11 on a normal PC), drawn to an
    // off-screen texture and read back; nothing is ever shown on screen. DESMM_SNAPSHOT_RENDERER=software (or a machine with
    // no usable GPU) draws on a plain surface with SDL's software renderer instead.
    SDL_Window* hidden = nullptr;
    SDL_Renderer* renderer = nullptr;
    SDL_Surface* surf = nullptr;      // the software target, or the pixels read back from the GPU target
    SDL_Texture* target = nullptr;
    if (env_get("DESMM_SNAPSHOT_RENDERER") != "software" && SDL_Init(SDL_INIT_VIDEO)) {
        hidden = SDL_CreateWindow("snapshot", W, H, SDL_WINDOW_HIDDEN);
        if (hidden) renderer = SDL_CreateRenderer(hidden, a.get("--renderer") == "software" ? "software" : nullptr);
        if (renderer) target = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, W, H);
        if (!target && renderer) {
            SDL_DestroyRenderer(renderer);
            renderer = nullptr;
        }
    }
    if (!renderer) {
        surf = SDL_CreateSurface(W, H, SDL_PIXELFORMAT_RGBA32);
        renderer = surf ? SDL_CreateSoftwareRenderer(surf) : nullptr;
        if (!renderer) {
            std::fprintf(stderr, "cannot create a renderer: %s\n", SDL_GetError());
            return 3;
        }
    }
    const std::string renderer_name = SDL_GetRendererName(renderer) ? SDL_GetRendererName(renderer) : "?";
    if (target) SDL_SetRenderTarget(renderer, target);
    int rc = 0;
    // the made-up pictures of the snapshot's Nexus mods go next to the PNG, never anywhere else
    const fs::path thumb_dir = path_from_utf8(out).parent_path() / "snapshot-thumbs";
    {
        HeadlessSystem sys;
        SdlRenderInterface render(renderer);
        render.set_thumb_dir(thumb_dir);
        // the interface kit: --kit-game <USRDIR> cuts it from a game copy (read only), otherwise (or with --kit fallback) our look-alike;
        // the pictures go next to the PNG, never into the game folder
        fs::path kit;
        {
            const bool fallback = a.get("--kit") == "fallback" || !a.has("--kit-game");
            kit = a.has("--kit-dir") ? path_from_utf8(a.get("--kit-dir")) : path_from_utf8(out).parent_path() / (fallback ? "snapshot-kit-fallback" : "snapshot-kit-game");
            ensure_kit(a.has("--kit-game") ? path_from_utf8(a.get("--kit-game")) : fs::path(), kit, fallback);
            render.set_kit_dir(kit);
        }
        Rml::SetSystemInterface(&sys);
        Rml::SetRenderInterface(&render);
        Rml::Initialise();
        if (!load_fonts(assets)) std::fprintf(stderr, "fonts not found in %s\n", (assets / "fonts").string().c_str());
        Rml::Context* ctx = Rml::CreateContext("snapshot", Rml::Vector2i(W, H));
        ctx->SetDensityIndependentPixelRatio(snap_scale);

        Localizer loc;
        loc.set_fallback("en");
        loc.load_dir(assets / "lang");
        const std::string lang = a.get("--lang", "pt-BR") == "en" ? "en" : "pt-BR";

        // the scenario: which fixture, which first screen, what to set before drawing
        Fixture fx = Fixture::Library;
        bool setup_done = true;
        if (screen == "setup" || screen == "setup-old" || screen == "setup-notfound") setup_done = false;
        if (screen == "empty" || screen == "setup-art" || screen == "collections-empty") fx = Fixture::Empty;
        else if (screen == "found") fx = Fixture::Found;
        else if (screen == "firstdone") fx = Fixture::FirstDone;
        else if (screen == "open") fx = Fixture::Open;
        else if (screen == "program" || screen == "program-detail") fx = Fixture::Program;
        else if (screen == "profile") fx = Fixture::Profile;
        else if (screen == "merged") fx = Fixture::Merged;
        else if (screen == "clash") fx = Fixture::Clash;
        if (his) fx = Fixture::His;
        // --real: the real core on test folders (--mods / --data / --program), for end-to-end checks; never the player's data
        // unless the caller points it there.
        std::unique_ptr<Backend> owned;
        const bool real = a.has("--real");
        FixtureBackend* fixture = nullptr;
        std::unique_ptr<FolderHttp> fake_http;
        std::unique_ptr<FolderReleases> fake_releases;
        std::unique_ptr<FakeBuildTool> fake_tool;
        if (real) {
            CoreBackendOptions bo;
            bo.locate.mods_dir = a.get("--mods");
            bo.locate.data_dir = a.get("--data");
            bo.locate.program_dir = a.get("--program");
            bo.locate.game_dir = a.get("--game");
            if (a.has("--fake-net")) {   // the end-to-end check: releases and the build tool come from a folder
                fake_http = std::make_unique<FolderHttp>(path_from_utf8(a.get("--fake-net")));
                fake_releases = std::make_unique<FolderReleases>(path_from_utf8(a.get("--fake-net")));
                fake_tool = std::make_unique<FakeBuildTool>();
                bo.http = fake_http.get();
                bo.releases = fake_releases.get();
                bo.runner = fake_tool.get();
            }
            if (a.has("--catalog")) bo.default_catalog_urls = {a.get("--catalog")};
            bo.official_catalog = a.get("--official");   // a check against the real list names it
            bo.nxm_root = a.get("--nxm-root", "Software\\DesmmSnapshot\\Classes");   // never the real nxm handler
#ifdef _WIN32
            {
                wchar_t exe[MAX_PATH * 4];
                const DWORD n = GetModuleFileNameW(nullptr, exe, DWORD(sizeof exe / sizeof exe[0]));
                if (n > 0 && n < sizeof exe / sizeof exe[0]) bo.exe_path = fs::path(std::wstring(exe, n));
            }
#endif
            if (a.has("--downloads")) bo.downloads = path_from_utf8(a.get("--downloads"));   // a test run's own Downloads folder
            bo.locate.use_environment = false;
            bo.locate.probe_running_process = false;
            bo.locate.search_near_executable = false;
            bo.app_version = kAppVersion;
            owned = std::make_unique<CoreBackend>(bo);
        } else {
            auto fb = std::make_unique<FixtureBackend>(fx);
            fixture = fb.get();
            fb->set_thumb_dir(path_to_utf8(thumb_dir));
            // Nexus: a made-up account for the screens that need one (Premium for the ones that install, free for the website flow)
            const bool nx_premium = screen == "explore-nexus" || screen == "explore-nexus-files" || screen == "nexus-link" || screen == "nexus-account" || screen == "explore-despatcher" || screen == "explore-ps5" || screen == "library-page" || screen == "error-403" || screen.rfind("req-", 0) == 0;   // req-*: what a mod needs
            const bool nx_free = screen == "nexus-free-download" || screen == "nexus-site-manual";
            fb->prepare_requirement_screen(screen);
            if (nx_premium || nx_free) fb->set_nexus_account(true, nx_premium);
            else fb->set_nexus_account(false, false);
            if (screen == "nexus-account") fb->set_nexus_handler(true);
            if (screen == "library-page") fb->set_mod_catalog("Névoa e luz mais limpas (exemplo)", "nexus-4821");
            fb->set_catalog_index(a.get("--fixture-index", (assets.parent_path() / "fixtures" / "catalog-index.json").string()));
            if (screen == "explore-variants" || screen == "explore-installing" || screen == "modal-options" || screen == "modal-requirements" || screen == "collections-import") fb->remove_mod("Névoa e luz mais limpas (exemplo)");
            if (screen == "modal-gone") fb->delete_folder("Névoa e luz mais limpas (exemplo)");
            if (screen == "modal-gone-two") {
                fb->delete_folder("Névoa e luz mais limpas (exemplo)");
                fb->delete_folder("Ícones de interface em HD (exemplo)", "");
            }
            if (screen == "collections-import") fb->remove_mod("Ícones de interface em HD (exemplo)");
            if (screen == "setup-notfound") {
                SetupInfo si;
                fb->set_setup_override(si);
            } else if (screen == "setup-old") {
                SetupInfo si = fb->setup_info();
                si.version = "0.1.2";
                si.mods_supported = false;
                si.other_old_version.clear();
                si.copies = {{si.program_dir, si.version, false, true}};
                si.ptbr_standalone = false;
                fb->set_setup_override(si);
            }
            owned = std::move(fb);
        }
        Backend& backend = *owned;
        if (real && !backend.thumb_dir().empty()) render.set_thumb_dir(path_from_utf8(backend.thumb_dir()));
        AppSettings settings;
        settings.lang = lang;
        settings.setup_done = setup_done;
        settings.fog_paused = a.get("--fog", "on") == "off";   // --bench: the About switch turned off
        Platform plat;
        plat.video_player = [](const std::string&, VideoEvents ev) -> std::unique_ptr<IVideoPlayer> {   // nothing plays in a picture: YouTube says no
            ev.failed("youtube: error 150");
            return nullptr;
        };
        // --input-script: the dialogs, the clipboard and window requests are only written down (and answered by the script)
        const bool scripted = a.has("--input-script");
        ScriptHooks hooks;
        if (!scripted) {   // a plain snapshot: the clipboard is just a string (the Collections states copy and paste through it)
            plat.set_clipboard = [&hooks](const std::string& t) { hooks.clip = t; };
            plat.get_clipboard = [&hooks] { return hooks.clip; };
        }
        if (scripted) {
            using Cb = std::function<void(const std::string&)>;
            auto ask = [&hooks](const std::string& what, const Cb& cb) {
                hooks.events.push_back("dialog:" + what);
                hooks.pending.push_back({cb, hooks.answer});
            };
            plat.pick_folder = [ask](const Cb& cb) { ask("pick_folder", cb); };
            plat.pick_zip = [ask](const Cb& cb) { ask("pick_zip", cb); };
            plat.pick_json = [ask](const Cb& cb) { ask("pick_json", cb); };
            plat.pick_save_zip = [ask](const std::string& name, const Cb& cb) { ask("pick_save_zip:" + name, cb); };
            plat.pick_save_json = [ask](const std::string& name, const Cb& cb) { ask("pick_save_json:" + name, cb); };
            plat.set_clipboard = [&hooks](const std::string& t) {
                hooks.events.push_back("clipboard:" + std::to_string(t.size()) + ":" + t.substr(0, 40));
                hooks.clip = t;
            };
            plat.get_clipboard = [&hooks] { return hooks.clip; };
            plat.minimize = [&hooks] { hooks.events.push_back("minimize"); };
            plat.maximize = [&hooks] { hooks.events.push_back("maximize"); };
            plat.close = [&hooks] { hooks.events.push_back("close"); };
            plat.raise = [&hooks] { hooks.events.push_back("raise"); };
        }
        App app(backend, loc, settings, plat, true);
        // newer versions: a test server on this machine (the end-to-end check) or made-up answers
        std::unique_ptr<UpdateService> upd;
        const std::string upd_server = a.get("--update-test-server");
        bool updated = a.has("--after-update"), undone = a.has("--update-failed");
        if (real && updates::valid_test_base(upd_server)) {
            const fs::path dir = desmm::this_executable_dir();
            const auto how = updates::recover_on_start(dir, kAppVersion, updated, undone);
            if (how == updates::Startup::Wait) return 0;
            updated = updated || how == updates::Startup::Updated;
            undone = undone || how == updates::Startup::Recovered || how == updates::Startup::Failed;
            CoreUpdatesOptions uo;
            uo.current_version = kAppVersion;
            uo.program_dir = dir;
            uo.exe = dir / "desmm-ui.exe";
            uo.server.test_base = upd_server;
            const std::string shot = a.get("--update-shot", out);
            uo.relaunch = {"--snapshot", shot, "--update-shot", shot, "--real", "--mods", a.get("--mods"), "--data", a.get("--data"), "--program", a.get("--program"),
                           "--update-test-server", upd_server, "--kit-dir", path_to_utf8(kit), "--lang", lang, "--screen", "library", "--size", "1280x720"};
            uo.log = [](const std::string& line) { std::fprintf(stderr, "%s\n", line.c_str()); };
            upd = std::make_unique<CoreUpdates>(std::move(uo));
        } else if (fixture) {
            auto fake = std::make_unique<FixtureUpdates>();
            FakeUpdates spec;
            spec.parse(a.get("--updates"), *fake);
            if (!spec.installed.empty()) {
                SetupInfo si = fixture->setup_info();
                si.version = spec.installed;
                fixture->set_setup_override(si);
            }
            if (spec.adapted) fixture->set_adapted();
            if (spec.ptbr) fixture->set_translation();
            if (spec.labels) fixture->set_labels();
            app.set_hold_self_update(spec.hold);
            upd = std::move(fake);
        }
        if (upd) app.set_updates(upd.get());
        app.set_offer_update(a.has("--offer-update"));
        app.set_offer_nexus(a.has("--offer-nexus"));
        if (!app.attach(ctx, (assets / "ui").generic_string())) {
            std::fprintf(stderr, "cannot load assets/ui/main.rml from %s\n", assets.string().c_str());
            rc = 4;
        } else {
            HeroPainter hero(renderer, a.get("--art"));
            hero.load(true, std::atoi(a.get("--hero", "0").c_str()));
            BackdropPainter backdrop(renderer);
            backdrop.set_cached(is_software(renderer));
            backdrop.load(kit);
            if (a.has("--fog-t")) backdrop.advance(std::atof(a.get("--fog-t").c_str()), true);   // the contrast check looks at several fog positions
            std::error_code kec;
            app.set_art_present(fs::exists(kit / "brand.png", kec));   // the game's logo, when the kit was cut from a game copy
            app.start();
            app.set_maximized(a.has("--maximized"));
            for (int i = 0; i < 4; ++i) app.update(0);
            if (updated || undone) app.show_update_result(updated);

            AppState& st = app.mutable_state();
            auto settle = [&] {
                for (int i = 0; i < 6; ++i) app.update(0);
            };
            const bool fx_mode = !real;
            if (fx_mode)   // made-up cached pictures for some of the sample mods (the others keep the placeholder), as when their Nexus pictures were fetched before
                for (const auto& [cid, n] : {std::pair<const char*, int>{"flare", 21}, {"fog", 22}, {"hdui", 23}}) {
                    const std::string f = backend.nexus_thumb("https://staticdelivery.nexusmods.com/fixture/" + std::to_string(n) + (n % 2 ? ".jpeg" : ".png"));
                    if (!f.empty()) st.thumb_index[cid] = f;
                }
            if (fx_mode && screen == "empty") st.show_stepper = true;
            if (screen == "found") st.found_notice = true;
            if (screen == "firstdone") st.first_done = true;
            if (screen == "program-detail") app.dispatch("sel|Reequilíbrio com programa alterado (exemplo)");
            if (screen == "files") app.dispatch("sel|Ícones de interface em HD (exemplo)"), app.dispatch("stab|files");
            if (screen == "variants") app.dispatch("sel|Névoa e luz mais limpas (exemplo)");
            if (screen == "notes") app.dispatch("sel|Ícones de interface em HD (exemplo)"), app.dispatch("stab|notes");
            if (screen == "restore") app.dispatch("go|restore");
            // --- Nexus (made-up mods; see backend_fixture_nexus.cpp) ---
            if (screen == "explore-nexus" || screen == "explore-nexus-files" || screen == "explore-nexus-signedout" || screen == "explore-github-soon" || screen == "nexus-free-download" ||
                screen == "nexus-site-manual" || screen == "nexus-login" || screen == "nexus-web" || screen == "nexus-web-wait" || screen == "nexus-account" || screen == "nexus-link" || screen == "explore-despatcher" || screen == "explore-ps5" || screen == "viewer-refused" || screen == "explore-cancelled") {
                app.dispatch("go|explore");
                settle();
                if (screen == "explore-despatcher" || screen == "explore-ps5") app.dispatch("nxmore"), settle();   // the made-up mods past the first page
                if (screen == "explore-despatcher") app.dispatch("bsel|nexus-5200");
                if (screen == "explore-ps5") app.dispatch("bsel|nexus-5100");
                if (screen == "explore-nexus") app.dispatch("bsel|nexus-4821");
                if (screen == "explore-cancelled") app.dispatch("bsel|nexus-4821"), settle(), app.show_toast(loc.tr("nxw.stopped.download", {"Névoa suave de Boletaria (exemplo)"}), true);
                if (screen == "viewer-refused") {   // a video whose owner allows it only on YouTube
                    app.dispatch("bsel|nexus-4821");
                    settle();
                    app.dispatch("gopen|nexus-4821");
                    for (int i = 0; i < 4; ++i) app.dispatch("gstep|nexus-4821|1");
                    app.dispatch("vplay");
                    settle();
                }
                if (screen == "explore-nexus-signedout") app.dispatch("bsel|nexus-4821");
                if (screen == "explore-nexus-files") {
                    app.dispatch("bsel|nexus-4821");
                    settle();
                    app.dispatch("cx|nexus-4821|f48213");
                }
                if (screen == "nexus-free-download") {
                    app.dispatch("bsel|nexus-1377");
                    settle();
                    app.dispatch("cinstgo|nexus-1377");
                }
                if (screen == "nexus-site-manual") {
                    app.dispatch("bsel|nexus-4821");
                    settle();
                    app.dispatch("cinstgo|nexus-4821");
                }
                if (screen == "nexus-login" || screen == "nexus-account" || screen == "nexus-web" || screen == "nexus-web-wait") app.dispatch("nxlogin");
                if (screen == "nexus-web" || screen == "nexus-web-wait") {
                    app.mutable_state().nexus.sso_available = true;
                    app.mutable_state().nexus_waiting = screen == "nexus-web-wait";
                    app.rebuild();
                }
                if (screen == "nexus-link") {
                    app.dispatch("go|lib");
                    settle();
                    app.dispatch("nxlink|Ícones de interface em HD (exemplo)");
                }
                settle();
            }
            if (screen.rfind("req-", 0) == 0) {
                for (const std::string& step : fixture->requirement_steps(screen)) app.dispatch(step), settle();
            }
            const bool explore_fog = screen == "explore-variants" || screen == "explore-installing" || screen == "modal-options" || screen == "modal-requirements";
            if (screen == "explore" || explore_fog) {
                app.dispatch("go|explore");
                settle();
            }
            if (screen == "explore") app.dispatch("bsel|ptbr");
            if (screen == "explore-variants") app.dispatch("bsel|fog"), app.dispatch("cx|fog|sky");
            if (screen == "explore-installing") {
                Job j1;
                j1.id = 1;
                j1.kind = "catalog";
                j1.mod = "Névoa e luz mais limpas (exemplo)";
                j1.key = "fog";
                j1.percent = 46;
                j1.step = "download";
                Job j2;
                j2.id = 2;
                j2.kind = "catalog";
                j2.mod = "Fonte em alta resolução (exemplo)";
                j2.key = "hdfont";
                j2.percent = 82;
                j2.step = "extract";
                st.jobs = {j1, j2};
                st.next_job = 3;
                app.dispatch("bsel|fog");
            }
            if (screen.rfind("random", 0) == 0) {   // the Item Randomizer: random, random-custom, random-done, random-library, random-spoiler, random-above, random-above-done
                app.dispatch("rnd"), settle();
                st.rando.seed = 12345;
                if (screen == "random-custom") app.dispatch("rndpre|custom"), app.dispatch("rndopt|16");
                else app.rebuild();
                if (screen == "random-done" || screen == "random-library" || screen == "random-spoiler" || screen.rfind("random-above", 0) == 0) app.dispatch("rndgo"), settle();
                if (screen == "random-library") app.dispatch("close"), app.dispatch("sel|Item Randomizer");
                if (screen == "random-spoiler") app.dispatch("rndspoil"), settle();
                // moved below the mods that change the same tables, then shuffled again (which keeps the position): both notes say so
                if (screen == "random-above" || screen == "random-above-done") {
                    app.dispatch("close");
                    for (const ModRow& m : st.lib.mods)   // one example mod that changes the item tables
                        if (m.rando_code.empty() && !m.file_rows.empty() && m.file_rows.front().path.rfind("param/gameparam/", 0) == 0) {
                            backend.set_enabled(m.name, true);
                            break;
                        }
                    backend.move("Item Randomizer", 3, 0), app.dispatch("rndagain"), settle();
                }
                if (screen == "random-above") app.dispatch("close"), app.dispatch("sel|Item Randomizer");
            }
            if (screen == "modal-options") app.dispatch("bsel|fog"), app.dispatch("cinst|fog");
            if (screen == "modal-requirements") {
                app.dispatch("cinst|hdfont");
                app.dispatch("cinstgo|hdfont");
            }
            if (screen == "modal-unverified") {
                Modal m;
                m.kind = ModalKind::Unverified;
                m.arg = "update";
                m.install_name = "Correção de reflexo de lente (exemplo)";
                st.modal = m;
            }
            if (screen == "updates") {
                UpdateRow u;
                u.name = "Correção de reflexo de lente (exemplo)";
                u.installed = "1.9";
                u.latest = "2.0";
                u.available = true;
                u.digest_missing = true;
                u.url = "https://example.invalid/releases/2.0";
                st.updates[u.name] = u;
                st.updates_checked = true;
                app.dispatch("sel|Correção de reflexo de lente (exemplo)");
            }
            const bool needs_more = screen.rfind("req-collection", 0) == 0;   // the question before installing a collection
            const bool coll_screen = screen.rfind("collections", 0) == 0 || needs_more;
            if (coll_screen || screen == "modal-sources") {
                app.dispatch("go|coll");
                settle();
            }
            // the page's states: collections (the list of my mods), -code (a code made), -paste (the install tab), -review (a pasted code read back),
            // -bad (a cut code), -installing, -installed, -empty (nothing to share); -import is a friend's list made up by hand
            const bool made = needs_more || screen == "collections-code" || screen == "collections-mine" || screen == "collections-review" || screen == "collections-bad" || screen == "collections-installing" || screen == "collections-installed";
            if (made || screen == "modal-sources") {
                app.dispatch("cshare");
                settle();
            }
            if (needs_more || screen == "collections-mine" || screen == "collections-review" || screen == "collections-bad" || screen == "collections-installing" || screen == "collections-installed") {
                app.dispatch("ccopy");   // the real way a friend gets it: copy here, paste there
                if (fixture && screen != "collections-mine") {   // the friend does not have two of the mods
                    fixture->remove_mod("Névoa e luz mais limpas (exemplo)");
                    fixture->forget_my_collections();
                }
                if (screen == "collections-bad") hooks.clip = hooks.clip.substr(0, hooks.clip.size() * 3 / 5);
                app.dispatch("ctab|install");
                app.dispatch("cpaste");
                settle();
            }
            if (screen == "collections-paste") {
                app.dispatch("ctab|install");
                settle();
            }
            if (screen == "collections-installing") {
                Job j;
                j.id = 1;
                j.kind = "collection";
                j.mod = "Meu jogo";
                j.percent = 42;
                st.jobs.push_back(j);
            }
            if (needs_more || screen == "collections-installed") {
                app.dispatch("cplango");
                settle();
            }
            if (screen == "collections-import") {
                // a collection from someone else: one mod is installed, one is to be downloaded, one is Nexus only, one is in no catalog
                Collection c;
                c.name = "Visual limpo (exemplo)";
                c.author = "StarKillerChief";
                c.items = {{"ptbr", "Tradução PT-BR", "v0.1.2", "", {}, "fonts=novas", true, ""},
                           {"fog", "Névoa e luz mais limpas (exemplo)", "1.0", "soft", {}, "", true, ""},
                           {"hdui", "Ícones de interface em HD (exemplo)", "1.3", "", {}, "", true, ""},
                           {"", "Meu ajuste de texturas", "", "", {}, "", false, "https://example.invalid/meu-ajuste"}};
                hooks.clip = collection_to_code(c);
                app.dispatch("ctab|install");
                app.dispatch("cpaste");
                settle();
            }
            if (screen == "modal-sources") {
                st.ex.sources = {{"https://catalogo.exemplo.invalid/index.json", true}, {"C:\\Users\\Jogador\\mods-teste\\index.json", false}};
                Modal m;
                m.kind = ModalKind::CatalogSources;
                st.modal = m;
            }
            if (screen == "setup-art") {
                st.show_stepper = true;
                st.art_busy = true;
                st.art_pct = 44;
                st.art_item = "10.png";
            }
            if (screen == "install-progress") {
                Job j1;
                j1.id = 1;
                j1.kind = "install";
                j1.mod = "Pacote de exemplo";
                j1.percent = 62;
                j1.step = "extract";
                Job j2;
                j2.id = 2;
                j2.kind = "update";
                j2.mod = "Correção de reflexo de lente (exemplo)";
                j2.percent = 38;
                j2.step = "download";
                st.jobs = {j1, j2};
                st.next_job = 3;
                app.dispatch("sel|Correção de reflexo de lente (exemplo)");
            }
            if (screen == "error") {
                ErrorInfo e;
                e.code = 43;
                st.modal.kind = ModalKind::Error;
                st.modal.error = e;
            }
            if (screen == "library-page") {
                app.dispatch("sel|Névoa e luz mais limpas (exemplo)");
                app.dispatch("stab|page");
                settle();
            }
            if (screen == "error-403") {   // a refused Nexus download: the next step is a button
                app.dispatch("go|explore");
                settle();
                app.dispatch("bsel|nexus-4821");
                settle();
                st.modal.kind = ModalKind::Error;
                st.modal.error.code = 42;
                st.modal.error.message = "The server refused the download of \"x\" (error 403).";
                st.modal.error_row = "nexus-4821";
                st.modal.error_retry = "nxf|nexus-4821|f48211";
                st.modal.error_mod = "Névoa suave de Boletaria (exemplo)";
            }
            if (screen == "error-generic") {
                st.modal.kind = ModalKind::Error;
                st.modal.error.code = 21;
            }
            if (screen == "toast-warn")
                app.show_install_toast(loc.tr("toast.installed", {"Mapa HD"}), {"AVISO: 3 arquivos do pacote n\xC3\xA3o foram lidos pela ferramenta e ficaram de fora.", "ATEN\xC3\x87\xC3\x83O: o arquivo da fonte vem de outra vers\xC3\xA3o do jogo.", "AVISO: um terceiro aviso."});
            // What an install says it left out or could not see (InstallNote texts, sample names).
            if (screen == "toast-leftout")
                app.show_toast(loc.tr("toast.installed", {"Tradu\xC3\xA7\xC3\xA3o de exemplo"}) + "\n" + loc.tr("note.left_out_backup", {"menu_bkp/"}) + "\n" + loc.tr("note.left_out_other", {"Op\xC3\xA7\xC3\xA3o B/"}));
            if (screen == "toast-locked")
                app.show_toast(loc.tr("toast.installed", {"Rusted Embers"}) + "\n" + loc.tr("note.locked_left_out", {"m07.chresdbnd.dcx.sdat, c0000.esd.dcx.sdat"}) + "\n" + loc.tr("note.locked_same", {"c0000.esd.dcx.sdat"}) + "\n" + loc.tr("note.locked_lost_area"));
            if (screen == "toast-nodiff")
                app.show_toast(loc.tr("toast.installed", {"Gray outline removal"}) + "\n" + loc.tr("note.no_visible_difference"));
            if (screen == "modal-pcpick") {
                app.dispatch("pcpick");
                settle();
            }
            if (screen == "modal-nxm" || screen == "modal-nxm-replace") {   // a download link nobody asked for
                app.dispatch("testnxm|nxm://demonssouls/mods/1377/files/13771?key=a&expires=9999999999");
                settle();
                if (screen == "modal-nxm-replace") app.mutable_state().modal.parent = "Correção de reflexo de lente (exemplo)";
            }
            if (screen == "modal-nxm-versions") {   // the same, for a file that holds several versions
                app.dispatch("testnxm|nxm://demonssouls/mods/1399/files/13991?key=a&expires=9999999999");
                settle();
            }
            if (screen == "modal-uninstall") app.dispatch("rm|Correção de reflexo de lente (exemplo)");
            if (screen == "modal-restore-new") {
                app.dispatch("go|restore");
                app.dispatch("rpnew");
            }
            if (screen == "modal-restore-apply") {
                app.dispatch("go|restore");
                settle();
                app.dispatch("rpgo|1");
            }
            if (screen == "report") app.dispatch("report");
            if (screen == "about") app.dispatch("about");
            if (screen == "licenses") app.dispatch("licenses");
            if (screen == "drop") st.dragging = true;
            if (screen == "drop-review") {   // three files dropped together: new, an update, an older one, and a broken package
                Modal m;
                m.kind = ModalKind::DropReview;
                DropItem d1, d2, d3, d4;
                d1.name = "Trilha sonora alternativa";
                d1.status = "new";
                d1.version = "1.0";
                d2.name = "Ajustes da câmera";
                d2.status = "update";
                d2.detail = "1.4";
                d2.version = "1.5";
                d3.name = "Mundo novo";
                d3.status = "newer";
                d3.detail = "0.3";
                d3.version = "0.2";
                d3.checked = false;
                d4.name = "arquivo-estranho.zip";
                d4.status = "invalid";
                d4.detail = "não achei nenhum arquivo de mod dentro dele";
                d4.checked = false;
                m.drops = {d1, d2, d3, d4};
                st.modal = m;
            }
            if (screen == "update-centre") {
                for (const auto& mr : st.lib.mods) {
                    if (mr.update.empty()) continue;
                    UpdateRow u;
                    u.name = mr.name;
                    u.installed = mr.version;
                    u.latest = mr.update;
                    u.available = true;
                    u.notes = "Corrige a névoa nas cavernas.\nMenos uso de memória.";
                    st.updates[u.name] = u;
                    st.upd_notes_open.insert(u.name);
                }
                st.updates_checked = true;
                st.modal.kind = ModalKind::UpdateCentre;
            }
            if (screen == "toast") app.show_toast(loc.tr("toast.installed", {"Tradução PT-BR"}));   // the message the owner saw as a tall strip
            if (screen == "toast-long") app.show_toast(loc.tr("toast.report", {"C:\\Users\\Jogador\\Documents\\Demon's Souls Mod Manager\\Relatórios\\relatorio-2026-12-21-1432.zip"}));
            if (screen == "modal-newgroup") app.dispatch("newgroup");
            if (a.has("--do")) {
                std::stringstream ss(a.get("--do"));
                std::string act;
                while (std::getline(ss, act, ',')) {
                    app.dispatch(act);
                    settle();
                }
            }
            if (screen == "modal-variants" || screen == "modal-giveup") {
                Modal m;
                m.kind = ModalKind::InstallVariants;
                m.install_name = "Névoa e luz mais limpas (exemplo)";
                m.variants = {{0, "Suave", 4, 3u << 20, true}, {1, "Forte", 4, 3u << 20, true}, {2, "Noite escura", 5, 4u << 20, true}};
                m.pick = 0;
                m.arg = "choice|";
                m.giving_up = screen == "modal-giveup";
                st.modal = m;
            }
            if (screen == "modal-wronggame") {
                app.dispatch("testnxm|nxm://demonssouls/mods/1398/files/13981?key=a&expires=9999999999");
                settle();
                app.dispatch("nxmok");
                settle();
            }
            settle();
            app.rebuild();
            settle();
            ctx->Update();

            // draws the frame off screen and returns a copy of it (the caller frees it)
            auto grab = [&]() -> SDL_Surface* {
                SDL_Texture* layer = nullptr;
                if (env_get("DESMM_SNAPSHOT_LAYER") == "1") {
                    // the window's layered path (UI in its own texture, composited over the header), to compare with the direct one
                    layer = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, W, H);
                    SDL_SetTextureBlendMode(layer, SDL_BLENDMODE_BLEND_PREMULTIPLIED);
                    SDL_SetRenderTarget(renderer, layer);
                    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 0);
                    SDL_RenderClear(renderer);
                    render.begin_frame();
                    ctx->Render();
                    SDL_SetRenderTarget(renderer, target);
                    SDL_SetRenderDrawColor(renderer, 11, 10, 8, 255);
                    SDL_RenderClear(renderer);
                    hero.draw(W, snap_scale, 32.f * snap_scale);
                    backdrop.draw(W, H);
                    SDL_RenderTexture(renderer, layer, nullptr, nullptr);
                } else {
                    SDL_SetRenderDrawColor(renderer, 11, 10, 8, 255);
                    SDL_RenderClear(renderer);
                    hero.draw(W, snap_scale, 32.f * snap_scale);
                    backdrop.draw(W, H);
                    render.begin_frame();
                    ctx->Render();
                }
                SDL_Surface* frame = nullptr;
                if (target) {
                    SDL_Surface* px = SDL_RenderReadPixels(renderer, nullptr);
                    if (px) {
                        frame = SDL_ConvertSurface(px, SDL_PIXELFORMAT_RGBA32);
                        SDL_DestroySurface(px);
                    }
                } else {
                    SDL_RenderPresent(renderer);
                    frame = SDL_DuplicateSurface(surf);
                }
                if (layer) SDL_DestroyTexture(layer);
                return frame;
            };
            if (a.has("--bench")) {
                if (target) SDL_SetRenderTarget(renderer, nullptr);   // the hidden window's own back buffer, presented like the window's
                FramePainter painter(renderer, render, ctx, hero, backdrop);
                rc = run_bench(app, painter, renderer, W, H, std::max(1.0, std::atof(a.get("--bench", "10").c_str())), screen, renderer_name);
                painter.release();
            } else if (scripted) {
                // test tooling: drive the screen with scripted keyboard / mouse / controller input, one picture per step
                SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");   // the hidden window never has the focus
                if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
                    std::fprintf(stderr, "cannot start SDL's controller support: %s\n", SDL_GetError());
                    rc = 6;
                } else {
                    SDL_Window* input_win = hidden ? hidden : SDL_CreateWindow("snapshot-input", W, H, SDL_WINDOW_HIDDEN);
                    const fs::path shots = a.has("--shots") ? path_from_utf8(a.get("--shots")) : path_from_utf8(out).parent_path();
                    ScriptEnv env{app, ctx, input_win, renderer, W, H, settle, grab, hooks, [fixture]() { return fixture ? fixture->last_url : std::string(); }, [&backdrop](double t) { backdrop.advance(t, true); }};
                    rc = run_input_script(env, a.get("--input-script"), shots, a.get("--shot-prefix", "step"), a.get("--pad", "xbox"));
                    if (input_win != hidden) SDL_DestroyWindow(input_win);
                }
            } else {
            SDL_Surface* frame = grab();
            if (frame && a.has("--after-update") && updates::valid_test_base(upd_server)) updates::mark_started(desmm::this_executable_dir(), kAppVersion);
            if (!frame) {
                std::fprintf(stderr, "cannot read the frame back: %s\n", SDL_GetError());
                rc = 5;
            }
            // --crop x,y,w,h [--zoom N]: save an enlarged detail instead of the whole window (for reviewing small things)
            SDL_Surface* result = frame;
            if (frame && a.has("--crop")) {
                int cx = 0, cy = 0, cw = W, ch = H;
                std::sscanf(a.get("--crop").c_str(), "%d,%d,%d,%d", &cx, &cy, &cw, &ch);
                const int zoom = std::max(1, std::atoi(a.get("--zoom", "3").c_str()));
                if (SDL_Surface* z = SDL_CreateSurface(cw * zoom, ch * zoom, SDL_PIXELFORMAT_RGBA32)) {
                    const SDL_Rect src{cx, cy, cw, ch};
                    SDL_BlitSurfaceScaled(frame, &src, z, nullptr, SDL_SCALEMODE_NEAREST);
                    result = z;
                }
            }
            if (a.has("--stats")) {
                size_t ws = 0, peak = 0;
                if (process_memory(&ws, &peak)) std::printf("memory: working set %.1f MB, peak %.1f MB (screen %s)\n", double(ws) / 1048576.0, double(peak) / 1048576.0, screen.c_str());
            }
            const bool saved = result && save_surface(result, out);
            if (result != frame && result) SDL_DestroySurface(result);
            if (frame) SDL_DestroySurface(frame);
            if (!saved) {
                std::fprintf(stderr, "cannot write %s: %s\n", out.c_str(), SDL_GetError());
                rc = 5;
            } else {
                std::printf("wrote %s (%dx%d, screen %s, lang %s, renderer %s)\n", out.c_str(), W, H, screen.c_str(), lang.c_str(), renderer_name.c_str());
            }
            }   // not scripted
        }
        app.detach();
        Rml::Shutdown();
    }
    if (target) SDL_DestroyTexture(target);
    SDL_DestroyRenderer(renderer);
    if (hidden) SDL_DestroyWindow(hidden);
    if (surf) SDL_DestroySurface(surf);
    return rc;
}

}  // namespace

// =============================================================================================================================
// The window
// =============================================================================================================================

int main(int argc, char** argv) {
    desmm::restrict_dll_search();
    const std::vector<std::string> argv8 = utf8_args(argc, argv);
    const Args args = parse_args(argv8);
    // updater.exe: a copy of this program that replaces it once it has closed. No window, no assets.
    if (args.has("--apply-update")) {
        // only for the copy this program prepared, and only on the folder that copy sits in
        fs::path self;
#ifdef _WIN32
        wchar_t image[MAX_PATH * 4];
        const DWORD len = GetModuleFileNameW(nullptr, image, DWORD(sizeof image / sizeof image[0]));
        if (len > 0 && len < sizeof image / sizeof image[0]) self = fs::path(std::wstring(image, len));
#endif
        const auto dir = updater_program_dir(self, args.get("--apply-update"));
        if (!dir) return 2;
        return run_updater(*dir, std::strtoul(args.get("--wait-pid", "0").c_str(), nullptr, 10));
    }
    const fs::path assets = find_assets(args);

    // a test run opens no address and no folder outside the program: the request is written down instead
    for (const std::string& arg : argv8)
        if (is_test_option(arg)) block_external_opens();

    if (args.has("--snapshot")) {
        desmm::never_open_dialogs();   // a snapshot or test-hook run must never leave a dialog on the desktop
        return run_snapshot(args, assets);
    }
    if (args.has("--window-check")) return run_window_check();

    // an update that was interrupted is finished or undone before anything else is read
    const fs::path program_dir = desmm::this_executable_dir();
    const auto recovery = updates::recover_on_start(program_dir, kAppVersion, args.has("--after-update"), args.has("--update-failed"));
    if (recovery == updates::Startup::Wait) return 0;   // being replaced right now
    const bool updated = args.has("--after-update") || recovery == updates::Startup::Updated;
    const bool undone = !updated && (args.has("--update-failed") || recovery == updates::Startup::Recovered || recovery == updates::Startup::Failed);

    // The mailbox between two copies of the program: a link from the browser starts a second copy, which hands it to the
    // first and leaves. Test runs name their own folder and event so they never touch the real ones.
    const fs::path inbox_dir = args.has("--inbox") ? path_from_utf8(args.get("--inbox")) : default_settings_file().parent_path() / "nxm-inbox";
    NxmInbox inbox(inbox_dir, args.get("--inbox-event", "DemonsSoulsModManager.Nxm"));
    SingleInstance single;
    if (!args.has("--no-single") && !single.acquire("DemonsSoulsModManager.UI")) {
        if (args.has("--nxm")) (void)inbox.post(args.get("--nxm"));   // the first copy installs it
        raise_other_window(L"Demon's Souls Mod Manager");
        return 0;
    }

    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_GAMEPAD)) {
        std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 3;
    }
    SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");

    // The display scale of the monitor the window opens on.
    float scale = SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay());
    if (scale <= 0.5f) scale = 1.f;
    const Uint32 flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_BORDERLESS | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    SDL_Rect free{0, 0, int(kDefaultW * scale), int(kDefaultH * scale)};
    WindowFit first{free.w, free.h, 0, 0};
    if (SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &free) && free.w > 0 && free.h > 0) first = fit_window(scale, free.w, free.h);
    SDL_Window* window = SDL_CreateWindow("Demon's Souls Mod Manager", first.w, first.h, flags);
    if (!window) {
        std::fprintf(stderr, "cannot create the window: %s\n", SDL_GetError());
        return 3;
    }
    keep_window_on_screen(window, scale);
    HitData hit{window, scale};
    SDL_SetWindowHitTest(window, hit_test, &hit);
    SDL_MaximizeWindow(window);   // opens maximized (the owner's decision); the title bar button restores it

    SDL_Renderer* renderer = nullptr;
    if (args.get("--renderer") != "software") renderer = SDL_CreateRenderer(window, nullptr);
    if (!renderer) renderer = SDL_CreateRenderer(window, "software");
    if (!renderer) {
        std::fprintf(stderr, "cannot create a renderer: %s\n", SDL_GetError());
        return 3;
    }
    SDL_SetRenderVSync(renderer, 1);

    const Uint32 wake_event = SDL_RegisterEvents(2);
    const Uint32 nxm_event = wake_event + 1;

    LogSystem sys(window);
    SdlRenderInterface render(renderer);
    Rml::SetSystemInterface(&sys);
    Rml::SetRenderInterface(&render);
    Rml::Initialise();
    if (!load_fonts(assets)) {
        std::fprintf(stderr, "the fonts are missing from %s\n", (assets / "fonts").string().c_str());
        return 4;
    }
    int pw = 0, ph = 0;
    SDL_GetWindowSizeInPixels(window, &pw, &ph);
    Rml::Context* ctx = Rml::CreateContext("main", Rml::Vector2i(pw, ph));
    float ui_scale = fit_ui_scale(scale, pw, ph);
    hit.scale = ui_scale;
    ctx->SetDensityIndependentPixelRatio(ui_scale);

    Localizer loc;
    loc.set_fallback("en");
    loc.load_dir(assets / "lang");

    const fs::path settings_file = args.has("--settings") ? path_from_utf8(args.get("--settings")) : default_settings_file();
    AppSettings settings = load_settings(settings_file);
    if (args.has("--lang")) settings.lang = args.get("--lang") == "en" ? "en" : "pt-BR";

    CoreBackendOptions bo;
    bo.locate.mods_dir = args.get("--mods");
    bo.locate.data_dir = args.get("--data");
    bo.locate.program_dir = args.has("--program") ? args.get("--program") : settings.program_dir;
    bo.app_version = kAppVersion;
    bo.nexus_oauth.client_id = kNexusClientId;   // signing in through the website: off until Nexus issues the id
    bo.signin_page_ok = loc.tr("nxa.web.page.ok");
    bo.signin_page_denied = loc.tr("nxa.web.page.denied");
    bo.nxm_root = args.get("--nxm-root", "Software\\Classes");
    bo.inbox = &inbox;
    bo.official_catalog = kOfficialCatalog;
#ifdef _WIN32
    {
        wchar_t exe[MAX_PATH * 4];
        const DWORD n = GetModuleFileNameW(nullptr, exe, DWORD(sizeof exe / sizeof exe[0]));
        if (n > 0 && n < sizeof exe / sizeof exe[0]) bo.exe_path = fs::path(std::wstring(exe, n));
    }
#endif
    CoreBackend backend(bo);
    if (!backend.thumb_dir().empty()) render.set_thumb_dir(path_from_utf8(backend.thumb_dir()));
    const fs::path kit_dir = backend.art_dir().empty() ? settings_file.parent_path() / "ui-kit" : path_from_utf8(backend.art_dir()).parent_path() / "ui-kit";
    auto game_usrdir = [&backend]() { const std::string g = backend.setup_info().game_dir; return g.empty() ? fs::path() : path_from_utf8(g); };
    ensure_kit(game_usrdir(), kit_dir, args.get("--kit") == "fallback");
    render.set_kit_dir(kit_dir);

    Platform plat;
    plat.minimize = [&] { SDL_MinimizeWindow(window); };
    plat.maximize = [&] {
        if (SDL_GetWindowFlags(window) & SDL_WINDOW_MAXIMIZED) SDL_RestoreWindow(window);
        else SDL_MaximizeWindow(window);
    };
    plat.close = [&] {
        SDL_Event q{};
        q.type = SDL_EVENT_QUIT;
        SDL_PushEvent(&q);
    };
    plat.wake = [wake_event] {
        SDL_Event e{};
        e.type = wake_event;
        SDL_PushEvent(&e);
    };
    plat.pick_folder = [window](const Chosen& cb) { SDL_ShowOpenFolderDialog(dialog_cb, new Chosen(cb), window, nullptr, false); };
    plat.pick_zip = [window](const Chosen& cb) {
        static const SDL_DialogFileFilter filters[] = {{"Mod (.zip, .7z, .rar)", "zip;7z;rar;bmod"}, {"All files", "*"}};
        SDL_ShowOpenFileDialog(dialog_cb, new Chosen(cb), window, filters, 2, nullptr, false);
    };
    plat.pick_save_zip = [window](const std::string& name, const Chosen& cb) {
        static const SDL_DialogFileFilter filters[] = {{"Report (.zip)", "zip"}};
        SDL_ShowSaveFileDialog(dialog_cb, new Chosen(cb), window, filters, 1, name.c_str());
    };
    plat.pick_json = [window](const Chosen& cb) {
        static const SDL_DialogFileFilter filters[] = {{"Collection (.json)", "json"}, {"All files", "*"}};
        SDL_ShowOpenFileDialog(dialog_cb, new Chosen(cb), window, filters, 2, nullptr, false);
    };
    plat.pick_save_json = [window](const std::string& name, const Chosen& cb) {
        static const SDL_DialogFileFilter filters[] = {{"Collection (.json)", "json"}};
        SDL_ShowSaveFileDialog(dialog_cb, new Chosen(cb), window, filters, 1, name.c_str());
    };
    plat.set_clipboard = [](const std::string& text) { SDL_SetClipboardText(text.c_str()); };
    plat.get_clipboard = [] {
        std::string out;
        if (char* t = SDL_GetClipboardText()) {
            out = t;
            SDL_free(t);
        }
        return out;
    };
    plat.raise = [window] {
        SDL_RestoreWindow(window);
        SDL_RaiseWindow(window);
    };
    // the window for the files Nexus only gives from its own page; its sign-in lives in the manager's folder, apart from Edge
    plat.nexus_window = [&backend, assets, window](INexusWindowEvents& events) -> std::unique_ptr<INexusWindow> {
        NexusWindowOptions o;
        o.profile_dir = path_from_utf8(backend.manual_dir()) / "nexus-browser";
        o.fonts_dir = assets / "fonts";
        o.log = [&backend](const std::string& line) { backend.log_line("nexus window: " + line); };
#ifdef _WIN32
        o.owner = SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
        auto made = make_webview_window(events, std::move(o));
        return made ? std::make_unique<PadAwareNexus>(std::move(made), window) : nullptr;
#else
        return make_webview_window(events, std::move(o));
#endif
    };
    plat.text_input = [window](bool on) { on ? SDL_StartTextInput(window) : SDL_StopTextInput(window); };
    plat.video_player = [&backend, window](const std::string& id, VideoEvents events) {
        void* hwnd = SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
        auto video = make_video_player(hwnd, path_from_utf8(backend.manual_dir()) / "video", id, std::move(events), [&backend](const std::string& line) { backend.log_line("video: " + line); });
        return video ? std::make_unique<PadAwareVideo>(std::move(video), window) : std::unique_ptr<PadAwareVideo>();
    };
    std::atomic<bool> reload_hero{false};
    plat.art_ready = [&reload_hero, wake_event] {
        reload_hero = true;
        SDL_Event e{};
        e.type = wake_event;
        SDL_PushEvent(&e);
    };

    App app(backend, loc, settings, plat, false);
    app.settings_save = [settings_file](const AppSettings& s) { save_settings(settings_file, s); };
    if (!app.attach(ctx, (assets / "ui").generic_string())) {
        std::fprintf(stderr, "cannot load the window layout from %s\n", assets.string().c_str());
        return 4;
    }

    app.set_reduce_motion(!system_animations_enabled());
    HeroPainter hero(renderer, backend.art_dir());
    hero.load(false);
    BackdropPainter backdrop(renderer);
    backdrop.set_cached(is_software(renderer));   // no GPU: the window-sized pictures are stretched once, not every frame
    backdrop.load(kit_dir);
    if (is_software(renderer)) app.set_fog_interval_ms(200);   // and the fog moves at 5 frames a second there
    std::error_code kec;
    app.set_art_present(fs::exists(kit_dir / "brand.png", kec));
    CoreUpdatesOptions uo;
    uo.current_version = kAppVersion;
    uo.program_dir = program_dir;
#ifdef _WIN32
    uo.exe = bo.exe_path;
#endif
    if (const std::string s = args.get("--update-test-server"); updates::valid_test_base(s)) uo.server.test_base = s;   // loopback only
    uo.relaunch = relaunch_args(argv8);
    CoreUpdates self_update(std::move(uo));
    app.set_updates(&self_update);
    app.set_offer_update(true);
    app.set_offer_nexus(true);
    app.start();
    app.set_maximized((SDL_GetWindowFlags(window) & SDL_WINDOW_MAXIMIZED) != 0);
    if (updated || undone) app.show_update_result(updated);
    bool confirm_start = args.has("--after-update");
    double tidy_at = now_seconds() + 10;
    // a second copy hands links over through the mailbox; the event wakes this loop (links left by an earlier crash too)
    inbox.listen([nxm_event] {
        SDL_Event e{};
        e.type = nxm_event;
        SDL_PushEvent(&e);
    });
    if (args.has("--nxm")) app.on_nxm_link(args.get("--nxm"));
    for (const std::string& l : backend.take_nxm_links()) app.on_nxm_link(l);

    std::vector<SDL_Gamepad*> pads;
    int gp_count = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&gp_count);
    for (int i = 0; i < gp_count; ++i)
        if (SDL_Gamepad* g = SDL_OpenGamepad(ids[i])) pads.push_back(g);
    SDL_free(ids);

    FramePainter painter(renderer, render, ctx, hero, backdrop);
    bool running = true, repaint = true, ui_dirty = true;
    double last = now_seconds();
    while (running) {
        // sleep until something needs us: an event, the next timed thing, or forever
        const int wait = loop_wait_ms(app, hero, now_seconds());
        SDL_Event ev;
        bool got = wait < 0 ? SDL_WaitEvent(&ev) : SDL_WaitEventTimeout(&ev, wait);
        while (got) {
            repaint = true;
            ui_dirty = true;
            switch (ev.type) {
                case SDL_EVENT_QUIT: running = false; break;
                case SDL_EVENT_WINDOW_CLOSE_REQUESTED: running = false; break;
                case SDL_EVENT_DISPLAY_USABLE_BOUNDS_CHANGED:
                case SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED: keep_window_on_screen(window, scale); break;   // the taskbar moved, the resolution changed
                case SDL_EVENT_WINDOW_RESIZED:
                case SDL_EVENT_WINDOW_MAXIMIZED:
                case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
                case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED: {
                    SDL_GetWindowSizeInPixels(window, &pw, &ph);
                    const float s = SDL_GetWindowDisplayScale(window);
                    if (s > 0.5f) scale = s;
                    keep_window_on_screen(window, scale);
                    if (pw > 0 && ph > 0) ui_scale = fit_ui_scale(scale, pw, ph);
                    hit.scale = ui_scale;
                    ctx->SetDensityIndependentPixelRatio(ui_scale);
                    ctx->SetDimensions(Rml::Vector2i(pw, ph));
                    app.set_maximized((SDL_GetWindowFlags(window) & SDL_WINDOW_MAXIMIZED) != 0);
                    ctx->Update();
                    app.rebuild_nav();
                    break;
                }
                case SDL_EVENT_WINDOW_FOCUS_LOST:
                    if (!app.nexus_window_open() && !app.state().viewer.playing) SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "0");
                    [[fallthrough]];
                case SDL_EVENT_WINDOW_MINIMIZED:
                case SDL_EVENT_WINDOW_HIDDEN: app.set_window_active(false); break;   // the fog stands still while nobody looks
                case SDL_EVENT_WINDOW_FOCUS_GAINED:
                case SDL_EVENT_WINDOW_RESTORED:
                case SDL_EVENT_WINDOW_SHOWN:
                    keep_window_on_screen(window, scale);
                    app.set_reduce_motion(!system_animations_enabled());   // the player may have changed the Windows setting meanwhile
                    app.set_window_active(true);
                    if (ev.type != SDL_EVENT_WINDOW_SHOWN) app.raise_nexus_window();   // the download window is never left behind
                    break;
                case SDL_EVENT_DROP_BEGIN: app.on_drop_begin(); break;
                case SDL_EVENT_DROP_COMPLETE: app.on_drop_end(); break;
                case SDL_EVENT_DROP_FILE:
                    if (ev.drop.data) app.on_drop_file(ev.drop.data);
                    break;
                default:
                    if ((ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || (ev.type == SDL_EVENT_GAMEPAD_AXIS_MOTION && std::abs(int(ev.gaxis.value)) > 6000)) && !program_in_front(window)) break;   // letting go always counts
                    if (route_input(app, ctx, window, renderer, pads, ev)) break;   // keyboard, mouse, controller
                    if (ev.type == wake_event) break;   // the worker finished something; update() below picks it up
                    if (ev.type == nxm_event) {         // a second copy of the program handed over a Nexus download link
                        for (const std::string& l : backend.take_nxm_links()) app.on_nxm_link(l);
                        break;
                    }
                    RmlSDL::InputEventHandler(ctx, window, ev);
                    break;
            }
            got = SDL_PollEvent(&ev);
        }

        const double now = now_seconds();
        const double dt = std::min(0.25, now - last);
        last = now;
        const bool ui_changed = app.update(dt);
        if (reload_hero.exchange(false)) {   // the first-run extraction just made the header pictures
            hero.reset();
            hero.load(false);
            // the game's files may be known now: cut the interface kit from them and let RmlUi read the pictures again
            ensure_kit(game_usrdir(), kit_dir, args.get("--kit") == "fallback");
            Rml::ReleaseTextures();
            backdrop.load(kit_dir);
            app.set_art_present(fs::exists(kit_dir / "brand.png", kec));
            repaint = true;
            ui_dirty = true;
        }
        repaint = ui_changed || repaint;
        ui_dirty = ui_dirty || ui_changed;
        repaint = hero.update(now) || repaint;
        if (app.fog_running()) {   // the fog moves under the interface: a repaint, not a new interface picture
            backdrop.advance(dt, true);
            repaint = true;
        }
        if (repaint) {
            painter.paint(pw, ph, scale, ui_dirty);
            SDL_RenderPresent(renderer);
            repaint = false;
            if (confirm_start) {   // the window is up and drawn: the updater may keep this version
                confirm_start = false;
                updates::mark_started(program_dir, kAppVersion);
                tidy_at = now + 10;
            }
        }
        if (tidy_at > 0 && now > tidy_at && !app.state().upd.busy) tidy_at = updates::clean_up(program_dir) ? 0 : now + 10;
    }

    app.cancel_all_jobs();
    app.detach();
    Rml::Shutdown();
    painter.release();
    backdrop.reset();
    for (SDL_Gamepad* g : pads) SDL_CloseGamepad(g);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
