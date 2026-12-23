// SPDX-License-Identifier: MIT
#include "ui/backdrop_painter.hpp"

#include <cmath>

namespace desmm::ui {

namespace {
SDL_Texture* load_kit_png(SDL_Renderer* r, const std::filesystem::path& file) {
    std::error_code ec;
    if (!std::filesystem::exists(file, ec)) return nullptr;
    SDL_Surface* png = SDL_LoadPNG(file.string().c_str());
    if (!png) return nullptr;
    SDL_Surface* rgba = SDL_ConvertSurface(png, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(png);
    if (!rgba) return nullptr;
    SDL_Texture* t = SDL_CreateTextureFromSurface(r, rgba);   // straight alpha, plain blend: as the RmlUi layer loads them
    SDL_DestroySurface(rgba);
    if (t) SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
    return t;
}
}  // namespace

void BackdropPainter::drop_cache() {
    for (SDL_Texture** t : {&base_, &period_a_, &period_b_}) {
        if (*t) SDL_DestroyTexture(*t);
        *t = nullptr;
    }
    cw_ = ch_ = 0;
}

void BackdropPainter::set_cached(bool cached) {
    cached_ = cached;
    if (!cached) drop_cache();
}

bool BackdropPainter::build_cache(int w, int h) {
    drop_cache();
    SDL_Texture* const out = SDL_GetRenderTarget(r_);
    auto make = [&](SDL_Texture** t) {
        *t = SDL_CreateTexture(r_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, w, h);
        return *t && SDL_SetRenderTarget(r_, *t);
    };
    const SDL_FRect all{0, 0, float(w), float(h)};
    bool ok = make(&base_);
    if (ok) {
        SDL_SetRenderDrawBlendMode(r_, SDL_BLENDMODE_NONE);
        SDL_SetRenderDrawColor(r_, 10, 9, 8, 255);
        SDL_RenderFillRect(r_, &all);
        if (smoke_) SDL_RenderTexture(r_, smoke_, nullptr, &all);
        SDL_SetTextureBlendMode(base_, SDL_BLENDMODE_NONE);
    }
    // each fog picture holds its cloud twice side by side; the left half stretched to the window is one period
    auto period = [&](SDL_Texture* src, SDL_Texture** dst) {
        if (!ok || !src) return;
        ok = make(dst);
        if (!ok) return;
        SDL_SetRenderDrawBlendMode(r_, SDL_BLENDMODE_NONE);
        SDL_SetRenderDrawColor(r_, 0, 0, 0, 0);
        SDL_RenderClear(r_);
        float sw = 0, sh = 0;
        SDL_GetTextureSize(src, &sw, &sh);
        const SDL_FRect half{0, 0, sw / 2, sh};
        SDL_SetTextureBlendMode(src, SDL_BLENDMODE_NONE);   // copy the straight-alpha pixels as they are
        SDL_RenderTexture(r_, src, &half, &all);
        SDL_SetTextureBlendMode(src, SDL_BLENDMODE_BLEND);
        SDL_SetTextureBlendMode(*dst, SDL_BLENDMODE_BLEND);
    };
    period(fog_a_, &period_a_);
    period(fog_b_, &period_b_);
    SDL_SetRenderTarget(r_, out);
    SDL_SetRenderDrawBlendMode(r_, SDL_BLENDMODE_BLEND);
    if (!ok) {
        drop_cache();
        return false;
    }
    cw_ = w;
    ch_ = h;
    return true;
}

void BackdropPainter::reset() {
    drop_cache();
    for (SDL_Texture** t : {&smoke_, &fog_a_, &fog_b_}) {
        if (*t) SDL_DestroyTexture(*t);
        *t = nullptr;
    }
}

void BackdropPainter::load(const std::filesystem::path& kit_dir) {
    reset();
    smoke_ = load_kit_png(r_, kit_dir / "smoke.png");
    fog_a_ = load_kit_png(r_, kit_dir / "fog_a.png");
    fog_b_ = load_kit_png(r_, kit_dir / "fog_b.png");
}

void BackdropPainter::advance(double dt, bool moving) {
    if (!moving || dt <= 0) return;
    phase_a_ = std::fmod(phase_a_ + dt / kPeriodA, 1.0);
    phase_b_ = std::fmod(phase_b_ + dt / kPeriodB, 1.0);
}

void BackdropPainter::draw(int w, int h) {
    const float W = float(w), H = float(h);
    if (cached_ && (cw_ != w || ch_ != h)) build_cache(w, h);
    if (cached_ && base_) {
        const SDL_FRect all{0, 0, W, H};
        SDL_RenderTexture(r_, base_, nullptr, &all);
        auto layer = [&](SDL_Texture* t, double left) {   // left in (-1, 0]: the period at left and the next one after it
            if (!t) return;
            const float x = std::round(float(left) * W);
            const SDL_FRect d1{x, 0, W, H}, d2{x + W, 0, W, H};
            SDL_RenderTexture(r_, t, nullptr, &d1);
            SDL_RenderTexture(r_, t, nullptr, &d2);
        };
        layer(period_a_, -phase_a_);
        layer(period_b_, -1.0 + phase_b_);
        veil(W, H);
        return;
    }
    SDL_SetRenderDrawBlendMode(r_, SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(r_, 10, 9, 8, 255);   // #0a0908, the window's colour
    const SDL_FRect all{0, 0, W, H};
    SDL_RenderFillRect(r_, &all);
    SDL_SetRenderDrawBlendMode(r_, SDL_BLENDMODE_BLEND);
    if (smoke_) SDL_RenderTexture(r_, smoke_, nullptr, &all);
    if (fog_a_) {
        const SDL_FRect d{float(-phase_a_) * W, 0, 2 * W, H};
        SDL_RenderTexture(r_, fog_a_, nullptr, &d);
    }
    if (fog_b_) {
        const SDL_FRect d{float(-1.0 + phase_b_) * W, 0, 2 * W, H};
        SDL_RenderTexture(r_, fog_b_, nullptr, &d);
    }
    veil(W, H);
}

// A dark veil over smoke and fog: the fog stays visible and moving, but its brightest frame stays dark enough for the text that sits near it
// (the owner could not read the text over the wave-4 fog). Strength: see docs/ui-kit.md, "Contrast".
void BackdropPainter::veil(float W, float H) {
    SDL_SetRenderDrawBlendMode(r_, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(r_, 6, 5, 5, kVeilAlpha);
    const SDL_FRect all{0, 0, W, H};
    SDL_RenderFillRect(r_, &all);
}

}  // namespace desmm::ui
