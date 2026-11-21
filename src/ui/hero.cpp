// SPDX-License-Identifier: MIT
#include "ui/hero.hpp"

#include <algorithm>
#include <cmath>

namespace desmm::ui {

const std::vector<HeroEntry>& hero_table() {
    static const std::vector<HeroEntry> t = {{13, -92}, {10, -17}, {5, -58}, {14, 0}, {16, -62}, {15, -65}, {8, 0}, {3, -136}};
    return t;
}

namespace {

struct Canvas {   // premultiplied float RGBA
    int w, h;
    std::vector<float> p;
    Canvas(int w_, int h_) : w(w_), h(h_), p(size_t(w_) * size_t(h_) * 4, 0.f) {}
    float* at(int x, int y) { return &p[(size_t(y) * size_t(w) + size_t(x)) * 4]; }
};

float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

// CSS: brightness(.62) saturate(.7) contrast(1.05), each clamped, on straight colour.
void css_filter(float& r, float& g, float& b) {
    r = clamp01(r * 0.62f);
    g = clamp01(g * 0.62f);
    b = clamp01(b * 0.62f);
    const float s = 0.7f;
    const float nr = (0.213f + 0.787f * s) * r + (0.715f - 0.715f * s) * g + (0.072f - 0.072f * s) * b;
    const float ng = (0.213f - 0.213f * s) * r + (0.715f + 0.285f * s) * g + (0.072f - 0.072f * s) * b;
    const float nb = (0.213f - 0.213f * s) * r + (0.715f - 0.715f * s) * g + (0.072f + 0.928f * s) * b;
    r = clamp01(nr);
    g = clamp01(ng);
    b = clamp01(nb);
    const float c = 1.05f;
    r = clamp01((r - 0.5f) * c + 0.5f);
    g = clamp01((g - 0.5f) * c + 0.5f);
    b = clamp01((b - 0.5f) * c + 0.5f);
}

// Bilinear sample of the painting at continuous pixel coordinates (centres at +0.5), edge clamped; straight RGBA 0..1.
void sample(const Rgba& img, float x, float y, float out[4]) {
    const float fx = x - 0.5f, fy = y - 0.5f;
    const int x0 = int(std::floor(fx)), y0 = int(std::floor(fy));
    const float tx = fx - float(x0), ty = fy - float(y0);
    auto px = [&](int xx, int yy, int c) {
        xx = std::clamp(xx, 0, img.w - 1);
        yy = std::clamp(yy, 0, img.h - 1);
        return float(img.px[(size_t(yy) * size_t(img.w) + size_t(xx)) * 4 + size_t(c)]) / 255.f;
    };
    for (int c = 0; c < 4; ++c) {
        const float a = px(x0, y0, c) * (1 - tx) + px(x0 + 1, y0, c) * tx;
        const float b = px(x0, y0 + 1, c) * (1 - tx) + px(x0 + 1, y0 + 1, c) * tx;
        out[c] = a * (1 - ty) + b * ty;
    }
}

// Fraction of the pixel [p, p+1) covered by [lo, hi).
float cover(int p, float lo, float hi) { return clamp01(std::min(float(p + 1), hi) - std::max(float(p), lo)); }

// Draws the part (sx,sy,sw,sh) of `src` into the canvas rectangle (dx,dy,dw,dh) with the colour filter (premultiplied).
void draw_image(Canvas& c, const Rgba& src, float sx, float sy, float sw, float sh, float dx, float dy, float dw, float dh) {
    for (int y = 0; y < c.h; ++y) {
        const float cy = cover(y, dy, dy + dh);
        if (cy <= 0) continue;
        for (int x = 0; x < c.w; ++x) {
            const float cx = cover(x, dx, dx + dw);
            if (cx <= 0) continue;
            const float u = sx + (float(x) + 0.5f - dx) / dw * sw;
            const float v = sy + (float(y) + 0.5f - dy) / dh * sh;
            float s[4];
            sample(src, u, v, s);
            css_filter(s[0], s[1], s[2]);
            const float a = s[3] * cx * cy;
            float* o = c.at(x, y);
            o[0] = s[0] * a;
            o[1] = s[1] * a;
            o[2] = s[2] * a;
            o[3] = a;
        }
    }
}

void box_blur_h(const std::vector<float>& in, std::vector<float>& out, int w, int h, int r) {
    const float inv = 1.f / float(2 * r + 1);
    for (int y = 0; y < h; ++y)
        for (int ch = 0; ch < 4; ++ch) {
            const float* row = &in[size_t(y) * size_t(w) * 4 + size_t(ch)];
            float* o = &out[size_t(y) * size_t(w) * 4 + size_t(ch)];
            float acc = 0;
            for (int i = -r; i <= r; ++i) acc += (i >= 0 && i < w) ? row[size_t(i) * 4] : 0.f;   // outside = transparent
            for (int x = 0; x < w; ++x) {
                o[size_t(x) * 4] = acc * inv;
                const int add = x + r + 1, sub = x - r;
                if (add < w) acc += row[size_t(add) * 4];
                if (sub >= 0) acc -= row[size_t(sub) * 4];
            }
        }
}

void box_blur_v(const std::vector<float>& in, std::vector<float>& out, int w, int h, int r) {
    const float inv = 1.f / float(2 * r + 1);
    for (int x = 0; x < w; ++x)
        for (int ch = 0; ch < 4; ++ch) {
            float acc = 0;
            for (int i = -r; i <= r; ++i) acc += (i >= 0 && i < h) ? in[(size_t(i) * size_t(w) + size_t(x)) * 4 + size_t(ch)] : 0.f;
            for (int y = 0; y < h; ++y) {
                out[(size_t(y) * size_t(w) + size_t(x)) * 4 + size_t(ch)] = acc * inv;
                const int add = y + r + 1, sub = y - r;
                if (add < h) acc += in[(size_t(add) * size_t(w) + size_t(x)) * 4 + size_t(ch)];
                if (sub >= 0) acc -= in[(size_t(sub) * size_t(w) + size_t(x)) * 4 + size_t(ch)];
            }
        }
}

// Gaussian blur of the given sigma as three box passes (a standard approximation), on premultiplied data.
void gaussian_blur(Canvas& c, float sigma) {
    const int n = 3;
    const float ideal = std::sqrt(12.f * sigma * sigma / float(n) + 1.f);
    int wl = int(std::floor(ideal));
    if (wl % 2 == 0) --wl;
    const int wu = wl + 2;
    const float m = std::round((12.f * sigma * sigma - float(n * wl * wl) - 4.f * float(n * wl) - 3.f * float(n)) / (-4.f * float(wl) - 4.f));
    std::vector<float> tmp(c.p.size());
    for (int i = 0; i < n; ++i) {
        const int r = ((float(i) < m ? wl : wu) - 1) / 2;
        box_blur_h(c.p, tmp, c.w, c.h, r);
        box_blur_v(tmp, c.p, c.w, c.h, r);
    }
}

}  // namespace

Rgba bake_hero(const Rgba& img, int y, int W, int H) {
    Rgba out;
    if (img.empty() || W <= 0 || H <= 0) return out;
    const float ih = 960.f * float(img.h) / float(img.w);
    const float k = float(img.w) / 960.f;

    // 1. the background to the band's edge: a blurred, stretched strip from the painting's left side
    Canvas bg(W, H);
    {
        const float sx = std::round(450.f * k), sw = std::round(30.f * k);
        draw_image(bg, img, sx, 0, sw, float(img.h), 300.f, float(y) - 30.f, float(W) - 300.f + 40.f, ih);
        gaussian_blur(bg, 30.f);
    }
    // 2. the painting on top, fading out between x 360 and 525
    Canvas top(W, H);
    draw_image(top, img, 0, 0, float(img.w), float(img.h), -430.f, float(y) - 30.f, 960.f, ih);
    const float f0 = 360.f, f1 = 525.f;
    for (int yy = 0; yy < H; ++yy)
        for (int x = 0; x < W; ++x) {
            const float t = clamp01((float(x) + 0.5f - f0) / (f1 - f0));
            float* p = top.at(x, yy);
            const float a = 1.f - t;
            for (int c = 0; c < 4; ++c) p[c] *= a;
        }
    // 3. composite (source-over), then the left fade and the top/bottom fade
    out.w = W;
    out.h = H;
    out.px.assign(size_t(W) * size_t(H) * 4, 0);
    for (int yy = 0; yy < H; ++yy) {
        const float fy = (float(yy) + 0.5f) / float(H);
        float vf;
        if (fy < 0.25f) vf = 0.55f + (1.f - 0.55f) * (fy / 0.25f);
        else if (fy <= 0.55f) vf = 1.f;
        else vf = 1.f - (fy - 0.55f) / 0.45f;
        for (int x = 0; x < W; ++x) {
            const float fx = (float(x) + 0.5f) / float(W);
            const float hf = fx < 0.23f ? fx / 0.23f : 1.f;
            const float* b = bg.at(x, yy);
            const float* t = top.at(x, yy);
            float p[4];
            for (int c = 0; c < 4; ++c) p[c] = t[c] + b[c] * (1.f - t[3]);
            const float m = hf * vf;
            const float a = p[3] * m;
            uint8_t* o = &out.px[(size_t(yy) * size_t(W) + size_t(x)) * 4];
            if (a > 0.0001f)
                for (int c = 0; c < 3; ++c) o[c] = uint8_t(std::lround(clamp01(p[c] * m / a) * 255.f));
            o[3] = uint8_t(std::lround(clamp01(a) * 255.f));
        }
    }
    return out;
}

}  // namespace desmm::ui
