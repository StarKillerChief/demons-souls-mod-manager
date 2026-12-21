// SPDX-License-Identifier: MIT
// Draws the header: the player's own paintings (cross-fading every 6 seconds) and the Demon's Souls logo, straight onto
// the SDL renderer under the RmlUi layer. Everything comes from <data>\mods-manager\art (NN.png and logo.png) and is
// optional: with no art the header is just the dark band with the text title (HeroPainter::has_art() is false).
// Baking runs on a background thread so a slow disk or a large painting never stalls the window.
#pragma once

#include <SDL3/SDL.h>

#include <future>
#include <string>
#include <vector>

#include "ui/hero.hpp"

namespace desmm::ui {

class HeroPainter {
public:
    HeroPainter(SDL_Renderer* renderer, std::string art_dir);
    ~HeroPainter();

    /// Forgets every picture, so load() can be called again (the first-run extraction just made them).
    void reset();
    /// Looks for logo.png and the paintings. Returns true if any art was found.
    bool load(bool synchronous, int first_index = 0);
    bool has_art() const { return has_art_; }

    /// Advances the cross-fade and the 6 second timer. Returns true if the picture changed (repaint).
    bool update(double now_s);
    /// Milliseconds until update() next has something to do; -1 when idle for good (no art).
    int next_wake_ms(double now_s) const;
    bool fading(double now_s) const { return fading_ && now_s < fade_start_ + kFade; }

    /// Draws the paintings band when paintings are on (they are off: the window has the smoke background; the logo is
    /// part of the interface kit now and is drawn by the stylesheet).
    void draw(int window_w, float scale, float top_y);
    void set_paintings(bool on) { paintings_ = on; }

    static constexpr double kPeriod = 6.0;   // seconds between paintings
    static constexpr double kFade = 1.5;     // cross-fade seconds

private:
    struct Slot {
        SDL_Texture* tex = nullptr;
        float alpha = 0;
    };
    void request(int index);
    bool take_ready(double now_s);
    SDL_Texture* make_texture(const Rgba& img);

    void start_fade(SDL_Texture* t, double now_s);

    SDL_Renderer* r_;
    std::string dir_;
    bool paintings_ = false;
    bool has_art_ = false;
    SDL_Texture* logo_ = nullptr;
    int logo_w_ = 0, logo_h_ = 0;
    Slot cur_, prev_;                    // non-owning views into cache_
    std::vector<SDL_Texture*> cache_;    // every painting baked so far (8 x 890x178, about 5 MB): later cycles only fade
    int index_ = 0;
    bool started_ = false;
    std::future<Rgba> pending_;
    bool pending_valid_ = false;
    double last_switch_ = 0;
    double fade_start_ = 0;
    bool fading_ = false;
    bool sync_ = false;
};

/// PNG file -> straight RGBA (empty on failure).
Rgba load_png_rgba(const std::string& path);

}  // namespace desmm::ui
