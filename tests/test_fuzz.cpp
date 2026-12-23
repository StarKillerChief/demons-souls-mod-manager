// SPDX-License-Identifier: MIT
// Malformed input for our own readers. Seeded, so a failure repeats; every case must come back (an error or a value), without a
// crash and within a time budget. The hand written cases are the ones that ask for far more memory or work than their size.
#include <chrono>
#include <random>

#include "desmm/collection.hpp"
#include "desmm/compat.hpp"
#include "desmm/convert.hpp"
#include "desmm/delta.hpp"
#include "desmm/despatcher.hpp"
#include "desmm/json.hpp"
#include "desmm/nexus.hpp"
#include "desmm/pair.hpp"
#include "desmm/texmerge.hpp"
#include "helpers.hpp"
#include "testing.hpp"

using namespace desmm;
namespace fs = std::filesystem;

namespace {

std::string mutate(std::string s, std::mt19937& r) {
    auto at = [&](size_t n) { return n ? size_t(r() % n) : size_t(0); };
    for (int k = 1 + int(r() % 6); k > 0; --k) {
        const size_t p = at(s.size());
        switch (r() % 7) {
            case 0: if (!s.empty()) s[p] = char(r()); break;
            case 1: s.resize(p); break;
            case 2: s.insert(p, s.substr(at(s.size()), at(64))); break;
            case 3: if (s.size() >= 4) s.replace(at(s.size() - 3), 4, std::string(4, char(0xFF))); break;
            case 4: if (s.size() >= 4) s.replace(at(s.size() - 3), 4, std::string("\x00\x00\x00\x00", 4)); break;
            case 5: s.erase(p, at(16)); break;
            default: if (!s.empty()) s[p] = char(s[p] + (r() % 2 ? 1 : -1)); break;
        }
    }
    return s;
}

template <class F>
void batter(const std::string& seed, int rounds, F&& read) {
    std::mt19937 r(20261223u);
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < rounds; ++i) read(mutate(seed, r));
    CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(60));
}

std::string be(uint32_t v) { return {char(v >> 24), char(v >> 16), char(v >> 8), char(v)}; }

std::string small_tpf() {
    TpfFile f;
    f.header = std::string("TPF\0", 4) + std::string(12, '\0');
    f.textures.push_back({"Menu00", std::string(32, '\0'), std::string(300, 'a')});
    f.textures.push_back({"Title", std::string(32, '\0'), std::string(200, 'b')});
    return tpf_write(f);
}

std::string small_bnd3() {
    const std::string name = "a.lua", data = "function a() end";
    const uint32_t name_at = 32 + 24, data_at = name_at + 8;
    std::string d = "BND307D7R6" + std::string(2, '\0') + std::string("\x2E\x01\0\0", 4) + be(1) + std::string(12, '\0');
    d.resize(32);
    d[12] = 0x2E;
    d[13] = 1;
    d.replace(16, 4, be(1));
    d += be(0x40000000) + be(uint32_t(data.size())) + be(data_at) + be(0) + be(name_at) + be(uint32_t(data.size()));
    d += name + std::string(8 - name.size(), '\0');
    return d + data;
}

}  // namespace

TEST(fuzz_texture_wrappers_and_packs) {
    const std::string tpf = small_tpf();
    CHECK_OK(tpf_parse(tpf));
    batter(tpf, 4000, [](const std::string& s) { (void)tpf_read_file(s); });
    std::string big(200000, 'x');
    for (size_t i = 0; i < big.size(); i += 7) big[i] = char(i);
    batter(dcx_encode_edge(big), 600, [](const std::string& s) { (void)dcx_decode(s); });
}

TEST(fuzz_a_dcx_or_a_pack_that_promises_more_than_it_holds_is_refused) {
    std::string d = dcx_encode_edge("tiny");
    d.replace(0x1C, 4, be(0x1FFFFFFF));
    CHECK(!dcx_decode(d).ok());
    std::string many = std::string("TPF\0", 4) + be(0) + be(20000) + be(0);
    const uint32_t size = 16 + 20000 * 32 + 8;
    for (int i = 0; i < 20000; ++i) many += be(0) + be(size) + std::string(16, '\0') + be(16 + 20000 * 32) + be(0);
    many += std::string("n\0", 2) + std::string(6, '\0');
    CHECK(!tpf_parse(many).ok());
}

TEST(fuzz_script_archives_and_patches) {
    const std::string bnd = small_bnd3();
    CHECK_OK(bnd3_read(bnd));
    batter(bnd, 4000, [](const std::string& s) { (void)bnd3_read(s); });
    const std::string patch = "@@ -1,4 +1,4 @@\n-4142\n+4344\n@@ -7 +7 @@\n-0\n+1\n";
    CHECK_OK(parse_dmp_patch(patch));
    batter(patch, 3000, [](const std::string& s) {
        if (auto h = parse_dmp_patch(s); h.ok()) (void)apply_dmp_strict("4142434445464748", h.value());
    });
    CHECK(!parse_dmp_patch("@@ -" + std::string(200000, '1') + " +1 @@\n").ok());
}

TEST(fuzz_json_collection_codes_copy_lists_and_links) {
    const std::string json = R"({"a":[1,2,{"b":"c\u00e9","d":null}],"e":true,"f":-1.5e3})";
    CHECK_OK(Json::parse(json));
    batter(json, 6000, [](const std::string& s) { (void)Json::parse(s); });
    CHECK(!Json::parse(std::string(200000, '[')).ok());
    batter(R"({"format":"desmm-collection","name":"x","items":[{"id":"a","name":"A"}]})", 3000, [](const std::string& s) { (void)collection_from_file_text(s); });
    batter("DES-AAAA-BBBB-CCCC-DDDD-EEEE-FFFF-GGGG", 4000, [](const std::string& s) { (void)collection_from_code(s); });
    batter("parts\\\nam_m.partsbnd.dcx am_f.partsbnd.dcx\nbd.partsbnd.dcx.mod bd.partsbnd.dcx\n", 4000, [](const std::string& s) { (void)parse_copy_list(s); });
    batter("nxm://demonssouls/mods/32/files/100?key=abc&expires=1&user_id=2", 4000, [](const std::string& s) { (void)parse_nxm_link(s); });
    const std::string page = R"({"mod_id":1,"name":"n","files":[{"file_id":2,"file_name":"a.zip","size_kb":1}]})";
    batter(page, 2000, [](const std::string& s) {
        (void)parse_nexus_mod(s);
        (void)parse_nexus_files(s);
        (void)parse_nexus_search(s);
        (void)parse_nexus_user(s);
    });
}

TEST(fuzz_the_text_a_package_or_a_page_carries) {
    CompatInput in;
    in.files = {{"data.json", 10}, {"a.ini", 10}, {"readme.txt", 10}, {"PARAM.SFO", 10}};
    const std::string blank(120000, ' '), letters(120000, 'a');
    for (const std::string& t : {"[" + letters, "[" + letters + ".fx", "made for" + blank + "x", "for the" + blank, "Techniques=" + std::string(60000, '['), std::string("\0PSF", 4) + letters}) {
        in.probes = {{"a.ini", t}, {"readme.txt", t}, {"PARAM.SFO", t}, {"data.json", t}};
        in.meta.name = "x";
        in.meta.description = t;
        (void)analyze_compat(in);
    }
    CHECK(true);
}

TEST(fuzz_archive_listings) {
    th::TempDir t;
    const fs::path seed = t.path() / "seed.zip";
    th::write_zip(seed, {th::file("mod/menu/a.tpf", "hello world", true), th::file("mod/readme.txt", "text")});
    const fs::path cut = t.path() / "cut.zip";
    batter(th::read_file(seed), 800, [&](const std::string& s) {
        th::write_file(cut, s);
        auto z = ZipArchive::open(cut);
        if (z.ok()) (void)z->read_files(z->file_paths(), 1u << 20);
    });
}

TEST(fuzz_difference_packages) {
    const std::string src(4000, 's'), dst = src.substr(0, 1000) + "changed here" + src.substr(1000);
    const std::string ops = make_delta(src, dst);
    CHECK_OK(apply_delta(src, ops, dst.size()));
    batter(ops, 4000, [&](const std::string& s) { (void)apply_delta(src, s, dst.size()); });
    DeltaManifest m;
    m.name = "x";
    m.files.push_back({"param/a.parambnd", std::string(64, 'a'), std::string(64, 'b'), 10, false, "delta/000.bin"});
    batter(delta_manifest_json(m), 3000, [](const std::string& s) { (void)parse_delta_manifest(s); });
}
