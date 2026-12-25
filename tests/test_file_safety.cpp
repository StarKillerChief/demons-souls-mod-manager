// SPDX-License-Identifier: MIT
// What a mod brings is examined before it enters the mods folder. The antivirus is played by the test: no sample of anything bad is used.
#include "helpers.hpp"

#include "desmm/file_safety.hpp"

using namespace desmm;
using th::Env;
using th::file;
using th::put;

namespace {
std::string program() {   // the first bytes of a Windows program, and nothing that could run
    std::string s(256, '\0');
    s[0] = 'M', s[1] = 'Z', s[60] = 64;
    s.replace(64, 4, std::string("PE\0\0", 4));
    return s;
}
InstallRequest rq(const fs::path& zip) {
    InstallRequest r;
    r.archive = zip;
    r.name = "M";
    return r;
}
}  // namespace

TEST(a_program_under_another_name_is_not_installed) {
    Env env;
    const fs::path zip = env.root / "downloads/m.zip";
    th::write_zip(zip, {file("menu/a.tpf", "texture"), file("sound/b.fsb", program())});
    auto r = env.mgr().install_archive(rq(zip));
    CHECK_ERR(r, ErrorCode::ModUnsafe);
    CHECK_EQ(r.error().subject, std::string("sound/b.fsb"));
    CHECK(r.error().related.size() == 1);
    CHECK(!fs::exists(env.mods() / "M"));
    CHECK(fs::exists(zip));   // the player's own file is theirs
    CHECK(!fs::exists(env.manager() / "cache/archives") || fs::is_empty(env.manager() / "cache/archives"));
    CHECK_EQ(env.mgr().restore_points()->size(), size_t(0));
    // an ordinary file that begins with the same two letters is one
    put(env.root.path(), "x/MZ.txt", "MZ, notes about the mod, long enough to have a header's size ................");
    CHECK(!is_program_image(env.root / "x/MZ.txt"));
}

TEST(what_the_antivirus_reports_is_not_installed_and_an_update_keeps_the_old_version) {
    Env env;
    ManagerOptions o = env.options();
    size_t asked = 0;
    o.virus_scan = [&](const std::string&, const void* p, size_t n) {
        ++asked;
        return std::string_view(static_cast<const char*>(p), n).find("BAD") != std::string_view::npos ? ScanVerdict::Threat : ScanVerdict::Clean;
    };
    auto m = Manager::open(o);
    const fs::path good = env.root / "downloads/good.zip", bad = env.root / "downloads/bad.zip";
    th::write_zip(good, {file("menu/a.tpf", "one"), file("menu/b.tpf", "two")});
    th::write_zip(bad, {file("menu/a.tpf", "one"), file("menu/b.tpf", "BAD")});
    CHECK_OK(m.value()->install_archive(rq(good)));
    CHECK_EQ(asked, size_t(3));   // the first question, and one for each file
    auto again = rq(bad);
    again.replace = true;
    CHECK_ERR(m.value()->install_archive(again), ErrorCode::ModUnsafe);
    CHECK_EQ(th::read_file(env.mods() / "M/menu/b.tpf"), std::string("two"));
}

TEST(a_large_file_is_shown_whole_to_the_antivirus_and_none_answering_does_not_block) {
    Env env;
    std::string big((16u << 20) + 1000, 'a');
    big.replace((16u << 20) - 2, 3, "BAD");   // across the border of the first piece
    put(env.root.path(), "f/big.bin", big);
    put(env.root.path(), "f/small.bin", "x");
    bool found = false;
    auto look = [&](const std::string&, const void* p, size_t n) {
        found = found || std::string_view(static_cast<const char*>(p), n).find("BAD") != std::string_view::npos;
        return ScanVerdict::Clean;
    };
    auto r = check_mod_files(env.root / "f", look);
    CHECK_OK(r);
    CHECK_EQ(r->scanned, size_t(2));
    CHECK(found);
    size_t asked = 0;
    auto r2 = check_mod_files(env.root / "f", [&](const std::string&, const void*, size_t) { ++asked; return ScanVerdict::Unavailable; });
    CHECK_OK(r2);
    CHECK_EQ(r2->scanned, size_t(0));
    CHECK_EQ(asked, size_t(1));
}

TEST(an_antivirus_that_stops_answering_does_not_let_a_file_through) {
    Env env;
    put(env.root.path(), "f/a.bin", "silent");
    put(env.root.path(), "f/b.bin", "BAD");
    int tries = 0;
    auto r = check_mod_files(env.root / "f", [&](const std::string& name, const void*, size_t) { return name == "a.bin" ? (++tries, ScanVerdict::Failed) : ScanVerdict::Clean; });
    CHECK_ERR(r, ErrorCode::ModUnsafe);
    CHECK_EQ(r.error().subject, std::string("a.bin"));
    CHECK_EQ(tries, 2);   // asked once more before giving up
    bool once = false;
    CHECK_OK(check_mod_files(env.root / "f", [&](const std::string& name, const void*, size_t) { return name == "a.bin" && !once ? (once = true, ScanVerdict::Failed) : ScanVerdict::Clean; }));
}

TEST(a_program_with_a_far_header_is_still_a_program) {
    Env env;
    const uint32_t at = (64u << 20) + 4096;
    std::string s(size_t(at) + 64, '\0');
    s[0] = 'M', s[1] = 'Z';
    for (int i = 0; i < 4; ++i) s[60 + i] = char(at >> (8 * i) & 0xff);
    s.replace(at, 4, std::string("PE\0\0", 4));
    put(env.root.path(), "x/a.tpf", s);
    CHECK(is_program_image(env.root / "x/a.tpf"));
    put(env.root.path(), "x/b.tpf", s.substr(0, 4096));   // it points past its own end
    CHECK(!is_program_image(env.root / "x/b.tpf"));
}

TEST(an_install_says_when_no_antivirus_examined_it) {
    Env env;
    const fs::path zip = env.root / "downloads/m.zip";
    th::write_zip(zip, {file("menu/a.tpf", "texture")});
    for (const ScanVerdict v : {ScanVerdict::Unavailable, ScanVerdict::Failed, ScanVerdict::Clean}) {
        ManagerOptions o = env.options();
        o.virus_scan = [v](const std::string&, const void*, size_t) { return v; };
        auto m = Manager::open(o);
        auto again = rq(zip);
        again.replace = true;
        auto r = m.value()->install_archive(again);
        CHECK_OK(r);
        bool told = false;
        for (const InstallNote& n : r->notes) told = told || n.code == "no_antivirus";
        CHECK_EQ(told, v != ScanVerdict::Clean);
    }
}
