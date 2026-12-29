// SPDX-License-Identifier: MIT
// Input normalization for the player UI (ADR 0003 section 6.2): raw keyboard / mouse / controller events become UI
// actions, the active device is tracked for hot-switching, and a glyph resolver names the prompt to show.
// No SDL, no RmlUi: the platform layer translates its events into InputEvent.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace desmm::ui {

enum class UiAction { None, Up, Down, Left, Right, Accept, Back, TabPrev, TabNext, PageUp, PageDown, Context, Search, Primary, Select, Update, Filters, Fog };   // Primary = Start / Menu (the screen's main action), Select = View / Back

enum class Device { KeyboardMouse, Controller };
enum class PadFamily { Generic, Xbox, PS3, PS4, PS5, Nintendo };
/// The "Button icons" setting. Auto follows the last used device and the connected controller family.
enum class GlyphStyle { Auto, Xbox, PlayStation, Nintendo, KeyboardMouse };

enum class Key { Other, Up, Down, Left, Right, Enter, Space, Escape, Backspace, Tab, PageUp, PageDown, Home, End, R, F, O, V, U, F5 };
enum class PadButton { South, East, West, North, Back, Start, LeftShoulder, RightShoulder, DpadUp, DpadDown, DpadLeft, DpadRight, LeftStick, RightStick };
enum class PadAxis { LeftX, LeftY, TriggerLeft, TriggerRight, RightY };

struct InputEvent {
    enum class Kind { KeyDown, KeyUp, PadDown, PadUp, PadAxis, MouseMove, MouseButton, MouseWheel, PadConnected };
    Kind kind = Kind::KeyDown;
    Key key = Key::Other;
    PadButton button = PadButton::South;
    PadAxis axis = PadAxis::LeftX;
    float value = 0;  ///< axis -1..1 (triggers 0..1); mouse wheel delta
    PadFamily family = PadFamily::Generic;  ///< for PadConnected and any pad event
    static InputEvent key_down(Key k) { InputEvent e; e.kind = Kind::KeyDown; e.key = k; return e; }
    static InputEvent key_up(Key k) { InputEvent e; e.kind = Kind::KeyUp; e.key = k; return e; }
    static InputEvent pad_down(PadButton b, PadFamily f = PadFamily::Generic) { InputEvent e; e.kind = Kind::PadDown; e.button = b; e.family = f; return e; }
    static InputEvent pad_up(PadButton b, PadFamily f = PadFamily::Generic) { InputEvent e; e.kind = Kind::PadUp; e.button = b; e.family = f; return e; }
    static InputEvent pad_axis(PadAxis a, float v, PadFamily f = PadFamily::Generic) { InputEvent e; e.kind = Kind::PadAxis; e.axis = a; e.value = v; e.family = f; return e; }
    static InputEvent mouse_move() { InputEvent e; e.kind = Kind::MouseMove; return e; }
    static InputEvent mouse_button() { InputEvent e; e.kind = Kind::MouseButton; return e; }
    static InputEvent mouse_wheel(float d) { InputEvent e; e.kind = Kind::MouseWheel; e.value = d; return e; }
    static InputEvent pad_connected(PadFamily f) { InputEvent e; e.kind = Kind::PadConnected; e.family = f; return e; }
};

/// Auto-repeat for held directions: first repeat after `delay`, then every `interval`, shrinking towards
/// `min_interval` by `accel` per repeat (held-direction acceleration, ADR 0003 section 6.2).
struct RepeatConfig {
    float delay = 0.40f;
    float interval = 0.14f;
    float min_interval = 0.05f;
    float accel = 0.92f;
};

class Repeater {
public:
    explicit Repeater(RepeatConfig c = {}) : cfg_(c) {}
    void press() { held_ = true; t_ = 0; next_ = cfg_.delay; cur_ = cfg_.interval; }
    void release() { held_ = false; }
    bool held() const { return held_; }
    /// Number of repeats that fire during `dt` seconds of holding (the initial press is not counted).
    int update(float dt);

private:
    RepeatConfig cfg_;
    bool held_ = false;
    float t_ = 0, next_ = 0, cur_ = 0;
};

/// Tracks the last used device and controller family. `generation()` increments whenever what the glyphs should
/// show may have changed, so the UI refreshes prompts on the next frame.
class DeviceTracker {
public:
    /// Returns true if the active device or controller family changed.
    bool note(const InputEvent& e);
    Device device() const { return device_; }
    PadFamily family() const { return family_; }
    uint32_t generation() const { return gen_; }
    void force_refresh() { ++gen_; }

private:
    Device device_ = Device::KeyboardMouse;
    PadFamily family_ = PadFamily::Generic;
    uint32_t gen_ = 1;
};

struct Glyph {
    std::string id;     ///< stable id the theme can map to art, e.g. "xbox_a", "ps_cross", "kbm_enter"
    std::string label;  ///< placeholder text for the default theme
    GlyphStyle style;   ///< resolved style (never Auto)
};

/// Which style is actually shown for a given setting, device and controller family.
GlyphStyle effective_style(GlyphStyle setting, Device device, PadFamily family);
/// The prompt for an action, e.g. Accept -> "A" (Xbox), "Cross" (PlayStation), "Enter" (keyboard).
Glyph glyph_for(UiAction a, GlyphStyle effective);
/// Prompt for the tab buttons of a tabbed screen ("L1/R1" style) is glyph_for(TabPrev/TabNext).

/// Right stick -> scrolling speed, -1..1: nothing inside the dead zone, slow for a small push, fast for a full one.
float stick_scroll_speed(float v);

/// Turns events into actions. Owns the device tracker and the held-direction repeater.
class InputRouter {
public:
    explicit InputRouter(RepeatConfig rc = {}) : repeater_(rc) {}

    /// Appends the actions caused by the event (in order) to `out`. Mouse events produce none but switch the device.
    void feed(const InputEvent& e, std::vector<UiAction>& out);
    /// Advances time; appends repeated directional actions.
    void update(float dt, std::vector<UiAction>& out);

    DeviceTracker& tracker() { return tracker_; }
    const DeviceTracker& tracker() const { return tracker_; }
    void set_stick_thresholds(float press, float release) { press_ = press; release_ = release; }

private:
    void dir_press(UiAction a, std::vector<UiAction>& out);
    void dir_release(UiAction a);

    DeviceTracker tracker_;
    Repeater repeater_;
    std::vector<UiAction> held_dirs_;  ///< most recent last
    bool stick_dir_[4] = {false, false, false, false};  ///< U D L R from the left stick
    bool trig_[2] = {false, false};
    float press_ = 0.55f, release_ = 0.35f;
    UiAction last_dir_ = UiAction::None;
};

}  // namespace desmm::ui
