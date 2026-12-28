// SPDX-License-Identifier: MIT
// Compatibility analysis and the DeSPatcher conversion. Synthetic fixtures only: tiny made-up files shaped like the structure
// described in docs/compatibility.md (no game data, no real mod contents).
#include <cstdlib>
#include <set>

#include "desmm/compat.hpp"
#include "desmm/despatcher.hpp"
#include "desmm/sha256.hpp"
#include "helpers.hpp"

using namespace desmm;
using th::Env;
using th::file;
using th::put;

namespace {

// A one-hunk diff-match-patch text that replaces the first `n` hex characters of `src_hex` by `dst_hex` (what the real mods do),
// written the way patch_toText writes it, with 1 character of context at both ends when they match.
std::string one_hunk_patch(const std::string& src_hex, const std::string& dst_hex, size_t covered, const char* eol = "\n") {
    const std::string s = src_hex.substr(0, covered);
    std::string out = "@@ -1," + std::to_string(s.size()) + " +1," + std::to_string(dst_hex.size()) + " @@" + eol;
    out += "-" + s + eol;
    out += "+" + dst_hex + eol;
    return out;
}

const std::string kSrc = std::string("NPD") + std::string(4, '\0') + " fake script one " + std::string(40, '\x11');   // pretend m02 file (an encrypted-looking original)
const std::string kDst = std::string("DCX") + std::string("\0\1\0\0", 4) + " fake edited script " + std::string(60, '\x22');

// A pretend DeSPatcher download laid out like the one on Nexus: the program with its runtime, and mods/<variant>/{data.json, mNN.patch}.
void make_package(const fs::path& root, const std::string& top, const std::string& src_bytes, bool with_exe = true) {
    const std::string pre = top.empty() ? "" : top + "/";
    if (with_exe) {
        put(root, pre + "DeSPatcher.exe", "MZ fake program");
        put(root, pre + "python37.dll", "fake");
        put(root, pre + "lib/tcl/init.tcl", "fake");
    }
    const std::string sh = hex_encode(src_bytes), dh = hex_encode(kDst);
    // the real patches leave the last byte of the file out of the hunk (the hunk covers all but the last 2 hex characters)
    const std::string patch = one_hunk_patch(sh, dh, sh.size() - 2, "\r\n");
    for (const char* v : {"warpmod_a", "warpmod_b"}) {
        put(root, pre + "mods/" + v + "/m02.patch", patch);
        const std::string result = kDst + src_bytes.substr(src_bytes.size() - 1);
        put(root, pre + "mods/" + v + "/data.json",
            "{\n  \"hashes\": {\n    \"2\": \"" + sha256_hex(result) + "\"\n  },\n  \"description\": \"Only warps within the level\\nsecond line\"\n}\n");
    }
}

std::vector<CompatFile> files_of(std::initializer_list<const char*> names) {
    std::vector<CompatFile> v;
    for (const char* n : names) v.push_back({n, 100});
    return v;
}

CompatReport run(std::initializer_list<const char*> names, std::map<std::string, std::string> probes = {}) {
    CompatInput in;
    in.files = files_of(names);
    in.probes = std::move(probes);
    return analyze_compat(in);
}

std::string sfo(const std::string& category, const std::string& title_id) {
    // header, 2 entries (CATEGORY, TITLE_ID), key table, data table
    std::string keys = std::string("CATEGORY\0TITLE_ID\0", 18);
    auto le32 = [](uint32_t v) { return std::string{char(v), char(v >> 8), char(v >> 16), char(v >> 24)}; };
    auto le16 = [](uint32_t v) { return std::string{char(v), char(v >> 8)}; };
    const uint32_t key_start = 20 + 32, data_start = key_start + uint32_t(keys.size());
    std::string h = std::string("\0PSF", 4) + le32(0x101) + le32(key_start) + le32(data_start) + le32(2);
    h += le16(0) + le16(0x0204) + le32(uint32_t(category.size() + 1)) + le32(16) + le32(0);
    h += le16(9) + le16(0x0204) + le32(uint32_t(title_id.size() + 1)) + le32(16) + le32(16);
    h += keys;
    std::string d1 = category + std::string(1, '\0'), d2 = title_id + std::string(1, '\0');
    d1.resize(16, '\0');
    d2.resize(16, '\0');
    return h + d1 + d2;
}

}  // namespace

// ------------------------------------------------------------------------------------------------ diff-match-patch

TEST(dmp_parse_and_apply_exact) {
    const std::string patch = "@@ -1,6 +1,7 @@\n abc\n-def\n+WXYZ\n+q\n";   // abc|def -> abc|WXYZq  (context abc, 7 = 3 + 5 ... fixed below)
    // abcdef -> abcWXYZq is 6 -> 8; write the lengths properly
    const std::string good = "@@ -1,6 +1,8 @@\n abc\n-def\n+WXYZq\n";
    auto h = parse_dmp_patch(good);
    CHECK_OK(h);
    CHECK_EQ(h->size(), size_t(1));
    CHECK_EQ(h.value()[0].source, std::string("abcdef"));
    CHECK_EQ(h.value()[0].result, std::string("abcWXYZq"));
    auto r = apply_dmp_strict("abcdef-tail", h.value());
    CHECK_OK(r);
    CHECK_EQ(r.value(), std::string("abcWXYZq-tail"));   // the part after the hunk stays
    CHECK(!parse_dmp_patch(patch).ok());          // lengths that do not match the text
}

TEST(dmp_crlf_percent_escapes_and_header_forms) {
    auto h = parse_dmp_patch("@@ -1 +1,2 @@\r\n-a\r\n+b%0A\r\n");   // "-1" = one character at 1; "%0A" is a newline
    CHECK_OK(h);
    CHECK_EQ(h.value()[0].len1, size_t(1));
    CHECK_EQ(h.value()[0].result, std::string("b\n"));
    CHECK(!parse_dmp_patch("@@ -1 +1 @@\n-\xC3\xA9\n+b\n").ok());   // non-ASCII: refused, positions would be in UTF-16 units
    CHECK(!parse_dmp_patch("+x\n").ok());                              // no header
    CHECK(!parse_dmp_patch("").ok());
    CHECK(!parse_dmp_patch("@@ -1 +1 @@\n*x\n").ok());                 // not a diff line
}

TEST(dmp_strict_refuses_a_different_file_and_never_guesses) {
    auto h = parse_dmp_patch("@@ -1,3 +1,3 @@\n-abc\n+xyz\n");
    CHECK_OK(h);
    size_t failed = 99;
    auto r = apply_dmp_strict("abd", h.value(), &failed);
    CHECK_ERR(r, ErrorCode::ConvertMismatch);
    CHECK_EQ(failed, size_t(0));
    CHECK_ERR(apply_dmp_strict("ab", h.value()), ErrorCode::ConvertMismatch);        // shorter than the hunk
    CHECK_ERR(apply_dmp_strict("zabc", h.value()), ErrorCode::ConvertMismatch);      // right text, wrong place: the original would search nearby, this does not
}

TEST(dmp_second_hunk_is_positioned_in_the_changed_text) {
    // text "AAAABBBB": hunk 1 turns AAAA into X (start 0), hunk 2 turns BBBB (now at 1) into YY
    auto h = parse_dmp_patch("@@ -1,4 +1 @@\n-AAAA\n+X\n@@ -5,4 +2,2 @@\n-BBBB\n+YY\n");
    CHECK_OK(h);
    auto r = apply_dmp_strict("AAAABBBB", h.value());
    CHECK_OK(r);
    CHECK_EQ(r.value(), std::string("XYY"));
}

TEST(hex_roundtrip) {
    const std::string b = std::string("\0\xff\x10z", 4);
    CHECK_EQ(hex_encode(b), std::string("00ff107a"));
    auto d = hex_decode("00FF107a");
    CHECK_OK(d);
    CHECK(d.value() == b);
    CHECK(!hex_decode("abc").ok());
    CHECK(!hex_decode("zz").ok());
}

// ------------------------------------------------------------------------------------------------ the package and the build

TEST(despatcher_package_is_read_with_variants_and_notes) {
    th::TempDir d;
    make_package(d.path(), "Better Fake", kSrc);
    put(d.path(), "Better Fake/mods/warpmod_c/data.json", "{\"hashes\":{\"3\":\"" + std::string(64, 'a') + "\"}}");   // no patch file for map 3
    auto p = read_despatcher_package(d.path());
    CHECK_OK(p);
    CHECK_EQ(p->root_rel, std::string("Better Fake"));
    CHECK(p->program_present);
    CHECK_EQ(p->variants.size(), size_t(3));
    CHECK_EQ(p->variants[0].name, std::string("warpmod_a"));
    CHECK_EQ(p->variants[0].targets.size(), size_t(1));
    CHECK_EQ(p->variants[0].targets[0].target_rel, std::string("script/m02.luabnd.dcx.sdat"));
    CHECK_EQ(p->variants[0].targets[0].patch_rel, std::string("Better Fake/mods/warpmod_a/m02.patch"));
    CHECK(p->variants[0].description.find("Only warps") == 0);
    CHECK(p->variants[2].targets[0].patch_rel.empty());
    CHECK(!p->variants[2].notes.empty());
    th::TempDir e;
    CHECK(!read_despatcher_package(e.path()).ok());
}

TEST(convert_builds_a_normal_mod_from_the_players_file_and_never_touches_the_game) {
    th::TempDir d, game, out;
    make_package(d.path(), "Pkg", kSrc);
    th::write_file(game.path() / "script/m02.luabnd.dcx.sdat", kSrc);
    put(game.path(), "menu/other.tpf", "untouched");
    const auto before = th::snapshot(game.path());
    auto pkg = read_despatcher_package(d.path());
    CHECK_OK(pkg);
    ConvertOptions co;
    co.game_usrdir = game.path();
    co.mod_title = "Better Fake";
    co.source_label = "Better Fake.zip";
    auto r = convert_despatcher_variant(d.path(), pkg.value(), pkg->variants[0], out / "Better Fake - warpmod_a", co);
    CHECK_OK(r);
    CHECK_EQ(r->files.size(), size_t(1));
    CHECK(r->files[0].checked_against_author);
    const std::string expect = kDst + kSrc.substr(kSrc.size() - 1);   // the byte after the hunk is the player's own
    CHECK(th::read_file(out / "Better Fake - warpmod_a/script/m02.luabnd.dcx.sdat") == expect);
    CHECK_EQ(r->files[0].sha256, sha256_hex(expect));
    const std::string note = th::read_file(out / "Better Fake - warpmod_a" / kBuiltLocallyNote);
    CHECK(note.find("built_locally: yes") != std::string::npos);
    CHECK(note.find("Better Fake.zip") != std::string::npos);
    CHECK(note.find("Only warps within the level second line") != std::string::npos);
    CHECK(before == th::snapshot(game.path()));   // read only
    // the new folder is a normal mod for the classifier: the script file is gameplay, the note is ignored
    ModInfo m = classify_mod(out / "Better Fake - warpmod_a");
    CHECK(m.usable());
    CHECK_EQ(m.kind, Kind::Gameplay);
    CHECK_EQ(m.files, size_t(1));
}

TEST(convert_refuses_a_file_that_is_not_the_one_the_mod_was_made_for_and_leaves_nothing) {
    th::TempDir d, game, out;
    make_package(d.path(), "Pkg", kSrc);
    std::string other = kSrc;
    other[10] = 'Z';   // another game version
    th::write_file(game.path() / "script/m02.luabnd.dcx.sdat", other);
    auto pkg = read_despatcher_package(d.path());
    ConvertOptions co;
    co.game_usrdir = game.path();
    auto r = convert_despatcher_variant(d.path(), pkg.value(), pkg->variants[0], out / "X", co);
    CHECK_ERR(r, ErrorCode::ConvertMismatch);
    CHECK(!fs::exists(out / "X"));
    // a missing file
    th::TempDir game2;
    put(game2.path(), "menu/x", "x");
    co.game_usrdir = game2.path();
    CHECK_ERR(convert_despatcher_variant(d.path(), pkg.value(), pkg->variants[0], out / "Y", co), ErrorCode::GameFilesMissing);
    CHECK(!fs::exists(out / "Y"));
    co.game_usrdir = out / "does-not-exist";
    CHECK_ERR(convert_despatcher_variant(d.path(), pkg.value(), pkg->variants[0], out / "Z", co), ErrorCode::GameFilesMissing);
}

TEST(convert_refuses_a_result_that_does_not_match_the_authors_checksum) {
    th::TempDir d, game, out;
    make_package(d.path(), "Pkg", kSrc);
    put(d.path(), "Pkg/mods/warpmod_a/data.json", "{\"hashes\":{\"2\":\"" + std::string(64, '0') + "\"}}");
    th::write_file(game.path() / "script/m02.luabnd.dcx.sdat", kSrc);
    auto pkg = read_despatcher_package(d.path());
    ConvertOptions co;
    co.game_usrdir = game.path();
    auto r = convert_despatcher_variant(d.path(), pkg.value(), pkg->variants[0], out / "X", co);
    CHECK_ERR(r, ErrorCode::ConvertMismatch);
    CHECK(!fs::exists(out / "X"));
}

// ------------------------------------------------------------------------------------------------ the analysis

TEST(despatcher_package_is_found_by_its_files) {
    auto r = run({"Better Fake/DeSPatcher.exe", "Better Fake/python37.dll", "Better Fake/mods/warpmod_a/data.json", "Better Fake/mods/warpmod_a/m02.patch",
                  "Better Fake/mods/warpmod_a/m03.patch"},
                 {{"Better Fake/mods/warpmod_a/data.json", "{\"hashes\":{\"2\":\"" + std::string(64, 'a') + "\",\"3\":\"" + std::string(64, 'b') + "\"},\"description\":\"x\"}"}});
    const CompatFinding* f = r.find(CompatKind::DesPatcher);
    CHECK(f != nullptr);
    if (!f) return;
    CHECK(f->action == CompatAction::Convert);
    CHECK(f->confidence == Confidence::High);
    CHECK(f->needs_external_program);
    CHECK(r.convertible);
    CHECK(r.needs_external_program);
    CHECK(r.blocks_install());
    CHECK(!r.has_game_files);
    CHECK(r.find(CompatKind::ExternalProgram) == nullptr);   // the program is part of the DeSPatcher finding, not a second problem
    CHECK(f->button_pt.empty());   // no button: Install does it
    CHECK(f->message_pt.find("DeSPatcher") != std::string::npos);
    CHECK(!f->evidence.empty());
}

TEST(despatcher_without_a_valid_data_json_is_only_blocked) {
    // the patches and the program are there but data.json does not have the "hashes" layout: we cannot check the result, so no conversion
    auto r = run({"DeSPatcher.exe", "mods/v/data.json", "mods/v/m02.patch"}, {{"mods/v/data.json", "{\"nothing\":1}"}});
    const CompatFinding* f = r.find(CompatKind::DesPatcher);
    CHECK(f != nullptr);
    if (f) CHECK(f->action == CompatAction::Block);
    CHECK(!r.convertible);
    CHECK(r.blocks_install());
}

TEST(a_normal_mod_has_no_findings) {
    auto r = run({"Mod/menu/menu.tpf.dcx", "Mod/param/gameparam/gameparamna.parambnd.dcx", "Mod/README.txt", "Mod/preview.png"});
    CHECK(r.findings.empty());
    CHECK(r.has_game_files);
    CHECK(!r.blocks_install());
    CHECK(!r.needs_external_program);
    CHECK(!r.ps5);
    CHECK_EQ(r.headline_pt(), std::string());
}

TEST(a_program_alone_is_blocked_and_beside_game_files_only_warned) {
    auto a = run({"Setup.exe", "readme.txt"});
    const CompatFinding* f = a.find(CompatKind::ExternalProgram);
    CHECK(f != nullptr);
    if (f) {
        CHECK(f->action == CompatAction::Block);
        CHECK(f->confidence == Confidence::High);
        CHECK(f->needs_external_program);
    }
    CHECK(a.blocks_install());
    auto b = run({"Mod/menu/menu.tpf.dcx", "Mod/tool/helper.bat"});
    const CompatFinding* g = b.find(CompatKind::ExternalProgram);
    CHECK(g != nullptr);
    if (g) CHECK(g->action == CompatAction::Warn);
    CHECK(!b.blocks_install());
    CHECK(b.needs_external_program);
}

TEST(reshade_preset_by_its_contents_not_its_name) {
    const std::string preset = "Techniques=Foo@Foo.fx,Bar@Bar.fx\n\n[Foo.fx]\nStrength=1.0\n";
    auto r = run({"Preset/despcremasterpreset.ini"}, {{"Preset/despcremasterpreset.ini", preset}});
    const CompatFinding* f = r.find(CompatKind::ReshadePreset);
    CHECK(f != nullptr);
    if (f) {
        CHECK(f->action == CompatAction::Block);
        CHECK(f->confidence == Confidence::High);
    }
    CHECK(r.needs_external_program);
    // an ordinary .ini is nothing
    auto n = run({"Mod/menu/a.tpf", "Mod/settings.ini"}, {{"Mod/settings.ini", "[Game]\nvolume=3\n"}});
    CHECK(n.find(CompatKind::ReshadePreset) == nullptr);
    // a preset beside game files: only a warning
    auto w = run({"Mod/menu/a.tpf", "Mod/x.ini"}, {{"Mod/x.ini", preset}});
    const CompatFinding* wf = w.find(CompatKind::ReshadePreset);
    CHECK(wf != nullptr);
    if (wf) CHECK(wf->action == CompatAction::Warn);
    CHECK(!w.blocks_install());
}

TEST(dll_proxies_and_reshade_dll_are_blocked_other_dlls_are_left_to_the_classifier) {
    auto r = run({"Mod/menu/a.tpf", "Mod/dxgi.dll", "Mod/ReShade.ini"});
    const CompatFinding* f = r.find(CompatKind::DllInjector);
    CHECK(f != nullptr);
    if (f) CHECK(f->action == CompatAction::Block);
    CHECK(r.blocks_install());
    auto p = run({"Mod/menu/a.tpf", "Mod/my_plugin.dll"});
    CHECK(p.find(CompatKind::DllInjector) == nullptr);   // a real plugin: Soulbrandt's own plugin rules apply
    auto fx = run({"Mod/reshade-shaders/Shaders/Foo.fx"});
    CHECK(fx.find(CompatKind::ReshadePreset) != nullptr);
}

TEST(cheat_tables_unpacked_tool_output_and_ps3_packages) {
    CHECK(run({"Trainer/DeS.CT"}).find(CompatKind::CheatTable) != nullptr);
    auto u = run({"c0000-anibnd-dcx/c0000-anibnd-dcx-yabber-dcx.xml", "c0000-anibnd-dcx/a.hkx"});
    const CompatFinding* f = u.find(CompatKind::UnpackedSource);
    CHECK(f != nullptr);
    if (f) CHECK(f->action == CompatAction::Block);
    auto k = run({"game.pkg", "license.rap"});
    CHECK(k.find(CompatKind::Ps3Package) != nullptr);
    CHECK(k.blocks_install());
}

TEST(a_ps3_save_is_recognised_from_param_sfo) {
    auto r = run({"Save/PARAM.SFO", "Save/PARAM.PFD", "Save/ICON0.PNG"}, {{"Save/PARAM.SFO", sfo("SD", "BLUS30443")}});
    const CompatFinding* f = r.find(CompatKind::SaveData);
    CHECK(f != nullptr);
    if (f) {
        CHECK(f->confidence == Confidence::High);
        CHECK(f->action == CompatAction::Block);
    }
    CHECK(r.find(CompatKind::OtherRegion) == nullptr);   // the title id is the player's own
    // a game folder's own SFO (category DG) is not a save
    auto g = run({"PS3_GAME/PARAM.SFO", "PS3_GAME/USRDIR/menu/a.tpf"}, {{"PS3_GAME/PARAM.SFO", sfo("DG", "BLUS30443")}});
    CHECK(g.find(CompatKind::SaveData) == nullptr);
}

TEST(other_regions_from_param_sfo_patch_files_and_language_folders) {
    auto s = run({"PS3_GAME/PARAM.SFO", "PS3_GAME/USRDIR/menu/a.tpf"}, {{"PS3_GAME/PARAM.SFO", sfo("DG", "BLES00932")}});
    const CompatFinding* f = s.find(CompatKind::OtherRegion);
    CHECK(f != nullptr);
    if (f) {
        CHECK(f->confidence == Confidence::High);
        CHECK(f->action == CompatAction::Warn);
        CHECK(f->message_pt.find("BLES00932") != std::string::npos);
    }
    CHECK(!s.blocks_install());
    // a patch for another serial only
    const std::string yml = "PPU-0123456789abcdef0123456789abcdef01234567:\n  \"Demon's Souls\":\n    BLES00932:\n      All: [ 05.40 ]\n";
    auto p = run({"patch.yml"}, {{"patch.yml", yml}});
    CHECK(p.find(CompatKind::Rpcs3Patch) != nullptr);
    const CompatFinding* pf = p.find(CompatKind::OtherRegion);
    CHECK(pf != nullptr);
    if (pf) CHECK(pf->confidence == Confidence::Medium);
    CHECK(!p.blocks_install());
    // a patch that lists the player's serial too is fine
    auto q = run({"patch.yml"}, {{"patch.yml", yml + "    BLUS30443:\n      All: [ 05.40 ]\n"}});
    CHECK(q.find(CompatKind::OtherRegion) == nullptr);
    // language folder the US disc does not have
    auto m = run({"Mod/msg/eu_english/menu.msgbnd.dcx"});
    CHECK(m.find(CompatKind::OtherRegion) != nullptr);
    CHECK(run({"Mod/msg/na_english/menu.msgbnd.dcx"}).find(CompatKind::OtherRegion) == nullptr);
}

TEST(rpcs3_settings_are_ignored_with_a_warning) {
    auto r = run({"Mod/menu/a.tpf", "custom_configs/config_BLUS30443.yml"});
    const CompatFinding* f = r.find(CompatKind::Rpcs3Config);
    CHECK(f != nullptr);
    if (f) CHECK(f->action == CompatAction::Warn);
    CHECK(!r.blocks_install());
}

TEST(nexus_text_gives_hints_before_any_download) {
    CompatMeta m;
    m.name = "Better Archstones";
    m.summary = "Warp between archstones";
    m.description = "Run DeSPatcher.exe and pick your game folder.";
    m.file_names = {"Better Archstones-76-1-0.zip"};
    auto r = analyze_compat_meta(m);
    const CompatFinding* f = r.find(CompatKind::DesPatcher);
    CHECK(f != nullptr);
    if (f) CHECK(f->confidence == Confidence::Medium);   // only the description says so
    CHECK(r.needs_external_program);

    CompatMeta ps5;
    ps5.name = "Demon's Souls PS5 Remake textures";
    auto p = analyze_compat_meta(ps5);
    CHECK(!p.ps5 && p.ps5_maybe);   // the name alone proves nothing on a page of the PS3 game
    CompatMeta mention;
    mention.name = "HD Menu";
    mention.description = "Looks a bit like the PS5 remake menu.";
    auto q = analyze_compat_meta(mention);
    CHECK(!q.ps5 && !q.ps5_maybe && !q.blocks_install());   // it only looks like it

    CompatMeta exe;
    exe.name = "Fixes";
    exe.file_names = {"Fixes Installer.exe"};
    auto e = analyze_compat_meta(exe);
    CHECK(e.find(CompatKind::ExternalProgram) != nullptr);
    CHECK(e.needs_external_program);

    CompatMeta plain;
    plain.name = "Better Menu";
    plain.summary = "A nicer menu";
    plain.file_names = {"Better Menu.zip"};
    CHECK(analyze_compat_meta(plain).findings.empty());
    CHECK(!analyze_compat_meta(plain).needs_external_program);
}

TEST(a_remaster_in_the_name_is_not_the_ps5_remake) {
    CompatMeta m;
    m.name = "Demon's Souls PC Remaster";
    m.file_names = {"DeS PC Remaster ReShade preset.zip"};
    auto r = analyze_compat_meta(m);
    CHECK(!r.ps5);
    CHECK(!r.ps5_maybe);
    CHECK(r.find(CompatKind::ReshadePreset) != nullptr);
}

TEST(findings_are_unique_per_kind_and_strongest_first) {
    auto r = run({"a.exe", "b.exe", "Trainer/DeS.CT", "dxgi.dll"});
    std::set<int> kinds;
    for (const CompatFinding& f : r.findings) CHECK(kinds.insert(int(f.kind)).second);
    for (size_t i = 1; i < r.findings.size(); ++i) CHECK(r.findings[i - 1].action >= r.findings[i].action);
    CHECK(r.findings.size() <= 6);
    for (const CompatFinding& f : r.findings) CHECK(f.evidence.size() <= 6);
}

// ------------------------------------------------------------------------------------------------ through the manager

TEST(compat_of_a_folder_on_disk_reads_the_evidence_itself) {
    th::TempDir d;
    make_package(d.path(), "", kSrc);
    auto r = analyze_compat_folder(d.path());
    CHECK(r.convertible);
    CHECK(r.find(CompatKind::DesPatcher) != nullptr);
}

TEST(analyze_and_install_stop_a_despatcher_zip_and_install_nothing) {
    Env env;
    th::TempDir pkg;
    make_package(pkg.path(), "Better Fake", kSrc);
    std::vector<th::ZEntry> entries;
    const std::string pre = "Better Fake/";
    entries.push_back(file(pre + "DeSPatcher.exe", "MZ"));
    entries.push_back(file(pre + "mods/warpmod_a/m02.patch", th::read_file(pkg.path() / "Better Fake/mods/warpmod_a/m02.patch"), true));
    entries.push_back(file(pre + "mods/warpmod_a/data.json", th::read_file(pkg.path() / "Better Fake/mods/warpmod_a/data.json"), true));
    const fs::path zip = env.root / "downloads/Better Fake.zip";
    th::write_zip(zip, entries);
    auto& m = env.mgr();
    auto a = m.analyze(zip);
    CHECK_OK(a);
    CHECK(a->compat.convertible);
    CHECK(a->compat.blocks_install());
    InstallRequest rq;
    rq.archive = zip;
    const auto before = th::snapshot(env.mods());
    auto r = m.install_archive(rq);
    CHECK_ERR(r, ErrorCode::GameFilesMissing);   // Install would build it, and this setup has no game folder: nothing is installed
    CHECK(before == th::snapshot(env.mods()));
    CHECK(th::mods_entries(env.mods()).empty() || th::mods_entries(env.mods()) == std::vector<std::string>{"load_order.txt"});
    // the player insisting installs it as the loose files it is (the old, no-check behaviour)
    rq.allow_incompatible = true;
    CHECK_OK(m.install_archive(rq));
    // and check explains why Soulbrandt shows it under Needs attention
    auto c = m.check();
    CHECK_OK(c);
    bool saw = false;
    for (const auto& i : c->issues)
        if (i.code == "compat.despatcher") saw = true;
    CHECK(saw);
}

TEST(convert_mod_installs_each_variant_as_its_own_mod_from_a_zip) {
    Env env;
    th::TempDir pkg, game;
    make_package(pkg.path(), "Better Fake", kSrc, false);
    th::write_file(game.path() / "script/m02.luabnd.dcx.sdat", kSrc);
    std::vector<th::ZEntry> entries;
    for (const char* v : {"warpmod_a", "warpmod_b"}) {
        entries.push_back(file(std::string("Better Fake/mods/") + v + "/m02.patch", th::read_file(pkg.path() / (std::string("Better Fake/mods/") + v + "/m02.patch")), true));
        entries.push_back(file(std::string("Better Fake/mods/") + v + "/data.json", th::read_file(pkg.path() / (std::string("Better Fake/mods/") + v + "/data.json")), true));
    }
    const fs::path zip = env.root / "downloads/Better Fake.zip";
    th::write_zip(zip, entries);
    auto& m = env.mgr();
    const auto game_before = th::snapshot(game.path());
    ConvertRequest rq;
    rq.package = zip;
    rq.game_usrdir = game.path();
    rq.variant = "warpmod_b";
    auto r = m.convert_mod(rq);
    CHECK_OK(r);
    CHECK_EQ(r->installed.size(), size_t(1));
    CHECK_EQ(r->installed[0].name, std::string("Better Fake - warpmod_b"));
    CHECK(fs::exists(env.mods() / "Better Fake - warpmod_b/script/m02.luabnd.dcx.sdat"));
    CHECK(fs::exists(env.mods() / "Better Fake - warpmod_b" / kBuiltLocallyNote));
    CHECK(!fs::exists(env.mods() / "Better Fake - warpmod_a"));
    CHECK(game_before == th::snapshot(game.path()));
    // nothing else of ours is in the mods folder, and no scratch folder is left in staging
    for (const std::string& e : th::mods_entries(env.mods())) CHECK(e == "load_order.txt" || e == "Better Fake - warpmod_b");
    // all variants, replacing
    rq.variant.clear();
    rq.replace = true;
    auto all = m.convert_mod(rq);
    CHECK_OK(all);
    CHECK_EQ(all->installed.size(), size_t(2));
    // the built mods are usable ordinary mods
    auto list = m.list();
    CHECK_OK(list);
    for (const auto& v : list.value()) CHECK(v.info.usable());
    // an unknown variant, a missing game folder
    rq.variant = "nope";
    CHECK_ERR(m.convert_mod(rq), ErrorCode::VariantInvalid);
    rq.variant.clear();
    rq.game_usrdir = env.root / "no-game";
    CHECK_ERR(m.convert_mod(rq), ErrorCode::GameFilesMissing);
}

TEST(convert_mod_dry_run_builds_into_the_folder_asked_and_installs_nothing) {
    Env env;
    th::TempDir pkg, game, out;
    make_package(pkg.path(), "Better Fake", kSrc);
    th::write_file(game.path() / "script/m02.luabnd.dcx.sdat", kSrc);
    auto& m = env.mgr();
    ConvertRequest rq;
    rq.package = pkg.path();
    rq.game_usrdir = game.path();
    rq.out_dir = out.path();
    const auto mods_before = th::snapshot(env.mods());
    auto r = m.convert_mod(rq);
    CHECK_OK(r);
    CHECK_EQ(r->built.size(), size_t(2));
    CHECK_EQ(r->installed.size(), size_t(0));
    CHECK(fs::exists(out / (sanitize_mod_name(path_to_utf8(pkg.path().filename())) + " - warpmod_a/script/m02.luabnd.dcx.sdat")));
    CHECK(mods_before == th::snapshot(env.mods()));
}

TEST(convert_mod_refuses_a_package_that_is_not_despatcher) {
    Env env;
    th::TempDir pkg, game;
    put(pkg.path(), "Mod/menu/a.tpf", "x");
    auto& m = env.mgr();
    ConvertRequest rq;
    rq.package = pkg.path();
    rq.game_usrdir = game.path();
    CHECK_ERR(m.convert_mod(rq), ErrorCode::Unsupported);
}

TEST(a_ps3_mod_that_only_compares_itself_to_the_remake_is_not_flagged_but_a_real_ps5_mod_is) {
    // the real case: Royal HUD (a PS3 mod) says it mixes the styles of the remake and the original
    CompatMeta royal;
    royal.name = "Royal HUD";
    royal.description = "This mod tries to make a mix of styles between Demon souls remake, the original, and the mods on this site. also changing status icons :D";
    auto a = analyze_compat_meta(royal);
    CHECK(!a.ps5);
    CHECK(!a.ps5_maybe);
    CompatMeta inspired;
    inspired.name = "Warm lighting";
    inspired.description = "Inspired by Bluepoint's remake, tuned for the original game.";
    auto b = analyze_compat_meta(inspired);
    CHECK(!b.ps5);
    CHECK(!b.ps5_maybe);
    // the remake in the title: most of these bring something from it to the PS3 game
    CompatMeta title;
    title.name = "Demon's Souls Remake - HD Weapons";
    CHECK(!analyze_compat_meta(title).ps5 && !analyze_compat_meta(title).ps5_maybe);
    CompatMeta desc;
    desc.name = "Better Armor";
    desc.description = "These textures are made for the Demon's Souls remake.";
    CHECK(analyze_compat_meta(desc).ps5_maybe);
    // the real case: Soul Value Icons offers the PS3 files and one extra file for the remake
    CompatMeta mixed;
    mixed.name = "Soul Value Icons";
    mixed.file_names = {"soul-values.7z", "soul-values-remake.7z"};
    CHECK(!analyze_compat_meta(mixed).ps5);
    CHECK(!analyze_compat_meta(mixed).blocks_install());
    mixed.file_names = {"soul-values-remake.7z"};   // that file on its own
    CHECK(!analyze_compat_meta(mixed).ps5_maybe);
    mixed.other_files = {"soul-values.7z"};         // and beside a file without the word
    CHECK(!analyze_compat_meta(mixed).ps5 && analyze_compat_meta(mixed).ps5_maybe);
    CompatMeta desc5;
    desc5.name = "Better Shields";
    desc5.description = "Works on the PS5 version of the game.";
    CHECK(analyze_compat_meta(desc5).ps5_maybe);
}

TEST(the_ps5_filter_hides_only_what_says_it_is_for_the_ps5_and_never_stops_an_install) {
    struct Case {
        const char *name, *text;
        int mark;   // 0 nothing, 1 maybe, 2 hidden by the filter
    };
    // the first group works on the PS3 game: the owner found two of them hidden
    for (const Case& c : {Case{"Demon's Souls Remake Opening", "Replaces the intro with the one from the remake. Tested on RPCS3.", 0}, {"Demon's Souls Remake OST", "The remake's music for the PS3 version.", 0},
                          {"Demon's Sounds (Remake OST Mod)", "Replaces the old soundtrack with the remake soundtrack.", 0}, {"Demons Souls Remake icons port", "", 0},
                          {"Remake Loading Screens", "Replaces the loading screens with remake artwork.", 0}, {"Small Tweaks", "Uses the drop rates from the PS5 remake.", 0},
                          {"Drop Tweaks", "Additional options to include the PS5 drop rates.", 0},
                          {"Remake HUD", "Only for the remake look. Works on PS3 and PS5 pads.", 0}, {"Voices", "Made for PlayStation 3, not for PS5.", 0},
                          {"Shields", "Works on the PS5 version of the game.", 1},
                          {"Remake Cheat Table for KytyPS5", "PPSA01341", 2}, {"Easy Mode", "Cheats for Demon Souls Remake", 2}, {"Trainer", "Trainer for the Demon's Souls remake in Regaliant.", 2},
                          {"Glow", "Only works on the PS5.", 2}, {"HUD novo", "S\xC3\xB3 para o remake de PS5.", 2}}) {
        CompatMeta m;
        m.name = c.name;
        m.description = c.text;
        const auto r = analyze_compat_meta(m);
        const int mark = r.ps5 ? 2 : r.ps5_maybe ? 1 : 0;
        if (mark != c.mark) std::printf("  %s: %d\n", c.name, mark);
        CHECK_EQ(mark, c.mark);
        CHECK(!r.blocks_install());   // the words of a page can mislead: a notice, never a wall
    }
}

// ------------------------------------------------------------------------------------------------ gaps seen on real downloads

TEST(the_files_of_a_package_say_whether_it_is_the_ps5_game) {
    for (const auto& list : {std::vector<std::string>{"PPSA01341-app0/data/a.bin"}, {"x/sce_sys/param.json", "x/eboot.bin"}, {"HUD (PS5)/hud.dat"}}) {
        CompatInput in;
        for (const auto& r : list) in.files.push_back({r, 10});
        const auto r = analyze_compat(in);
        CHECK(r.ps5 && r.blocks_install());
    }
    CompatInput ours;   // PS3 folders decide, whatever the names around them say
    ours.files = {{"Icons from PS5/menu/menu.drb.dcx", 10}};
    CHECK(!analyze_compat(ours).ps5 && !analyze_compat(ours).blocks_install());
}

TEST(compat_renamed_mod_files_beside_a_script_are_not_game_files) {
    auto r = run({"filelist.txt", "install.bat", "param/gameparam/gameparam.parambnd.dcx.mod", "msg/na_english/item.msgbnd.dcx.mod"});
    CHECK(!r.has_game_files);
    CHECK(r.blocks_install());
    CHECK(r.find(CompatKind::ExternalProgram) != nullptr);
}

TEST(compat_a_tool_with_its_own_param_definitions_is_blocked) {
    auto r = run({"Release/Tool.exe", "Release/param/gameparam/gameparam.parambnd", "Release/paramdef/item.paramdef"});
    CHECK(!r.has_game_files);
    CHECK(r.blocks_install());
}

TEST(compat_the_second_despatcher_layout_is_found) {
    const std::string h = std::string(64, 'a');
    auto r = run({"DeSPatcher.exe", "mods/v/data.json", "mods/v/script---m02.luabnd.dcx.sdat.patch"},
                 {{"mods/v/data.json", "{\"files\":{\"script\":{\"m02.luabnd.dcx.sdat\":[\"" + h + "\",\"" + h + "\"]}}}"}});
    CHECK(r.convertible);
}

TEST(compat_an_rpcs3_patch_named_after_the_game_in_patches_is_a_patch) {
    auto r = run({"patches/Roll_US_BLUS30443.yml", "tools/build.py"}, {{"patches/Roll_US_BLUS30443.yml", "Version: 1.2\nPPU-abc:\n"}});
    const CompatFinding* f = r.find(CompatKind::Rpcs3Patch);
    CHECK(f != nullptr);
    if (f) CHECK(f->message_pt.find("code cave") != std::string::npos);
    CHECK(!r.blocks_install());
}

TEST(compat_a_converted_mod_is_recorded_as_adapted_with_the_soulbrandt_version) {
    Env env;
    th::TempDir pkg, game;
    make_package(pkg.path(), "Better Fake", kSrc, false);
    th::write_file(game.path() / "script/m02.luabnd.dcx.sdat", kSrc);
    auto& m = env.mgr();
    ConvertRequest rq;
    rq.package = pkg.path() / "Better Fake";
    rq.variant = "warpmod_a";
    rq.game_usrdir = game.path();
    auto r = m.convert_mod(rq);
    CHECK_OK(r);
    auto list = m.list();
    CHECK_OK(list);
    CHECK_EQ(list->size(), size_t(1));
    CHECK(list->at(0).adapted);
    CHECK_EQ(list->at(0).adapted_for, std::string("0.2.2"));
    auto again = state_from_json(state_to_json(m.state().value()));
    CHECK_OK(again);
    CHECK(again->mods.begin()->second.adapted);
    CHECK(!state_from_json("{\"mods\":{\"Old\":{}}}")->mods["Old"].adapted);   // records written before have no such fields
}
