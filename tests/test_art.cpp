// SPDX-License-Identifier: MIT
// The header-art port: the DCX container, the TPF pack, DXT1, the lettering cleaner and the first-run extraction.
// Every input is built here (synthetic DCX / TPF / DXT1 files made byte by byte): no game file is read or kept.
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <set>

#include "helpers.hpp"
#include "desmm/art.hpp"
#include "miniz.h"

using namespace desmm;
using namespace desmm::art;
using th::TempDir;

namespace {

void be32w(Bytes& b, uint32_t v) {
    for (int s = 24; s >= 0; s -= 8) b.push_back(uint8_t(v >> s));
}
void be16w(Bytes& b, uint32_t v) {
    b.push_back(uint8_t(v >> 8));
    b.push_back(uint8_t(v));
}
void tag(Bytes& b, const char* t) { b.insert(b.end(), t, t + 4); }

// The "EDGE" DCX the game uses: 64 KB chunks, each raw deflate (or stored when it would grow).
Bytes build_dcx(const Bytes& data, bool one_byte_too_many = false) {
    const size_t kChunk = 0x10000;
    const uint32_t n = uint32_t(std::max<size_t>(1, (data.size() + kChunk - 1) / kChunk));
    const uint32_t last = data.empty() ? 0 : uint32_t(data.size() - size_t(n - 1) * kChunk);
    Bytes payload, table;
    uint32_t off = 0;
    for (uint32_t i = 0; i < n; ++i) {
        const size_t from = size_t(i) * kChunk, len = std::min(kChunk, data.size() - from);
        Bytes piece(data.begin() + long(from), data.begin() + long(from + len));
        if (one_byte_too_many && from + len < data.size()) piece.push_back(data[from + len]);   // an older writer's habit
        std::vector<uint8_t> comp(piece.size() + piece.size() / 8 + 64);
        const size_t cn = tdefl_compress_mem_to_mem(comp.data(), comp.size(), piece.data(), piece.size(), 128);
        comp.resize(cn);
        uint32_t flag = 1;
        if (cn >= piece.size()) {
            comp = piece;
            flag = 0;
        }
        be32w(table, 0);
        be32w(table, off);
        be32w(table, uint32_t(comp.size()));
        be32w(table, flag);
        const size_t pad = (16 - comp.size() % 16) % 16;
        payload.insert(payload.end(), comp.begin(), comp.end());
        payload.insert(payload.end(), pad, 0);
        off += uint32_t(comp.size() + pad);
    }
    const uint32_t tsz = 0x24 + 16 * n, dca = 8 + tsz;
    Bytes h;
    tag(h, "DCX\0");
    be32w(h, 0x10000);
    be32w(h, 0x18);
    be32w(h, 0x24);
    be32w(h, 0x24);
    be32w(h, 0x24 + dca);
    tag(h, "DCS\0");
    be32w(h, uint32_t(data.size()));
    be32w(h, uint32_t(payload.size()));
    tag(h, "DCP\0");
    tag(h, "EDGE");
    for (uint32_t v : {0x20u, 0x09000000u, 0x00010000u, 0u, 0u, 0x00100100u}) be32w(h, v);
    tag(h, "DCA\0");
    be32w(h, dca);
    tag(h, "EgdT");
    for (uint32_t v : {0x00010100u, 0x24u, 0x10u, uint32_t(kChunk), last, tsz, n, 0x00100000u}) be32w(h, v);
    h.insert(h.end(), table.begin(), table.end());
    h.insert(h.end(), payload.begin(), payload.end());
    return h;
}

struct Tex {
    std::string name;
    Bytes data;
    int w = 1024, h = 1024;
};

Bytes build_tpf(const std::vector<Tex>& texs) {
    Bytes head, names, body;
    const size_t table_end = 16 + 32 * texs.size();
    std::vector<uint32_t> noff, doff;
    size_t name_at = table_end;
    for (const Tex& t : texs) {
        noff.push_back(uint32_t(name_at));
        name_at += t.name.size() + 1;
        names.insert(names.end(), t.name.begin(), t.name.end());
        names.push_back(0);
    }
    size_t data_at = name_at;
    for (const Tex& t : texs) {
        doff.push_back(uint32_t(data_at));
        data_at += t.data.size();
        body.insert(body.end(), t.data.begin(), t.data.end());
    }
    tag(head, "TPF\0");
    be32w(head, uint32_t(data_at));
    be32w(head, uint32_t(texs.size()));
    be32w(head, 0x00030000);
    for (size_t i = 0; i < texs.size(); ++i) {
        be32w(head, doff[i]);
        be32w(head, uint32_t(texs[i].data.size()));
        head.push_back(0);   // format
        head.push_back(0);
        head.push_back(0);
        head.push_back(0);
        be16w(head, uint32_t(texs[i].w));
        be16w(head, uint32_t(texs[i].h));
        be32w(head, 0);
        be32w(head, 0);
        be32w(head, noff[i]);
        be32w(head, 0);
    }
    head.insert(head.end(), names.begin(), names.end());
    head.insert(head.end(), body.begin(), body.end());
    return head;
}

uint16_t rgb565(int r, int g, int b) { return uint16_t(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)); }

// A 1024 x 1024 DXT1 texture of solid 4x4 blocks, level 0 only: `color_at(bx, by)` gives each block's RGB565 colour.
template <class F>
Bytes solid_dxt1(F color_at) {
    Bytes d;
    d.reserve(size_t(256) * 256 * 8);
    for (int by = 0; by < 256; ++by)
        for (int bx = 0; bx < 256; ++bx) {
            const uint16_t c = color_at(bx, by);
            d.push_back(uint8_t(c));
            d.push_back(uint8_t(c >> 8));
            d.push_back(uint8_t(c));
            d.push_back(uint8_t(c >> 8));
            d.insert(d.end(), 4, 0);   // every pixel takes colour 0
        }
    return d;
}

void expand565(uint16_t c, int rgb[3]) {
    int r = (c & 0xF800) >> 8, g = (c & 0x07E0) >> 3, b = (c & 0x001F) << 3;
    rgb[0] = r | (r >> 5);
    rgb[1] = g | (g >> 6);
    rgb[2] = b | (b >> 5);
}

// A loading screen: flat paper, dark "letters" (4 px wide bars) where the character's name goes and light bars where
// NOW LOADING goes, a recognisable patch elsewhere that must survive.
Bytes loading_texture(bool with_lettering) {
    const uint16_t paper = rgb565(200, 190, 150), dark = rgb565(60, 50, 40), light = rgb565(250, 245, 220), mark = rgb565(30, 120, 200);
    return solid_dxt1([&](int bx, int by) -> uint16_t {
        const int x = bx * 4, y = by * 4;
        if (with_lettering) {
            if (y >= 56 && y < 84 && x >= 144 && x < 300 && (bx % 3) == 0) return dark;       // the name: bars at 12 px
            if (y >= 652 && y < 668 && x >= 308 && x < 500 && (bx % 3) == 0) return light;    // NOW LOADING
        }
        if (x >= 800 && x < 848 && y >= 300 && y < 348) return mark;                            // part of the picture
        return paper;
    });
}

Bytes title_texture() {
    // the main block at the left (a ramp), the strip below it holds the logo's right part: any content will do
    return solid_dxt1([](int bx, int by) -> uint16_t { return rgb565((bx * 7) & 255, (by * 5) & 255, 90); });
}

void write_bytes(const fs::path& p, const Bytes& b) {
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary);
    f.write(reinterpret_cast<const char*>(b.data()), std::streamsize(b.size()));
}

Bytes read_bytes_t(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return Bytes(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

// Just enough of a PNG reader for what miniz writes (8 bit, filter 0 on every row).
bool read_png(const Bytes& png, int& w, int& h, int& ch, Bytes& pixels) {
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

Image flat_picture(int r, int g, int b) {
    Image im;
    im.w = im.h = 1024;
    im.ch = 3;
    im.px.resize(size_t(1024) * 1024 * 3);
    for (size_t i = 0; i < im.px.size(); i += 3) {
        im.px[i] = uint8_t(r);
        im.px[i + 1] = uint8_t(g);
        im.px[i + 2] = uint8_t(b);
    }
    return im;
}

}  // namespace

TEST(dcx_decodes_every_chunk_and_refuses_damage) {
    Bytes data;
    for (size_t i = 0; i < 150000; ++i) data.push_back(uint8_t((i * 31 + i / 7) & 0xFF));   // three chunks
    auto out = dcx_decode(build_dcx(data));
    CHECK_OK(out);
    CHECK(out.value() == data);
    // an older writer put the next chunk's first byte at the end of every chunk: only the table's size is read
    auto tolerant = dcx_decode(build_dcx(data, true));
    CHECK_OK(tolerant);
    CHECK(tolerant.value() == data);
    // stored (incompressible) chunks and an empty file
    Bytes noise;
    uint32_t s = 7;
    for (int i = 0; i < 70000; ++i) {
        s = s * 1664525u + 1013904223u;
        noise.push_back(uint8_t(s >> 24));
    }
    CHECK(dcx_decode(build_dcx(noise)).value() == noise);
    // damage
    Bytes dcx = build_dcx(data);
    Bytes bad = dcx;
    bad[0] = 'X';
    CHECK_ERR(dcx_decode(bad), ErrorCode::InvalidArgument);
    CHECK_ERR(dcx_decode(Bytes(dcx.begin(), dcx.begin() + 50)), ErrorCode::InvalidArgument);
    bad = dcx;
    bad[0x28] = 'Z';   // another DCP method
    CHECK_ERR(dcx_decode(bad), ErrorCode::InvalidArgument);
    bad = dcx;
    bad[0x1F] ^= 0x40;   // the size in DCS no longer matches the chunks
    CHECK_ERR(dcx_decode(bad), ErrorCode::InvalidArgument);
    bad = dcx;
    for (size_t i = dcx.size() - 40; i < dcx.size(); ++i) bad[i] ^= 0xA5;   // damaged deflate data
    CHECK(!dcx_decode(bad).ok());
    bad = dcx;
    bad[0x6C - 4 + 3] = 0xFF;   // a lying chunk count
    CHECK(!dcx_decode(bad).ok());
}

TEST(tpf_entries_and_dxt1_blocks) {
    Tex a{"Title", solid_dxt1([](int, int) { return rgb565(10, 20, 30); }), 1024, 1024};
    Tex b{"Other", Bytes(64, 0), 8, 8};
    auto entries = tpf_entries(build_tpf({a, b}));
    CHECK_OK(entries);
    CHECK_EQ(entries->size(), size_t(2));
    CHECK_EQ(entries.value()[0].name, std::string("Title"));
    CHECK_EQ(entries.value()[0].w, 1024);
    CHECK_EQ(entries.value()[1].name, std::string("Other"));
    CHECK_EQ(entries.value()[1].size, uint32_t(64));
    Bytes broken = build_tpf({a});
    broken[0] = 'Q';
    CHECK_ERR(tpf_entries(broken), ErrorCode::InvalidArgument);
    CHECK_ERR(tpf_entries(Bytes(8, 0)), ErrorCode::InvalidArgument);
    Bytes cut = build_tpf({a});
    cut.resize(100);
    CHECK_ERR(tpf_entries(cut), ErrorCode::InvalidArgument);

    // a 4 colour block: c0 > c1, the other two colours are thirds; a 3 colour block: c0 <= c1, half and black
    Bytes blocks;
    auto block = [&](uint16_t c0, uint16_t c1, uint32_t lut) {
        for (uint16_t c : {c0, c1}) {
            blocks.push_back(uint8_t(c));
            blocks.push_back(uint8_t(c >> 8));
        }
        for (int s = 0; s < 32; s += 8) blocks.push_back(uint8_t(lut >> s));
    };
    const uint16_t hi = rgb565(248, 128, 64), lo = rgb565(8, 0, 192);
    block(hi, lo, 0xE4E4E4E4u);   // rows of indices 0 1 2 3
    block(lo, hi, 0xE4E4E4E4u);
    auto img = dxt1_decode(blocks.data(), blocks.size(), 8, 4);
    CHECK_OK(img);
    int c0[3], c1[3];
    expand565(hi, c0);
    expand565(lo, c1);
    for (int k = 0; k < 3; ++k) {
        CHECK_EQ(int(img->at(0, 0)[k]), c0[k]);
        CHECK_EQ(int(img->at(1, 0)[k]), c1[k]);
        CHECK_EQ(int(img->at(2, 0)[k]), (2 * c0[k] + c1[k]) / 3);
        CHECK_EQ(int(img->at(3, 0)[k]), (2 * c1[k] + c0[k]) / 3);
        CHECK_EQ(int(img->at(4 + 2, 2)[k]), (c0[k] + c1[k]) / 2);   // the second block: c0 <= c1
        CHECK_EQ(int(img->at(4 + 3, 3)[k]), 0);                     // ... and black
    }
    CHECK_ERR(dxt1_decode(blocks.data(), 8, 8, 4), ErrorCode::InvalidArgument);   // too short
    CHECK_ERR(dxt1_decode(blocks.data(), blocks.size(), 7, 4), ErrorCode::InvalidArgument);
}

TEST(png_output_round_trips_in_grey_and_colour) {
    Image rgb;
    rgb.w = 5;
    rgb.h = 3;
    rgb.ch = 3;
    for (int i = 0; i < 45; ++i) rgb.px.push_back(uint8_t(i * 5));
    int w = 0, h = 0, ch = 0;
    Bytes px;
    CHECK(read_png(png_encode(rgb), w, h, ch, px));
    CHECK(w == 5 && h == 3 && ch == 3);
    CHECK(px == rgb.px);
    Image g = to_gray(rgb);
    CHECK(read_png(png_encode(g), w, h, ch, px));
    CHECK(ch == 1 && px == g.px);
}

TEST(the_cleaner_paints_the_lettering_back_to_paper_and_leaves_the_rest) {
    // a flat picture with dark bars where the name is and light bars where NOW LOADING is
    Image pic = flat_picture(200, 190, 150);
    auto bar = [&](int x0, int y0, int x1, int y1, int v) {
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x) pic.at(x, y)[0] = pic.at(x, y)[1] = pic.at(x, y)[2] = uint8_t(v);
    };
    for (int x = 144; x < 300; x += 12) bar(x, 57, x + 4, 84, 50);          // the name
    for (int x = 308; x < 500; x += 12) bar(x, 652, x + 4, 668, 255);       // NOW LOADING
    bar(800, 300, 848, 348, 20);                                            // the picture itself
    const Image before = pic;
    auto r = clean_painting(pic, "13");
    CHECK_OK(r);
    CHECK_EQ(r->w, 1024);
    CHECK_EQ(r->h, 720);
    CHECK(std::abs(int(r->at(146, 70)[0]) - 200) <= 2);        // a dark bar is gone (the paper, to within a rounding)
    CHECK(std::abs(int(r->at(146, 70)[2]) - 150) <= 2);
    CHECK(std::abs(int(r->at(310, 660)[0]) - 200) <= 2);       // a light bar is gone
    CHECK_EQ(int(r->at(820, 320)[0]), 20);        // the picture is not touched
    for (int y = 0; y < 720; y += 7)
        for (int x = 0; x < 1024; x += 5)
            if (!(x >= 100 && x < 520 && ((y >= 30 && y < 140) || (y >= 630 && y < 700)))) CHECK_EQ(int(r->at(x, y)[1]), int(before.at(x, y)[1]));   // outside the two bands: identical
    // no lettering: the caller keeps the plain crop
    CHECK_ERR(clean_painting(flat_picture(200, 190, 150), "13"), ErrorCode::InvalidArgument);
    CHECK_ERR(clean_painting(flat_picture(200, 190, 150), "99"), ErrorCode::InvalidArgument);
    const Image plain = plain_crop_painting(before);
    CHECK_EQ(plain.h, 720);
    CHECK(std::memcmp(plain.at(0, 0), before.at(0, 0), size_t(1024) * 720 * 3) == 0);
}

TEST(the_image_operations_are_the_documented_ones) {
    // median 11 of a grid with isolated bright pixels removes them; the border is filtered too
    Image g;
    g.w = 30;
    g.h = 30;
    g.ch = 1;
    g.px.assign(900, 100);
    g.px[15 * 30 + 15] = 255;
    g.px[0] = 255;
    const Image med = median_filter(g, 11);
    CHECK_EQ(int(med.px[15 * 30 + 15]), 100);
    CHECK_EQ(int(med.px[0]), 100);
    const Image mx = max_filter3(g);
    CHECK_EQ(int(mx.px[14 * 30 + 14]), 255);
    CHECK_EQ(int(mx.px[13 * 30 + 13]), 100);
    // a blur keeps a flat picture flat and spreads a point
    Image flat = g;
    flat.px.assign(900, 77);
    CHECK(gaussian_blur(flat, 3).px == flat.px);
    Image dot = g;
    dot.px.assign(900, 0);
    dot.px[15 * 30 + 15] = 255;
    const Image soft = gaussian_blur(dot, 2);
    CHECK_EQ(int(soft.px[15 * 30 + 15]), 9);   // Pillow 13: GaussianBlur(2) of the same dot gives 9
    CHECK(soft.px[15 * 30 + 16] > 0);
    // grey is ITU-R 601
    Image rgb;
    rgb.w = rgb.h = 1;
    rgb.ch = 3;
    rgb.px = {255, 0, 0};
    CHECK_EQ(int(to_gray(rgb).px[0]), 76);
    // crop reads zeros outside the picture
    const Image c = crop(g, -2, -2, 3, 3);
    CHECK_EQ(c.w, 5);
    CHECK_EQ(int(c.px[0]), 0);
    CHECK_EQ(int(c.px[2 * 5 + 2]), 255);   // the (0, 0) pixel
}

TEST(extraction_makes_the_logo_and_eight_paintings_from_a_synthetic_disc) {
    TempDir d;
    const fs::path usr = d / "disc/PS3_GAME/USRDIR";
    write_bytes(usr / "menu/menu.tpf.dcx", build_dcx(build_tpf({Tex{"Other", Bytes(64, 1), 8, 8}, Tex{"Title", title_texture(), 1024, 1024}})));
    for (const auto& k : painting_keys()) write_bytes(usr / "menu" / (k + ".tpf.dcx"), build_dcx(build_tpf({Tex{"pic", loading_texture(true), 1024, 1024}})));
    const fs::path art = d / "data/mods-manager/art";
    CHECK(!header_art_complete(art));
    std::vector<Progress> seen;
    OpContext ctx;
    ctx.on_progress = [&](const Progress& p) { seen.push_back(p); };
    auto r = extract_header_art(usr, art, ctx);
    CHECK_OK(r);
    CHECK_EQ(r->made, 9);
    CHECK_EQ(r->cleaned, 8);
    CHECK_EQ(r->plain, 0);
    CHECK(header_art_complete(art));
    // one bar, never going down, ending at 100, naming each file
    double last = -1;
    std::set<std::string> items;
    for (auto& p : seen) {
        CHECK(p.percent >= last - 1e-9);
        last = p.percent;
        items.insert(p.item);
    }
    CHECK(last >= 99.9);
    CHECK(items.count("logo.png") && items.count("13.png") && items.count("03.png"));
    // the files are real PNGs of the right shape; the lettering is gone and the patch of the picture is there
    int w = 0, h = 0, ch = 0;
    Bytes px;
    CHECK(read_png(read_bytes_t(art / "13.png"), w, h, ch, px));
    CHECK(w == 1024 && h == 720 && ch == 3);
    int paper[3], mark[3];
    expand565(rgb565(200, 190, 150), paper);
    expand565(rgb565(30, 120, 200), mark);
    auto at = [&](int x, int y, int c) { return int(px[(size_t(y) * 1024 + size_t(x)) * 3 + size_t(c)]); };
    CHECK(std::abs(at(146, 70, 0) - paper[0]) <= 2);
    CHECK(std::abs(at(310, 660, 1) - paper[1]) <= 2);
    CHECK_EQ(at(820, 320, 0), mark[0]);
    CHECK(read_png(read_bytes_t(art / "logo.png"), w, h, ch, px));
    CHECK(w == 1050 && h == 450 && ch == 1);
    // nothing is written next to the game, only the art folder gets files, and no temporary file is left
    CHECK_EQ(th::list_dir(art).size(), size_t(9));
    for (const auto& n : th::list_dir(art)) CHECK(n.size() > 4 && n.substr(n.size() - 4) == ".png");
    // a second run keeps everything; one missing file is made again
    auto again = extract_header_art(usr, art);
    CHECK_EQ(again->made, 0);
    CHECK_EQ(again->kept, 9);
    fs::remove(art / "05.png");
    auto one = extract_header_art(usr, art);
    CHECK_EQ(one->made, 1);
    CHECK_EQ(one->kept, 8);
    // the disc's own files were only read
    CHECK(th::list_dir(usr / "menu").size() == 9);
}

TEST(extraction_copes_with_missing_damaged_and_plain_files_and_can_be_cancelled) {
    TempDir d;
    const fs::path usr = d / "disc/USRDIR";
    const fs::path art = d / "art";
    CHECK_ERR(extract_header_art(usr, art), ErrorCode::GameFilesMissing);   // no menu folder at all
    fs::create_directories(usr / "menu");
    // the logo file is damaged, one painting is missing, one has no lettering (kept as a plain crop), the rest are fine
    write_bytes(usr / "menu/menu.tpf.dcx", Bytes(200, 7));
    for (const auto& k : painting_keys()) {
        if (k == "10") continue;
        write_bytes(usr / "menu" / (k + ".tpf.dcx"), build_dcx(build_tpf({Tex{"pic", loading_texture(k != "05"), 1024, 1024}})));
    }
    auto r = extract_header_art(usr, art);
    CHECK_OK(r);
    CHECK_EQ(r->made, 7);
    CHECK_EQ(r->missing, 2);
    CHECK_EQ(r->cleaned, 6);
    CHECK_EQ(r->plain, 1);
    CHECK(!header_art_complete(art));
    CHECK(fs::exists(art / "05.png"));
    CHECK(!fs::exists(art / "logo.png"));
    CHECK(!fs::exists(art / "10.png"));
    // cancel
    std::atomic<bool> stop{true};
    OpContext ctx;
    ctx.cancel = &stop;
    CHECK_ERR(extract_header_art(usr, d / "art2", ctx), ErrorCode::Cancelled);
    CHECK(!fs::exists(d / "art2/13.png"));
}
