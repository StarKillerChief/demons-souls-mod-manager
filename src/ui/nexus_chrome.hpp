// SPDX-License-Identifier: MIT
// Drawing and layout of the Nexus window's own parts (GDI), shared by the window and its snapshot.
#pragma once

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "ui/nexus_window.hpp"

namespace desmm::ui {

std::wstring widen(const std::string& s);
std::string narrow(const wchar_t* s);

class Chrome {
public:
    struct Layout {
        RECT header{}, nav{}, page{}, footer{};
        RECT back{}, reload{}, address{}, open{}, close{}, premium{};
        RECT heading{}, sub{}, bar{}, rows{};
        RECT panel{}, ask_title{}, ask_name{}, ask_body{}, keep{}, stop{};   // the question over the page
        bool fits = true;
    };
    explicit Chrome(const std::filesystem::path& fonts_dir);
    ~Chrome();
    Chrome(const Chrome&) = delete;
    Chrome& operator=(const Chrome&) = delete;

    void set_scale(float scale);
    int px(int dip) const { return int(float(dip) * scale_ + 0.5f); }
    Layout layout(HDC dc, const NexusView& v, int width, int height) const;
    /// Everything but the buttons and the page (the question is drawn in the page's place).
    void paint(HDC dc, const Layout& l, const NexusView& v, const std::string& address) const;
    /// The card that says how the controller points and clicks, shown over the page for a moment.
    SIZE card_size(HDC dc, const NexusView& v) const;
    void paint_card(HDC dc, const RECT& r, const NexusView& v) const;
    static constexpr int kCount = 6;
    /// 0 Back, 1 Reload, 2 Open in my browser, 3 Close, and in the question 4 Go on, 5 Stop: the controller's button (when one is in use; Back has none) or the icon, then the text.
    void button(HDC dc, const RECT& r, const NexusView& v, int which, bool focused, bool pressed) const;

private:
    struct Mask {
        int size = 0;
        std::vector<uint8_t> alpha;
    };
    enum class Pad { South, East, West, North, None, LeftStick, RightStick };
    static constexpr Pad kPads[kCount] = {Pad::None, Pad::West, Pad::North, Pad::East, Pad::East, Pad::None};
    void release_fonts();
    const Mask& mask(const std::string& name) const;
    void stamp(HDC dc, const std::string& name, int x, int y, int size, COLORREF color) const;
    void pad_glyph(HDC dc, const NexusView& v, Pad p, int x, int middle) const;
    int button_width(HDC dc, const NexusView& v, int which) const;
    int hints_width(HDC dc, const NexusView& v) const;
    std::filesystem::path icons_;
    mutable std::map<std::string, Mask> masks_;
    float scale_ = 0;
    HFONT title_ = nullptr, body_ = nullptr, row_ = nullptr, small_ = nullptr, bold_ = nullptr, button_ = nullptr;
};

}  // namespace desmm::ui
#endif
