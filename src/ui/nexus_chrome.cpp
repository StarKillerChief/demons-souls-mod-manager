// SPDX-License-Identifier: MIT
// The approved mockup (colours, Old Standard TT, sizes in device-independent pixels) drawn with GDI.
#include "ui/nexus_chrome.hpp"

#ifdef _WIN32
#include <algorithm>
#include <vector>

#include "desmm/util.hpp"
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

Chrome::Chrome(const std::filesystem::path& fonts_dir) {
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
    const int back_w = int(measure(dc, row_, v.back).cx) + px(24), reload_w = int(measure(dc, row_, v.reload).cx) + px(24);
    l.back = {pad, ny, pad + back_w, ny + small_h};
    l.reload = {l.back.right + px(12), ny, l.back.right + px(12) + reload_w, ny + small_h};
    l.address = {l.reload.right + px(12), ny, width - pad, ny + small_h};

    const int button_h = px(33), foot_h = button_h + px(24);
    l.footer = {0, height - foot_h, width, height};
    const int by = l.footer.top + px(12);
    const int open_w = int(measure(dc, button_, v.open_browser).cx) + px(32), later_w = int(measure(dc, button_, v.later).cx) + px(32);
    l.open = {pad, by, pad + open_w, by + button_h};
    l.later = {l.open.right + px(12), by, l.open.right + px(12) + later_w, by + button_h};
    l.premium = {l.later.right + px(16), by, width - pad, by + button_h};
    l.page = {0, l.nav.bottom, width, std::max(l.nav.bottom, l.footer.top)};

    // for the tests: nothing cut off
    const int note_w = std::max(0L, l.premium.right - l.premium.left);
    for (const NexusRow& r : v.rows)
        if (measure(dc, row_, r.name).cx + measure(dc, row_, r.state).cx + px(18) > rows_w - px(20)) l.fits = false;
    if (wrapped_height(dc, small_, v.premium, std::max(1, note_w)) > button_h || l.later.right > width - pad || l.page.bottom - l.page.top < px(240)) l.fits = false;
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

    fill(dc, l.footer, kFoot);
    fill(dc, {0, l.footer.top, l.footer.right, l.footer.top + one}, kLine);
    if (l.premium.right > l.premium.left) {
        RECT r = l.premium;
        const int h = wrapped_height(dc, small_, v.premium, r.right - r.left);
        r.top += std::max(0, (int(r.bottom - r.top) - h) / 2);
        r.bottom = r.top + h;
        text(dc, small_, kMuted, v.premium, r, DT_WORDBREAK | DT_RIGHT);
    }
}

void Chrome::button(HDC dc, const RECT& r, const std::string& label, bool focused, bool pressed, bool small_text) const {
    fill(dc, r, pressed ? kButtonDown : kButton);
    frame(dc, r, focused ? kWaiting : kButtonLine, focused ? std::max(2, px(2)) : std::max(1, px(1)));
    text(dc, small_text ? row_ : button_, kBright, label, r, DT_SINGLELINE | DT_VCENTER | DT_CENTER);
}

ChromeImage render_nexus_chrome(const NexusView& view, const std::string& address, int width, int height, float scale,
                                const std::filesystem::path& fonts_dir, const std::string& page_note) {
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
        chrome.button(dc, l.back, view.back, false, false, true);
        chrome.button(dc, l.reload, view.reload, false, false, true);
        chrome.button(dc, l.open, view.open_browser, false, false, false);
        chrome.button(dc, l.later, view.later, false, false, false);
        fill(dc, l.page, rgb(0xe9e9ec));
        HFONT note = CreateFontW(-chrome.px(16), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Segoe UI");
        const int h = wrapped_height(dc, note, page_note, width - chrome.px(40));
        const int top = int(l.page.top + (l.page.bottom - l.page.top - h) / 2);
        text(dc, note, rgb(0x55555c), page_note, {chrome.px(20), top, width - chrome.px(20), top + h}, DT_WORDBREAK | DT_CENTER);
        GdiFlush();
        out.width = width;
        out.height = height;
        out.fits = l.fits;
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
