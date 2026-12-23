// SPDX-License-Identifier: MIT
// Draws the window's backdrop straight onto the SDL renderer, under the RmlUi layer: the dark colour, the smoke picture
// and the two drifting fog layers (all from the interface kit: smoke.png, fog_a.png, fog_b.png).
//
// Why it is not in the stylesheet: as an RmlUi animation the fog dirtied the whole document ten times a second, so every
// fog frame drew every widget again. Here a fog frame is four quads (backdrop + the cached interface texture) and the
// interface is drawn only when it really changes. The look is the stylesheet's: the smoke fills the window, each fog
// layer is twice the window wide and slides by one window width (fog_a to the left in 36 s, fog_b to the right in 56 s: the owner found 70 s / 110 s too slow to notice),
// and a still fog stands where the old "fogoff" rule put it (-20 % and -60 %). Pausing now freezes the fog where it is
// instead of jumping back.
#pragma once

#include <SDL3/SDL.h>

#include <filesystem>

namespace desmm::ui {

class BackdropPainter {
public:
    explicit BackdropPainter(SDL_Renderer* renderer) : r_(renderer) {}
    ~BackdropPainter() { reset(); }
    BackdropPainter(const BackdropPainter&) = delete;
    BackdropPainter& operator=(const BackdropPainter&) = delete;

    /// Loads smoke.png, fog_a.png and fog_b.png from the kit folder (any of them may be missing: it is then not drawn).
    void load(const std::filesystem::path& kit_dir);
    void reset();

    /// Advances the fog by `dt` seconds when it is moving (paused fog keeps its place).
    void advance(double dt, bool moving);
    /// Draws the backdrop over the whole w x h target.
    void draw(int w, int h);
    /// The software renderer (no GPU): stretching and blending window-sized pictures on the CPU is what costs there, so the
    /// smoke is composed once onto the window colour and one period of each fog layer is stretched once, at the window's
    /// size (three window-sized textures, rebuilt on resize); a fog frame is then one copy and two plain blends.
    void set_cached(bool cached);

    static constexpr double kPeriodA = 36.0;   // seconds for fog_a to slide one window width to the left
    static constexpr double kPeriodB = 56.0;   // seconds for fog_b to slide one window width to the right

private:
    SDL_Renderer* r_;
    SDL_Texture* smoke_ = nullptr;
    SDL_Texture* fog_a_ = nullptr;
    SDL_Texture* fog_b_ = nullptr;
    bool cached_ = false;
    SDL_Texture* base_ = nullptr;     // cached: colour + smoke at the window size (opaque)
    SDL_Texture* period_a_ = nullptr; // cached: one period (the left half) of fog_a stretched to the window size
    SDL_Texture* period_b_ = nullptr;
    int cw_ = 0, ch_ = 0;
    void drop_cache();
    void veil(float w, float h);
    static constexpr Uint8 kVeilAlpha = 175;
    bool build_cache(int w, int h);
    double phase_a_ = 0.2;   // in window widths: fog_a's left edge is at -phase_a (the old still place, -20 %)
    double phase_b_ = 0.4;   // fog_b's left edge is at -1 + phase_b (the old still place, -60 %)
};

}  // namespace desmm::ui
