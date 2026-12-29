// SPDX-License-Identifier: MIT
// The approved mockup (colours, Old Standard TT, sizes in device-independent pixels) drawn with GDI.
#include "ui/nexus_chrome.hpp"

#ifdef _WIN32
#include <algorithm>
#include <cmath>
#include <vector>

#include "desmm/util.hpp"
#include "ui/image_decode.hpp"
#include "ui/nexus_window_logic.hpp"
#include "ui/nexus_window_win32.hpp"

namespace desmm::ui {

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}

std::string narrow(const wchar_t* s) {
    if (!s || !*s) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, s, -1, nullptr, 0, nullptr, nullptr);
    std::string out(size_t(n > 0 ? n - 1 : 0), '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, s, -1, out.data(), n, nullptr, nullptr);
    return out;
}

namespace {

constexpr COLORREF rgb(unsigned hex) { return RGB((hex >> 16) & 255, (hex >> 8) & 255, hex & 255); }
constexpr COLORREF kText = rgb(0xcfc4a6), kBright = rgb(0xefe3c6), kMuted = rgb(0xa39a83), kWaiting = rgb(0xe2b765), kDone = rgb(0xa4bd76),
                   kFailed = rgb(0xe08b80), kHeader = rgb(0x15151a), kNav = rgb(0x101014), kFoot = rgb(0x0d0d12), kLine = rgb(0x4b4136),
                   kLineSoft = rgb(0x2c2923), kDivider = rgb(0x38342c), kButton = rgb(0x2a2922), kButtonDown = rgb(0x39372c),
                   kButtonLine = rgb(0x7d7455), kAddress = rgb(0x08080a), kBarLine = rgb(0x4b4538), kBarFill = rgb(0xa8453f);

void fill(HDC dc, const RECT& r, COLORREF c) {
    SetDCBrushColor(dc, c);
    FillRect(dc, &r, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}

void frame(HDC dc, const RECT& r, COLORREF c, int thick) {
    fill(dc, {r.left, r.top, r.right, r.top + thick}, c);
    fill(dc, {r.left, r.bottom - thick, r.right, r.bottom}, c);
    fill(dc, {r.left, r.top, r.left + thick, r.bottom}, c);
    fill(dc, {r.right - thick, r.top, r.right, r.bottom}, c);
}

SIZE measure(HDC dc, HFONT font, const std::string& text) {
    const std::wstring w = widen(text);
    SelectObject(dc, font);
    SIZE s{};
    GetTextExtentPoint32W(dc, w.c_str(), int(w.size()), &s);
    return s;
}

int wrapped_height(HDC dc, HFONT font, const std::string& text, int width) {
    const std::wstring w = widen(text);
    SelectObject(dc, font);
    RECT r{0, 0, width, 0};
    DrawTextW(dc, w.c_str(), int(w.size()), &r, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    return r.bottom;
}

void text(HDC dc, HFONT font, COLORREF color, const std::string& s, RECT r, UINT flags) {
    const std::wstring w = widen(s);
    SelectObject(dc, font);
    SetTextColor(dc, color);
    SetBkMode(dc, TRANSPARENT);
    DrawTextW(dc, w.c_str(), int(w.size()), &r, flags | DT_NOPREFIX);
}

}  // namespace

Chrome::Chrome(const std::filesystem::path& fonts_dir) : icons_(fonts_dir.parent_path() / "icons") {
    for (const char* f : {"OldStandard-Regular.ttf", "OldStandard-Bold.ttf"}) AddFontResourceExW((fonts_dir / f).c_str(), FR_PRIVATE, nullptr);
    set_scale(1.f);
}

Chrome::~Chrome() { release_fonts(); }

void Chrome::release_fonts() {
    for (HFONT* f : {&title_, &body_, &row_, &small_, &bold_, &button_}) {
        if (*f) DeleteObject(*f);
        *f = nullptr;
    }
}

void Chrome::set_scale(float scale) {
    scale = std::max(0.5f, std::min(4.f, scale));
    if (scale == scale_) return;
    scale_ = scale;
    release_fonts();
    auto font = [this](int dip, int weight) {
        return CreateFontW(-px(dip), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                           DEFAULT_PITCH, L"Old Standard TT");
    };
    title_ = font(21, FW_BOLD);
    body_ = font(15, FW_NORMAL);
    row_ = font(14, FW_NORMAL);
    small_ = font(13, FW_NORMAL);
    bold_ = font(14, FW_BOLD);
    button_ = font(15, FW_NORMAL);
}

namespace {
struct ButtonSpec {
    std::string NexusView::*text;
    const char* icon;
};
const ButtonSpec kButtons[Chrome::kCount] = {{&NexusView::back, "back"}, {&NexusView::reload, "refresh"}, {&NexusView::open_browser, "globe"}, {&NexusView::close, "x"},
                                            {&NexusView::ask_keep, nullptr}, {&NexusView::ask_stop, nullptr}};
constexpr int kGlyph = 20, kIcon = 15, kChip = 11;
}  // namespace

const Chrome::Mask& Chrome::mask(const std::string& name) const {
    const auto [it, fresh] = masks_.try_emplace(name);
    if (fresh) {
        DecodedImage img;
        if (decode_image_file(icons_ / (name + ".png"), img) && img.w == img.h) {
            it->second.size = img.w;
            for (size_t i = 3; i < img.rgba.size(); i += 4) it->second.alpha.push_back(img.rgba[i]);
        }
    }
    return it->second;
}

// A white icon in another colour and size, over what is already there.
void Chrome::stamp(HDC dc, const std::string& name, int x, int y, int size, COLORREF color) const {
    const Mask& m = mask(name);
    if (!m.size || size <= 0) return;
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = size;
    bi.bmiHeader.biHeight = -size;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HDC mem = CreateCompatibleDC(dc);
    HBITMAP bmp = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (bmp) {
        auto* out = static_cast<uint8_t*>(bits);
        constexpr int kSub = 4;   // samples each way in one pixel
        const auto at = [&](int px_, int py_) { return float(m.alpha[size_t(std::clamp(py_, 0, m.size - 1)) * size_t(m.size) + size_t(std::clamp(px_, 0, m.size - 1))]); };
        for (int j = 0; j < size; ++j)
            for (int i = 0; i < size; ++i) {
                float sum = 0;
                for (int s = 0; s < kSub * kSub; ++s) {
                    const float u = (float(i) + (float(s % kSub) + 0.5f) / kSub) * float(m.size) / float(size) - 0.5f;
                    const float v = (float(j) + (float(s / kSub) + 0.5f) / kSub) * float(m.size) / float(size) - 0.5f;
                    const int u0 = int(std::floor(u)), v0 = int(std::floor(v));
                    const float fu = u - float(u0), fv = v - float(v0);
                    sum += (at(u0, v0) * (1 - fu) + at(u0 + 1, v0) * fu) * (1 - fv) + (at(u0, v0 + 1) * (1 - fu) + at(u0 + 1, v0 + 1) * fu) * fv;
                }
                const int a = std::clamp(int(sum / (kSub * kSub) + 0.5f), 0, 255);
                uint8_t* p = out + (size_t(j) * size_t(size) + size_t(i)) * 4;
                p[0] = uint8_t(GetBValue(color) * a / 255);
                p[1] = uint8_t(GetGValue(color) * a / 255);
                p[2] = uint8_t(GetRValue(color) * a / 255);
                p[3] = uint8_t(a);
            }
        GdiFlush();
        HGDIOBJ old = SelectObject(mem, bmp);
        const BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
        AlphaBlend(dc, x, y, size, size, mem, 0, 0, size, size, blend);
        SelectObject(mem, old);
        DeleteObject(bmp);
    }
    DeleteDC(mem);
}

void Chrome::pad_glyph(HDC dc, const NexusView& v, Pad p, int x, int middle) const {
    const int size = px(kGlyph), top = middle - size / 2;
    const bool stick = p == Pad::LeftStick || p == Pad::RightStick;
    stamp(dc, "pad_disc", x, top, size, stick ? kMuted : rgb(0x0b0a09));
    if (stick) stamp(dc, "pad_disc", x + std::max(1, px(1)), top + std::max(1, px(1)), size - 2 * std::max(1, px(1)), rgb(0x1d1b17));
    if (!stick && v.pad == "ps") {
        const char* name = p == Pad::South ? "pad_cross" : p == Pad::East ? "pad_circle" : p == Pad::West ? "pad_square" : "pad_triangle";
        return stamp(dc, name, x, top, size, p == Pad::South ? rgb(0x7ba0dc) : p == Pad::East ? rgb(0xe0605a) : p == Pad::West ? rgb(0xd98bb8) : rgb(0x6fc2a0));
    }
    const char* letter = p == Pad::South ? "A" : p == Pad::East ? "B" : p == Pad::West ? "X" : p == Pad::North ? "Y" : p == Pad::LeftStick ? "L" : "R";
    const COLORREF c = p == Pad::South ? rgb(0x8fc27a) : p == Pad::East ? rgb(0xe0705f) : p == Pad::West ? rgb(0x6fa8dc) : p == Pad::North ? rgb(0xe6c35a) : kText;
    text(dc, stick ? small_ : bold_, c, letter, {x, top, x + size, top + size}, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
}

int Chrome::button_width(HDC dc, const NexusView& v, int which) const {
    // with a controller its button says which one it is, and the icon would only say it again
    const bool glyph = !v.pad.empty() && kPads[which] != Pad::None;
    return int(measure(dc, which < 2 ? row_ : button_, v.*kButtons[which].text).cx) + 2 * px(which < 2 ? kChip : 14) + (glyph ? px(kGlyph + 8) : kButtons[which].icon ? px(kIcon + 8) : 0);
}

int Chrome::hints_width(HDC dc, const NexusView& v) const {
    int w = 0;
    for (const std::string* t : {&v.hint_move, &v.hint_click, &v.hint_scroll})
        if (!t->empty()) w += (w ? px(22) : 0) + px(kGlyph) + px(7) + int(measure(dc, button_, *t).cx);
    return w;
}

Chrome::Layout Chrome::layout(HDC dc, const NexusView& v, int width, int height) const {
    Layout l;
    const int pad = px(20), line = px(24);

    // the list on the right: as wide as its longest row, never more than half the window
    int rows_w = px(300);
    for (const NexusRow& r : v.rows) rows_w = std::max(rows_w, int(measure(dc, row_, r.name).cx + measure(dc, row_, r.state).cx) + px(18 + 20));
    rows_w = std::min(rows_w, width / 2);
    const int rows_h = int(v.rows.size()) * line;
    const int left_w = std::max(px(120), width - 2 * pad - rows_w - px(22));

    const int heading_h = wrapped_height(dc, title_, v.heading, left_w);
    const int sub_h = wrapped_height(dc, body_, v.sub, left_w);
    const int bar_h = v.progress >= 0 ? px(9) + px(6) : 0;
    const int left_h = heading_h + sub_h + bar_h;
    const int inner = std::max(left_h, rows_h);
    const int header_h = inner + px(28);
    l.header = {0, 0, width, header_h};
    int y = px(14) + (inner - left_h) / 2;
    l.heading = {pad, y, pad + left_w, y + heading_h};
    l.sub = {pad, l.heading.bottom, pad + left_w, l.heading.bottom + sub_h};
    if (v.progress >= 0) l.bar = {pad, l.sub.bottom + px(9), pad + std::min(px(420), left_w), l.sub.bottom + px(15)};
    const int rows_y = px(14) + (inner - rows_h) / 2;
    l.rows = {width - pad - rows_w, rows_y, width - pad, rows_y + rows_h};

    const int small_h = px(26), nav_h = small_h + px(16);
    l.nav = {0, l.header.bottom, width, l.header.bottom + nav_h};
    const int ny = l.nav.top + px(8);
    const int back_w = button_width(dc, v, 0), reload_w = button_width(dc, v, 1);
    l.back = {pad, ny, pad + back_w, ny + small_h};
    l.reload = {l.back.right + px(12), ny, l.back.right + px(12) + reload_w, ny + small_h};
    l.address = {l.reload.right + px(12), ny, width - pad, ny + small_h};

    const int button_h = px(33), foot_h = button_h + px(24);
    l.footer = {0, height - foot_h, width, height};
    const int by = l.footer.top + px(12);
    const int open_w = button_width(dc, v, 2), close_w = button_width(dc, v, 3);
    l.close = {width - pad - close_w, by, width - pad, by + button_h};
    l.open = {l.close.left - px(12) - open_w, by, l.close.left - px(12), by + button_h};
    l.premium = {pad, by, l.open.left - px(16), by + button_h};   // the left: how the controller points and clicks, or the note
    if (!v.pad.empty() && !v.asking()) {   // with a controller, Close stands with the other controller hints
        l.open = {width - pad - open_w, by, width - pad, by + button_h};
        const int hints = hints_width(dc, v) + px(4);
        l.premium.right = pad + hints;
        l.close = {l.premium.right + px(18), by, l.premium.right + px(18) + close_w, by + button_h};
        if (l.close.right > l.open.left - px(12)) l.fits = false;
    }
    l.page = {0, l.nav.bottom, width, std::max(l.nav.bottom, l.footer.top)};

    if (v.asking()) {
        const int in = px(28), keep_w = button_width(dc, v, 4), stop_w = button_width(dc, v, 5);
        const int w = std::min(width - 2 * pad, std::max(px(560), keep_w + stop_w + px(12) + 2 * in)), tw = w - 2 * in;
        const int title_h = wrapped_height(dc, title_, v.ask_title, tw), name_h = wrapped_height(dc, bold_, v.ask_name, tw), body_h = wrapped_height(dc, body_, v.ask_body, tw);
        const int h = in + title_h + px(12) + name_h + px(6) + body_h + px(22) + button_h + in;
        const int x = (width - w) / 2, top = int(l.page.top) + (int(l.page.bottom - l.page.top) - h) / 2;
        l.panel = {x, top, x + w, top + h};
        l.ask_title = {x + in, top + in, x + in + tw, top + in + title_h};
        l.ask_name = {x + in, l.ask_title.bottom + px(12), x + in + tw, l.ask_title.bottom + px(12) + name_h};
        l.ask_body = {x + in, l.ask_name.bottom + px(6), x + in + tw, l.ask_name.bottom + px(6) + body_h};
        const int ay = l.ask_body.bottom + px(22);
        l.keep = {x + in, ay, x + in + keep_w, ay + button_h};
        l.stop = {l.keep.right + px(12), ay, l.keep.right + px(12) + stop_w, ay + button_h};
        if (l.panel.top < l.page.top || l.panel.bottom > l.page.bottom || l.stop.right > l.panel.right - in) l.fits = false;
    }

    // for the tests: nothing cut off
    const int note_w = std::max(0L, l.premium.right - l.premium.left);
    for (const NexusRow& r : v.rows)
        if (measure(dc, row_, r.name).cx + measure(dc, row_, r.state).cx + px(18) > rows_w - px(20)) l.fits = false;
    if ((v.pad.empty() ? wrapped_height(dc, small_, v.premium, std::max(1, note_w)) > button_h : hints_width(dc, v) > note_w) || l.page.bottom - l.page.top < px(240)) l.fits = false;
    return l;
}

void Chrome::paint(HDC dc, const Layout& l, const NexusView& v, const std::string& address) const {
    const int one = std::max(1, px(1));
    fill(dc, l.header, kHeader);
    fill(dc, {0, l.header.bottom - one, l.header.right, l.header.bottom}, kLine);
    text(dc, title_, kBright, v.heading, l.heading, DT_WORDBREAK);
    text(dc, body_, v.warning ? kWaiting : kText, v.sub, l.sub, DT_WORDBREAK);
    if (v.progress >= 0) {
        fill(dc, l.bar, kButton);
        frame(dc, l.bar, kBarLine, one);
        RECT f{l.bar.left + one, l.bar.top + one, l.bar.right - one, l.bar.bottom - one};
        f.right = f.left + int(float(f.right - f.left) * std::min(1.f, v.progress));
        fill(dc, f, kBarFill);
    }
    fill(dc, {l.rows.left, px(14), l.rows.left + one, l.header.bottom - px(14)}, kDivider);
    RECT row{l.rows.left + px(20), l.rows.top, l.rows.right, l.rows.top + px(24)};
    for (const NexusRow& r : v.rows) {
        const COLORREF tone = r.tone == RowTone::Waiting ? kWaiting : r.tone == RowTone::Done ? kDone : r.tone == RowTone::Failed ? kFailed : kMuted;
        const int state_w = int(measure(dc, row_, r.state).cx);
        RECT name = row;
        name.right = std::max(name.left, row.right - state_w - (state_w ? px(18) : 0));
        text(dc, row_, kText, r.name, name, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
        text(dc, row_, tone, r.state, row, DT_SINGLELINE | DT_VCENTER | DT_RIGHT);
        OffsetRect(&row, 0, px(24));
    }

    fill(dc, l.nav, kNav);
    fill(dc, {0, l.nav.bottom - one, l.nav.right, l.nav.bottom}, kLineSoft);
    fill(dc, l.address, kAddress);
    frame(dc, l.address, kDivider, one);
    Address a;
    if (parse_address(address, a)) {   // the real host, in bold
        RECT r{l.address.left + px(12), l.address.top, l.address.right - px(8), l.address.bottom};
        const std::string scheme = a.scheme + "://";
        text(dc, row_, kText, scheme, r, DT_SINGLELINE | DT_VCENTER);
        r.left += measure(dc, row_, scheme).cx;
        const std::string host = a.port.empty() ? a.host : a.host + ":" + a.port;
        // a host too long for the line keeps its end, the part that says whose it is
        std::string shown = host;
        while (shown.size() > 8 && measure(dc, bold_, shown == host ? shown : "\xE2\x80\xA6" + shown).cx > r.right - r.left) shown.erase(0, 1);
        text(dc, bold_, kBright, shown == host ? shown : "\xE2\x80\xA6" + shown, r, DT_SINGLELINE | DT_VCENTER);
    }

    if (v.asking()) {
        fill(dc, l.page, rgb(0x08080a));
        fill(dc, l.panel, kHeader);
        frame(dc, l.panel, kButtonLine, std::max(1, px(2)));
        text(dc, title_, kBright, v.ask_title, l.ask_title, DT_WORDBREAK);
        text(dc, bold_, kBright, v.ask_name, l.ask_name, DT_WORDBREAK);
        text(dc, body_, kText, v.ask_body, l.ask_body, DT_WORDBREAK);
    }

    fill(dc, l.footer, kFoot);
    fill(dc, {0, l.footer.top, l.footer.right, l.footer.top + one}, kLine);
    if (!v.pad.empty()) {   // how the controller points and clicks, in place of the note about Premium
        const Pad pads[3] = {Pad::LeftStick, Pad::South, Pad::RightStick};
        const std::string* texts[3] = {&v.hint_move, &v.hint_click, &v.hint_scroll};
        int x = l.premium.left;
        for (int i = 0; i < 3; ++i) {
            if (texts[i]->empty()) continue;
            pad_glyph(dc, v, pads[i], x, (l.premium.top + l.premium.bottom) / 2);
            x += px(kGlyph) + px(7);
            const int w = int(measure(dc, button_, *texts[i]).cx);
            text(dc, button_, kBright, *texts[i], {x, l.premium.top, x + w + px(2), l.premium.bottom}, DT_SINGLELINE | DT_VCENTER);
            x += w + px(22);
        }
    } else if (l.premium.right > l.premium.left) {
        RECT r = l.premium;
        const int h = wrapped_height(dc, small_, v.premium, r.right - r.left);
        r.top += std::max(0, (int(r.bottom - r.top) - h) / 2);
        r.bottom = r.top + h;
        text(dc, small_, kMuted, v.premium, r, DT_WORDBREAK);
    }
}

SIZE Chrome::card_size(HDC dc, const NexusView& v) const {
    const int text_w = std::max(int(measure(dc, title_, v.card_move).cx), int(measure(dc, title_, v.card_click).cx));
    return {px(28) * 2 + px(kGlyph) + px(14) + text_w, px(20) * 2 + px(34) * 2};
}

void Chrome::paint_card(HDC dc, const RECT& r, const NexusView& v) const {
    fill(dc, r, kHeader);
    frame(dc, r, kButtonLine, std::max(1, px(2)));
    int y = int(r.top) + px(20);
    for (const auto& [pad, line] : {std::pair<Pad, const std::string*>{Pad::LeftStick, &v.card_move}, {Pad::South, &v.card_click}}) {
        pad_glyph(dc, v, pad, int(r.left) + px(28), y + px(17));
        text(dc, title_, kBright, *line, {r.left + px(28) + px(kGlyph) + px(14), y, r.right, y + px(34)}, DT_SINGLELINE | DT_VCENTER);
        y += px(34);
    }
}

void Chrome::button(HDC dc, const RECT& r, const NexusView& v, int which, bool focused, bool pressed) const {
    const bool idle = which == 0 && !v.can_back;   // no page before this one
    fill(dc, r, which == 5 ? rgb(pressed ? 0x6a201c : 0x4a1512) : pressed ? kButtonDown : kButton);
    frame(dc, r, focused ? kWaiting : kButtonLine, focused ? std::max(2, px(2)) : std::max(1, px(1)));
    int x = int(r.left) + px(which < 2 ? kChip : 14);
    const int middle = int(r.top + r.bottom) / 2, icon = px(kIcon);
    if (!v.pad.empty() && kPads[which] != Pad::None) {
        pad_glyph(dc, v, kPads[which], x, middle);
        x += px(kGlyph + 8);
    } else if (kButtons[which].icon) {
        stamp(dc, kButtons[which].icon, x, middle - icon / 2, icon, idle ? kMuted : kText);
        x += icon + px(8);
    }
    text(dc, which < 2 ? row_ : button_, idle ? kMuted : kBright, v.*kButtons[which].text, {x, r.top, r.right, r.bottom}, DT_SINGLELINE | DT_VCENTER);
}

ChromeImage render_nexus_chrome(const NexusView& view, const std::string& address, int width, int height, float scale,
                                const std::filesystem::path& fonts_dir, const std::string& page_note, bool card) {
    ChromeImage out;
    Chrome chrome(fonts_dir);
    chrome.set_scale(scale);
    HDC screen = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(screen);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = width;
    bi.bmiHeader.biHeight = -height;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (bmp) {
        HGDIOBJ old = SelectObject(dc, bmp);
        const Chrome::Layout l = chrome.layout(dc, view, width, height);
        chrome.paint(dc, l, view, address);
        const RECT* rects[Chrome::kCount] = {&l.back, &l.reload, &l.open, &l.close, &l.keep, &l.stop};
        for (int i = view.asking() ? 4 : 0; i < (view.asking() ? 6 : 4); ++i) chrome.button(dc, *rects[i], view, i, i == 4, false);
        if (!view.asking()) fill(dc, l.page, rgb(0xe9e9ec));
        HFONT note = CreateFontW(-chrome.px(16), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Segoe UI");
        const int h = wrapped_height(dc, note, page_note, width - chrome.px(40));
        const int top = int(l.page.top + (l.page.bottom - l.page.top - h) / 2);
        if (!view.asking()) text(dc, note, rgb(0x55555c), page_note, {chrome.px(20), top, width - chrome.px(20), top + h}, DT_WORDBREAK | DT_CENTER);
        if (card) {   // see-through, as in the window: drawn apart and laid over the page
            const SIZE sz = chrome.card_size(dc, view);
            HDC mem = CreateCompatibleDC(dc);
            HBITMAP cb = CreateCompatibleBitmap(screen, sz.cx, sz.cy);
            HGDIOBJ was = SelectObject(mem, cb);
            chrome.paint_card(mem, {0, 0, sz.cx, sz.cy}, view);
            const int x = (width - sz.cx) / 2, y = int(l.page.top + l.page.bottom - sz.cy) / 2;
            AlphaBlend(dc, x, y, sz.cx, sz.cy, mem, 0, 0, sz.cx, sz.cy, BLENDFUNCTION{AC_SRC_OVER, 0, kCardAlpha, 0});
            SelectObject(mem, was);
            DeleteObject(cb);
            DeleteDC(mem);
        }
        GdiFlush();
        out.width = width;
        out.height = height;
        out.fits = l.fits && (!card || chrome.card_size(dc, view).cx < width);
        out.rgba.resize(size_t(width) * size_t(height) * 4);
        const uint8_t* p = static_cast<const uint8_t*>(bits);
        for (size_t i = 0; i < out.rgba.size(); i += 4) {
            out.rgba[i] = p[i + 2];
            out.rgba[i + 1] = p[i + 1];
            out.rgba[i + 2] = p[i];
            out.rgba[i + 3] = 255;
        }
        SelectObject(dc, old);
        DeleteObject(note);
        DeleteObject(bmp);
    }
    DeleteDC(dc);
    ReleaseDC(nullptr, screen);
    return out;
}

}  // namespace desmm::ui
#endif
