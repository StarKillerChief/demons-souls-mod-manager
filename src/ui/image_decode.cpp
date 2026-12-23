// SPDX-License-Identifier: MIT
#include "ui/image_decode.hpp"

#include <cstring>
#include <fstream>
#include <iterator>

#include "src/webp/decode.h"

#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_MAX_DIMENSIONS 4096
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#define STBI_WRITE_NO_STDIO
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

namespace desmm::ui {
namespace {
// Read from the header before anything is decoded: a few kilobytes of file can describe gigabytes of pixels.
constexpr int kMaxSide = 8192;
constexpr int64_t kMaxPixels = 4096ll * 4096;
bool size_ok(int w, int h) { return w > 0 && h > 0 && w <= kMaxSide && h <= kMaxSide && int64_t(w) * h <= kMaxPixels; }
}  // namespace

bool decode_image_file(const std::filesystem::path& file, DecodedImage& out) {
    std::ifstream f(file, std::ios::binary);
    if (!f) return false;
    std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (bytes.empty() || bytes.size() > (8u << 20)) return false;
    int w = 0, h = 0, n = 0;
    if (bytes.size() > 12 && std::memcmp(bytes.data(), "RIFF", 4) == 0 && std::memcmp(bytes.data() + 8, "WEBP", 4) == 0) {   // what Nexus's picture servers send
        if (!WebPGetInfo(bytes.data(), bytes.size(), &w, &h) || !size_ok(w, h)) return false;
        uint8_t* px = WebPDecodeRGBA(bytes.data(), bytes.size(), &w, &h);
        if (!px) return false;
        out.w = w;
        out.h = h;
        out.rgba.assign(px, px + size_t(w) * size_t(h) * 4);
        WebPFree(px);
        return true;
    }
    if (!stbi_info_from_memory(bytes.data(), int(bytes.size()), &w, &h, &n) || !size_ok(w, h)) return false;
    unsigned char* px = stbi_load_from_memory(bytes.data(), int(bytes.size()), &w, &h, &n, 4);
    if (!px) return false;
    out.w = w;
    out.h = h;
    out.rgba.assign(px, px + size_t(w) * size_t(h) * 4);
    stbi_image_free(px);
    return true;
}

namespace {
void to_file(void* ctx, void* data, int size) { static_cast<std::ofstream*>(ctx)->write(static_cast<const char*>(data), size); }
}  // namespace

bool write_image_file(const std::filesystem::path& file, int w, int h, const std::vector<uint8_t>& rgba, bool jpeg, int quality) {
    if (w <= 0 || h <= 0 || rgba.size() != size_t(w) * size_t(h) * 4) return false;
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    std::ofstream f(file, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    const int ok = jpeg ? stbi_write_jpg_to_func(to_file, &f, w, h, 4, rgba.data(), quality) : stbi_write_png_to_func(to_file, &f, w, h, 4, rgba.data(), w * 4);
    return ok != 0 && f.good();
}

std::vector<uint8_t> synthetic_picture(int w, int h, uint32_t a, uint32_t b) {
    std::vector<uint8_t> px(size_t(w) * size_t(h) * 4);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const double t = (double(x) / w + double(y) / h) / 2.0;
            const bool frame = x < 3 || y < 3 || x >= w - 3 || y >= h - 3;
            uint8_t* p = &px[(size_t(y) * size_t(w) + size_t(x)) * 4];
            for (int c = 0; c < 3; ++c) {
                const int shift = 16 - 8 * c;
                const double va = double((a >> shift) & 255), vb = double((b >> shift) & 255);
                double v = va + (vb - va) * t;
                if (frame) v = v * 0.6;
                p[c] = uint8_t(v);
            }
            p[3] = 255;
        }
    return px;
}

}  // namespace desmm::ui
