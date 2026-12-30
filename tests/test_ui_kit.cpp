// SPDX-License-Identifier: MIT
// The interface kit: the look-alike pieces, the cuts from a synthetic menu texture pack (solid colours, byte by byte),
// the stamp that decides when it is rebuilt. No game file is read.
#include <algorithm>
#include <fstream>
#include <cstring>
#include <iterator>

#include "helpers.hpp"
#include "desmm/ui_kit.hpp"
#include "miniz.h"

using namespace desmm;
using namespace desmm::art;
using th::TempDir;

namespace {

void put32(Bytes& b, uint32_t v) {
    for (int s = 24; s >= 0; s -= 8) b.push_back(uint8_t(v >> s));
}
void put16(Bytes& b, uint32_t v) {
    b.push_back(uint8_t(v >> 8));
    b.push_back(uint8_t(v));
}

/// A DXT5 texture of one opaque colour (565 value `c565`).
Bytes solid_dxt5(int w, int h, uint16_t c565) {
    Bytes b;
    for (int i = 0; i < (w / 4) * (h / 4); ++i) {
        const uint8_t blk[16] = {255, 255, 0, 0, 0, 0, 0, 0, uint8_t(c565 & 255), uint8_t(c565 >> 8), uint8_t(c565 & 255), uint8_t(c565 >> 8), 0, 0, 0, 0};
        b.insert(b.end(), blk, blk + 16);
    }
    return b;
}
Bytes solid_dxt1(int w, int h, uint16_t c565) {
    Bytes b;
    for (int i = 0; i < (w / 4) * (h / 4); ++i) {
        const uint8_t blk[8] = {uint8_t(c565 & 255), uint8_t(c565 >> 8), uint8_t(c565 & 255), uint8_t(c565 >> 8), 0, 0, 0, 0};
        b.insert(b.end(), blk, blk + 8);
    }
    return b;
}

struct Tex {
    std::string name;
    int w, h;
    uint8_t format;
    Bytes data;
};

Bytes build_tpf(const std::vector<Tex>& texs) {
    const size_t n = texs.size();
    size_t names_at = 16 + n * 32, data_at = names_at;
    for (const auto& t : texs) data_at += t.name.size() + 1;
    Bytes out(16, 0);
    std::memcpy(out.data(), "TPF\0", 4);
    out[11] = uint8_t(n);
    Bytes entries, names, data;
    for (const auto& t : texs) {
        put32(entries, uint32_t(data_at + data.size()));
        put32(entries, uint32_t(t.data.size()));
        entries.push_back(t.format);
        entries.insert(entries.end(), 3, 0);
        put16(entries, uint32_t(t.w));
        put16(entries, uint32_t(t.h));
        put32(entries, 0);
        put32(entries, 0);
        put32(entries, uint32_t(names_at + names.size()));
        put32(entries, 0);
        names.insert(names.end(), t.name.begin(), t.name.end());
        names.push_back(0);
        data.insert(data.end(), t.data.begin(), t.data.end());
    }
    out.insert(out.end(), entries.begin(), entries.end());
    out.insert(out.end(), names.begin(), names.end());
    out.insert(out.end(), data.begin(), data.end());
    return out;
}

void write_pack(const fs::path& usrdir, const Bytes& tpf) {
    fs::create_directories(usrdir / "menu");
    std::ofstream f(usrdir / "menu" / "menu.tpf", std::ios::binary);
    f.write(reinterpret_cast<const char*>(tpf.data()), std::streamsize(tpf.size()));
}

// Just enough of a PNG reader for what miniz writes (8 bit, filter 0 on every row).
bool read_png_local(const Bytes& png, int& w, int& h, int& ch, Bytes& pixels) {
    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    if (png.size() < 33 || std::memcmp(png.data(), sig, 8) != 0) return false;
    size_t pos = 8;
    Bytes idat;
    int type = 0;
    while (pos + 12 <= png.size()) {
        const uint32_t n = (uint32_t(png[pos]) << 24) | (uint32_t(png[pos + 1]) << 16) | (uint32_t(png[pos + 2]) << 8) | png[pos + 3];
        const std::string t(reinterpret_cast<const char*>(&png[pos + 4]), 4);
        const uint8_t* d = &png[pos + 8];
        if (t == "IHDR") {
            w = int((uint32_t(d[0]) << 24) | (uint32_t(d[1]) << 16) | (uint32_t(d[2]) << 8) | d[3]);
            h = int((uint32_t(d[4]) << 24) | (uint32_t(d[5]) << 16) | (uint32_t(d[6]) << 8) | d[7]);
            type = d[9];
            if (d[8] != 8) return false;
        } else if (t == "IDAT") {
            idat.insert(idat.end(), d, d + n);
        }
        pos += 12 + n;
    }
    ch = type == 0 ? 1 : type == 2 ? 3 : 4;
    size_t out_len = 0;
    void* raw = tinfl_decompress_mem_to_heap(idat.data(), idat.size(), &out_len, TINFL_FLAG_PARSE_ZLIB_HEADER);
    if (!raw) return false;
    const size_t stride = size_t(w) * size_t(ch);
    bool ok = out_len == (stride + 1) * size_t(h);
    pixels.clear();
    for (int y = 0; ok && y < h; ++y) {
        const uint8_t* row = static_cast<uint8_t*>(raw) + size_t(y) * (stride + 1);
        if (row[0] != 0) ok = false;
        pixels.insert(pixels.end(), row + 1, row + 1 + stride);
    }
    mz_free(raw);
    return ok;
}

Image load_png(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    Bytes b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    Image im;
    Bytes px;
    if (read_png_local(b, im.w, im.h, im.ch, px)) im.px = px;
    return im;
}

}  // namespace

TEST(the_look_alike_kit_is_complete_and_deterministic) {
    TempDir t;
    const fs::path kit = t.path() / "kit";
    auto r = build_ui_kit({}, kit);
    CHECK(r.ok());
    CHECK(!r->game_found);
    CHECK_EQ(r->from_game, 0);
    CHECK(r->fallback >= 14);
    for (const char* f : {"sheet.png", "band.png", "plate.png", "plate_red.png", "plate_gold.png", "redband.png", "smoke.png", "fog_a.png", "fog_b.png", "kit.txt"}) CHECK(fs::is_regular_file(kit / f));
    CHECK(ui_kit_current(kit, {}));
    CHECK(!ui_kit_current(t.path() / "nowhere", {}));
    // the fog is banks with clear air between them: without real holes its slide cannot be seen
    for (const char* f : {"fog_a.png", "fog_b.png"}) {
        const Image fog = load_png(kit / f);
        size_t clear = 0, thick = 0;
        for (size_t i = 3; i < fog.px.size(); i += 4) {
            if (fog.px[i] < 10) ++clear;
            if (fog.px[i] > 80) ++thick;
        }
        const double n = double(fog.w) * double(fog.h);
        CHECK(double(clear) / n > 0.35 && double(clear) / n < 0.70);
        CHECK(double(thick) / n > 0.05);
    }
    // a second build writes the same bytes (the smoke has a fixed seed)
    auto a = Image{};
    const Image s1 = make_smoke(64, 36), s2 = make_smoke(64, 36);
    CHECK(s1.px == s2.px);
    double mean = 0;
    for (uint8_t v : s1.px) mean += v;
    mean /= double(s1.px.size());
    CHECK(mean > 4 && mean < 70);   // dark, but not black
    (void)a;
}

TEST(no_two_sprites_of_the_sheet_touch) {   // neighbours that touch bleed into each other when the sheet is enlarged and scaled: thin lines beside the arrows icon
    const auto& all = kit_sprites();
    for (size_t i = 0; i < all.size(); ++i)
        for (size_t j = i + 1; j < all.size(); ++j) {
            const KitSprite &a = all[i], &b = all[j];
            const int gap_x = std::max(a.x, b.x) - std::min(a.x + a.w, b.x + b.w), gap_y = std::max(a.y, b.y) - std::min(a.y + a.h, b.y + b.h);
            CHECK(std::max(gap_x, gap_y) >= 4);
        }
}

TEST(every_sprite_of_the_sheet_fits_and_has_pixels) {
    TempDir t;
    auto r = build_ui_kit({}, t.path() / "kit");
    CHECK(r.ok());
    const Image sheet = load_png(t.path() / "kit" / "sheet.png");
    CHECK_EQ(sheet.w, kKitSheetW * kKitSheetScale);   // saved at 2x: the stylesheet says resolution: 2x
    CHECK_EQ(sheet.h, kKitSheetH * kKitSheetScale);
    CHECK_EQ(sheet.ch, 4);
    for (const auto& s : kit_sprites()) {
        CHECK(s.x >= 0 && s.y >= 0 && s.x + s.w <= kKitSheetW && s.y + s.h <= kKitSheetH);
        int seen = 0;
        for (int y = s.y * kKitSheetScale; y < (s.y + s.h) * kKitSheetScale; ++y)
            for (int x = s.x * kKitSheetScale; x < (s.x + s.w) * kKitSheetScale; ++x) seen += sheet.at(x, y)[3] > 24;
        CHECK(seen > 20);
    }
}

TEST(the_kit_is_cut_from_a_synthetic_menu_pack_and_rebuilt_when_it_changes) {
    TempDir t;
    const fs::path usr = t.path() / "USRDIR";
    // Menu00 pure green: the glyph cells must come out green; the others get distinct colours
    write_pack(usr, build_tpf({{"Menu00", 512, 512, 5, solid_dxt5(512, 512, 0x07E0)},
                               {"Menu03", 1024, 1024, 5, solid_dxt5(1024, 1024, 0xF800)},
                               {"Menu03_2", 1024, 512, 5, solid_dxt5(1024, 512, 0x4208)},
                               {"Menu04", 1024, 128, 0, solid_dxt1(1024, 128, 0x39E7)},
                               {"Menu19", 256, 256, 0, solid_dxt1(256, 256, 0x4208)}}));
    const fs::path kit = t.path() / "kit";
    CHECK(!ui_kit_current(kit, usr));
    auto r = build_ui_kit(usr, kit);
    CHECK(r.ok());
    CHECK(r->game_found);
    CHECK(r->from_game >= 14);
    CHECK_EQ(r->fallback, 0);
    const Image sheet = load_png(kit / "sheet.png");
    const KitSprite* g = nullptr;
    for (const auto& s : kit_sprites())
        if (std::string(s.name) == "g_circ") g = &s;
    CHECK(g != nullptr);
    const uint8_t* px = sheet.at((g->x + 15) * kKitSheetScale, (g->y + 15) * kKitSheetScale);
    CHECK(px[1] > 200 && px[0] < 60);   // green, from Menu00
    CHECK(ui_kit_current(kit, usr));
    CHECK(!ui_kit_current(kit, usr, true));   // asking for the look-alike is a different kit
    // a game copy with a different pack size: rebuilt
    write_pack(usr, build_tpf({{"Menu00", 512, 512, 5, solid_dxt5(512, 512, 0x07E0)}}));
    CHECK(!ui_kit_current(kit, usr));
    // the missing textures are drawn by us, the one present is still used
    auto r2 = build_ui_kit(usr, kit);
    CHECK(r2.ok());
    CHECK(r2->game_found && r2->from_game > 0 && r2->fallback > 0);
}

TEST(a_game_folder_without_the_menu_pack_gives_the_look_alike_and_the_red_tint_is_red) {
    TempDir t;
    fs::create_directories(t.path() / "USRDIR");
    auto r = build_ui_kit(t.path() / "USRDIR", t.path() / "kit");
    CHECK(r.ok());
    CHECK(!r->game_found);
    Image grey;
    grey.w = grey.h = 4;
    grey.ch = 3;
    grey.px.assign(48, 90);
    const Image red = tint_red(grey);
    CHECK(red.px[0] > red.px[1] + 60);
    CHECK_EQ(red.ch, 4);
}

TEST(the_pane_frame_has_one_uniform_dark_fill_up_to_the_moulding) {
    // The panes used to show a lighter translucent rectangle inside a black band (a step on every side). The fill is now one tone,
    // opaque enough that the fog never shows through it, from the moulding inwards.
    TempDir t;
    auto r = build_ui_kit({}, t.path() / "kit");
    CHECK(r.ok());
    const Image sheet = load_png(t.path() / "kit" / "sheet.png");
    const KitSprite* d = nullptr;
    for (const auto& s : kit_sprites())
        if (std::string(s.name) == "dlg") d = &s;
    CHECK(d != nullptr);
    const int k = kKitSheetScale, mid = d->w / 2;
    const uint8_t* ref = sheet.at((d->x + mid) * k, (d->y + mid) * k);
    CHECK(ref[3] >= 230);
    CHECK(ref[0] < 24 && ref[1] < 24 && ref[2] < 24);
    // along the middle row and column, from 20 px inside the edge to the centre: the same pixel
    for (int i = 20; i <= mid; ++i) {
        const uint8_t* a = sheet.at((d->x + i) * k, (d->y + mid) * k);
        const uint8_t* b = sheet.at((d->x + mid) * k, (d->y + i) * k);
        for (int c = 0; c < 4; ++c) {
            CHECK_EQ(a[c], ref[c]);
            CHECK_EQ(b[c], ref[c]);
        }
    }
}
