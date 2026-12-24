// SPDX-License-Identifier: MIT
#include "ui/input.hpp"

#include <algorithm>
#include <cmath>

namespace desmm::ui {

int Repeater::update(float dt) {
    if (!held_) return 0;
    int n = 0;
    t_ += dt;
    while (t_ >= next_ && n < 16) {
        ++n;
        next_ += cur_;
        cur_ = std::max(cfg_.min_interval, cur_ * cfg_.accel);
    }
    return n;
}

bool DeviceTracker::note(const InputEvent& e) {
    Device d = device_;
    PadFamily f = family_;
    switch (e.kind) {
        case InputEvent::Kind::KeyDown:
        case InputEvent::Kind::KeyUp:
        case InputEvent::Kind::MouseMove:
        case InputEvent::Kind::MouseButton:
        case InputEvent::Kind::MouseWheel:
            if (e.kind == InputEvent::Kind::KeyUp) return false;  // releasing a key is not a switch
            d = Device::KeyboardMouse;
            break;
        case InputEvent::Kind::PadAxis:
            if (std::fabs(e.value) < 0.3f) return false;  // stick drift must not steal the device
            d = Device::Controller;
            f = e.family;
            break;
        case InputEvent::Kind::PadDown:
            d = Device::Controller;
            f = e.family;
            break;
        case InputEvent::Kind::PadUp: return false;
        case InputEvent::Kind::PadConnected:
            // Connecting a pad updates the family used for glyphs but does not switch away from the mouse.
            if (f != e.family) { f = e.family; family_ = f; ++gen_; return true; }
            return false;
    }
    if (d == device_ && f == family_) return false;
    device_ = d;
    family_ = f;
    ++gen_;
    return true;
}

GlyphStyle effective_style(GlyphStyle setting, Device device, PadFamily family) {
    if (setting != GlyphStyle::Auto) return setting;
    if (device == Device::KeyboardMouse) return GlyphStyle::KeyboardMouse;
    switch (family) {
        case PadFamily::PS3:
        case PadFamily::PS4:
        case PadFamily::PS5: return GlyphStyle::PlayStation;
        case PadFamily::Nintendo: return GlyphStyle::Nintendo;
        default: return GlyphStyle::Xbox;
    }
}

Glyph glyph_for(UiAction a, GlyphStyle s) {
    struct Row { UiAction a; const char* id; const char* label; };
    static const Row xbox[] = {
        {UiAction::Accept, "xbox_a", "A"}, {UiAction::Back, "xbox_b", "B"}, {UiAction::Context, "xbox_y", "Y"}, {UiAction::Search, "xbox_x", "X"},
        {UiAction::TabPrev, "xbox_lb", "LB"}, {UiAction::TabNext, "xbox_rb", "RB"}, {UiAction::PageUp, "xbox_lt", "LT"}, {UiAction::PageDown, "xbox_rt", "RT"},
        {UiAction::Primary, "xbox_menu", "Menu"}, {UiAction::Select, "xbox_view", "View"},
        {UiAction::Up, "xbox_dpad", "D-pad"}, {UiAction::Down, "xbox_dpad", "D-pad"}, {UiAction::Left, "xbox_dpad", "D-pad"}, {UiAction::Right, "xbox_dpad", "D-pad"}};
    static const Row ps[] = {
        {UiAction::Accept, "ps_cross", "Cross"}, {UiAction::Back, "ps_circle", "Circle"}, {UiAction::Context, "ps_triangle", "Triangle"}, {UiAction::Search, "ps_square", "Square"},
        {UiAction::TabPrev, "ps_l1", "L1"}, {UiAction::TabNext, "ps_r1", "R1"}, {UiAction::PageUp, "ps_l2", "L2"}, {UiAction::PageDown, "ps_r2", "R2"},
        {UiAction::Primary, "ps_options", "Options"}, {UiAction::Select, "ps_share", "Share"},
        {UiAction::Up, "ps_dpad", "D-pad"}, {UiAction::Down, "ps_dpad", "D-pad"}, {UiAction::Left, "ps_dpad", "D-pad"}, {UiAction::Right, "ps_dpad", "D-pad"}};
    static const Row nin[] = {  // positional like the others: Accept = the south button, which Nintendo labels B
        {UiAction::Accept, "nin_b", "B"}, {UiAction::Back, "nin_a", "A"}, {UiAction::Context, "nin_x", "X"}, {UiAction::Search, "nin_y", "Y"},
        {UiAction::TabPrev, "nin_l", "L"}, {UiAction::TabNext, "nin_r", "R"}, {UiAction::PageUp, "nin_zl", "ZL"}, {UiAction::PageDown, "nin_zr", "ZR"},
        {UiAction::Primary, "nin_plus", "+"}, {UiAction::Select, "nin_minus", "-"},
        {UiAction::Up, "nin_dpad", "D-pad"}, {UiAction::Down, "nin_dpad", "D-pad"}, {UiAction::Left, "nin_dpad", "D-pad"}, {UiAction::Right, "nin_dpad", "D-pad"}};
    static const Row kbm[] = {
        {UiAction::Accept, "kbm_enter", "Enter"}, {UiAction::Back, "kbm_esc", "Esc"}, {UiAction::Context, "kbm_r", "R"}, {UiAction::Search, "kbm_f", "F"},
        {UiAction::TabPrev, "kbm_pgup", "PgUp"}, {UiAction::TabNext, "kbm_pgdn", "PgDn"}, {UiAction::PageUp, "kbm_home", "Home"}, {UiAction::PageDown, "kbm_end", "End"},
        {UiAction::Primary, "kbm_ctrl_enter", "Ctrl+Enter"}, {UiAction::Select, "kbm_ctrl_o", "Ctrl+O"},
        {UiAction::Up, "kbm_arrows", "Arrows"}, {UiAction::Down, "kbm_arrows", "Arrows"}, {UiAction::Left, "kbm_arrows", "Arrows"}, {UiAction::Right, "kbm_arrows", "Arrows"}};
    const Row* t = nullptr;
    size_t n = 0;
    switch (s) {
        case GlyphStyle::PlayStation: t = ps; n = sizeof ps / sizeof *ps; break;
        case GlyphStyle::Nintendo: t = nin; n = sizeof nin / sizeof *nin; break;
        case GlyphStyle::KeyboardMouse: t = kbm; n = sizeof kbm / sizeof *kbm; break;
        default: t = xbox; n = sizeof xbox / sizeof *xbox; s = GlyphStyle::Xbox; break;
    }
    for (size_t i = 0; i < n; ++i)
        if (t[i].a == a) return {t[i].id, t[i].label, s};
    return {"none", "", s};
}

void InputRouter::dir_press(UiAction a, std::vector<UiAction>& out) {
    held_dirs_.erase(std::remove(held_dirs_.begin(), held_dirs_.end(), a), held_dirs_.end());
    held_dirs_.push_back(a);
    last_dir_ = a;
    repeater_.press();
    out.push_back(a);
}

void InputRouter::dir_release(UiAction a) {
    held_dirs_.erase(std::remove(held_dirs_.begin(), held_dirs_.end(), a), held_dirs_.end());
    if (held_dirs_.empty()) {
        repeater_.release();
        last_dir_ = UiAction::None;
    } else if (last_dir_ == a) {
        last_dir_ = held_dirs_.back();  // keep repeating the direction still held; timing restarts
        repeater_.press();
    }
}

void InputRouter::update(float dt, std::vector<UiAction>& out) {
    if (last_dir_ == UiAction::None) return;
    for (int i = repeater_.update(dt); i > 0; --i) out.push_back(last_dir_);
}

float stick_scroll_speed(float v) {
    constexpr float dead = 0.18f;
    const float m = std::min(std::fabs(v), 1.f);
    if (m <= dead) return 0.f;
    const float t = (m - dead) / (1.f - dead);
    return std::copysign(0.12f * t + 0.88f * t * t, v);
}

void InputRouter::feed(const InputEvent& e, std::vector<UiAction>& out) {
    tracker_.note(e);
    auto key_action = [](Key k) {
        switch (k) {
            case Key::Up: return UiAction::Up;
            case Key::Down: return UiAction::Down;
            case Key::Left: return UiAction::Left;
            case Key::Right: return UiAction::Right;
            case Key::Enter:
            case Key::Space: return UiAction::Accept;
            case Key::Escape:
            case Key::Backspace: return UiAction::Back;
            case Key::PageUp: return UiAction::TabPrev;
            case Key::PageDown: return UiAction::TabNext;
            case Key::Home: return UiAction::PageUp;
            case Key::End: return UiAction::PageDown;
            case Key::R: return UiAction::Context;
            case Key::F: return UiAction::Search;
            case Key::U: return UiAction::Update;
            default: return UiAction::None;
        }
    };
    auto pad_action = [](PadButton b) {
        switch (b) {
            case PadButton::South: return UiAction::Accept;
            case PadButton::East: return UiAction::Back;
            case PadButton::North: return UiAction::Context;
            case PadButton::West: return UiAction::Search;
            case PadButton::LeftShoulder: return UiAction::TabPrev;
            case PadButton::RightShoulder: return UiAction::TabNext;
            case PadButton::Start: return UiAction::Primary;
            case PadButton::Back: return UiAction::Select;
            case PadButton::LeftStick: return UiAction::Filters;
            case PadButton::RightStick: return UiAction::Fog;
            case PadButton::DpadUp: return UiAction::Up;
            case PadButton::DpadDown: return UiAction::Down;
            case PadButton::DpadLeft: return UiAction::Left;
            case PadButton::DpadRight: return UiAction::Right;
            default: return UiAction::None;
        }
    };
    auto is_dir = [](UiAction a) { return a == UiAction::Up || a == UiAction::Down || a == UiAction::Left || a == UiAction::Right; };
    using K = InputEvent::Kind;
    switch (e.kind) {
        case K::KeyDown: {
            UiAction a = key_action(e.key);
            if (a == UiAction::None) break;
            if (is_dir(a)) dir_press(a, out);
            else out.push_back(a);
            break;
        }
        case K::KeyUp: {
            UiAction a = key_action(e.key);
            if (is_dir(a)) dir_release(a);
            break;
        }
        case K::PadDown: {
            UiAction a = pad_action(e.button);
            if (a == UiAction::None) break;
            if (is_dir(a)) dir_press(a, out);
            else out.push_back(a);
            break;
        }
        case K::PadUp: {
            UiAction a = pad_action(e.button);
            if (is_dir(a)) dir_release(a);
            break;
        }
        case K::PadAxis: {
            if (e.axis == PadAxis::LeftX || e.axis == PadAxis::LeftY) {
                // Stick as four digital directions with hysteresis. LeftY is positive downwards (SDL convention).
                bool neg = e.axis == PadAxis::LeftX ? stick_dir_[2] : stick_dir_[0];
                bool pos = e.axis == PadAxis::LeftX ? stick_dir_[3] : stick_dir_[1];
                bool nneg = neg ? e.value < -release_ : e.value < -press_;
                bool npos = pos ? e.value > release_ : e.value > press_;
                UiAction an = e.axis == PadAxis::LeftX ? UiAction::Left : UiAction::Up;
                UiAction ap = e.axis == PadAxis::LeftX ? UiAction::Right : UiAction::Down;
                int in = e.axis == PadAxis::LeftX ? 2 : 0, ip = in + 1;
                if (nneg && !neg) dir_press(an, out);
                if (!nneg && neg) dir_release(an);
                if (npos && !pos) dir_press(ap, out);
                if (!npos && pos) dir_release(ap);
                stick_dir_[in] = nneg;
                stick_dir_[ip] = npos;
            } else if (e.axis != PadAxis::RightY) {   // the right stick scrolls (App), it is not an action
                int i = e.axis == PadAxis::TriggerLeft ? 0 : 1;
                bool now = trig_[i] ? e.value > release_ : e.value > press_;
                if (now && !trig_[i]) out.push_back(i == 0 ? UiAction::PageUp : UiAction::PageDown);
                trig_[i] = now;
            }
            break;
        }
        default: break;
    }
}

}  // namespace desmm::ui
