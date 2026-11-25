// SPDX-License-Identifier: MIT
// Reads the JPEG and PNG pictures of Nexus mods (SDL's own reader does PNG only). Pure CPU: no SDL, so it is unit tested.
#pragma once

#include <cstdint>
#include <filesystem>
#include <vector>

namespace desmm::ui {

struct DecodedImage {
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;   // w * h * 4, straight alpha
};

/// False for a file that is not a JPEG / PNG, is damaged, is over 8 MB or is larger than 4096 pixels on a side.
bool decode_image_file(const std::filesystem::path& file, DecodedImage& out);

/// Writes a small picture (the snapshots' stand-in thumbnails and the tests). `quality` is for JPEG.
bool write_image_file(const std::filesystem::path& file, int w, int h, const std::vector<uint8_t>& rgba, bool jpeg, int quality = 85);

/// A made-up picture: a diagonal gradient between two colours (0xRRGGBB) with a soft frame, so a card shows an image.
std::vector<uint8_t> synthetic_picture(int w, int h, uint32_t a, uint32_t b);

}  // namespace desmm::ui
