// SPDX-License-Identifier: MIT
// The header art: one of the player's own loading-screen paintings, baked for the header band. Pure CPU, no SDL, so it
// is unit tested with synthetic images. The paintings are never part of this repository: the app reads them from
// <data>\mods-manager\art\NN.png, where a later step extracts them from the player's own game.
//
// The math is the approved mockup's bake() (gerenciador-mods.html), one for one:
//   1. the background to the band's right edge: a strip of the painting's left side (x 450..480 of 960) stretched over
//      x 300..W+40, dimmed, desaturated and blurred (sigma 30);
//   2. the painting itself, drawn at 960 px wide, offset x -430, fading out between x 360 and 525 so it melts into 1;
//   3. a fade in from the left (0 at the left edge, full at 23% of the band) and a fade at the top and bottom.
// The colour filter is brightness(.62) saturate(.7) contrast(1.05), as CSS defines them.
#pragma once

#include <cstdint>
#include <vector>

namespace desmm::ui {

struct Rgba {
    int w = 0, h = 0;
    std::vector<uint8_t> px;   // straight (non-premultiplied) RGBA8, row after row
    bool empty() const { return w <= 0 || h <= 0 || px.size() < size_t(w) * size_t(h) * 4; }
};

struct HeroEntry {
    int id;    // file NN.png
    int y;     // vertical offset of the painting inside the band
};

/// The eight paintings and their crops (the launcher's table).
const std::vector<HeroEntry>& hero_table();

inline constexpr int kHeroBandW = 890;
inline constexpr int kHeroBandH = 178;

/// Bakes one painting into a band_w x band_h straight-alpha RGBA image. An empty input gives an empty result.
Rgba bake_hero(const Rgba& painting, int y_offset, int band_w = kHeroBandW, int band_h = kHeroBandH);

}  // namespace desmm::ui
