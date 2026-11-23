// SPDX-License-Identifier: MIT
#include "ui/hero_painter.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>

namespace desmm::ui {

Rgba load_png_rgba(const std::string& path) {
    Rgba out;
    SDL_Surface* s = SDL_LoadPNG(path.c_str());
    if (!s) return out;
    SDL_Surface* c = SDL_ConvertSurface(s, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(s);
    if (!c) return out;
    out.w = c->w;
    out.h = c->h;
    out.px.resize(size_t(c->w) * size_t(c->h) * 4);
    for (int y = 0; y < c->h; ++y) std::copy_n(static_cast<const uint8_t*>(c->pixels) + size_t(y) * size_t(c->pitch), size_t(c->w) * 4, out.px.begin() + long(size_t(y) * size_t(c->w) * 4));
    SDL_DestroySurface(c);
    return out;
}

namespace {
std::string art_file(const std::string& dir, int id) {
    char name[16];
    std::snprintf(name, sizeof name, "%02d.png", id);
    return (std::filesystem::path(dir) / name).string();
}
}  // namespace

HeroPainter::HeroPainter(SDL_Renderer* renderer, std::string art_dir) : r_(renderer), dir_(std::move(art_dir)) {}

HeroPainter::~HeroPainter() {
    if (pending_valid_) pending_.wait();
    for (SDL_Texture* t : cache_)
        if (t) SDL_DestroyTexture(t);
    if (logo_) SDL_DestroyTexture(logo_);
}

SDL_Texture* HeroPainter::make_texture(const Rgba& img) {
    if (img.empty()) return nullptr;
    SDL_Surface* s = SDL_CreateSurfaceFrom(img.w, img.h, SDL_PIXELFORMAT_RGBA32, const_cast<uint8_t*>(img.px.data()), img.w * 4);
    if (!s) return nullptr;
    SDL_Texture* t = SDL_CreateTextureFromSurface(r_, s);
    SDL_DestroySurface(s);
    if (t) SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
    return t;
}

void HeroPainter::reset() {
    if (pending_valid_) {
        pending_.wait();
        pending_valid_ = false;
    }
    for (SDL_Texture* t : cache_)
        if (t) SDL_DestroyTexture(t);
    cache_.clear();
    if (logo_) SDL_DestroyTexture(logo_);
    logo_ = nullptr;
    cur_ = {};
    prev_ = {};
    has_art_ = false;
    started_ = false;
    fading_ = false;
    index_ = 0;
}

bool HeroPainter::load(bool synchronous, int first_index) {
    sync_ = synchronous;
    std::error_code ec;
    if (dir_.empty() || !std::filesystem::is_directory(dir_, ec)) return false;
    // the logo: drawn with the "screen" blend of the mockup, approximated by additive blending on the dark header
    if (SDL_Surface* s = SDL_LoadPNG((std::filesystem::path(dir_) / "logo.png").string().c_str())) {
        SDL_Surface* c = SDL_ConvertSurface(s, SDL_PIXELFORMAT_RGBA32);
        SDL_DestroySurface(s);
        if (c) {
            logo_w_ = c->w;
            logo_h_ = c->h;
            logo_ = SDL_CreateTextureFromSurface(r_, c);
            SDL_DestroySurface(c);
            if (logo_) SDL_SetTextureBlendMode(logo_, SDL_BLENDMODE_ADD);
            has_art_ = has_art_ || logo_ != nullptr;
        }
    }
    bool any = false;
    for (const auto& e : hero_table())
        if (std::filesystem::is_regular_file(art_file(dir_, e.id), ec)) any = true;
    has_art_ = has_art_ || any;
    if (!any) return has_art_;
    index_ = first_index;
    request(index_);
    if (sync_) take_ready(0);
    started_ = true;
    return has_art_;
}

void HeroPainter::request(int index) {
    const auto& t = hero_table();
    // skip paintings that are not there (the player may have extracted only some)
    for (size_t k = 0; k < t.size(); ++k) {
        const HeroEntry& e = t[size_t(index + int(k)) % t.size()];
        std::error_code ec;
        if (!std::filesystem::is_regular_file(art_file(dir_, e.id), ec)) continue;
        index_ = int((size_t(index) + k) % t.size());
        const std::string path = art_file(dir_, e.id);
        const int y = e.y;
        pending_ = std::async(sync_ ? std::launch::deferred : std::launch::async, [path, y] { return bake_hero(load_png_rgba(path), y); });
        pending_valid_ = true;
        return;
    }
}

void HeroPainter::start_fade(SDL_Texture* t, double now_s) {
    prev_ = cur_;
    cur_.tex = t;
    cur_.alpha = 0;
    if (!prev_.tex) {
        cur_.alpha = 1;   // the first painting simply appears
        fading_ = false;
    } else {
        fading_ = true;
        fade_start_ = now_s;
        prev_.alpha = 1;
    }
    last_switch_ = now_s;
}

bool HeroPainter::take_ready(double now_s) {
    if (!pending_valid_) return false;
    if (!sync_ && pending_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
    Rgba img = pending_.get();
    pending_valid_ = false;
    SDL_Texture* t = make_texture(img);
    if (!t) return false;
    if (cache_.size() < hero_table().size()) cache_.resize(hero_table().size(), nullptr);
    if (cache_[size_t(index_)]) SDL_DestroyTexture(cache_[size_t(index_)]);
    cache_[size_t(index_)] = t;
    start_fade(t, now_s);
    return true;
}

bool HeroPainter::update(double now_s) {
    bool changed = false;
    if (pending_valid_) changed = take_ready(now_s) || changed;
    if (fading_) {
        const double t = std::clamp((now_s - fade_start_) / kFade, 0.0, 1.0);
        cur_.alpha = float(t);
        prev_.alpha = float(1.0 - t);
        if (t >= 1.0) {
            fading_ = false;
            prev_.tex = nullptr;
        }
        changed = true;
    }
    if (started_ && !pending_valid_ && !fading_ && cur_.tex && now_s - last_switch_ >= kPeriod) {
        // next painting that exists: cached ones just fade in, the others are baked first
        const auto& t = hero_table();
        const int next = (index_ + 1) % int(t.size());
        if (size_t(next) < cache_.size() && cache_[size_t(next)]) {
            index_ = next;
            start_fade(cache_[size_t(next)], now_s);
            changed = true;
        } else {
            request(next);
        }
    }
    return changed;
}

int HeroPainter::next_wake_ms(double now_s) const {
    if (!started_ || !cur_.tex) return -1;
    if (fading_ || pending_valid_) return 33;
    return std::max(1, int((last_switch_ + kPeriod - now_s) * 1000.0) + 1);
}

void HeroPainter::draw(int window_w, float scale, float top_y) {
    const float bw = float(kHeroBandW) * scale, bh = float(kHeroBandH) * scale;
    const float left = std::max(0.f, float(window_w) - bw);
    auto paint = [&](const Slot& s) {
        if (!s.tex || s.alpha <= 0) return;
        SDL_SetTextureAlphaMod(s.tex, Uint8(std::clamp(s.alpha, 0.f, 1.f) * 255.f));
        const SDL_FRect dst{left, top_y, bw, bh};
        SDL_RenderTexture(r_, s.tex, nullptr, &dst);
    };
    paint(prev_);
    paint(cur_);
    if (logo_) {
        // 210 px wide, at most 90 px tall, 34 px from the left and 22 below the top of the header
        const float w = 210.f * scale;
        float h = w * float(logo_h_) / float(logo_w_);
        float src_h = float(logo_h_);
        if (h > 90.f * scale) {
            src_h = float(logo_h_) * (90.f * scale) / h;
            h = 90.f * scale;
        }
        const SDL_FRect src{0, 0, float(logo_w_), src_h};
        const SDL_FRect dst{34.f * scale, top_y + 22.f * scale, w, h};
        SDL_RenderTexture(r_, logo_, &src, &dst);
    }
}

}  // namespace desmm::ui
