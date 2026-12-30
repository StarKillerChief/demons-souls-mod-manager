// SPDX-License-Identifier: MIT
// How large the window may be on the monitor it is on, and how large the interface is drawn in it. The window is never larger than the
// free area of the screen (without the taskbar), and an interface that does not fit is drawn smaller, never cut.
#pragma once

#include <algorithm>
#include <cmath>

namespace desmm::ui {

constexpr int kDefaultW = 1180, kDefaultH = 780;   // the restored (not maximized) window, before the display scale
constexpr int kMinW = 1060, kMinH = 680;           // the smallest interface everything fits in

struct WindowFit {
    int w = 0, h = 0;           // the restored window
    int min_w = 0, min_h = 0;   // the player cannot make it smaller than this
};

/// `scale`: the display scale of Windows (1.5 = 150%). `free_w`, `free_h`: the screen without the taskbar, in pixels.
inline WindowFit fit_window(float scale, int free_w, int free_h) {
    const auto part = [](int wanted, float s, int free, float most) { return std::max(1, std::min(int(float(wanted) * s), int(float(free) * most))); };
    return {part(kDefaultW, scale, free_w, 0.88f), part(kDefaultH, scale, free_h, 0.88f), part(kMinW, scale, free_w, 0.7f), part(kMinH, scale, free_h, 0.7f)};
}

/// The scale the interface is drawn at in a window of w x h pixels: the display's own, or less when it would not fit. A smaller one goes
/// down in quarters (150%, 125%, 100%), as Windows' own zoom does: letters sit a pixel off the middle of their keys at odd scales.
inline float fit_ui_scale(float display, int w, int h) {
    const float room = std::min(float(w) / float(kMinW), float(h) / float(kMinH));
    if (room >= display) return display;
    return room >= 1.f ? std::floor(room * 4.f) / 4.f : std::max(0.5f, room);
}

}  // namespace desmm::ui
