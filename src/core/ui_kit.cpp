// SPDX-License-Identifier: MIT
// See ui_kit.hpp. The cuts from the game's menu texture pack are listed in docs/ui-kit.md.
#include "desmm/ui_kit.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <sstream>

#include "desmm/util.hpp"

namespace fs = std::filesystem;

namespace desmm::art {

namespace {

constexpr int kKitVersion = 13;   // bumped when the layout or a cut changes: older kits are rebuilt

// --- tiny RGBA toolbox ---------------------------------------------------------------------------------------------------

Image blank(int w, int h) {
    Image i;
    i.w = w;
    i.h = h;
    i.ch = 4;
    i.px.assign(size_t(w) * size_t(h) * 4, 0);
    return i;
}

Image to_rgba(const Image& in) {
    if (in.ch == 4) return in;
    Image o = blank(in.w, in.h);
    for (int y = 0; y < in.h; ++y)
        for (int x = 0; x < in.w; ++x) {
            const uint8_t* s = in.at(x, y);
            uint8_t* d = o.at(x, y);
            d[0] = s[0];
            d[1] = in.ch >= 3 ? s[1] : s[0];
            d[2] = in.ch >= 3 ? s[2] : s[0];
            d[3] = 255;
        }
    return o;
}

/// Copies a rectangle (replaces the destination pixels, alpha included). Anything outside either image is skipped.
void blit(Image& dst, int dx, int dy, const Image& src, int sx, int sy, int w, int h) {
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const int X = dx + x, Y = dy + y, SX = sx + x, SY = sy + y;
            if (X < 0 || Y < 0 || X >= dst.w || Y >= dst.h || SX < 0 || SY < 0 || SX >= src.w || SY >= src.h) continue;
            std::memcpy(dst.at(X, Y), src.at(SX, SY), 4);
        }
}

/// Source-over blend of one straight-alpha pixel.
void plot(Image& im, int x, int y, int r, int g, int b, int a) {
    if (x < 0 || y < 0 || x >= im.w || y >= im.h || a <= 0) return;
    uint8_t* d = im.at(x, y);
    const int da = d[3];
    const int oa = a + da * (255 - a) / 255;
    if (oa <= 0) return;
    d[0] = uint8_t((r * a + d[0] * da * (255 - a) / 255) / oa);
    d[1] = uint8_t((g * a + d[1] * da * (255 - a) / 255) / oa);
    d[2] = uint8_t((b * a + d[2] * da * (255 - a) / 255) / oa);
    d[3] = uint8_t(oa);
}

void fill_rect(Image& im, int x0, int y0, int w, int h, int r, int g, int b, int a = 255) {
    for (int y = y0; y < y0 + h; ++y)
        for (int x = x0; x < x0 + w; ++x) plot(im, x, y, r, g, b, a);
}

/// Fraction of pixels with some alpha: a cut from the wrong place is empty and must not pass for a piece.
double coverage(const Image& im) {
    size_t n = 0;
    for (size_t i = 3; i < im.px.size(); i += 4) n += im.px[i] > 24;
    return im.w * im.h ? double(n) / double(im.w * im.h) : 0;
}

/// Deterministic noise in [0,1).
float hash01(uint32_t x, uint32_t y, uint32_t seed) {
    uint32_t h = x * 374761393u + y * 668265263u + seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return float(h & 0xffffff) / float(0x1000000);
}

float value_noise(float x, float y, uint32_t seed) {
    const int xi = int(std::floor(x)), yi = int(std::floor(y));
    const float fx = x - float(xi), fy = y - float(yi);
    const float sx = fx * fx * (3 - 2 * fx), sy = fy * fy * (3 - 2 * fy);
    const float a = hash01(uint32_t(xi), uint32_t(yi), seed), b = hash01(uint32_t(xi + 1), uint32_t(yi), seed);
    const float c = hash01(uint32_t(xi), uint32_t(yi + 1), seed), d = hash01(uint32_t(xi + 1), uint32_t(yi + 1), seed);
    return (a + (b - a) * sx) + ((c + (d - c) * sx) - (a + (b - a) * sx)) * sy;
}

float fbm(float x, float y, uint32_t seed, int octaves = 5) {
    float v = 0, amp = 0.5f, sum = 0;
    for (int o = 0; o < octaves; ++o) {
        v += amp * value_noise(x, y, seed + uint32_t(o) * 31u);
        sum += amp;
        x *= 2.03f;
        y *= 2.03f;
        amp *= 0.5f;
    }
    return v / sum;
}

int clamp8(float v) { return int(std::min(255.f, std::max(0.f, v))); }

// --- cleaning toolbox for the game cuts (wave 4) ------------------------------------------------------------------------------

/// Per-channel median of a list of values.
uint8_t median_of(std::vector<uint8_t>& v) {
    std::nth_element(v.begin(), v.begin() + std::ptrdiff_t(v.size() / 2), v.end());
    return v[v.size() / 2];
}

/// Every column of `strip` replaced by its median over the rows: a strip for the long left/right sides of a frame. A 9-slice stretches
/// such a strip along the whole side, so any one-off bump on its outer columns would become a long thin line (the stray lines of wave 3).
Image median_down(const Image& strip) {
    Image o = to_rgba(strip);
    std::vector<uint8_t> v(size_t(o.h));
    for (int x = 0; x < o.w; ++x)
        for (int c = 0; c < 4; ++c) {
            for (int y = 0; y < o.h; ++y) v[size_t(y)] = strip.at(x, y)[c];
            const uint8_t m = median_of(v);
            for (int y = 0; y < o.h; ++y) o.at(x, y)[c] = m;
        }
    return o;
}

/// The same for the top/bottom sides: every row replaced by its median over the columns.
Image median_across(const Image& strip) {
    Image o = to_rgba(strip);
    std::vector<uint8_t> v(size_t(o.w));
    for (int y = 0; y < o.h; ++y)
        for (int c = 0; c < 4; ++c) {
            for (int x = 0; x < o.w; ++x) v[size_t(x)] = strip.at(x, y)[c];
            const uint8_t m = median_of(v);
            for (int x = 0; x < o.w; ++x) o.at(x, y)[c] = m;
        }
    return o;
}

/// Removes the slow brightness drift of a texture (a wide moving average along x, and along y when ry > 0) and keeps the overall mean,
/// so two copies of it laid side by side do not show a brightness step. Detail is kept.
Image flatten(const Image& in, int rx, int ry) {
    Image o = to_rgba(in);
    auto pass = [&](bool horizontal, int r) {
        if (r <= 0) return;
        const int n = horizontal ? o.w : o.h, lines = horizontal ? o.h : o.w;
        std::vector<double> ps(size_t(n) + 1);
        Image src = o;
        for (int l = 0; l < lines; ++l)
            for (int c = 0; c < 3; ++c) {
                ps[0] = 0;
                for (int i = 0; i < n; ++i) ps[size_t(i) + 1] = ps[size_t(i)] + (horizontal ? src.at(i, l)[c] : src.at(l, i)[c]);
                const double line_mean = ps[size_t(n)] / double(n);   // each line keeps its own mean: a vertical gradient survives the horizontal pass
                for (int i = 0; i < n; ++i) {
                    const int a = std::max(0, i - r), b = std::min(n, i + r + 1);
                    const double avg = (ps[size_t(b)] - ps[size_t(a)]) / double(b - a);
                    uint8_t& d = horizontal ? o.at(i, l)[c] : o.at(l, i)[c];
                    d = uint8_t(clamp8(float(double(d) - avg + line_mean)));
                }
            }
    };
    pass(true, rx);
    pass(false, ry);
    return o;
}

/// Makes `in` wrap around horizontally without a seam: the last `b` columns are cross-faded into the first `b`, and the picture is `b`
/// narrower. (The same along y for `seamless_y`.) The cross-fade is a plain linear blend of the two overlapping pieces of the texture.
Image seamless_x(const Image& in, int b) {
    const Image s = to_rgba(in);
    const int P = s.w - b;
    Image o = blank(P, s.h);
    for (int y = 0; y < s.h; ++y)
        for (int x = 0; x < P; ++x)
            for (int c = 0; c < 4; ++c) {
                if (x >= b) o.at(x, y)[c] = s.at(x, y)[c];
                else {
                    const float t = float(x) / float(b);   // 0 at the wrap point (continues the last column), 1 where the plain picture starts
                    o.at(x, y)[c] = uint8_t(clamp8(float(s.at(P + x, y)[c]) * (1.f - t) + float(s.at(x, y)[c]) * t + 0.5f));
                }
            }
    return o;
}

/// `in` repeated (not mirrored) to w x h.
Image repeat_to(const Image& in, int w, int h) {
    Image o = blank(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) std::memcpy(o.at(x, y), in.at(x % in.w, y % in.h), 4);
    return o;
}

/// A fine mineral grain (a few grey levels, per pixel, deterministic) over a stone: hides the blockiness that remains after a small
/// texture is enlarged, and gives a clean rendering instead of the compression squares of the original.
Image add_grain(Image im, float amp, uint32_t seed) {
    for (int y = 0; y < im.h; ++y)
        for (int x = 0; x < im.w; ++x) {
            const float n = (hash01(uint32_t(x), uint32_t(y), seed) - 0.5f) * amp + (value_noise(float(x) * 0.35f, float(y) * 0.35f, seed + 3) - 0.5f) * amp * 0.8f;
            uint8_t* p = im.at(x, y);
            for (int c = 0; c < 3; ++c) p[c] = uint8_t(clamp8(float(p[c]) + n));
        }
    return im;
}

// --- look-alike pieces (ours, no game data) ------------------------------------------------------------------------------

/// A 20 x 20 corner flourish drawn into `im` at (ox, oy), mirrored by (fx, fy). Thin gold-brown, like a small leaf cluster.
void corner_flourish(Image& im, int ox, int oy, bool fx, bool fy, int size) {
    auto P = [&](int x, int y, int r, int g, int b, int a) { plot(im, ox + (fx ? size - 1 - x : x), oy + (fy ? size - 1 - y : y), r, g, b, a); };
    for (int i = 0; i < size; ++i) {   // the two arms of the bracket
        P(i, 1, 125, 98, 52, 230);
        P(1, i, 125, 98, 52, 230);
        if (i < size - 4) {
            P(i, 2, 70, 55, 30, 200);
            P(2, i, 70, 55, 30, 200);
        }
    }
    for (int k = 0; k < 7; ++k) {   // a leaf diamond just inside the corner
        for (int d = -k; d <= k; ++d) {
            if (std::abs(d) + k > 6) continue;
            P(6 + d, 6 + (6 - k) - 3 + k, 150, 118, 60, 210 - k * 14);
        }
    }
    P(4, 4, 190, 150, 80, 255);
    P(5, 5, 190, 150, 80, 255);
}

Image fallback_frame() {   // 64 x 64, corners 20, thin line, transparent middle
    Image im = blank(64, 64);
    const int c = 20;
    for (int x = c - 2; x < 64 - c + 2; ++x) {
        plot(im, x, 1, 110, 88, 50, 220);
        plot(im, x, 62, 110, 88, 50, 220);
    }
    for (int y = c - 2; y < 64 - c + 2; ++y) {
        plot(im, 1, y, 110, 88, 50, 220);
        plot(im, 62, y, 110, 88, 50, 220);
    }
    corner_flourish(im, 0, 0, false, false, c);
    corner_flourish(im, 64 - c, 0, true, false, c);
    corner_flourish(im, 0, 64 - c, false, true, c);
    corner_flourish(im, 64 - c, 64 - c, true, true, c);
    return im;
}

constexpr int kDlgW = 160, kDlgH = 136, kDlgCx = 72, kDlgCy = 60;   // the ornate frame: corners 72 x 60 (the whole ornament), a 16 x 16 middle

Image fallback_dlg() {   // heavier ring with knobbed corners, dark opaque middle, nothing outside the ring
    const int W = kDlgW, H = kDlgH;
    Image im = blank(W, H);
    fill_rect(im, 5, 5, W - 10, H - 10, 12, 11, 15, 238);
    auto ring = [&](int t, int r, int g, int b) {
        for (int i = 0; i < t; ++i) {
            for (int x = 8; x < W - 8; ++x) {
                plot(im, x, 3 + i, r, g, b, 255);
                plot(im, x, H - 4 - i, r, g, b, 255);
            }
            for (int y = 8; y < H - 8; ++y) {
                plot(im, 3 + i, y, r, g, b, 255);
                plot(im, W - 4 - i, y, r, g, b, 255);
            }
        }
    };
    ring(5, 70, 62, 54);
    for (int i = 0; i < 2; ++i) {
        for (int x = 8; x < W - 8; ++x) plot(im, x, 3 + i, 112, 100, 86, 255);
        for (int y = 8; y < H - 8; ++y) plot(im, 3 + i, y, 112, 100, 86, 255);
    }
    const int cx[2] = {1, W - 17}, cy[2] = {1, H - 17};
    for (int a = 0; a < 2; ++a)
        for (int b = 0; b < 2; ++b) {
            fill_rect(im, cx[a], cy[b], 16, 16, 62, 55, 47, 255);
            fill_rect(im, cx[a] + 2, cy[b] + 2, 12, 12, 88, 78, 66, 255);
            fill_rect(im, cx[a] + 6, cy[b] + 6, 4, 4, 128, 114, 94, 255);
        }
    return im;
}

/// The bevel of a button as a 9-patch picture (64 x 40, corners 12): a dark outline, then a light top/left edge and a dark bottom/right edge.
Image bevel_sprite(bool red) {
    Image im = blank(64, 40);
    const int W = 64, H = 40;
    const int hl[3] = {red ? 205 : 150, red ? 96 : 145, red ? 88 : 130}, sh[3] = {red ? 40 : 14, red ? 8 : 13, red ? 8 : 11};
    for (int x = 0; x < W; ++x) {
        plot(im, x, 0, 6, 5, 5, 235);
        plot(im, x, H - 1, 6, 5, 5, 235);
        plot(im, x, 1, hl[0], hl[1], hl[2], 170);
        plot(im, x, H - 2, sh[0], sh[1], sh[2], 210);
    }
    for (int y = 0; y < H; ++y) {
        plot(im, 0, y, 6, 5, 5, 235);
        plot(im, W - 1, y, 6, 5, 5, 235);
        plot(im, 1, y, hl[0], hl[1], hl[2], 170);
        plot(im, W - 2, y, sh[0], sh[1], sh[2], 210);
    }
    return im;
}

void disc(Image& im, float cx, float cy, float r, int cr, int cg, int cb, bool shade) {
    for (int y = int(cy - r - 1); y <= int(cy + r + 1); ++y)
        for (int x = int(cx - r - 1); x <= int(cx + r + 1); ++x) {
            const float d = std::hypot(float(x) + 0.5f - cx, float(y) + 0.5f - cy);
            const float cov = std::min(1.f, std::max(0.f, r - d + 0.5f));
            if (cov <= 0) continue;
            float k = 1.f;
            if (shade) {   // a bright spot up and left, darker rim
                const float hx = (float(x) + 0.5f - cx + r * 0.35f) / r, hy = (float(y) + 0.5f - cy + r * 0.4f) / r;
                k = 0.55f + 0.6f * std::max(0.f, 1.f - (hx * hx + hy * hy));
            }
            plot(im, x, y, clamp8(float(cr) * k), clamp8(float(cg) * k), clamp8(float(cb) * k), int(255 * cov));
        }
}

void thick_line(Image& im, float x0, float y0, float x1, float y1, float w, int r, int g, int b) {
    const float len = std::hypot(x1 - x0, y1 - y0);
    const int n = int(len * 3) + 1;
    for (int i = 0; i <= n; ++i) {
        const float t = float(i) / float(n);
        disc(im, x0 + (x1 - x0) * t, y0 + (y1 - y0) * t, w * 0.5f, r, g, b, false);
    }
}

Image fallback_orb(int r, int g, int b) {
    Image im = blank(34, 35);
    disc(im, 17, 17.5f, 15.5f, r, g, b, true);
    return im;
}

// 5 x 7 bitmaps for the two letters and the digit the shoulder-button glyphs need
const char* kLetterL[7] = {"X....", "X....", "X....", "X....", "X....", "X....", "XXXXX"};
const char* kLetterR[7] = {"XXXX.", "X...X", "X...X", "XXXX.", "X.X..", "X..X.", "X...X"};
const char* kDigit1[7] = {"..X..", ".XX..", "..X..", "..X..", "..X..", "..X..", ".XXX."};

void draw_bitmap(Image& im, const char* const* rows, int ox, int oy, int scale, int r, int g, int b) {
    for (int y = 0; y < 7; ++y)
        for (int x = 0; x < 5; ++x)
            if (rows[y][x] == 'X') fill_rect(im, ox + x * scale, oy + y * scale, scale, scale, r, g, b);
}

enum class Glyph { Square, Triangle, LeftRight, L1, Circle, Cross, UpDown, R1 };

Image fallback_glyph(Glyph g) {
    Image im = blank(30, 30);
    if (g == Glyph::L1 || g == Glyph::R1) {
        fill_rect(im, 1, 1, 28, 28, 18, 17, 15);
        draw_bitmap(im, g == Glyph::L1 ? kLetterL : kLetterR, 5, 8, 2, 205, 190, 154);
        draw_bitmap(im, kDigit1, 16, 8, 2, 205, 190, 154);
        return im;
    }
    if (g == Glyph::LeftRight || g == Glyph::UpDown) {
        const bool lr = g == Glyph::LeftRight;
        for (int k = 0; k < 2; ++k)
            for (int a = 0; a < 14; ++a) {            // a: distance from the tip towards the centre
                const int half = a / 2 + 1;           // the triangle widens towards the centre
                for (int d = -half; d <= half; ++d) {
                    const int along = k ? 28 - a : 1 + a, across = 15 + d;
                    const int shade = 200 + (13 - a) * 4;
                    if (lr) plot(im, along, across, shade, shade * 3 / 4, 40, 255);
                    else plot(im, across, along, shade, shade * 3 / 4, 40, 255);
                }
            }
        return im;
    }
    disc(im, 15, 15, 14.5f, 16, 16, 20, false);
    switch (g) {
        case Glyph::Circle:
            for (int y = 0; y < 30; ++y)
                for (int x = 0; x < 30; ++x) {
                    const float d = std::hypot(float(x) + 0.5f - 15.f, float(y) + 0.5f - 15.f);
                    const float cov = std::min(1.f, std::max(0.f, 1.5f - std::abs(d - 8.f)));
                    plot(im, x, y, 235, 82, 88, int(255 * cov));
                }
            break;
        case Glyph::Cross:
            thick_line(im, 8.5f, 8.5f, 21.5f, 21.5f, 2.6f, 92, 124, 196);
            thick_line(im, 21.5f, 8.5f, 8.5f, 21.5f, 2.6f, 92, 124, 196);
            break;
        case Glyph::Square:
            for (int i = 8; i < 22; ++i) {
                for (int t = 0; t < 2; ++t) {
                    plot(im, i, 8 + t, 232, 118, 164, 255);
                    plot(im, i, 21 - t, 232, 118, 164, 255);
                    plot(im, 8 + t, i, 232, 118, 164, 255);
                    plot(im, 21 - t, i, 232, 118, 164, 255);
                }
            }
            break;
        default:
            thick_line(im, 15, 7.5f, 22.5f, 21, 2.2f, 82, 178, 170);
            thick_line(im, 22.5f, 21, 7.5f, 21, 2.2f, 82, 178, 170);
            thick_line(im, 7.5f, 21, 15, 7.5f, 2.2f, 82, 178, 170);
            break;
    }
    return im;
}

Image fallback_rule() {   // 256 x 31: a fine line with a small arrow head at each end
    Image im = blank(256, 31);
    for (int x = 20; x < 236; ++x) {
        plot(im, x, 15, 120, 104, 78, 230);
        plot(im, x, 16, 60, 52, 40, 200);
    }
    for (int i = 0; i < 12; ++i)
        for (int s = -i / 2; s <= i / 2; ++s) {
            plot(im, 20 - 12 + i, 15 + s, 140, 122, 92, 235);
            plot(im, 236 + 12 - i, 15 + s, 140, 122, 92, 235);
        }
    return im;
}

Image fallback_band(int w, int h) {   // dark stone with a lighter lower edge, like a header slab
    Image im = blank(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float t = float(y) / float(h - 1);
            const float grain = fbm(float(x) * 0.09f, float(y) * 0.09f, 11) * 26.f + hash01(uint32_t(x), uint32_t(y), 5) * 8.f;
            const float v = 14.f + 30.f * t * t + grain * (0.45f + 0.55f * t);
            plot(im, x, y, clamp8(v + 1), clamp8(v), clamp8(v - 2), 255);
        }
    return im;
}

// --- cuts from the game --------------------------------------------------------------------------------------------------

using Pack = std::map<std::string, Image>;

Result<Bytes> read_all(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return make_error(ErrorCode::NotFound, path_to_utf8(p), "A game file is not there.", "");
    f.seekg(0, std::ios::end);
    const std::streamoff n = f.tellg();
    if (n <= 0 || n > (64ll << 20)) return make_error(ErrorCode::InvalidArgument, path_to_utf8(p), "A game file has an unexpected size.", "");
    f.seekg(0);
    Bytes b;
    b.resize(size_t(n));
    f.read(reinterpret_cast<char*>(b.data()), n);
    if (!f) return make_error(ErrorCode::IoError, path_to_utf8(p), "A game file could not be read.", "");
    return b;
}

/// The textures of menu/menu.tpf.dcx (or the plain menu.tpf) that the kit uses, decoded to RGBA.
bool load_pack(const fs::path& usrdir, Pack& out, uint64_t* stamp) {
    std::error_code ec;
    const fs::path dcx = usrdir / "menu" / "menu.tpf.dcx", plain = usrdir / "menu" / "menu.tpf";
    Bytes tpf;
    if (fs::is_regular_file(dcx, ec)) {
        auto raw = read_all(dcx);
        if (!raw.ok()) return false;
        if (stamp) *stamp = raw->size();
        auto d = dcx_decode(raw.value());
        if (!d.ok()) return false;
        tpf = std::move(d.value());
    } else if (fs::is_regular_file(plain, ec)) {
        auto raw = read_all(plain);
        if (!raw.ok()) return false;
        if (stamp) *stamp = raw->size();
        tpf = std::move(raw.value());
    } else {
        return false;
    }
    auto entries = tpf_entries(tpf);
    if (!entries.ok()) return false;
    for (const auto& e : entries.value()) {
        if (e.name != "Menu00" && e.name != "Menu03" && e.name != "Menu03_2" && e.name != "Menu04" && e.name != "Menu19" && e.name != "Title") continue;
        const bool dxt5 = e.format == 5, dxt1 = e.format == 0;
        if (!dxt5 && !dxt1) continue;
        auto im = dxt_decode_rgba(tpf.data() + e.offset, e.size, e.w, e.h, dxt5);
        if (im.ok()) out[e.name] = std::move(im.value());
    }
    return !out.empty();
}

Image gain(Image im, float k) {
    for (size_t i = 0; i + 3 < im.px.size(); i += 4)
        for (int c = 0; c < 3; ++c) im.px[i + size_t(c)] = uint8_t(clamp8(float(im.px[i + size_t(c)]) * k));
    return im;
}

/// Catmull-Rom (bicubic) enlargement by an integer factor: the game's textures are small (PS3), and a window at 125-200 %
/// Windows scale shows them blocky when the renderer stretches them; the kit is therefore saved at 2x and drawn at half size.
Image upscale(const Image& in, int k) {
    if (in.empty() || k <= 1) return in;
    const Image src = to_rgba(in);
    auto cr = [](float t, float p0, float p1, float p2, float p3) {
        return 0.5f * ((2.f * p1) + (-p0 + p2) * t + (2.f * p0 - 5.f * p1 + 4.f * p2 - p3) * t * t + (-p0 + 3.f * p1 - 3.f * p2 + p3) * t * t * t);
    };
    Image mid = blank(src.w * k, src.h);
    for (int y = 0; y < src.h; ++y)
        for (int X = 0; X < mid.w; ++X) {
            const float fx = (float(X) + 0.5f) / float(k) - 0.5f;
            const int x1 = int(std::floor(fx));
            const float t = fx - float(x1);
            for (int c = 0; c < 4; ++c) {
                float p[4];
                for (int i = 0; i < 4; ++i) p[i] = float(src.at(std::clamp(x1 - 1 + i, 0, src.w - 1), y)[c]);
                mid.at(X, y)[c] = uint8_t(clamp8(cr(t, p[0], p[1], p[2], p[3])));
            }
        }
    Image out = blank(src.w * k, src.h * k);
    for (int Y = 0; Y < out.h; ++Y) {
        const float fy = (float(Y) + 0.5f) / float(k) - 0.5f;
        const int y1 = int(std::floor(fy));
        const float t = fy - float(y1);
        for (int X = 0; X < out.w; ++X)
            for (int c = 0; c < 4; ++c) {
                float p[4];
                for (int i = 0; i < 4; ++i) p[i] = float(mid.at(X, std::clamp(y1 - 1 + i, 0, mid.h - 1))[c]);
                out.at(X, Y)[c] = uint8_t(clamp8(cr(t, p[0], p[1], p[2], p[3])));
            }
    }
    return out;
}

}  // namespace

Image tint_red(const Image& src) {
    Image o = to_rgba(src);
    for (size_t i = 0; i + 3 < o.px.size(); i += 4) {
        const float L = 0.30f * o.px[i] + 0.59f * o.px[i + 1] + 0.11f * o.px[i + 2];
        o.px[i] = uint8_t(clamp8(L * 1.1f + 26.f));
        o.px[i + 1] = uint8_t(clamp8(L * 0.26f + 8.f));
        o.px[i + 2] = uint8_t(clamp8(L * 0.26f + 9.f));
    }
    return o;
}

/// The stone of the chosen button: the blue of the soul orb in the game's menu (#243c6c to #5484cc), kept darker than what is
/// selected: the pale outline is what says where the player is.
Image tint_blue(const Image& src) {
    Image o = to_rgba(src);
    for (size_t i = 0; i + 3 < o.px.size(); i += 4) {
        const float L = 0.30f * o.px[i] + 0.59f * o.px[i + 1] + 0.11f * o.px[i + 2];
        o.px[i] = uint8_t(clamp8(L * 0.28f + 6.f));
        o.px[i + 1] = uint8_t(clamp8(L * 0.55f + 16.f));
        o.px[i + 2] = uint8_t(clamp8(L * 0.95f + 38.f));
    }
    return o;
}

Image make_smoke(int w, int h, unsigned seed) {
    Image im;
    im.w = w;
    im.h = h;
    im.ch = 3;
    im.px.assign(size_t(w) * size_t(h) * 3, 0);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float fx = float(x) / float(h) * 3.2f, fy = float(y) / float(h) * 3.2f;
            const float wx = fbm(fx + 1.7f, fy + 9.2f, seed, 4), wy = fbm(fx + 8.3f, fy + 2.8f, seed + 5, 4);
            const float n = fbm(fx + 2.4f * wx, fy + 2.4f * wy, seed + 9, 5);
            const float cloud = std::pow(std::max(0.f, n - 0.28f) * 1.8f, 1.5f);
            const float ex = (float(x) / float(w) - 0.5f) * 2.f, ey = (float(y) / float(h) - 0.5f) * 2.f;
            const float vig = std::max(0.25f, 1.f - 0.45f * (ex * ex * 0.7f + ey * ey));
            const float v = (9.f + cloud * 44.f) * vig;
            uint8_t* o = im.at(x, y);
            o[0] = uint8_t(clamp8(v * 1.02f));
            o[1] = uint8_t(clamp8(v));
            o[2] = uint8_t(clamp8(v * 0.97f));
        }
    return im;
}

/// One fog layer: separate banks of cloud with clear air between them. `clear` is the share of the picture with no fog at all;
/// without real holes the slide cannot be seen (the owner's report: "it does not even look like fog"). Periodic in x, so two
/// copies side by side have no seam and a slow slide can loop.
static Image make_fog(int w, int h, unsigned seed, float scale, float clear, int alpha_max) {
    Image im;
    im.w = w;
    im.h = h;
    im.ch = 4;
    im.px.assign(size_t(w) * size_t(h) * 4, 0);
    auto noise = [&](float x, float y) {
        const float fx = x / float(h) * scale, fy = y / float(h) * scale * 1.4f;   // wider than tall: banks, not balls
        const float wx = fbm(fx + 1.1f, fy + 4.2f, seed, 4), wy = fbm(fx + 6.3f, fy + 7.8f, seed + 3, 4);
        return fbm(fx + 1.3f * wx, fy + 1.3f * wy, seed + 7, 5) - 0.5f;
    };
    std::vector<float> n(size_t(w) * size_t(h));
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float t = float(x) / float(w);
            // blended with itself one period away, at an even strength (a plain blend turns the middle grey)
            n[size_t(y) * size_t(w) + size_t(x)] = (noise(float(x), float(y)) * (1.f - t) + noise(float(x - w), float(y)) * t) / std::sqrt((1.f - t) * (1.f - t) + t * t);
        }
    std::vector<float> sorted = n;
    std::sort(sorted.begin(), sorted.end());
    const float lo = sorted[size_t(clear * float(sorted.size() - 1))], hi = sorted.back();
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float v = std::min(1.f, std::max(0.f, (n[size_t(y) * size_t(w) + size_t(x)] - lo) / std::max(1e-6f, hi - lo)));
            const float c = std::pow(v, 1.25f);   // thin edges, and no flat plateau in the middle of a bank
            uint8_t* o = im.at(x, y);
            o[0] = 210;
            o[1] = 208;
            o[2] = 200;
            o[3] = uint8_t(clamp8(c * float(alpha_max)));
        }
    return im;
}

/// The program's logo with the game's own lettering: the letters come from the player's game (`logo`: white, opacity = letter), the blue
/// mist is ours and is made here from their shape. It is only ever written to the player's own kit folder. "MOD MANAGER" is a separate
/// picture of ours (assets/brand/app-sub.png) with the same canvas, laid on top by the stylesheet.
static Image make_brand(const Image& logo) {
    constexpr int W = 600, H = 308;
    std::vector<float> letters(size_t(W) * H, 0.f);
    // the letters keep the place they have in the owner's composition; each output pixel is the mean of the source pixels under it
    const float k = 0.4860f, ox = 45.f, oy = 44.5f;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            float sum = 0;
            for (int j = 0; j < 4; ++j)
                for (int i = 0; i < 4; ++i) {
                    const int sx = int((float(x) + (float(i) + 0.5f) / 4.f - ox) / k), sy = int((float(y) + (float(j) + 0.5f) / 4.f - oy) / k);
                    if (sx < 0 || sy < 0 || sx >= logo.w || sy >= logo.h) continue;
                    if (sx >= 953 && sy >= 385 && sy < 415) continue;   // the trademark sign is left out
                    sum += float(logo.at(sx, sy)[3]);
                }
            letters[size_t(y) * W + size_t(x)] = sum / 16.f / 255.f;
        }
    auto blurred = [&](double radius, bool sub) {
        Image m;
        m.w = W;
        m.h = H;
        m.ch = 1;
        m.px.assign(size_t(W) * H, 0);
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                const bool in = x >= 78 && x < 299 && y >= 179 && y < 201;   // where MOD MANAGER is laid
                *m.at(x, y) = sub ? uint8_t(in ? 120 : 0) : uint8_t(letters[size_t(y) * W + size_t(x)] * 255.f);
            }
        return gaussian_blur(m, radius);
    };
    const Image near = blurred(3.8, false), mid = blurred(6.4, false), far = blurred(9.1, false), halo = blurred(11.6, false), sub = blurred(6.5, true);
    auto noise = [](float x, float y, float base, uint32_t seed) { return (fbm(x / base, y / base, seed, 5) - 0.5f) / 0.13f; };   // about -2..2
    auto at = [](const Image& m, float x, float y) {
        const int ix = std::min(W - 1, std::max(0, int(x))), iy = std::min(H - 1, std::max(0, int(y)));
        return float(*m.at(ix, iy)) / 255.f;
    };
    Image o;
    o.w = W;
    o.h = H;
    o.ch = 4;
    o.px.assign(size_t(W) * H * 4, 0);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const float fx = float(x), fy = float(y);
            const float dx = noise(fx, fy, 51, 5) * 9.f, dy = noise(fx, fy, 51, 105) * 9.f;
            const float patch = std::min(1.7f, std::max(0.12f, 0.78f + 0.36f * noise(fx, fy, 32, 205)));
            const float mist = patch * (0.9f * at(near, fx + dx * 0.45f, fy + dy * 0.45f) + 0.8f * at(mid, fx + dx, fy + dy) + 0.6f * at(far, fx + dx * 1.8f, fy + dy * 1.8f) + 1.5f * at(sub, fx + dx * 0.5f, fy + dy * 0.5f));
            const float glow = at(halo, fx, fy) * std::min(1.6f, std::max(0.f, 0.6f + 0.4f * noise(fx, fy, 55, 305)));
            const float edge = std::min(std::min(fx, fy), std::min(float(W - 1 - x), float(H - 1 - y)));
            float v = (0.62f * mist + 0.55f * glow) * std::pow(std::min(1.f, edge / 32.f), 1.5f);   // nothing is cut in a straight line
            v = 0.60f * std::tanh((1.f - std::exp(-1.35f * v)) / 0.60f);
            const float t = std::min(1.f, v / 0.25f), u = std::min(1.f, std::max(0.f, (v - 0.25f) / 0.35f));
            const float mr = (16.f + 44.f * t) + 44.f * u, mg = (30.f + 62.f * t) + 54.f * u, mb = (84.f + 66.f * t) + 58.f * u;
            const float l = letters[size_t(y) * W + size_t(x)], ma = std::min(0.92f, v * 1.05f) * (1.f - l), a = l + ma;
            if (a <= 0.f) continue;
            uint8_t* p = o.at(x, y);
            p[0] = uint8_t(clamp8((255.f * l + mr * ma) / a));
            p[1] = uint8_t(clamp8((255.f * l + mg * ma) / a));
            p[2] = uint8_t(clamp8((255.f * l + mb * ma) / a));
            p[3] = uint8_t(clamp8(a * 255.f));
        }
    return o;
}

/// The picture twice, side by side (not mirrored: a periodic cloud repeats exactly).
static Image twice(const Image& a) {
    Image o;
    o.w = a.w * 2;
    o.h = a.h;
    o.ch = a.ch;
    o.px.assign(size_t(o.w) * size_t(o.h) * size_t(o.ch), 0);
    for (int y = 0; y < a.h; ++y)
        for (int x = 0; x < a.w; ++x) {
            std::memcpy(o.at(x, y), a.at(x, y), size_t(a.ch));
            std::memcpy(o.at(x + a.w, y), a.at(x, y), size_t(a.ch));
        }
    return o;
}

const std::vector<KitSprite>& kit_sprites() {
    static const std::vector<KitSprite> k = {
        // 8 px (1x) gutters between the big pieces: a 9-slice's outer column is sampled with bilinear filtering and would otherwise pick up the
        // neighbouring sprite's edge (the thin vertical lines beside every frame in wave 3 were the button bevel's and the old frame's edges)
        {"frame", 0, 0, 64, 64},     {"cell", 160, 0, 64, 40},   {"cellred", 232, 0, 64, 40},
        {"orb_blue", 304, 0, 34, 35}, {"orb_red", 346, 0, 34, 35}, {"g_sq", 0, 96, 30, 30},    {"g_tri", 34, 96, 30, 30},
        {"g_lr", 68, 96, 30, 30},    {"g_l1", 102, 96, 30, 30},    {"g_circ", 136, 96, 30, 30}, {"g_cross", 170, 96, 30, 30},
        {"g_ud", 204, 96, 30, 30},   {"g_r1", 238, 96, 30, 30},   {"rule", 0, 136, 256, 31},
        {"dlg", 0, 200, 160, 136},   {"dlgon", 176, 200, 160, 136}, {"dlgm", 344, 200, 160, 136},
    };
    return k;
}

namespace {

std::string stamp_text(const fs::path& usrdir, bool force_fallback) {
    uint64_t size = 0;
    bool game = false;
    if (!force_fallback && !usrdir.empty()) {
        std::error_code ec;
        for (const char* n : {"menu.tpf.dcx", "menu.tpf"}) {
            const fs::path p = usrdir / "menu" / n;
            if (fs::is_regular_file(p, ec)) {
                size = fs::file_size(p, ec);
                game = true;
                break;
            }
        }
    }
    std::ostringstream s;
    s << "kit " << kKitVersion << "\n" << (game ? "game " + std::to_string(size) : std::string("fallback")) << "\n";
    return s.str();
}

bool all_files_present(const fs::path& dir) {
    std::error_code ec;
    for (const char* n : {"sheet.png", "band.png", "plate.png", "plate_red.png", "plate_blue.png", "redband.png", "smoke.png", "fog_a.png", "fog_b.png", "kit.txt"})
        if (!fs::is_regular_file(dir / n, ec)) return false;
    return true;
}

Status save_png(const fs::path& dir, const std::string& name, const Image& im) {
    const Bytes png = png_encode(im);
    if (png.empty()) return make_error(ErrorCode::Internal, name, "A picture of the interface could not be saved.", "");
    std::error_code ec;
    fs::create_directories(dir, ec);
    const fs::path tmp = dir / (name + ".tmp"), dst = dir / name;
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        f.write(reinterpret_cast<const char*>(png.data()), std::streamsize(png.size()));
        if (!f) return make_error(ErrorCode::IoError, name, "A picture of the interface could not be saved.", "Check free disk space.");
    }
    return rename_retry(tmp, dst);
}

}  // namespace

bool ui_kit_current(const fs::path& kit_dir, const fs::path& usrdir, bool force_fallback) {
    if (!all_files_present(kit_dir)) return false;
    auto t = read_text_file(kit_dir / "kit.txt", 4096);
    return t.ok() && t.value() == stamp_text(usrdir, force_fallback);
}

Result<KitStats> build_ui_kit(const fs::path& usrdir, const fs::path& kit_dir, bool force_fallback) {
    KitStats st;
    Pack pack;
    uint64_t stamp = 0;
    if (!force_fallback && !usrdir.empty()) st.game_found = load_pack(usrdir, pack, &stamp);

    Image sheet = blank(kKitSheetW, kKitSheetH);
    auto place = [&](const char* name, const Image& piece) {
        for (const auto& s : kit_sprites())
            if (std::strcmp(s.name, name) == 0) blit(sheet, s.x, s.y, piece, 0, 0, s.w, s.h);
    };
    // each piece: try the game cut, else draw ours; either way it lands in the same rectangle
    auto piece = [&](const char* name, const std::function<bool(Image&)>& from_game, const std::function<Image()>& ours) {
        Image img;
        bool ok = false;
        if (st.game_found) {
            try {
                ok = from_game(img) && coverage(img) > 0.03;
            } catch (...) {
                ok = false;
            }
        }
        if (ok) ++st.from_game;
        else {
            img = ours();
            ++st.fallback;
            st.fell_back.push_back(name);
        }
        place(name, img);
        return img;
    };
    auto tex = [&](const char* n) -> const Image* {
        auto it = pack.find(n);
        return it == pack.end() ? nullptr : &it->second;
    };

    // frame: Menu00's thin dialog frame (0,257 64x96): corner flourishes kept, the long sides cut to 64 x 64
    piece("frame", [&](Image& o) {
        const Image* t = tex("Menu00");
        if (!t) return false;
        o = blank(64, 64);
        const int c = 20, sy = 257;
        blit(o, 0, 0, *t, 0, sy, c, c);
        blit(o, 64 - c, 0, *t, 64 - c, sy, c, c);
        blit(o, 0, 64 - c, *t, 0, sy + 96 - c, c, c);
        blit(o, 64 - c, 64 - c, *t, 64 - c, sy + 96 - c, c, c);
        blit(o, c, 0, *t, c, sy, 64 - 2 * c, c);
        blit(o, c, 64 - c, *t, c, sy + 96 - c, 64 - 2 * c, c);
        blit(o, 0, c, *t, 0, sy + c + 20, c, 64 - 2 * c);
        blit(o, 64 - c, c, *t, 64 - c, sy + c + 20, c, 64 - 2 * c);
        return true;
    }, fallback_frame);

    const Image dlg =
    // dlg: Menu03's ornate black-centred frame (761,4 258x138): each corner with its whole ornament, plain stretches of the sides
    piece("dlg", [&](Image& o) {
        const Image* t = tex("Menu03");
        if (!t) return false;
        o = blank(kDlgW, kDlgH);   // outside the moulding there is nothing: what is behind the frame shows
        const int cx = kDlgCx, cy = kDlgCy, mw = kDlgW - 2 * cx, mh = kDlgH - 2 * cy, X = 761, Y = 4, W = 258, H = 138;
        blit(o, 0, 0, *t, X, Y, cx, cy);
        blit(o, kDlgW - cx, 0, *t, X + W - cx, Y, cx, cy);
        blit(o, 0, kDlgH - cy, *t, X, Y + H - cy, cx, cy);
        blit(o, kDlgW - cx, kDlgH - cy, *t, X + W - cx, Y + H - cy, cx, cy);
        fill_rect(o, cx, cy, mw, mh, 12, 11, 15, 238);
        // the four stretched side strips are cleaned: each is replaced by its median row / column, so no one-off ornament pixel on an
        // outer column is stretched into a long thin line beside the frame (the stray lines seen in wave 3)
        auto side = [&](int dx, int dy, int sx, int sy, int w, int h, bool vertical) {
            Image strip = blank(w, h);
            blit(strip, 0, 0, *t, sx, sy, w, h);
            blit(o, dx, dy, vertical ? median_down(strip) : median_across(strip), 0, 0, w, h);
        };
        side(cx, 0, X + 121, Y, mw, cy, false);
        side(cx, kDlgH - cy, X + 121, Y + H - cy, mw, cy, false);
        side(0, cy, X, Y + 61, cx, mh, true);
        side(kDlgW - cx, cy, X + W - cx, Y + 61, cx, mh, true);
        // One uniform fill up to the moulding: the game's frame has a black band inside its border, and the translucent middle was lighter than
        // that band, so a hard-edged rectangle showed inside every pane (wave 4). Every dark, non-ornament pixel gets the same colour and alpha;
        // the soft pixels of the ornament's outer edge keep theirs.
        for (int y = 0; y < o.h; ++y)
            for (int x = 0; x < o.w; ++x) {
                uint8_t* d = o.at(x, y);
                if (d[3] >= 200 && d[0] < 48 && d[1] < 48 && d[2] < 52) {
                    d[0] = 12; d[1] = 11; d[2] = 15; d[3] = 238;
                }
            }
        return true;
    }, fallback_dlg);
    {   // dlgm: the same frame with a closed middle, for a window that stands over the page
        Image closed = dlg;
        for (int y = 0; y < closed.h; ++y)
            for (int x = 0; x < closed.w; ++x)
                if (uint8_t* d = closed.at(x, y); d[3] >= 200) d[3] = 255;
        place("dlgm", closed);
    }
    {   // dlgon: the same frame lit up in the focus colour, for the panel the player is in
        Image lit = dlg;
        for (int y = 0; y < lit.h; ++y)
            for (int x = 0; x < lit.w; ++x) {
                uint8_t* d = lit.at(x, y);
                const int v = std::max({d[0], d[1], d[2]});
                if (d[3] == 0 || v < 40) continue;
                const float k = std::min(1.f, float(v) / 255.f * 1.7f + 0.10f);
                d[0] = uint8_t(128.f * k); d[1] = uint8_t(176.f * k); d[2] = uint8_t(246.f * k);
            }
        place("dlgon", lit);
    }

    // cell / cellred: only the bevel of a button (a dark outline and a light / dark inner edge, 9-patch, drawn by us in both modes). The stone
    // behind it is plate.png / plate_red.png, laid by the stylesheet underneath: a clean texture that is cover-scaled, never stretched
    // (wave 3 stretched the 24 px middle of the game's plate and it came out streaky).
    {
        const bool have = st.game_found && tex("Menu04") != nullptr;
        place("cell", bevel_sprite(false));
        place("cellred", bevel_sprite(true));
        for (const char* n : {"cell", "cellred"}) {
            if (have) ++st.from_game;
            else {
                ++st.fallback;
                st.fell_back.push_back(n);
            }
        }
    }

    // orbs: Menu03 (570,226 34x35 red) and (570,265 34x35 blue)
    piece("orb_red", [&](Image& o) {
        const Image* t = tex("Menu03");
        if (!t) return false;
        o = blank(34, 35);
        blit(o, 0, 0, *t, 570, 226, 34, 35);
        return true;
    }, [] { return fallback_orb(190, 40, 36); });
    piece("orb_blue", [&](Image& o) {
        const Image* t = tex("Menu03");
        if (!t) return false;
        o = blank(34, 35);
        blit(o, 0, 0, *t, 570, 265, 34, 35);
        return true;
    }, [] { return fallback_orb(50, 90, 190); });

    // button glyphs: Menu00, 30 x 30 cells
    struct G { const char* name; int x, y; Glyph g; };
    for (const G& g : {G{"g_sq", 161, 1, Glyph::Square}, G{"g_tri", 193, 1, Glyph::Triangle}, G{"g_lr", 225, 1, Glyph::LeftRight}, G{"g_l1", 257, 1, Glyph::L1},
                       G{"g_circ", 161, 33, Glyph::Circle}, G{"g_cross", 193, 33, Glyph::Cross}, G{"g_ud", 225, 33, Glyph::UpDown}, G{"g_r1", 257, 33, Glyph::R1}}) {
        piece(g.name, [&](Image& o) {
            const Image* t = tex("Menu00");
            if (!t) return false;
            o = blank(30, 30);
            blit(o, 0, 0, *t, g.x, g.y, 30, 30);
            return true;
        }, [&] { return fallback_glyph(g.g); });
    }

    // rule: Menu03's arrow-ended divider (532,478 326x31): both ends kept, 200 px of the line between
    piece("rule", [&](Image& o) {
        const Image* t = tex("Menu03");
        if (!t) return false;
        o = blank(256, 31);
        const int X = 532, Y = 478, W = 326, e = 28;
        blit(o, 0, 0, *t, X, Y, e, 31);
        blit(o, 256 - e, 0, *t, X + W - e, Y, e, 31);
        blit(o, e, 0, *t, X + 100, Y, 256 - 2 * e, 31);
        return true;
    }, fallback_rule);

    // The stone: Menu04's upper 66 rows (1024 wide; the game's own title plate sits below them and is left out). It is cleaned before anything
    // is laid: the outer 6 columns are dropped (texture padding: they made the double line at every mirror seam of wave 3), a light blur removes
    // the DXT squares, the slow left-right brightness drift is flattened and the last 96 columns are cross-faded into the first 96, so the stone
    // repeats without a seam. The header / footer band is that unit repeated (never mirrored, never stretched), the button plate is the same stone
    // flattened in both directions and lighter. Both get a fine grain after the 2x enlargement.
    Image stone_unit;   // wraps around horizontally, 916 x 66
    {
        bool ok = false;
        if (const Image* t = tex("Menu04")) {
            Image raw = blank(1012, 66);
            blit(raw, 0, 0, *t, 6, 0, 1012, 66);
            stone_unit = seamless_x(flatten(gain(gaussian_blur(raw, 1.1), 3.0f), 70, 0), 96);
            ok = coverage(stone_unit) > 0.5;
        }
        if (ok) ++st.from_game;
        else {
            stone_unit = seamless_x(flatten(fallback_band(1012, 66), 70, 0), 96);
            ++st.fallback;
            st.fell_back.push_back("band");
        }
    }
    const Image band = stone_unit;
    const bool stone_from_game = st.fell_back.empty() || std::find(st.fell_back.begin(), st.fell_back.end(), "band") == st.fell_back.end();
    Image plate;   // the button stone: flat, 58 rows
    {
        Image rows = blank(stone_unit.w, 58);
        blit(rows, 0, 0, stone_unit, 0, 4, stone_unit.w, 58);
        plate = flatten(rows, 0, 14);
        plate = gain(plate, stone_from_game ? 1.0f : 1.6f);
    }
    // the focus band: the same stone, tinted red (a plain strip of it, no plate)
    Image red = blank(512, 64);
    {
        bool ok = false;
        if (const Image* t = tex("Menu04")) {
            blit(red, 0, 0, *t, 300, 40, 512, 64);
            red = tint_red(gain(gaussian_blur(red, 0.8), 1.6f));
            ok = true;
        }
        if (ok) ++st.from_game;
        else {
            red = tint_red(gain(fallback_band(512, 64), 2.0f));
            ++st.fallback;
            st.fell_back.push_back("redband");
        }
    }

    // the game's logo (Title texture), joined as in the header art, as white lettering whose opacity is the picture's brightness:
    // it sits on the smoke without a black box. No game logo, no file (the window then shows a text title).
    {
        std::error_code ec;
        bool made = false;
        if (const Image* t = tex("Title"); t && t->w == 1024 && t->h == 1024) {
            Image rgb;
            rgb.w = t->w;
            rgb.h = t->h;
            rgb.ch = 3;
            rgb.px.resize(size_t(rgb.w) * size_t(rgb.h) * 3);
            for (int y = 0; y < t->h; ++y)
                for (int x = 0; x < t->w; ++x) std::memcpy(rgb.at(x, y), t->at(x, y), 3);
            const Image grey = make_logo(rgb);
            Image logo = blank(grey.w, grey.h);
            for (int y = 0; y < grey.h; ++y)
                for (int x = 0; x < grey.w; ++x) {
                    const uint8_t v = *grey.at(x, y);
                    uint8_t* o = logo.at(x, y);
                    o[0] = o[1] = o[2] = 255;
                    o[3] = uint8_t(std::min(255, int(v) * 5 / 4));
                }
            if (coverage(logo) > 0.01) {
                if (auto w = save_png(kit_dir, "logo.png", logo); !w.ok()) return w.error();
                if (auto w = save_png(kit_dir, "brand.png", make_brand(logo)); !w.ok()) return w.error();
                made = true;
                st.logo = true;
            }
        }
        if (!made) {
            fs::remove(kit_dir / "logo.png", ec);
            fs::remove(kit_dir / "brand.png", ec);
        }
    }
    if (auto w = save_png(kit_dir, "sheet.png", upscale(sheet, kKitSheetScale)); !w.ok()) return w.error();
    // the stone is laid at its own size, mirrored, as wide as the widest window (never stretched): 4 x 1024 = 4096 px
    {
        const int copies = 5;   // 5 x 916 x 2 = 9160 px: wider than any window, the stylesheet covers (scales) it by height
        Image b2 = upscale(band, kKitSheetScale);
        if (auto w = save_png(kit_dir, "band.png", add_grain(repeat_to(b2, b2.w * copies, b2.h), 7.f, 41)); !w.ok()) return w.error();
        Image p2 = add_grain(upscale(plate, kKitSheetScale), 6.f, 57);
        const Image p3 = repeat_to(p2, p2.w * 2, p2.h);
        if (auto w = save_png(kit_dir, "plate.png", p3); !w.ok()) return w.error();
        if (auto w = save_png(kit_dir, "plate_red.png", tint_red(gain(p3, 0.8f))); !w.ok()) return w.error();
        if (auto w = save_png(kit_dir, "plate_blue.png", tint_blue(gain(p3, 0.8f))); !w.ok()) return w.error();
    }
    if (auto w = save_png(kit_dir, "redband.png", upscale(red, kKitSheetScale)); !w.ok()) return w.error();
    if (auto w = save_png(kit_dir, "smoke.png", make_smoke(320, 180)); !w.ok()) return w.error();
    // two drifting cloud layers (our own noise, in both modes): each holds the same cloud twice, so sliding it by half loops
    if (auto w = save_png(kit_dir, "fog_a.png", twice(make_fog(512, 288, 21, 2.2f, 0.36f, 255))); !w.ok()) return w.error();
    if (auto w = save_png(kit_dir, "fog_b.png", twice(make_fog(512, 288, 77, 3.0f, 0.45f, 225))); !w.ok()) return w.error();
    {
        const std::string t = stamp_text(usrdir, force_fallback);
        std::ofstream f(kit_dir / "kit.txt", std::ios::binary | std::ios::trunc);
        f << t;
        if (!f) return make_error(ErrorCode::IoError, "kit.txt", "A picture of the interface could not be saved.", "");
    }
    return st;
}

}  // namespace desmm::art
