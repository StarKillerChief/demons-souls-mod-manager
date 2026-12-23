// SPDX-License-Identifier: MIT
// C++ port of the PT-BR launcher's art extraction (tools/launcher_backend.py cmd_art with dcx_tool.py, the TPF reader
// of gen_ptbr_glyphs.py and gen_ptbr_loading.py clean()). The image operations follow Pillow's, one for one, because
// the paintings are cleaned with them (median filter, rank max filter, the box-blur based Gaussian blur, 8 bit
// compositing) and the result is compared with what the Python tool makes.
//
// The only thing the Python version gets from a font is how wide and tall the English lettering of each screen is
// when it is set in EB Garamond; those measurements are a handful of numbers per screen (the table below, made by
// measuring the set text, nothing of the game), so no font is needed here.
#include "desmm/art.hpp"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstring>
#include <fstream>

#include "desmm/util.hpp"
#include "miniz.h"

namespace fs = std::filesystem;

namespace desmm::art {

namespace {

constexpr int kSize = 1024;     // the loading textures are 1024 x 1024
constexpr int kPicH = 720;      // the picture part
constexpr int kNameArea[4] = {100, 30, 1000, 140};
constexpr int kLoadArea[4] = {260, 630, 640, 695};
constexpr int kThr = 30;
constexpr int kNameCovH = 47;   // height of the set English name line (EB Garamond, the launcher's NAME_STYLE)
constexpr int kLoadCovH = 35;   // the same for NOW LOADING
constexpr int kLoadFixed[3] = {305, 652, 501};   // first letter, cap top, end of the last letter
constexpr int kLoadInk[2] = {8, 24};             // ink top and bottom of the set "NOW LOADING"

struct NameMetric {
    const char* key;
    int width, ink_top, ink_bottom, baseline;
};
// Measured on the set English line of each screen: ink width, ink top, ink bottom, baseline row.
constexpr NameMetric kNames[] = {
    {"00", 412, 10, 34, 32}, {"01", 489, 10, 43, 32}, {"02", 318, 10, 43, 32}, {"03", 519, 10, 43, 32}, {"04", 339, 10, 39, 32}, {"05", 255, 10, 34, 32},
    {"06", 556, 10, 34, 32}, {"07", 384, 10, 43, 32}, {"08", 412, 10, 34, 32}, {"09", 142, 10, 34, 32}, {"10", 237, 10, 43, 32}, {"11", 277, 10, 34, 32},
    {"12", 456, 10, 39, 20}, {"13", 453, 10, 39, 32}, {"14", 309, 10, 42, 32}, {"15", 336, 10, 34, 32}, {"16", 325, 10, 34, 32},
};

const NameMetric* metric_for(const std::string& key) {
    for (const auto& m : kNames)
        if (key == m.key) return &m;
    return nullptr;
}

Image make_image(int w, int h, int ch, uint8_t fill = 0) {
    Image im;
    im.w = w;
    im.h = h;
    im.ch = ch;
    im.px.assign(size_t(w) * size_t(h) * size_t(ch), fill);
    return im;
}

uint32_t be32(const uint8_t* p) { return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3]; }
uint32_t be16(const uint8_t* p) { return (uint32_t(p[0]) << 8) | p[1]; }

Diagnostic bad_file(const std::string& what) {
    return make_error(ErrorCode::InvalidArgument, what, "A game file needed for the header pictures could not be read.", "The pictures are optional; the manager works without them.");
}

}  // namespace

// ================================================================================================= DCX, TPF, DXT1

Result<Bytes> dcx_decode(const Bytes& d) {
    auto tag = [&](size_t o, const char* t) { return d.size() >= o + 4 && std::memcmp(&d[o], t, 4) == 0; };
    if (d.size() < 0x70 || !tag(0, "DCX\0") || !tag(0x18, "DCS\0") || !tag(0x24, "DCP\0") || !tag(0x28, "EDGE") || !tag(0x44, "DCA\0") || !tag(0x4C, "EgdT")) return bad_file("dcx");
    const uint32_t usize = be32(&d[0x1C]);
    const size_t payload = 0x44 + be32(&d[0x48]);
    const uint32_t hdr = be32(&d[0x54]), esz = be32(&d[0x58]), chunk = be32(&d[0x5C]), last = be32(&d[0x60]), tsz = be32(&d[0x64]), n = be32(&d[0x68]);
    if (esz != 16 || n == 0 || n > 100000 || uint64_t(hdr) + uint64_t(n) * esz != tsz || chunk == 0 || chunk > 0x10000 || usize > (128u << 20)) return bad_file("dcx");
    // nothing is reserved until the header agrees with itself: the chunks add up to the size and their table is in the file
    if (last > chunk || uint64_t(n - 1) * chunk + last != usize || 0x4C + uint64_t(hdr) + uint64_t(n) * esz > d.size()) return bad_file("dcx");
    Bytes out;
    out.reserve(usize);
    uint64_t total = 0;
    for (uint32_t i = 0; i < n; ++i) {
        const size_t e = 0x4C + hdr + size_t(i) * esz;
        if (e + 16 > d.size()) return bad_file("dcx");
        const uint32_t off = be32(&d[e + 4]), size = be32(&d[e + 8]), flag = be32(&d[e + 12]);
        if (flag > 1 || payload + off + size > d.size()) return bad_file("dcx");
        const uint32_t ulen = i == n - 1 ? last : chunk;
        total += ulen;
        const uint8_t* src = &d[payload + off];
        if (flag) {
            std::vector<uint8_t> buf(size_t(ulen) + 64);
            const size_t got = tinfl_decompress_mem_to_mem(buf.data(), buf.size(), src, size, 0);
            if (got == TINFL_DECOMPRESS_MEM_TO_MEM_FAILED || got < ulen) return bad_file("dcx");
            out.insert(out.end(), buf.begin(), buf.begin() + ulen);   // the table's size, as the game reads it
        } else {
            if (size < ulen) return bad_file("dcx");
            out.insert(out.end(), src, src + ulen);
        }
    }
    if (total != usize || out.size() != usize) return bad_file("dcx");
    return out;
}

Result<std::vector<TpfEntry>> tpf_entries(const Bytes& d) {
    if (d.size() < 16 || std::memcmp(d.data(), "TPF\0", 4) != 0) return bad_file("tpf");
    const uint32_t n = be32(&d[8]);
    if (n == 0 || n > 4096 || 16 + size_t(n) * 32 > d.size()) return bad_file("tpf");
    std::vector<TpfEntry> out;
    for (uint32_t i = 0; i < n; ++i) {
        const uint8_t* o = &d[16 + size_t(i) * 32];
        TpfEntry e;
        e.offset = be32(o);
        e.size = be32(o + 4);
        e.format = o[8];
        e.w = int(be16(o + 12));
        e.h = int(be16(o + 14));
        const uint32_t noff = be32(o + 24);
        if (uint64_t(e.offset) + e.size > d.size() || noff >= d.size()) return bad_file("tpf");
        size_t end = noff;
        while (end < d.size() && d[end] != 0 && end - noff < 256) ++end;
        e.name.assign(reinterpret_cast<const char*>(&d[noff]), end - noff);
        out.push_back(std::move(e));
    }
    return out;
}

Result<Image> dxt1_decode(const uint8_t* data, size_t size, int w, int h) {
    if (w <= 0 || h <= 0 || w % 4 || h % 4 || size < size_t(w / 4) * size_t(h / 4) * 8) return bad_file("dxt1");
    Image im = make_image(w, h, 3);
    auto expand = [](uint16_t c, uint8_t* rgb) {
        int r = (c & 0xF800) >> 8, g = (c & 0x07E0) >> 3, b = (c & 0x001F) << 3;
        r |= r >> 5;
        g |= g >> 6;
        b |= b >> 5;
        rgb[0] = uint8_t(r);
        rgb[1] = uint8_t(g);
        rgb[2] = uint8_t(b);
    };
    for (int by = 0; by < h / 4; ++by)
        for (int bx = 0; bx < w / 4; ++bx) {
            const uint8_t* blk = data + (size_t(by) * size_t(w / 4) + size_t(bx)) * 8;
            const uint16_t c0 = uint16_t(blk[0] | (blk[1] << 8)), c1 = uint16_t(blk[2] | (blk[3] << 8));
            uint8_t p[4][3];
            expand(c0, p[0]);
            expand(c1, p[1]);
            for (int k = 0; k < 3; ++k) {
                if (c0 > c1) {
                    p[2][k] = uint8_t((2 * p[0][k] + p[1][k]) / 3);
                    p[3][k] = uint8_t((2 * p[1][k] + p[0][k]) / 3);
                } else {
                    p[2][k] = uint8_t((p[0][k] + p[1][k]) / 2);
                    p[3][k] = 0;
                }
            }
            uint32_t lut = uint32_t(blk[4]) | (uint32_t(blk[5]) << 8) | (uint32_t(blk[6]) << 16) | (uint32_t(blk[7]) << 24);
            for (int j = 0; j < 4; ++j)
                for (int i = 0; i < 4; ++i) {
                    std::memcpy(im.at(bx * 4 + i, by * 4 + j), p[lut & 3], 3);
                    lut >>= 2;
                }
        }
    return im;
}

Result<Image> dxt_decode_rgba(const uint8_t* data, size_t size, int w, int h, bool dxt5) {
    const size_t bs = dxt5 ? 16 : 8;
    if (w <= 0 || h <= 0 || w % 4 || h % 4 || size < size_t(w / 4) * size_t(h / 4) * bs) return bad_file("dxt");
    Image im = make_image(w, h, 4);
    auto expand = [](uint16_t c, uint8_t* rgb) {
        int r = (c & 0xF800) >> 8, g = (c & 0x07E0) >> 3, b = (c & 0x001F) << 3;
        rgb[0] = uint8_t(r | (r >> 5));
        rgb[1] = uint8_t(g | (g >> 6));
        rgb[2] = uint8_t(b | (b >> 5));
    };
    for (int by = 0; by < h / 4; ++by)
        for (int bx = 0; bx < w / 4; ++bx) {
            const uint8_t* blk = data + (size_t(by) * size_t(w / 4) + size_t(bx)) * bs;
            uint8_t alpha[16];
            std::memset(alpha, 255, sizeof alpha);
            const uint8_t* cb = blk;
            if (dxt5) {
                cb = blk + 8;
                uint8_t pal[8];
                pal[0] = blk[0];
                pal[1] = blk[1];
                if (pal[0] > pal[1]) for (int k = 1; k < 7; ++k) pal[k + 1] = uint8_t(((7 - k) * pal[0] + k * pal[1]) / 7);
                else {
                    for (int k = 1; k < 5; ++k) pal[k + 1] = uint8_t(((5 - k) * pal[0] + k * pal[1]) / 5);
                    pal[6] = 0;
                    pal[7] = 255;
                }
                uint64_t bits = 0;
                for (int k = 0; k < 6; ++k) bits |= uint64_t(blk[2 + k]) << (8 * k);
                for (int k = 0; k < 16; ++k) alpha[k] = pal[(bits >> (3 * k)) & 7];
            }
            const uint16_t c0 = uint16_t(cb[0] | (cb[1] << 8)), c1 = uint16_t(cb[2] | (cb[3] << 8));
            uint8_t p[4][4];
            expand(c0, p[0]);
            expand(c1, p[1]);
            const bool four = dxt5 || c0 > c1;
            for (int k = 0; k < 3; ++k) {
                if (four) {
                    p[2][k] = uint8_t((2 * p[0][k] + p[1][k]) / 3);
                    p[3][k] = uint8_t((2 * p[1][k] + p[0][k]) / 3);
                } else {
                    p[2][k] = uint8_t((p[0][k] + p[1][k]) / 2);
                    p[3][k] = 0;
                }
            }
            for (int i = 0; i < 4; ++i) p[i][3] = 255;
            // DXT1 here is always opaque: the game's DXT1 menu textures (stone, title) have no punch-through holes
            uint32_t lut = uint32_t(cb[4]) | (uint32_t(cb[5]) << 8) | (uint32_t(cb[6]) << 16) | (uint32_t(cb[7]) << 24);
            for (int j = 0; j < 4; ++j)
                for (int i = 0; i < 4; ++i) {
                    uint8_t* o = im.at(bx * 4 + i, by * 4 + j);
                    const uint8_t* c = p[lut & 3];
                    lut >>= 2;
                    o[0] = c[0];
                    o[1] = c[1];
                    o[2] = c[2];
                    o[3] = dxt5 ? alpha[j * 4 + i] : c[3];
                }
        }
    return im;
}

Bytes png_encode(const Image& im) {
    size_t len = 0;
    void* mem = tdefl_write_image_to_png_file_in_memory_ex(im.px.data(), im.w, im.h, im.ch, &len, 6, MZ_FALSE);
    Bytes out;
    if (mem) {
        out.assign(static_cast<uint8_t*>(mem), static_cast<uint8_t*>(mem) + len);
        mz_free(mem);
    }
    return out;
}

// ================================================================================================= Pillow's operations

Image to_gray(const Image& rgb) {
    Image g = make_image(rgb.w, rgb.h, 1);
    for (size_t i = 0, n = size_t(rgb.w) * size_t(rgb.h); i < n; ++i) {
        const uint8_t* p = &rgb.px[i * 3];
        g.px[i] = uint8_t((uint32_t(p[0]) * 19595 + uint32_t(p[1]) * 38470 + uint32_t(p[2]) * 7471 + 0x8000) >> 16);
    }
    return g;
}

Image crop(const Image& im, int x0, int y0, int x1, int y1) {
    Image o = make_image(std::max(0, x1 - x0), std::max(0, y1 - y0), im.ch);
    for (int y = 0; y < o.h; ++y) {
        const int sy = y + y0;
        if (sy < 0 || sy >= im.h) continue;
        for (int x = 0; x < o.w; ++x) {
            const int sx = x + x0;
            if (sx < 0 || sx >= im.w) continue;
            std::memcpy(o.at(x, y), im.at(sx, sy), size_t(im.ch));
        }
    }
    return o;
}

namespace {

// Pillow's RankFilter.filter expands the image by size / 2 (the edge pixels repeated) and filters the expanded copy,
// so the border is filtered too.
Image rank_filter(const Image& in, int size, bool maximum) {
    Image out = in;
    const int m = size / 2;
    std::vector<uint8_t> win(size_t(size) * size_t(size));
    for (int y = 0; y < in.h; ++y)
        for (int x = 0; x < in.w; ++x) {
            size_t k = 0;
            for (int j = -m; j <= m; ++j)
                for (int i = -m; i <= m; ++i) {
                    const int sx = x + i, sy = y + j;
                    win[k++] = in.px[size_t(std::clamp(sy, 0, in.h - 1)) * size_t(in.w) + size_t(std::clamp(sx, 0, in.w - 1))];
                }
            if (maximum) {
                out.px[size_t(y) * size_t(in.w) + size_t(x)] = *std::max_element(win.begin(), win.end());
            } else {
                const size_t mid = win.size() / 2;
                std::nth_element(win.begin(), win.begin() + long(mid), win.end());
                out.px[size_t(y) * size_t(in.w) + size_t(x)] = win[mid];
            }
        }
    return out;
}

// Pillow's BoxBlur.c: one horizontal pass with a fractional radius. The window is the pixel, `radius` pixels each
// side (the edge pixel repeated beyond the image), and a partial weight on the two pixels just outside it.
void box_pass(const uint8_t* in, uint8_t* out, int n, float float_radius) {
    const int radius = int(float_radius);
    const uint32_t ww = uint32_t(float(1u << 24) / (float_radius * 2 + 1));
    const uint32_t fw = ((1u << 24) - uint32_t(radius * 2 + 1) * ww) / 2;
    auto px = [&](int i) -> uint64_t { return in[std::clamp(i, 0, n - 1)]; };
    uint64_t acc = 0;
    for (int k = -radius; k <= radius; ++k) acc += px(k);
    for (int x = 0; x < n; ++x) {
        const uint64_t bulk = acc * ww + (px(x - radius - 1) + px(x + radius + 1)) * uint64_t(fw);
        out[x] = uint8_t((bulk + (1u << 23)) >> 24);
        acc += px(x + radius + 1) - px(x - radius);
    }
}

// Pillow's _gaussian_blur_radius, in the float arithmetic it uses.
float gaussian_box_radius(float radius, int passes) {
    const float sigma2 = radius * radius / float(passes);
    const float L = float(std::sqrt(12.0 * double(sigma2) + 1.0));
    const float l = float(std::floor((double(L) - 1.0) / 2.0));
    float a = (2 * l + 1) * (l * (l + 1) - 3 * sigma2);
    a /= 6 * (sigma2 - (l + 1) * (l + 1));
    return l + a;
}

}  // namespace

Image median_filter(const Image& g, int size) { return rank_filter(g, size, false); }
Image max_filter3(const Image& g) { return rank_filter(g, 3, true); }

Image gaussian_blur(const Image& in, double radius) {
    if (radius <= 0) return in;
    const float r = gaussian_box_radius(float(radius), 3);
    Image cur = in;
    std::vector<uint8_t> line_in, line_out;
    for (int c = 0; c < in.ch; ++c) {
        // three horizontal passes, then three vertical ones, each rounded to 8 bits (as Pillow does)
        for (int pass = 0; pass < 6; ++pass) {
            const bool horizontal = pass < 3;
            const int lines = horizontal ? cur.h : cur.w, len = horizontal ? cur.w : cur.h;
            const int step = horizontal ? cur.ch : cur.w * cur.ch;
            for (int l = 0; l < lines; ++l) {
                uint8_t* base = horizontal ? cur.at(0, l) + c : cur.at(l, 0) + c;
                line_in.resize(size_t(len));
                line_out.resize(size_t(len));
                for (int i = 0; i < len; ++i) line_in[size_t(i)] = base[size_t(i) * size_t(step)];
                box_pass(line_in.data(), line_out.data(), len, r);
                for (int i = 0; i < len; ++i) base[size_t(i) * size_t(step)] = line_out[size_t(i)];
            }
        }
    }
    return cur;
}

// ================================================================================================= cleaning the lettering

namespace {

Image subtract_clamped(const Image& a, const Image& b) {   // ImageChops.subtract: max(a - b, 0)
    Image o = a;
    for (size_t i = 0; i < o.px.size(); ++i) o.px[i] = uint8_t(std::max(0, int(a.px[i]) - int(b.px[i])));
    return o;
}

struct Band {
    bool ok = false;
    int top = 0, bot = 0;
    std::vector<int> rows;
};

// Rows (top, bottom) of the line of letters, found where the line starts (the left part of the area).
Band find_band(const Image& mask, int x0, int x1, int thr) {
    Band b;
    const int w = mask.w, h = mask.h;
    b.rows.assign(size_t(h), 0);
    for (int y = 0; y < h; ++y)
        for (int x = x0; x < std::min(x1, w); ++x)
            if (mask.px[size_t(y) * size_t(w) + size_t(x)] > thr) ++b.rows[size_t(y)];
    int peak = 0;
    for (int v : b.rows) peak = std::max(peak, v);
    if (peak < 20) return b;
    const int level = std::max(5, peak / 14);
    int best = int(std::find(b.rows.begin(), b.rows.end(), peak) - b.rows.begin());
    int top = best, bot = best;
    auto at = [&](int i) { return b.rows[size_t(i)]; };
    while (top - 1 >= 0 && (at(top - 1) >= level || (top - 2 >= 0 && at(top - 2) >= level))) --top;
    while (bot + 1 < h && (at(bot + 1) >= level || (bot + 2 < h && at(bot + 2) >= level))) ++bot;
    b.ok = true;
    b.top = top;
    b.bot = bot + 1;
    return b;
}

// First column of the line: ink in it and in at least two of the next three (a lone speck of grain is not a letter).
int find_first_col(const Image& mask, int top, int bot, int thr) {
    std::vector<char> cols(size_t(mask.w), 0);
    for (int x = 0; x < mask.w; ++x) {
        int n = 0;
        for (int y = top; y < bot; ++y) n += mask.px[size_t(y) * size_t(mask.w) + size_t(x)] > thr;
        cols[size_t(x)] = n >= 3;
    }
    for (int x = 0; x + 3 < mask.w; ++x)
        if (cols[size_t(x)] && cols[size_t(x) + 1] + cols[size_t(x) + 2] + cols[size_t(x) + 3] >= 2) return x;
    return -1;
}

struct Line {
    int left = 0, right = 0, top = 0, bot = 0;
    Image diff;       // area sized
    int area[4]{};
    int cov_h = 0;
    int thr = kThr;
};

bool make_name_line(const Image& pic, const NameMetric& m, Line& L) {
    std::memcpy(L.area, kNameArea, sizeof L.area);
    L.cov_h = kNameCovH;
    const Image crop_l = to_gray(crop(pic, kNameArea[0], kNameArea[1], kNameArea[2], kNameArea[3]));
    const Image bg = median_filter(crop_l, 11);
    L.diff = subtract_clamped(bg, crop_l);   // dark letters on the paper
    const Band b = find_band(L.diff, 0, 300, kThr);
    if (!b.ok) return false;
    const int left = find_first_col(L.diff, b.top, b.bot, kThr);
    if (left < 0) return false;
    int base_pic = b.top;
    for (int y = b.top; y < b.bot; ++y)
        if (b.rows[size_t(y)] >= b.rows[size_t(base_pic)]) base_pic = y;   // the last row with the most ink
    L.left = kNameArea[0] + left;
    const int oy = kNameArea[1] + base_pic - m.baseline;
    L.right = L.left + int(m.width * 1.08) + 8;
    const int top = std::min(kNameArea[1] + b.top, oy + m.ink_top);
    const int bot = std::max(kNameArea[1] + b.bot, oy + m.ink_bottom);
    L.top = top;
    L.bot = bot;
    return true;
}

void make_load_line(const Image& pic, Line& L) {
    std::memcpy(L.area, kLoadArea, sizeof L.area);
    L.cov_h = kLoadCovH;
    const Image crop_l = to_gray(crop(pic, kLoadArea[0], kLoadArea[1], kLoadArea[2], kLoadArea[3]));
    const Image bg = median_filter(crop_l, 11);
    L.diff = subtract_clamped(crop_l, bg);   // light letters
    L.left = kLoadFixed[0];
    L.right = kLoadFixed[2];
    const int oy = kLoadFixed[1] - kLoadInk[0];
    L.top = kLoadFixed[1];
    L.bot = oy + kLoadInk[1];
}

// Picture-sized mask of the letter pixels inside the English line's box. The filters only reach a few pixels, so they
// run on a window around the box (zeros all round, which the edge repeat keeps zero) and the result is placed in an
// empty picture-sized mask: the same pixels as filtering the whole picture, a lot less work.
Image erase_mask(const Line& L) {
    const int bx0 = L.left - 6, by0 = L.top - 4, bx1 = L.right + 6, by1 = L.bot + 4;
    Image found = crop(L.diff, bx0 - L.area[0], by0 - L.area[1], bx1 - L.area[0], by1 - L.area[1]);
    for (auto& v : found.px) v = v > L.thr / 3 ? 255 : 0;
    const int wx0 = std::max(0, bx0 - 6), wy0 = std::max(0, by0 - 6), wx1 = std::min(kSize, bx1 + 6), wy1 = std::min(kSize, by1 + 6);
    Image win = make_image(wx1 - wx0, wy1 - wy0, 1);
    for (int y = 0; y < found.h; ++y)
        for (int x = 0; x < found.w; ++x) {
            const int px = bx0 + x - wx0, py = by0 + y - wy0;
            if (px >= 0 && py >= 0 && px < win.w && py < win.h) win.px[size_t(py) * size_t(win.w) + size_t(px)] = found.px[size_t(y) * size_t(found.w) + size_t(x)];
        }
    win = gaussian_blur(max_filter3(win), 0.8);
    Image m = make_image(kSize, kSize, 1);
    for (int y = 0; y < win.h; ++y) std::memcpy(&m.px[size_t(wy0 + y) * kSize + size_t(wx0)], &win.px[size_t(y) * size_t(win.w)], size_t(win.w));
    return m;
}

struct Box {
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool empty = true;
};
Box bbox_of(const Image& g) {
    Box b;
    b.x0 = g.w;
    b.y0 = g.h;
    b.x1 = b.y1 = 0;
    for (int y = 0; y < g.h; ++y)
        for (int x = 0; x < g.w; ++x)
            if (g.px[size_t(y) * size_t(g.w) + size_t(x)]) {
                b.x0 = std::min(b.x0, x);
                b.y0 = std::min(b.y0, y);
                b.x1 = std::max(b.x1, x + 1);
                b.y1 = std::max(b.y1, y + 1);
                b.empty = false;
            }
    return b;
}

// Paints the paper back where `mask` is set: a smooth background that ignores the letters (from fine to coarse
// normalised blurs) plus the paper's grain copied from `grain_dy` rows away.
void repaint(Image& pic, const Image& mask, Box area, int grain_dy) {
    const int pad = 12;
    const int bx0 = std::max(0, area.x0 - pad), by0 = std::max(0, area.y0 - pad), bx1 = std::min(kSize, area.x1 + pad), by1 = std::min(kPicH, area.y1 + pad);
    const Image cropped = crop(pic, bx0, by0, bx1, by1);
    const Image m = crop(mask, bx0, by0, bx1, by1);
    const int w = cropped.w, h = cropped.h;
    Image hole = make_image(w, h, 1), known = make_image(w, h, 1);
    for (size_t i = 0; i < hole.px.size(); ++i) {
        hole.px[i] = m.px[i] > 10 ? 255 : 0;
        known.px[i] = uint8_t(255 - hole.px[i]);
    }
    Image fill = cropped;
    std::vector<size_t> todo;
    for (size_t i = 0; i < hole.px.size(); ++i)
        if (hole.px[i]) todo.push_back(i);
    Image premul = cropped;
    for (size_t i = 0; i < known.px.size(); ++i)
        if (!known.px[i])
            for (int c = 0; c < 3; ++c) premul.px[i * 3 + size_t(c)] = 0;   // multiply by 255 keeps a pixel, by 0 drops it
    for (double r : {2.0, 4.0, 8.0, 16.0, 32.0}) {
        if (todo.empty()) break;
        const Image np = gaussian_blur(premul, r), dp = gaussian_blur(known, r);
        std::vector<size_t> rest;
        for (size_t i : todo) {
            const int d = dp.px[i];
            if (d > 40)
                for (int c = 0; c < 3; ++c) fill.px[i * 3 + size_t(c)] = uint8_t(std::min(255, np.px[i * 3 + size_t(c)] * 255 / d));
            else
                rest.push_back(i);
        }
        todo = std::move(rest);
    }
    // paper grain: the fine detail of rows just outside the line
    const int sy = std::max(0, std::min(kPicH - h, by0 + grain_dy));
    const Image near_ = crop(pic, bx0, sy, bx1, sy + h);
    const Image soft = gaussian_blur(near_, 3);
    const Image smoothed = gaussian_blur(fill, 1);
    Image filled = smoothed;
    for (size_t i = 0; i < filled.px.size(); ++i) {
        const int detail = std::clamp(int(near_.px[i]) - int(soft.px[i]) + 128, 0, 255);   // subtract(near, blur, 1, 128)
        filled.px[i] = uint8_t(std::clamp(int(smoothed.px[i]) + detail - 128, 0, 255));      // add(smoothed, detail, 1, -128)
    }
    // composite(filled, crop, mask): Pillow's 8 bit blend
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const size_t mi = size_t(y) * size_t(w) + size_t(x);
            const int mk = m.px[mi];
            for (int c = 0; c < 3; ++c) {
                const int a = cropped.px[mi * 3 + size_t(c)], b = filled.px[mi * 3 + size_t(c)];
                int tmp = a * (255 - mk) + b * mk + 128;
                tmp = ((tmp >> 8) + tmp) >> 8;
                pic.px[(size_t(by0 + y) * size_t(pic.w) + size_t(bx0 + x)) * 3 + size_t(c)] = uint8_t(tmp);
            }
        }
}

}  // namespace

Image plain_crop_painting(const Image& rgb) { return crop(rgb, 0, 0, kSize, kPicH); }

namespace {
Result<Image> clean_with_key(const Image& rgb, const std::string& key) {
    const NameMetric* nm = metric_for(key);
    if (!nm || rgb.w != kSize || rgb.h != kSize || rgb.ch != 3) return make_error(ErrorCode::InvalidArgument, key, "Not a loading screen.", "");
    Image pic = rgb;
    Line name, load;
    if (!make_name_line(pic, *nm, name)) return make_error(ErrorCode::InvalidArgument, key, "No lettering found.", "");
    make_load_line(pic, load);
    const Image m1 = erase_mask(name), m2 = erase_mask(load);
    Box b1 = bbox_of(m1), b2 = bbox_of(m2);
    if (b1.empty) b1 = {kNameArea[0], kNameArea[1], kNameArea[2], kNameArea[3], false};
    if (b2.empty) b2 = {kLoadArea[0], kLoadArea[1], kLoadArea[2], kLoadArea[3], false};
    repaint(pic, m1, b1, name.cov_h + 6);
    repaint(pic, m2, b2, -(load.cov_h + 6));
    return crop(pic, 0, 0, kSize, kPicH);
}
}  // namespace

Result<Image> clean_painting(const Image& rgb1024, const std::string& key) { return clean_with_key(rgb1024, key); }

Image make_logo(const Image& title) {
    Image canvas = make_image(1024 + 256, 720, 3);
    const Image main_part = crop(title, 0, 0, 1024, 720);
    for (int y = 0; y < 720; ++y) std::memcpy(canvas.at(0, y), main_part.at(0, y), size_t(1024) * 3);
    // the right part is stored rotated in the strip under the main block (one row in from each edge of the strip)
    const Image strip = crop(title, 0, 729, 720, 983);   // 720 x 254
    for (int y = 0; y < 720; ++y)
        for (int x = 0; x < 254; ++x) std::memcpy(canvas.at(1025 + x, y), strip.at(719 - y, x), 3);   // rotate(90): counter clockwise
    return to_gray(crop(canvas, 120, 60, 1170, 510));
}

// ================================================================================================= the whole job

const std::vector<std::string>& painting_keys() {
    static const std::vector<std::string> k = {"13", "10", "05", "14", "16", "15", "08", "03"};
    return k;
}

bool header_art_complete(const fs::path& dir) {
    std::error_code ec;
    if (!fs::is_regular_file(dir / "logo.png", ec)) return false;
    for (const auto& k : painting_keys())
        if (!fs::is_regular_file(dir / (k + ".png"), ec)) return false;
    return true;
}

namespace {

Result<Bytes> read_bytes(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return make_error(ErrorCode::NotFound, path_to_utf8(p), "A game file needed for the header pictures is not there.", "");
    f.seekg(0, std::ios::end);
    const std::streamoff n = f.tellg();
    if (n < 0 || n > (256ll << 20)) return bad_file(path_to_utf8(p));
    f.seekg(0);
    Bytes b;
    b.resize(size_t(n));
    f.read(reinterpret_cast<char*>(b.data()), n);
    if (!f) return bad_file(path_to_utf8(p));
    return b;
}

Status write_png(const fs::path& dir, const std::string& name, const Image& im) {
    const Bytes png = png_encode(im);
    if (png.empty()) return make_error(ErrorCode::Internal, name, "The picture could not be saved.", "");
    std::error_code ec;
    fs::create_directories(dir, ec);
    const fs::path tmp = dir / (name + ".tmp"), dst = dir / name;
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        f.write(reinterpret_cast<const char*>(png.data()), std::streamsize(png.size()));
        if (!f) return make_error(ErrorCode::IoError, name, "The picture could not be saved.", "Check free disk space.");
    }
    return rename_retry(tmp, dst);
}

// menu/<name>.tpf.dcx -> the first texture of the pack as a 1024 x 1024 RGB image
Result<Image> load_texture(const fs::path& usrdir, const std::string& file, const char* want_name) {
    auto raw = read_bytes(usrdir / "menu" / path_from_utf8(file));
    if (!raw.ok()) return raw.error();
    auto tpf = dcx_decode(raw.value());
    if (!tpf.ok()) return tpf.error();
    auto entries = tpf_entries(tpf.value());
    if (!entries.ok()) return entries.error();
    const TpfEntry* e = nullptr;
    for (const auto& x : entries.value())
        if (!want_name || x.name == want_name) {
            e = &x;
            break;
        }
    if (!e || e->w != kSize || e->h != kSize || e->size < size_t(kSize) * kSize / 2) return bad_file(file);
    return dxt1_decode(tpf->data() + e->offset, e->size, kSize, kSize);
}

}  // namespace

Result<ExtractStats> extract_header_art(const fs::path& usrdir, const fs::path& art_dir, const OpContext& ctx) {
    ExtractStats st;
    std::error_code ec;
    if (!fs::is_directory(usrdir / "menu", ec)) return make_error(ErrorCode::GameFilesMissing, path_to_utf8(usrdir), "The game folder has no menu folder, so the header pictures cannot be made.", "");
    std::vector<std::string> jobs = {"logo"};
    for (const auto& k : painting_keys()) jobs.push_back(k);
    for (size_t i = 0; i < jobs.size(); ++i) {
        if (ctx.cancelled()) return make_error(ErrorCode::Cancelled, "art", "Cancelled.", "");
        const std::string out = jobs[i] + ".png";
        ctx.report_step("art", 0, 100, i, jobs.size(), out);
        if (fs::is_regular_file(art_dir / out, ec)) {
            ++st.kept;
            continue;
        }
        if (jobs[i] == "logo") {
            auto tex = load_texture(usrdir, "menu.tpf.dcx", "Title");
            if (!tex.ok()) {
                ++st.missing;
                continue;
            }
            if (auto w = write_png(art_dir, out, make_logo(tex.value())); !w.ok()) return w.error();
        } else {
            auto tex = load_texture(usrdir, jobs[i] + ".tpf.dcx", nullptr);
            if (!tex.ok()) {
                ++st.missing;
                continue;
            }
            auto cleaned = clean_with_key(tex.value(), jobs[i]);
            if (cleaned.ok()) ++st.cleaned;
            else ++st.plain;
            if (auto w = write_png(art_dir, out, cleaned.ok() ? cleaned.value() : plain_crop_painting(tex.value())); !w.ok()) return w.error();
        }
        ++st.made;
    }
    ctx.report_step("art", 0, 100, jobs.size(), jobs.size(), "");
    return st;
}

}  // namespace desmm::art
