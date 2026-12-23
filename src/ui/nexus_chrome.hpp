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
#include <string>

#include "ui/nexus_window.hpp"

namespace desmm::ui {

std::wstring widen(const std::string& s);
std::string narrow(const wchar_t* s);

class Chrome {
public:
    struct Layout {
        RECT header{}, nav{}, page{}, footer{};
        RECT back{}, reload{}, address{}, open{}, later{}, premium{};
        RECT heading{}, sub{}, bar{}, rows{};
        bool fits = true;
    };
    explicit Chrome(const std::filesystem::path& fonts_dir);
    ~Chrome();
    Chrome(const Chrome&) = delete;
    Chrome& operator=(const Chrome&) = delete;

    void set_scale(float scale);
    int px(int dip) const { return int(float(dip) * scale_ + 0.5f); }
    Layout layout(HDC dc, const NexusView& v, int width, int height) const;
    /// Everything but the four buttons and the page.
    void paint(HDC dc, const Layout& l, const NexusView& v, const std::string& address) const;
    void button(HDC dc, const RECT& r, const std::string& text, bool focused, bool pressed, bool small_text) const;

private:
    void release_fonts();
    float scale_ = 0;
    HFONT title_ = nullptr, body_ = nullptr, row_ = nullptr, small_ = nullptr, bold_ = nullptr, button_ = nullptr;
};

}  // namespace desmm::ui
#endif
