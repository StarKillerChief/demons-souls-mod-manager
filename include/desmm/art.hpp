// SPDX-License-Identifier: MIT
// Header art from the player's own game. The window's header shows the game's loading-screen paintings and the
// title logo; none of that is shipped. On the first run this module reads them from the player's disc folder (read
// only) and writes plain PNG files into <data>\mods-manager\art\ :
//     menu/menu.tpf.dcx  ->  logo.png        (the "Title" texture, its two parts joined, grey)
//     menu/NN.tpf.dcx    ->  NN.png          (1024 x 720: the painting with the lettering painted over with parchment)
// It is a C++ port of the PT-BR launcher's art extraction (DCX "EDGE" container, TPF texture pack, DXT1 texture, the
// lettering cleaner). Nothing is written next to the game and nothing of the game is kept except those PNGs.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "desmm/error.hpp"
#include "desmm/progress.hpp"
#include "desmm/util.hpp"

namespace desmm::art {

/// An 8 bit image: 1 channel (grey) or 3 (RGB), rows top to bottom.
struct Image {
    int w = 0, h = 0, ch = 3;
    std::vector<uint8_t> px;
    uint8_t* at(int x, int y) { return &px[(size_t(y) * size_t(w) + size_t(x)) * size_t(ch)]; }
    const uint8_t* at(int x, int y) const { return &px[(size_t(y) * size_t(w) + size_t(x)) * size_t(ch)]; }
    bool empty() const { return w <= 0 || h <= 0 || px.size() != size_t(w) * size_t(h) * size_t(ch); }
};

// --- the file formats -----------------------------------------------------------------------------------------------

/// The DCX container of the PS3 game ("EDGE" variant: 64 KB chunks of raw deflate).
Result<Bytes> dcx_decode(const Bytes& dcx);

struct TpfEntry {
    std::string name;
    uint32_t offset = 0, size = 0;
    uint8_t format = 0;
    int w = 0, h = 0;
};
/// The texture pack's entries (big endian header).
Result<std::vector<TpfEntry>> tpf_entries(const Bytes& tpf);

/// The first level of a DXT1 (BC1) texture to RGB, the way Pillow's DDS reader decodes it.
Result<Image> dxt1_decode(const uint8_t* data, size_t size, int w, int h);

/// DXT1 (BC1, 1 bit alpha as the PS3 textures use it) or DXT5 (BC3, smooth alpha) to RGBA (4 channels).
Result<Image> dxt_decode_rgba(const uint8_t* data, size_t size, int w, int h, bool dxt5);

Bytes png_encode(const Image& image);   // 1, 3 or 4 channels

// --- the image operations (ports of the Pillow calls the launcher uses; exposed for the comparison harness) ----------

Image to_gray(const Image& rgb);                                  // ITU-R 601, as Pillow's convert("L")
Image median_filter(const Image& gray, int size);                // Pillow MedianFilter: the edge pixels are repeated, as Pillow does
Image max_filter3(const Image& gray);                             // Pillow MaxFilter(3)
Image gaussian_blur(const Image& image, double radius);          // Pillow GaussianBlur: three box passes each way, 8 bit rounding
Image crop(const Image& image, int x0, int y0, int x1, int y1);   // outside the image reads as 0

// --- the two pictures -----------------------------------------------------------------------------------------------

/// `key` is the screen's file number ("13"): the size of its English lettering is known per screen.
/// The 1024 x 1024 loading texture with the lettering (the character's name at the top left, NOW LOADING at the
/// bottom) painted over with parchment; returns the 1024 x 720 picture. Fails (InvalidArgument) when no lettering is
/// found, then the caller keeps the plain crop.
Result<Image> clean_painting(const Image& rgb1024, const std::string& key);
Image plain_crop_painting(const Image& rgb1024);
/// The logo from the decoded "Title" texture: its two parts joined, cropped, in grey.
Image make_logo(const Image& title_rgb1024);

// --- the whole job --------------------------------------------------------------------------------------------------

/// The paintings the header uses.
const std::vector<std::string>& painting_keys();
/// True when logo.png and all the paintings are in `art_dir`.
bool header_art_complete(const std::filesystem::path& art_dir);

struct ExtractStats {
    int made = 0;          // files written now
    int kept = 0;          // files that were there already
    int cleaned = 0;       // paintings whose lettering was removed
    int plain = 0;         // paintings kept as a plain crop (no lettering found)
    int missing = 0;       // files the disc does not have
};

/// Writes what is missing into `art_dir` (each file through a temporary name, then renamed). `usrdir` is the disc's
/// PS3_GAME/USRDIR, only read. Reports step "art" with item = the file being made, one bar for the whole job.
Result<ExtractStats> extract_header_art(const std::filesystem::path& usrdir, const std::filesystem::path& art_dir, const OpContext& ctx = {});

}  // namespace desmm::art
