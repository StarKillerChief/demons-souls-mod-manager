// SPDX-License-Identifier: MIT
// The files the manager builds itself (a patched game file, its own small mods, the Item Randomizer) go through the same
// check as a downloaded mod: a link standing where the mod's folder would go is never written through.
#include <cstdlib>

#include "desmm/manager.hpp"
#include "desmm/recipes.hpp"
#include "desmm/util.hpp"
#include "desmm/write_plan.hpp"
#include "helpers.hpp"
#include "rando_fixture.hpp"
#include "testing.hpp"
#include "ui/compat_ui.hpp"
#include "vcdiff_fixtures.hpp"

using namespace desmm;
using th::Env;
using th::file;
using th::put;

namespace {

bool junction_to(const fs::path& link, const fs::path& target) {
    fs::create_directories(link.parent_path());
    fs::create_directories(target);
    fs::path l = link, t = target;
    const std::string cmd = "cmd /c mklink /J \"" + path_to_utf8(l.make_preferred()) + "\" \"" + path_to_utf8(t.make_preferred()) + "\" >nul 2>nul <nul";
    return std::system(cmd.c_str()) == 0 && is_reparse_point(link);
}

}  // namespace

TEST(safety_a_patched_game_file_is_not_written_through_a_link) {
    Env env;
    th::TempDir d;
    const fs::path usr = d.path() / "PS3_GAME" / "USRDIR";
    put(usr, "font/a.ccm", "f");
    put(usr, "msg/na_english/item.msgbnd.dcx", "disc items");
    put(usr, "param/gameparam/gameparamna.parambnd.dcx", "disc params of america");
    ManagerOptions o = env.options();
    o.locate.game_dir = path_to_utf8(d.path());
    auto m = std::move(Manager::open(o).value());
    const fs::path zip = env.root / "downloads/offline.zip";
    th::write_zip(zip, {file("param/gameparam/gameparamna.parambnd.dcx.xdelta",
                             th::make_xdelta("disc params of america", "disc params, changed", "gameparamna.parambnd.dcx", "gameparamna.parambnd.dcx"), true)});
    CHECK(junction_to(env.mods() / "Linked", env.root / "elsewhere"));
    InstallRequest rq;
    rq.archive = zip;
    rq.name = "Linked";
    rq.replace = true;
    auto r = m->install_archive(rq);
    CHECK(!r.ok() && r.error().code == ErrorCode::ArchiveUnsafePath);
    CHECK(th::list_dir(env.root / "elsewhere").empty());
    CHECK_EQ(th::read_file(usr / "param/gameparam/gameparamna.parambnd.dcx"), std::string("disc params of america"));
}

TEST(safety_a_recipe_is_not_built_through_a_link) {
    Env env;
    const fs::path usr = env.root / "game/PS3_GAME/USRDIR";
    put(usr, "font/a.ccm", "f");
    const Recipe& recipe = recipes().front();
    ManagerOptions o = env.options();
    o.locate.game_dir = path_to_utf8(env.root / "game");
    auto m = std::move(Manager::open(o).value());
    // --out: the folder the recipe would be written into is a link
    CHECK(junction_to(env.root / "out" / path_from_utf8(recipe.name), env.root / "elsewhere"));
    RecipeRequest rq;
    rq.id = recipe.id;
    rq.out_dir = env.root / "out";
    auto r = m->make_recipe(rq);
    CHECK(!r.ok() && r.error().code == ErrorCode::ArchiveUnsafePath);
    CHECK(th::list_dir(env.root / "elsewhere").empty());
}

TEST(safety_the_randomizer_is_not_written_through_a_link) {
    Env env;
    rf::make_game(env.root / "disc");
    ManagerOptions o = env.options();
    o.locate.game_dir = path_to_utf8(env.root / "disc");
    auto m = std::move(Manager::open(o).value());
    // a link that looks like an earlier Item Randomizer of ours (it holds our marker), pointing somewhere else
    CHECK_OK(m->randomizer_apply(RandoCode{kRandoLight, 7}));
    const fs::path mod = env.mods() / kRandomizerModName, elsewhere = env.root / "elsewhere";
    fs::rename(mod, elsewhere);
    const auto before = th::snapshot(elsewhere);
    CHECK(junction_to(mod, elsewhere));
    auto r = m->randomizer_apply(RandoCode{kRandoAll, 8});
    CHECK(!r.ok() && r.error().code == ErrorCode::ArchiveUnsafePath);
    CHECK(th::snapshot(elsewhere) == before);
}

// what the Explore tab says before the download must be what Install really converts
TEST(compat_the_list_of_mods_adapted_on_install_matches_the_conversions) {
    for (const int64_t id : {32, 44, 114, 122, 179}) CHECK(desmm::ui::adapts_on_install(id));
    for (const int64_t id : {1, 8, 22, 192, 200}) CHECK(!desmm::ui::adapts_on_install(id));
}
