// SPDX-License-Identifier: MIT
// Conversions done inside Install (docs/compatibility.md section 11). Made-up bytes only.
#include <atomic>

#include "desmm/convert.hpp"
#include "desmm/despatcher.hpp"
#include "desmm/sha256.hpp"
#include "helpers.hpp"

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
