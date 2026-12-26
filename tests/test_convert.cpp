// SPDX-License-Identifier: MIT
// Conversions done inside Install (docs/compatibility.md section 11). Made-up bytes only.
#include <atomic>

#include "desmm/platform.hpp"
#include "desmm/delta.hpp"
#include "desmm/incompatible.hpp"
#include "desmm/convert.hpp"
#include "desmm/despatcher.hpp"
#include "desmm/merge.hpp"
#include "desmm/pair.hpp"
#include "desmm/texmerge.hpp"
#include "desmm/sha256.hpp"
#include "helpers.hpp"
#include "ui/backend_core.hpp"
#include "ui/loc.hpp"
#include "ui/views.hpp"

using namespace desmm;
using th::Env;
using th::file;
using th::put;

namespace {

// a game folder the locator accepts, plus the files the packages below work on
struct Game {
    th::TempDir d;
    fs::path usr() const { return d.path() / "PS3_GAME" / "USRDIR"; }
    Game() {
        put(usr(), "font/a.ccm", "f");
        put(usr(), "msg/na_english/item.msgbnd.dcx", "disc items");
        put(usr(), "param/gameparam/gameparam.parambnd", "disc params");
        put(usr(), "parts/am_f_1.partsbnd", "female arms");
        put(usr(), "script/m02.luabnd.dcx.sdat", "locked script two");
        put(usr(), "sfx/fx.ffxbnd.dcx", "effects");
    }
};

ManagerOptions with_game(Env& env, const Game& g) {
    ManagerOptions o = env.options();
    o.locate.game_dir = path_to_utf8(g.d.path());
    return o;
}

std::string whole_patch(const std::string& before, const std::string& after) {
    const std::string a = hex_encode(before), b = hex_encode(after);
    return "@@ -1," + std::to_string(a.size()) + " +1," + std::to_string(b.size()) + " @@\r\n-" + a + "\r\n+" + b + "\r\n";
}
std::string pair_of(const std::string& before, const std::string& after) { return "[\"" + sha256_hex(before) + "\",\"" + sha256_hex(after) + "\"]"; }

// the second DeSPatcher layout, one folder per version
std::vector<th::ZEntry> patch_package(const std::vector<std::string>& variants, const std::string& script_dir = "script", const std::string& script_patch = "") {
    std::vector<th::ZEntry> e{file("DeSPatcher.exe", "MZ never written")};
    for (const std::string& v : variants) {
        const std::string json = "{\"files\":{\"" + script_dir + "\":{\"m02.luabnd.dcx.sdat\":" + pair_of("locked script two", "new script " + v) + "},\"sfx\":{\"fx.ffxbnd.dcx\":" +
                                 pair_of("effects", "new effects") + "}}}";
        e.push_back(file("mods/" + v + "/data.json", json, true));
        e.push_back(file("mods/" + v + "/" + script_dir + "---m02.luabnd.dcx.sdat.patch", script_patch.empty() ? whole_patch("locked script two", "new script " + v) : script_patch, true));
        e.push_back(file("mods/" + v + "/sfx---fx.ffxbnd.dcx.patch", whole_patch("effects", "new effects"), true));
    }
    return e;
}

std::vector<th::ZEntry> copy_package(const std::string& list) {
    return {file("filelist-x.txt", list), file("install-x.bat", "@echo off"), file("param/gameparam/gameparam.parambnd.mod", "mod params")};
}
const std::string kList = ".\\parts\r\nam_f_1.partsbnd am_a_1.partsbnd\r\n..\\param\\gameparam\r\ngameparam.parambnd.mod gameparam.parambnd\r\n";

fs::path zip_in(Env& env, const std::string& name, const std::vector<th::ZEntry>& e) {
    const fs::path zip = env.root / ("downloads/" + name + ".zip");
    th::write_zip(zip, e);
    return zip;
}

InstallRequest rq_of(const fs::path& zip) {
    InstallRequest rq;
    rq.archive = zip;
    return rq;
}

// nothing installed and nothing half built left in the manager's staging area
void check_nothing(Env& env) {
    CHECK(subfolder_names(env.mods()).empty());
    CHECK(subfolder_names(env.manager() / "staging").empty());
}

bool has_note(const fs::path& mod, const char* text) { return th::read_file(mod / "BUILT-LOCALLY.txt").find(text) != std::string::npos; }

ErrorCode fails_with(const std::vector<th::ZEntry>& package) {
    Env env;
    Game game;
    auto m = Manager::open(with_game(env, game));
    const auto before = th::snapshot(game.d.path());
    auto r = m.value()->install_archive(rq_of(zip_in(env, "Bad", package)));
    CHECK(!r.ok());
    check_nothing(env);
    CHECK(before == th::snapshot(game.d.path()));
    return r.ok() ? ErrorCode::Ok : r.error().code;
}

}  // namespace

TEST(conversion_install_builds_a_patch_mod_from_the_players_game) {
    Env env;
    Game game;
    auto m = std::move(Manager::open(with_game(env, game)).value());
    const auto before = th::snapshot(game.d.path());
    auto r = m->install_archive(rq_of(zip_in(env, "Patcher", patch_package({"only"}))));
    CHECK_OK(r);
    if (!r.ok()) return;
    CHECK(r->status == InstallOutcome::Status::Installed);
    CHECK_EQ(th::read_file(env.mods() / "Patcher/script/m02.luabnd.dcx.sdat"), std::string("new script only"));
    CHECK_EQ(th::read_file(env.mods() / "Patcher/sfx/fx.ffxbnd.dcx"), std::string("new effects"));
    CHECK(!fs::exists(env.mods() / "Patcher/DeSPatcher.exe"));
    CHECK(before == th::snapshot(game.d.path()));
    const ModMeta meta = m->state()->mods.at("Patcher");
    CHECK(meta.adapted);
    CHECK_EQ(meta.adapted_for, std::string(kAdaptedFor));
    CHECK(!meta.archive_sha256.empty());
    CHECK(subfolder_names(env.manager() / "staging").empty());
    // undo: the point made before the install takes the mod away again
    CHECK_OK(m->apply_restore_point(r->restore_id));
    CHECK(subfolder_names(env.mods()).empty());
}

TEST(conversion_install_asks_which_version_and_switching_rebuilds_it) {
    Env env;
    Game game;
    auto m = std::move(Manager::open(with_game(env, game)).value());
    const fs::path zip = zip_in(env, "Two", patch_package({"alpha", "beta"}));
    auto ask = m->install_archive(rq_of(zip));
    CHECK_OK(ask);
    CHECK(ask->status == InstallOutcome::Status::NeedsVariant);
    CHECK_EQ(ask->analysis.variants.size(), size_t(2));
    CHECK_EQ(ask->analysis.variants[1].label, std::string("beta"));
    check_nothing(env);
    InstallRequest rq = rq_of(zip);
    rq.variant_name = "BETA";   // by name, as a collection or an update asks for it
    CHECK_OK(m->install_archive(rq));
    CHECK_EQ(th::read_file(env.mods() / "Two/script/m02.luabnd.dcx.sdat"), std::string("new script beta"));
    CHECK_EQ(m->state()->mods.at("Two").source.options, std::string("convert=beta"));
    CHECK_OK(m->switch_variant("Two", 0));
    CHECK_EQ(th::read_file(env.mods() / "Two/script/m02.luabnd.dcx.sdat"), std::string("new script alpha"));
    CHECK_EQ(m->state()->mods.at("Two").source.options, std::string("convert=alpha"));
    CHECK(m->state()->mods.at("Two").adapted);
    CHECK_OK(m->reinstall("Two"));   // from the kept download: built again, not unpacked as it is
    CHECK_EQ(th::read_file(env.mods() / "Two/script/m02.luabnd.dcx.sdat"), std::string("new script alpha"));
    CHECK(!fs::exists(env.mods() / "Two/mods"));
}

TEST(conversion_refuses_another_game_version_a_damaged_patch_and_a_path_outside) {
    {   // the player's file is not the one the patch was made for
        Env env;
        Game game;
        th::write_file(game.usr() / "script/m02.luabnd.dcx.sdat", "another region");
        auto m = std::move(Manager::open(with_game(env, game)).value());
        CHECK_ERR(m->install_archive(rq_of(zip_in(env, "P", patch_package({"only"})))), ErrorCode::ConvertMismatch);
        check_nothing(env);
    }
    CHECK_EQ(int(fails_with(patch_package({"only"}, "script", "this is not a patch"))), int(ErrorCode::ConvertDamaged));
    CHECK_EQ(int(fails_with(patch_package({"only"}, "script", whole_patch("locked script two", "tampered")))), int(ErrorCode::ConvertDamaged));
    // a data.json that names a folder outside the game's
    auto escape = patch_package({"only"});
    escape[1] = file("mods/only/data.json", "{\"files\":{\"..\":{\"evil.lua\":" + pair_of("a", "b") + "}}}");
    CHECK_EQ(int(fails_with(escape)), int(ErrorCode::ConvertDamaged));
}

TEST(conversion_cancel_midway_leaves_nothing) {
    Env env;
    Game game;
    auto m = std::move(Manager::open(with_game(env, game)).value());
    std::atomic<bool> stop{false};
    OpContext ctx;
    ctx.cancel = &stop;
    ctx.on_progress = [&](const Progress& p) {
        if (p.step == "convert") stop = true;
    };
    CHECK_ERR(m->install_archive(rq_of(zip_in(env, "P", patch_package({"only"}))), ctx), ErrorCode::Cancelled);
    check_nothing(env);
    stop = false;
    CHECK_ERR(m->install_archive(rq_of(zip_in(env, "C", copy_package(kList))), ctx), ErrorCode::Cancelled);
    check_nothing(env);
}

TEST(conversion_copy_list_is_done_by_the_manager) {
    Env env;
    Game game;
    auto m = std::move(Manager::open(with_game(env, game)).value());
    const fs::path zip = zip_in(env, "Unisex", copy_package(kList));
    auto a = m->analyze(zip);
    CHECK_OK(a);
    CHECK_EQ(a->conversion.kind, std::string("copy_list"));
    CHECK(a->compat.find(CompatKind::CopyList) != nullptr);
    CHECK(a->compat.find(CompatKind::ExternalProgram) == nullptr);
    CHECK(!a->needs_choice);
    auto r = m->install_archive(rq_of(zip));
    CHECK_OK(r);
    CHECK_EQ(th::read_file(env.mods() / "Unisex/parts/am_a_1.partsbnd"), std::string("female arms"));
    CHECK_EQ(th::read_file(env.mods() / "Unisex/param/gameparam/gameparam.parambnd"), std::string("mod params"));
    CHECK(!fs::exists(env.mods() / "Unisex/install-x.bat"));
    CHECK(m->state()->mods.at("Unisex").adapted);
}

TEST(conversion_copy_list_with_a_missing_source_installs_nothing) {
    Env env;
    Game game;
    fs::remove(game.usr() / "parts/am_f_1.partsbnd");
    auto m = std::move(Manager::open(with_game(env, game)).value());
    CHECK_ERR(m->install_archive(rq_of(zip_in(env, "U", copy_package(kList)))), ErrorCode::ConvertMismatch);
    check_nothing(env);
}

TEST(conversion_copy_list_is_read_as_data_with_strict_limits) {
    CHECK_OK(parse_copy_list(kList));
    for (const char* bad : {"..\\..\r\nx.mod x",
                            ".\\parts\r\n..\\..\\..\\x\r\na.partsbnd b.partsbnd",
                            "C:\\Windows\r\na.partsbnd b.partsbnd",
                            "\\parts\r\na.partsbnd b.partsbnd",
                            ".\\parts\r\n..\\..\\a.partsbnd b.partsbnd",
                            ".\\parts\r\nC:/a.partsbnd b.partsbnd",
                            ".\\parts\r\na.partsbnd ../b.partsbnd",
                            ".\\parts\r\na.partsbnd b.exe",
                            ".\\parts\r\nsecret.txt b.partsbnd",
                            ".\\script\r\na.partsbnd b.partsbnd",
                            "a.partsbnd b.partsbnd",
                            ".\\parts\r\na.partsbnd b.partsbnd\r\nc.partsbnd B.partsbnd",
                            ".\\parts\r\ndel a.partsbnd b.partsbnd"})
        CHECK(!parse_copy_list(bad).ok());
    CHECK(!parse_copy_list(std::string(kCopyListMaxBytes + 1, 'a')).ok());
    std::string many = ".\\parts\r\n";
    for (size_t i = 0; i <= kCopyListMaxSteps; ++i) many += "a.partsbnd b" + std::to_string(i) + ".partsbnd\r\n";
    CHECK(!parse_copy_list(many).ok());
    // such a package is a script package like any other: blocked, nothing built
    CHECK_EQ(int(fails_with(copy_package(".\\parts\r\n..\\..\\x\r\ngameparam.parambnd.mod gameparam.parambnd\r\n"))), int(ErrorCode::ModIncompatible));
}

// ------------------------------------------------------------------------------------- Better Archstones + Storm Ruler Anywhere

namespace {

std::string be32s(uint32_t v) { return {char(v >> 24), char(v >> 16), char(v >> 8), char(v)}; }

// a script archive laid out like the game's: 24-byte entries, names, then the files on 16-byte lines
std::string bnd(const std::vector<std::pair<std::string, std::string>>& files) {
    std::string names;
    std::vector<uint32_t> name_at;
    const size_t names_from = 32 + files.size() * 24;
    for (const auto& f : files) {
        name_at.push_back(uint32_t(names_from + names.size()));
        names += f.first + '\0';
    }
    std::string table, data;
    const size_t data_from = (names_from + names.size() + 15) / 16 * 16;
    for (size_t i = 0; i < files.size(); ++i) {
        data.resize((data.size() + 15) / 16 * 16, '\0');
        const uint32_t n = uint32_t(files[i].second.size());
        table += std::string("\x02\0\0\0", 4) + be32s(n) + be32s(uint32_t(data_from + data.size())) + be32s(uint32_t(i)) + be32s(name_at[i]) + be32s(n);
        data += files[i].second;
    }
    std::string out = std::string("BND307D7R6\0\0", 12) + std::string("\x2e\x01\x01\0", 4) + be32s(uint32_t(files.size())) + be32s(uint32_t(data_from)) + std::string(8, '\0') + table + names;
    out.resize(data_from, '\0');
    return out + data;
}

const std::string kShared = "function Start()\r\n  OnEvent()\r\nend\r\n";
const std::string kSharedRuler = "function Start()\r\n  AcquireRuler()\r\n  OnEvent()\r\nend\r\nfunction AcquireRuler()\r\nend\r\n";
const std::string kSharedCheat = kShared + "function Warp()\r\nend\r\n";
const std::string kSharedCheatRuler = "function Start()\r\n  AcquireRuler()\r\n  OnEvent()\r\nend\r\nfunction Warp()\r\nend\r\nfunction AcquireRuler()\r\nend\r\n";
std::string map_script(const std::string& warp, bool unlock = false) { return std::string("function Init()\r\n  Stone()\r\n") + warp + (unlock ? "  proxy:SetEventFlag( 8030 , true );\r\n" : "") + "end\r\n"; }

std::string archive(const std::string& shared, const std::string& map) { return dcx_encode_edge(bnd({{"x\\global_event.lua", shared}, {"x\\map.lua", map}})); }

struct Pair {
    Env env;
    th::TempDir game;
    std::shared_ptr<PairRecipe> recipe = std::make_shared<PairRecipe>();
    std::unique_ptr<Manager> m;
    fs::path ba_zip, ruler_zip;
    std::string m01 = archive(kShared, map_script("")), m02 = archive(kShared, map_script(""));
    std::string nocheat = archive(kShared, map_script("  Gated()\r\n")), cheat = archive(kSharedCheat, map_script("  Free()\r\n")), other = archive(kShared, map_script("  Other()\r\n"));
    std::string ruler01 = archive(kSharedCheatRuler, map_script("  Rule()\r\n", true)), ruler02 = archive(kSharedCheatRuler, "function Init()\r\n  Rule()\r\n  Stone()\r\n  Free()\r\nend\r\n");

    static constexpr const char* k1 = "script/m01.luabnd.dcx.sdat";
    static constexpr const char* k2 = "script/m02.luabnd.dcx.sdat";

    static std::vector<th::ZEntry> version(const std::string& v, const std::string& before, const std::string& after) {
        const std::string json = "{\"files\":{\"script\":{\"m02.luabnd.dcx.sdat\":" + pair_of(before, after) + "}}}";
        return {file("mods/" + v + "/data.json", json, true), file("mods/" + v + "/script---m02.luabnd.dcx.sdat.patch", whole_patch(before, after), true)};
    }

    Pair() {
        const fs::path usr = game.path() / "PS3_GAME/USRDIR";
        put(usr, "font/a.ccm", "f");
        put(usr, "msg/na_english/item.msgbnd.dcx", "items");
        for (const auto& [name, bytes] : {std::pair<const char*, const std::string*>{"m01", &m01}, {"m02", &m02}}) {
            put(usr, std::string("script/") + name + ".luabnd.dcx", *bytes);
            put(usr, std::string("script/") + name + ".luabnd.dcx.sdat", *bytes);
        }
        std::vector<th::ZEntry> e{file("DeSPatcher.exe", "MZ")};
        for (const auto& [v, bytes] : {std::pair<const char*, const std::string*>{"warpmod_b_cheat", &cheat}, {"warpmod_b_nocheat", &nocheat}, {"warpmod_b+_cheat", &other}})
            for (auto& z : version(v, m02, *bytes)) e.push_back(z);
        ba_zip = zip_in(env, "Better Archstones", e);
        ruler_zip = zip_in(env, "Storm Ruler Anywhere", {file("script/m01.luabnd.dcx.sdat", ruler01, true), file("script/m02.luabnd.dcx.sdat", ruler02, true)});
        recipe->archstones = {{"warpmod_b_cheat", {{k2, sha256_hex(cheat)}}}, {"warpmod_b_nocheat", {{k2, sha256_hex(nocheat)}}}, {"warpmod_b+_cheat", {{k2, sha256_hex(other)}}}};
        recipe->ruler = {{k1, sha256_hex(ruler01)}, {k2, sha256_hex(ruler02)}};
        recipe->base_version = {{"warpmod_b_nocheat", "warpmod_b_cheat"}};
        recipe->authors_own = {"warpmod_b_cheat"};
        recipe->mergeable = {"warpmod_b_nocheat"};
        recipe->unlock_files = {k1};
        recipe->unlock_lines = {"proxy:SetEventFlag( 8030 , true );"};
        ManagerOptions o = env.options();
        o.locate.game_dir = path_to_utf8(game.path());
        o.pair_recipe = recipe;
        m = std::move(Manager::open(o).value());
    }
    void install(const fs::path& zip, const std::string& version_name = "") {
        InstallRequest rq = rq_of(zip);
        rq.variant_name = version_name;
        rq.enable = true;
        auto r = m->install_archive(rq);
        CHECK_OK(r);
    }
    MergeOutcome apply() {
        auto r = m->merge_apply();
        CHECK_OK(r);
        return r.ok() ? r.value() : MergeOutcome{};
    }
    fs::path combined() const { return env.mods() / path_from_utf8(kMergedModName); }
    std::string script(const std::string& rel, size_t entry) const {
        auto plain = dcx_decode(th::read_file(combined() / path_from_utf8(rel)));
        if (!plain.ok()) return "";
        auto files = bnd3_read(plain.value());
        return files.ok() && entry < files->size() ? files->at(entry).data : "";
    }
};

bool has_text(const std::string& s, const char* t) { return s.find(t) != std::string::npos; }

}  // namespace

TEST(pair_line_merge_adds_only_what_the_other_side_adds) {
    const std::string base = "a\nb\nc\n";
    auto r = merge_added_lines(base, "a\nmine\nb\nc\n", "a\nb\nnew\nc\nBASE\n", {});
    CHECK_OK(r);
    CHECK_EQ(r.value(), std::string("a\nmine\nb\nnew\nc\nBASE\n"));
    // a changed line is not an addition
    CHECK_EQ(merge_added_lines(base, "a\nb\nc\n", "a\nB!\nc\n", {}).value(), std::string("a\nb\nc\n"));
    CHECK_EQ(merge_added_lines(base, base, "a\n drop me \nb\nc\n", {"drop me"}).value(), base);
    // the place is gone from my version: no guess
    CHECK(!merge_added_lines(base, "a\nx\nc\n", "a\nb\nnew\nc\n", {}).ok());
    const std::string arch = bnd({{"a", "one"}, {"b", "two two two two two"}});
    CHECK_EQ(bnd3_replace(arch, bnd3_read(arch).value()).value(), arch);
    CHECK(!bnd3_read("BND3 short").ok());
}

TEST(pair_no_cheat_gets_the_ruler_lines_and_none_of_the_unlocks) {
    Pair p;
    p.install(p.ba_zip, "warpmod_b_nocheat");
    CHECK(p.apply().action == MergeOutcome::Action::Nothing);   // alone: nothing to do
    p.install(p.ruler_zip);
    const MergeOutcome o = p.apply();
    CHECK(o.action == MergeOutcome::Action::Built);
    CHECK_EQ(o.files.size(), size_t(2));
    const std::string shared = p.script(Pair::k2, 0), map2 = p.script(Pair::k2, 1), map1 = p.script(Pair::k1, 1);
    CHECK(has_text(shared, "AcquireRuler") && !has_text(shared, "Warp"));
    CHECK(has_text(map2, "Gated()") && has_text(map2, "Rule()") && !has_text(map2, "Free()"));
    CHECK(has_text(map1, "Rule()") && !has_text(map1, "8030"));
    CHECK(!has_text(p.script(Pair::k1, 0), "Warp"));
    // no conflict is left to show for these files, and the note is there
    const ConflictIndex after = p.m->conflicts(true).value();
    for (const FileConflict& c : after.files) CHECK(c.merged);
    bool note = false;
    const CheckReport report = p.m->check().value();
    for (const auto& c : report.issues) {
        CHECK(c.code.rfind("conflict.hidden", 0) != 0);
        note = note || (c.code == "pair.combined" && c.message_pt == kPairNotePt);
    }
    CHECK(note);
    CHECK(p.apply().action == MergeOutcome::Action::Nothing);   // up to date
}

TEST(pair_the_cheat_version_gets_the_ruler_authors_own_files) {
    Pair p;
    p.install(p.ruler_zip);   // the other order of installing
    p.install(p.ba_zip, "warpmod_b_cheat");
    CHECK(p.apply().action == MergeOutcome::Action::Built);
    CHECK_EQ(th::read_file(p.combined() / Pair::k2), p.ruler02);
    CHECK(!fs::exists(p.combined() / Pair::k1));   // only the ruler has that one: nothing to combine
}

TEST(pair_follows_on_off_update_remove_order_version_and_undo) {
    Pair p;
    p.install(p.ba_zip, "warpmod_b_nocheat");
    p.install(p.ruler_zip);
    p.apply();
    const std::string nocheat2 = th::read_file(p.combined() / Pair::k2);

    CHECK_OK(p.m->set_enabled("Storm Ruler Anywhere", false));
    CHECK(p.apply().action == MergeOutcome::Action::Removed);
    CHECK(!fs::exists(p.combined()));
    CHECK_OK(p.m->set_enabled("Storm Ruler Anywhere", true));
    CHECK(p.apply().action == MergeOutcome::Action::Built);

    CHECK_OK(p.m->set_enabled("Better Archstones", false));
    CHECK(p.apply().action == MergeOutcome::Action::Removed);
    CHECK_OK(p.m->set_enabled("Better Archstones", true));
    p.apply();

    // another version: rebuilt; one that cannot be combined: removed, and the conflict shows as usual
    CHECK_OK(p.m->switch_variant("Better Archstones", 2));   // warpmod_b+_cheat comes last
    CHECK_EQ(p.m->state()->mods.at("Better Archstones").source.options, std::string("convert=warpmod_b+_cheat"));
    CHECK(p.apply().action == MergeOutcome::Action::Removed);
    bool shown = false;
    const ConflictIndex plain = p.m->conflicts(true).value();
    for (const FileConflict& c : plain.files) shown = shown || !c.merged;
    CHECK(shown);
    CHECK_OK(p.m->switch_variant("Better Archstones", 1));
    CHECK(p.apply().action == MergeOutcome::Action::Built);
    CHECK_EQ(th::read_file(p.combined() / Pair::k2), p.ruler02);
    CHECK_OK(p.m->switch_variant("Better Archstones", 0));
    CHECK(p.apply().action == MergeOutcome::Action::Built);
    CHECK_EQ(th::read_file(p.combined() / Pair::k2), nocheat2);

    // order between the two does not matter; an update that changes a file is no longer a known release
    CHECK_OK(p.m->move("Better Archstones", MoveSpec{MoveSpec::Kind::Top}));
    p.apply();
    CHECK(fs::exists(p.combined()));
    CHECK_EQ(p.m->list().value().front().info.name, std::string(kMergedModName));
    th::write_file(p.env.mods() / "Storm Ruler Anywhere" / Pair::k2, "a newer release");
    CHECK(p.apply().action == MergeOutcome::Action::Removed);
    CHECK_OK(p.m->reinstall("Storm Ruler Anywhere"));
    CHECK(p.apply().action == MergeOutcome::Action::Built);

    auto point = p.m->create_restore_point("both on");
    CHECK_OK(point);
    CHECK_OK(p.m->uninstall("Storm Ruler Anywhere"));
    CHECK(p.apply().action == MergeOutcome::Action::Removed);
    CHECK_OK(p.m->apply_restore_point(point->id));
    p.apply();
    CHECK(fs::exists(p.combined() / Pair::k2));
}

TEST(pair_a_third_mod_above_keeps_its_file_and_a_lost_download_falls_back) {
    Pair p;
    p.install(p.ba_zip, "warpmod_b_nocheat");
    p.install(p.ruler_zip);
    p.install(zip_in(p.env, "Third", {file("script/m02.luabnd.dcx.sdat", "third mod script", true)}));
    CHECK_OK(p.m->move("Third", MoveSpec{MoveSpec::Kind::Top}));
    MergeOutcome o = p.apply();
    CHECK_EQ(o.files.size(), size_t(1));
    CHECK(!fs::exists(p.combined() / Pair::k2));
    bool third = false;
    const CheckReport report = p.m->check().value();
    for (const auto& c : report.issues) third = third || (c.code.rfind("conflict.hidden", 0) == 0 && has_text(c.message, "Third"));
    CHECK(third);
    CHECK_OK(p.m->uninstall("Third"));
    p.apply();
    CHECK(fs::exists(p.combined() / Pair::k2));
    // without the kept download the other version cannot be rebuilt: plain conflict, no half made patch
    fs::rename(p.env.manager() / "cache" / "archives", p.env.manager() / "cache" / "gone");
    CHECK(p.apply().action == MergeOutcome::Action::Nothing);   // already made: it stays
    CHECK(fs::exists(p.combined() / Pair::k2));
    fs::rename(p.env.manager() / "cache" / "gone", p.env.manager() / "cache" / "archives");
    CHECK_OK(p.m->set_enabled("Storm Ruler Anywhere", false));
    p.apply();
    fs::remove_all(p.env.manager() / "cache" / "archives");
    CHECK_OK(p.m->set_enabled("Storm Ruler Anywhere", true));
    CHECK(p.apply().action == MergeOutcome::Action::Nothing);
    CHECK_EQ(int(p.m->merge_plan().value().pair.why == "no_copy"), 1);
}

// ------------------------------------------------------------------------------------------- what the window shows of it

namespace {

struct Window {
    Pair& p;
    ui::CoreBackend be;
    static ui::CoreBackendOptions options(Pair& p) {
        ui::CoreBackendOptions o;
        o.locate = p.env.options().locate;
        o.locate.game_dir = path_to_utf8(p.game.path());
        o.pair_recipe = p.recipe;
        o.builtin_catalog = false;
        return o;
    }
    explicit Window(Pair& pair) : p(pair), be(options(pair)) {}
    ui::LibraryView library() {
        ui::LibraryView v;
        ui::ErrorInfo err;
        CHECK(be.load_library(v, err));
        return v;
    }
    std::string html(const ui::LibraryView& v, const char* lang) const {
        ui::Localizer l;
        l.set_fallback("en");
        CHECK(l.load_dir(fs::path(DESMM_SOURCE_DIR) / "assets" / "lang") >= 2);
        l.set_language(lang);
        ui::AppState s;
        s.screen = ui::Screen::Library;
        s.lib = v;
        s.sel = v.mods.empty() ? std::string() : v.mods.front().name;
        s.stab = "det";
        return ui::view_screen(s, l);
    }
};

std::string shown_text(const std::string& html) {
    std::string out;
    bool tag = false;
    for (char c : html) {
        if (c == '<') tag = true;
        else if (c == '>') tag = false;
        else if (!tag) out += c;
    }
    return out;
}

const ui::ModRow* row_named(const ui::LibraryView& v, const std::string& name) {
    for (const auto& m : v.mods)
        if (m.name == name) return &m;
    return nullptr;
}

}  // namespace

TEST(pair_the_window_shows_only_the_note_and_counts_only_the_players_mods) {
    const ScopedProcessProbe no_game([](const std::string&) { return false; });   // whatever runs on this PC
    Pair p;
    p.install(p.ba_zip, "warpmod_b_nocheat");
    p.install(p.ruler_zip);
    p.apply();
    Window w(p);
    ui::LibraryView v = w.library();
    CHECK_EQ(v.mods.size(), size_t(2));
    CHECK(row_named(v, kMergedModName) == nullptr);
    for (const auto& m : v.mods) {
        bool note = false;
        for (const auto& h : m.hints) note = note || h.code == "pair.combined";
        CHECK(note);
    }
    for (const char* lang : {"pt-BR", "en"}) {
        const std::string h = w.html(v, lang);
        CHECK(!has_text(h, kMergedModName));
        CHECK(has_text(h, std::string(lang) == "en" ? "<b>2 of 2</b><span>on" : "<b>2 de 2</b><span>ligados"));
    }
    const CheckReport checked = p.m->check().value();
    for (const auto& c : checked.issues)
        if (c.code == "online.offline") CHECK(!has_text(c.subject, kMergedModName));
    // moving by position in the shorter list lands where the player dropped it, and the patch stays above
    const std::string second = v.mods[1].name;
    CHECK(w.be.move(second, 4, 0).ok);
    v = w.library();
    CHECK_EQ(v.mods.front().name, second);
    const auto order = p.m->list().value();
    CHECK_EQ(order.front().info.name, std::string(kMergedModName));
    CHECK(w.be.settle_order(nullptr).ok);
    // a folder changed outside the window: the unseen patch is redone when the list is read
    th::write_file(p.env.mods() / "Storm Ruler Anywhere" / Pair::k2, "edited by hand");
    v = w.library();
    CHECK(!fs::exists(p.combined()));
}

TEST(pair_combined_textures_keep_their_row) {
    Pair p;
    p.install(p.ba_zip, "warpmod_b_nocheat");
    p.install(p.ruler_zip);
    p.apply();
    th::write_file(p.combined() / "menu/menu.tpf.dcx", "textures of two mods");
    Window w(p);
    const ui::LibraryView v = w.library();
    const ui::ModRow* r = row_named(v, kMergedModName);
    CHECK(r != nullptr && r->made_by_manager);
    if (r) CHECK(r->hints.empty() || r->hints.front().code != "pair.combined");
    for (const char* lang : {"pt-BR", "en"}) {
        const std::string h = w.html(v, lang);
        CHECK(has_text(h, std::string(lang) == "en" ? "Combined mods" : "Mods combinados"));
        CHECK(!has_text(shown_text(h), kMergedModName));   // the folder name is only in the elements' ids
        CHECK(has_text(h, std::string(lang) == "en" ? "<b>2 of 2</b><span>on" : "<b>2 de 2</b><span>ligados"));
    }
}

// ------------------------------------------------------------------------------- a release with out-of-date checksums (BA 0.3)

namespace {

// layout 1: data.json lists checksums of nothing; each version also ships its results ready made
std::vector<th::ZEntry> ready_package(const std::vector<std::pair<std::string, std::string>>& versions) {   // version, ready copy
    std::vector<th::ZEntry> e;
    for (const auto& [v, ready] : versions) {
        e.push_back(file("mods/" + v + "/data.json", "{\"hashes\":{\"2\":\"" + sha256_hex("an older build") + "\"}}", true));
        e.push_back(file("mods/" + v + "/m02.patch", whole_patch("locked script two", "new script " + v), true));
        e.push_back(file("mods/" + v + "/script/m02.luabnd.dcx.sdat", ready, true));
    }
    return e;
}

}  // namespace

TEST(conversion_accepts_the_authors_own_copy_when_the_listed_checksum_is_out_of_date) {
    Env env;
    Game game;
    auto m = std::move(Manager::open(with_game(env, game)).value());
    const fs::path zip = zip_in(env, "Fixes", ready_package({{"warpmod_cheat", "new script warpmod_cheat"}, {"warpmod_nocheat", "new script warpmod_nocheat"}}));
    auto a = m->analyze(zip);
    CHECK_OK(a);
    CHECK_EQ(a->conversion.variants.size(), size_t(2));
    CHECK_EQ(a->conversion.variants[0].name, std::string("warpmod_nocheat"));   // normal progress is what comes selected
    InstallRequest rq = rq_of(zip);
    rq.variant_name = "warpmod_cheat";
    CHECK_OK(m->install_archive(rq));
    CHECK_EQ(th::read_file(env.mods() / "Fixes/script/m02.luabnd.dcx.sdat"), std::string("new script warpmod_cheat"));
    CHECK(has_note(env.mods() / "Fixes", "matches the copy the author ships"));
}

TEST(conversion_refuses_when_neither_the_checksum_nor_the_authors_copy_matches) {
    CHECK_EQ(int(fails_with(ready_package({{"only", "something else"}}))), int(ErrorCode::ConvertMismatch));
}

TEST(conversion_versions_are_offered_without_unlocks_and_extras_first) {
    Env env;
    Game game;
    auto m = std::move(Manager::open(with_game(env, game)).value());
    auto a = m->analyze(zip_in(env, "Order", patch_package({"warpmod_b+_cheat", "warpmod_b_cheat", "warpmod_a", "warpmod_b+_nocheat", "warpmod_b_nocheat"})));
    CHECK_OK(a);
    std::vector<std::string> names;
    for (const auto& v : a->conversion.variants) names.push_back(v.name);
    CHECK(names == std::vector<std::string>({"warpmod_b_nocheat", "warpmod_a", "warpmod_b_cheat", "warpmod_b+_nocheat", "warpmod_b+_cheat"}));
}

TEST(pair_a_cheat_version_that_is_combined_keeps_what_it_already_unlocks) {
    Pair p;
    p.recipe->authors_own.clear();
    p.recipe->mergeable = {"warpmod_b_cheat"};
    p.recipe->base_version = {{"warpmod_b_cheat", "warpmod_b_cheat"}};
    p.recipe->keeps_unlocks = {"warpmod_b_cheat"};
    p.install(p.ba_zip, "warpmod_b_cheat");
    p.install(p.ruler_zip);
    CHECK(p.apply().action == MergeOutcome::Action::Built);
    CHECK(has_text(p.script(Pair::k2, 0), "AcquireRuler") && has_text(p.script(Pair::k2, 0), "Warp"));
    CHECK(has_text(p.script(Pair::k2, 1), "Free()") && has_text(p.script(Pair::k2, 1), "Rule()"));
    CHECK(!fs::exists(p.combined() / Pair::k1));   // nothing to combine there: the ruler mod's own file stays
}

// ------------------------------------------------------------------------------- menu texture templates (keyboard and mouse icons)

namespace {

constexpr size_t kMenu00 = 512 * 512;
std::string picture(char art) { return std::string(kMenu00, '\0') .replace(0, 16 * 128, std::string(16 * 128, art)); }   // art above, black strip below
std::string with_reticle(std::string p, char mark) {
    p.replace(110 * 128 * 16 + 10 * 16, 8, std::string(8, mark));   // the alpha half of one block inside the corner
    return p;
}
std::string corner_block(const std::string& p) { return p.substr(110 * 128 * 16 + 10 * 16, 8); }

TpfFile pack_of(const std::vector<std::pair<std::string, std::string>>& textures) {
    TpfFile f;
    f.header = std::string("TPF\0", 4) + std::string(12, '\0');
    for (const auto& [n, d] : textures) f.textures.push_back({n, std::string(32, '\0'), d});
    return f;
}
std::string dds(const std::string& data) { return "DDS " + std::string(124, '\0') + data; }

const std::string kRoot = "Icons/PROGRAM/RESOURCES/TEMPLATES/MENU BACKUP/";

std::vector<th::ZEntry> icons_package(const std::string& reticle_menu00) {
    std::vector<th::ZEntry> e = {file("Icons/Setup.bat", "rem never run", true), file("Icons/PROGRAM/x/magick.exe", "MZ", true)};
    for (const std::string sub : {"menu-tpf", "menu-tpf-dcx"}) {
        e.push_back(file(kRoot + "GREY FIX/" + sub + "/Title.dds", dds("black title"), true));
        e.push_back(file(kRoot + "GREY FIX/" + sub + "/Logo_03.dds", dds("another size!!"), true));
        e.push_back(file(kRoot + "GREY FIX/" + sub + "/Menu00.dds", dds("the game's"), true));
        e.push_back(file(kRoot + "GREY FIX + RETICLE/" + sub + "/Menu00.dds", dds(reticle_menu00), true));
    }
    return e;
}

}  // namespace

TEST(menu_templates_give_the_three_choices_and_only_the_reticle_when_asked) {
    Env env;
    Game game;
    const std::string disc00 = picture('a');
    const std::string plain = tpf_write(pack_of({{"Title", "white title"}, {"Logo_03", "the game logo"}, {"Menu00", disc00}}));
    th::write_file(game.usr() / "menu/menu.tpf", plain);
    th::write_file(game.usr() / "menu/menu.tpf.dcx", dcx_encode_edge(plain));
    auto m = std::move(Manager::open(with_game(env, game)).value());
    const fs::path zip = zip_in(env, "Icons", icons_package(with_reticle(picture('K'), 'R')));   // 'K': the author's key icons

    auto a = m->analyze(zip);
    CHECK_OK(a);
    CHECK_EQ(a->conversion.kind, std::string("menu_textures"));
    CHECK_EQ(a->variants.size(), size_t(3));
    CHECK_EQ(a->variants[0].label, std::string("reticle"));
    CHECK(a->variants[0].kind == Kind::Look);

    InstallRequest rq = rq_of(zip);
    rq.variant_name = "reticle";
    CHECK_OK(m->install_archive(rq));
    auto built = tpf_read_file(th::read_file(env.mods() / "Icons/menu/menu.tpf.dcx"));
    CHECK_OK(built);
    CHECK_EQ(built->find("Title")->data, std::string("white title"));
    CHECK_EQ(corner_block(built->find("Menu00")->data), std::string(8, 'R'));
    CHECK(built->find("Menu00")->data.compare(0, 16 * 128, disc00, 0, 16 * 128) == 0);   // not the keys drawn above

    rq.variant_name = "greyfix";
    rq.replace = true;
    CHECK_OK(m->install_archive(rq));
    built = tpf_read_file(th::read_file(env.mods() / "Icons/menu/menu.tpf"));
    CHECK_OK(built);
    CHECK_EQ(built->find("Title")->data, std::string("black title"));
    CHECK_EQ(built->find("Logo_03")->data, std::string("the game logo"));
    CHECK_EQ(built->find("Menu00")->data, disc00);
    CHECK(has_note(env.mods() / "Icons", "kept_from_the_game: Logo_03"));
    CHECK_EQ(th::read_file(game.usr() / "menu/menu.tpf"), plain);
}

TEST(menu_templates_refuse_a_menu00_that_is_not_the_games_picture) {
    Env env;
    Game game;
    const std::string plain = tpf_write(pack_of({{"Menu00", std::string(kMenu00, '\xff')}}));   // art where the strip should be black
    th::write_file(game.usr() / "menu/menu.tpf.dcx", dcx_encode_edge(plain));
    auto m = std::move(Manager::open(with_game(env, game)).value());
    InstallRequest rq = rq_of(zip_in(env, "Icons", icons_package(picture('K'))));
    rq.variant_name = "reticle";
    auto r = m->install_archive(rq);
    CHECK(!r.ok() && r.error().code == ErrorCode::ConvertMismatch);
    CHECK(!fs::exists(env.mods() / "Icons"));
}

TEST(menu00_with_only_a_new_reticle_keeps_the_lower_mods_art) {
    const std::string disc = picture('a'), hud = with_reticle(picture('h'), 'H'), mine = with_reticle(disc, 'R');
    const TpfFile base = pack_of({{"Menu00", disc}}), a = pack_of({{"Menu00", hud}}), b = pack_of({{"Menu00", mine}});
    const TpfMerge top = tpf_merge(base, {{"hud", &a}, {"reticle", &b}});
    CHECK_EQ(corner_block(top.merged.textures[0].data), std::string(8, 'R'));
    CHECK_EQ(top.merged.textures[0].data[0], 'h');
    CHECK_EQ(top.given[0].size(), size_t(1));
    const TpfMerge under = tpf_merge(base, {{"reticle", &b}, {"hud", &a}});   // the higher mod's own reticle is the one seen
    CHECK_EQ(under.merged.textures[0].data, hud);
}

TEST(a_downloaded_file_installs_under_the_mods_name_and_an_old_folder_keeps_its_own) {
    Env env;
    auto m = std::move(Manager::open(env.options()).value());
    const fs::path zip = zip_in(env, "Royal HUD-57-1-5-2-1745425010", {file("menu/menu.tpf.dcx", "pack", true)});
    auto a = m->analyze(zip);
    CHECK_OK(a);
    CHECK_EQ(a->suggested_name, std::string("Royal HUD"));
    fs::create_directories(env.mods() / "Royal HUD-57-1-5-2-1745425010");
    a = m->analyze(zip);
    CHECK_OK(a);
    CHECK_EQ(a->suggested_name, std::string("Royal HUD-57-1-5-2-1745425010"));
}

// ------------------------------------------------------------------------------- difference packages

namespace {

std::string varied(size_t n, unsigned seed) {   // data with no long repeats
    std::string s(n, '\0');
    for (size_t i = 0; i < n; ++i) s[i] = char((seed = seed * 1103515245u + 12345u) >> 16);
    return s;
}

}  // namespace

TEST(delta_operations_rebuild_the_result_and_stay_inside_the_source) {
    const std::string src = varied(5000, 1), added = varied(300, 2), dst = src.substr(100, 2000) + added + src.substr(3000);
    std::string literal;
    const std::string ops = make_delta(src, dst, &literal);
    CHECK_EQ(literal, added);
    CHECK(ops.size() < 400);
    auto r = apply_delta(src, ops, dst.size());
    CHECK_OK(r);
    CHECK(r.value() == dst);
    CHECK(!apply_delta(src, ops, dst.size() - 1).ok());                  // more than it declares
    CHECK(!apply_delta(src.substr(0, 4000), ops, dst.size()).ok());      // a copy outside the file
    CHECK(!apply_delta(src, ops.substr(0, ops.size() - 3), dst.size()).ok());
    CHECK(!apply_delta(src, "DSD1\\x07", 1).ok());
    CHECK_EQ(bytes_also_in_source(added, src), uint64_t(0));
    CHECK_EQ(bytes_also_in_source("x" + src.substr(7, 40) + "y", src), uint64_t(40));   // at any position, not only aligned
    CHECK_EQ(bytes_also_in_source(std::string(100, '\0'), src + std::string(100, '\0')), uint64_t(0));
}

TEST(delta_package_builds_a_mod_from_the_players_own_files_and_no_other) {
    Env env;
    Game game;
    const std::string table = varied(6000, 3), changed = table.substr(0, 3000) + "new values" + table.substr(3000);
    const std::string anim = varied(9000, 4), moved = anim.substr(0, 100) + varied(50, 5) + anim.substr(100);
    th::write_file(game.usr() / "param/a.parambnd", table);
    th::write_file(game.usr() / "chr/c.anibnd.dcx", dcx_encode_edge(anim));
    const fs::path mod = env.root / "author";
    th::write_file(mod / "param/a.parambnd", changed);
    th::write_file(mod / "chr/c.anibnd.dcx", dcx_encode_edge(moved));
    th::write_file(mod / "readme.txt", "hi");
    const fs::path pkg = env.root / "pkg.zip";
    DeltaManifest info;
    info.name = "Faster Things";
    info.author = "Someone";
    info.link = "https://www.nexusmods.com/demonssouls/mods/1";
    auto made = write_delta_package(mod, game.usr(), pkg, info);
    CHECK_OK(made);
    CHECK_EQ(made->files.size(), size_t(2));
    CHECK_EQ(made->skipped.size(), size_t(1));
    CHECK(th::read_file(pkg).size() < 2000);

    auto m = std::move(Manager::open(with_game(env, game)).value());
    auto a = m->analyze(pkg);
    CHECK_OK(a);
    CHECK_EQ(a->conversion.kind, std::string("difference"));
    CHECK_EQ(a->suggested_name, std::string("Faster Things"));
    CHECK(a->variants[0].kind == Kind::Gameplay);
    CHECK_OK(m->install_archive(rq_of(pkg)));
    CHECK_EQ(th::read_file(env.mods() / "Faster Things/param/a.parambnd"), changed);
    CHECK(dcx_decode(th::read_file(env.mods() / "Faster Things/chr/c.anibnd.dcx")).value() == moved);
    CHECK(has_note(env.mods() / "Faster Things", "author: Someone"));

    th::write_file(game.usr() / "param/a.parambnd", table + "!");   // another copy of the game
    InstallRequest rq = rq_of(pkg);
    rq.replace = true;
    auto r = m->install_archive(rq);
    CHECK(!r.ok() && r.error().code == ErrorCode::ConvertMismatch);
    CHECK_EQ(th::read_file(env.mods() / "Faster Things/param/a.parambnd"), changed);   // the old build stays

    th::write_file(mod / "param/new.parambnd", "the author's own");
    CHECK(!write_delta_package(mod, game.usr(), env.root / "no.zip", info).ok());   // only changes, no new files
}

// The disc holds each script twice: protected (.sdat, never opened) and open. The package reads the open copy and still
// installs under the protected name, the one the game loads.
TEST(delta_package_reads_the_open_copy_beside_a_protected_script) {
    Env env;
    Game game;
    const std::string lua = varied(5000, 7), changed = lua.substr(0, 2000) + "free running" + lua.substr(2000);
    th::write_file(game.usr() / "script/m02.luabnd.dcx.sdat", std::string("NPD\0", 4) + varied(5100, 8));
    th::write_file(game.usr() / "script/m02.luabnd.dcx", dcx_encode_edge(lua));
    const fs::path mod = env.root / "author";
    th::write_file(mod / "script/m02.luabnd.dcx.sdat", dcx_encode_edge(changed));
    DeltaManifest info;
    info.name = "Stamina";
    const fs::path pkg = env.root / "pkg.zip";
    CHECK_OK(write_delta_package(mod, game.usr(), pkg, info));
    CHECK(th::read_file(pkg).size() < 2000);
    auto m = std::move(Manager::open(with_game(env, game)).value());
    CHECK_OK(m->install_archive(rq_of(pkg)));
    CHECK(dcx_decode(th::read_file(env.mods() / "Stamina/script/m02.luabnd.dcx.sdat")).value() == changed);

    fs::remove(game.usr() / "script/m02.luabnd.dcx");   // only the protected copy: refused in plain words, nothing half made
    InstallRequest rq = rq_of(pkg);
    rq.replace = true;
    auto r = m->install_archive(rq);
    CHECK(!r.ok() && r.error().code == ErrorCode::ConvertMismatch);
    CHECK(dcx_decode(th::read_file(env.mods() / "Stamina/script/m02.luabnd.dcx.sdat")).value() == changed);
}

TEST(incompatible_mods_are_found_by_entry_and_by_folder_name) {
    auto big = parse_catalog_index(R"({"schema":1,"mods":[
        {"id":"big-mod","name":"Big Mod","contains":["small-mod"],"source":{"kind":"github","repo":"o/a"}},
        {"id":"small-mod","name":"Small Mod","conflicts":["big-mod"],"source":{"kind":"github","repo":"o/b"}}]})", "test");
    CHECK_OK(big);
    const auto own = catalog_incompatible(big.value());
    auto pairs = find_incompatible({{"Other", ""}, {"big mod", ""}, {"small-MOD", ""}}, own);
    CHECK_EQ(pairs.size(), size_t(1));
    CHECK(pairs[0].first == 1 && pairs[0].second == 2 && pairs[0].why_pt.find("Small Mod") != std::string::npos && !pairs[0].why_en.empty());
    CHECK_EQ(pairs[0].above, 1);   // the one that has the other inside has to be the higher one, whichever comes first
    CHECK_EQ(find_incompatible({{"Small Mod", ""}, {"renamed", "big-mod"}}, own)[0].above, 2);
    CHECK(find_incompatible({{"Small Mod", ""}, {"Big Modern", ""}}, own).empty());
    auto cat = parse_catalog_index(R"({"schema":1,"mods":[
        {"id":"one","name":"Mod One","conflicts":["two","one","Bad Id!"],"source":{"kind":"github","repo":"o/a"}},
        {"id":"two","name":"Mod Two","conflicts":["one"],"source":{"kind":"github","repo":"o/b"}}]})", "test");
    CHECK_OK(cat);
    CHECK_EQ(cat->entries[0].conflicts.size(), size_t(1));
    CHECK_EQ(find_incompatible({{"Mod Two", ""}, {"renamed", "one"}}, catalog_incompatible(cat.value())).size(), size_t(1));   // named twice, told once
}

TEST(delta_package_that_points_outside_the_game_is_refused_not_installed) {
    Env env;
    Game game;
    const std::string h(64, 'a');
    const fs::path pkg = env.root / "bad.zip";
    th::write_zip(pkg, {th::file("desmm-difference.json", "{\"format\":\"desmm-difference\",\"format_version\":1,\"name\":\"Bad\",\"files\":[{\"path\":\"../../menu/a.tpf\",\"source_sha256\":\"" + h +
                                                            "\",\"result_sha256\":\"" + h + "\",\"patch\":\"p/0.bin\",\"result_size\":4,\"wrap\":\"none\"}]}"),
                        th::file("p/0.bin", "xxxx")});
    auto m = std::move(Manager::open(with_game(env, game)).value());
    auto r = m->install_archive(rq_of(pkg));
    CHECK(!r.ok() && r.error().code == ErrorCode::ConvertDamaged);
    CHECK(!fs::exists(env.mods() / "Bad"));
    CHECK(th::mods_entries(env.mods()).empty());
}

TEST(delta_manifest_refuses_places_outside_the_game_folders) {
    DeltaManifest m;
    m.name = "x";
    m.files.push_back({"param/a.parambnd", std::string(64, 'a'), std::string(64, 'b'), 10, false, "delta/000.bin"});
    CHECK_OK(parse_delta_manifest(delta_manifest_json(m)));
    for (const char* bad : {"../a", "param/../../a", "a.parambnd", "savedata/a", "C:/a", "param/NUL", "param/a:b", "param/A~1.BIN"}) {
        m.files[0].path = bad;
        CHECK(!parse_delta_manifest(delta_manifest_json(m)).ok());
    }
}
