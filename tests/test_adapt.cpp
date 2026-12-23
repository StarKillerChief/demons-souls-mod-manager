// SPDX-License-Identifier: MIT
// Adaptations that need the player's game (docs/compatibility.md sections 13 and 14). Made-up bytes only.
#include "desmm/adapt.hpp"
#include "desmm/texmerge.hpp"
#include "helpers.hpp"
#include "vcdiff_fixtures.hpp"

using namespace desmm;
using th::Env;
using th::file;
using th::put;

namespace {

struct Game {
    th::TempDir d;
    fs::path usr() const { return d.path() / "PS3_GAME" / "USRDIR"; }
    Game() {
        put(usr(), "font/a.ccm", "f");
        put(usr(), "msg/na_english/item.msgbnd.dcx", "disc items");
        put(usr(), "param/gameparam/gameparamna.parambnd.dcx", "disc params of america");
        put(usr(), "param/gameparam/gameparam.parambnd.dcx", "disc params of asia, another file");
        put(usr(), "chr/same.esd.dcx.sdat", std::string("NPD\0locked copy of the disc", 26));
    }
    ManagerOptions options(Env& env) const {
        ManagerOptions o = env.options();
        o.locate.game_dir = path_to_utf8(d.path());
        return o;
    }
};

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

}  // namespace

TEST(adapt_a_patch_of_a_game_file_is_applied_to_the_players_file) {
    Env env;
    Game g;
    auto m = std::move(Manager::open(g.options(env)).value());
    const std::string patch = th::make_xdelta("disc params of america", "disc params, changed", "gameparamna.parambnd.dcx", "gameparamna.parambnd.dcx");
    const auto zip = zip_in(env, "offline", {file("param/gameparam/gameparamna.parambnd.dcx.xdelta", patch, true), file("readme.txt", "r")});
    auto a = m->analyze(zip);
    CHECK_OK(a);
    CHECK_EQ(a->conversion.kind, std::string("data_patch"));
    CHECK_EQ(a->variants.size(), size_t(1));
    CHECK(a->compat.find(CompatKind::DataPatch) != nullptr);
    auto r = m->install_archive(rq_of(zip));
    CHECK_OK(r);
    CHECK(r->status == InstallOutcome::Status::Installed);
    const fs::path mod = env.mods() / path_from_utf8(r->name);
    CHECK_EQ(th::read_file(mod / "param/gameparam/gameparamna.parambnd.dcx"), std::string("disc params, changed"));
    CHECK(!fs::exists(mod / "param/gameparam/gameparamna.parambnd.dcx.xdelta"));
    CHECK(th::read_file(mod / "BUILT-LOCALLY.txt").find("built_locally: yes") != std::string::npos);
}

TEST(adapt_two_patches_for_two_results_are_two_versions_and_a_misfit_is_only_a_warning) {
    Env env;
    Game g;
    auto m = std::move(Manager::open(g.options(env)).value());
    const auto two = zip_in(env, "two", {file("A/x.xdelta", th::make_xdelta("disc params of america", "result one", "gameparamna.parambnd.dcx", "x"), true),
                                         file("B/y.xdelta", th::make_xdelta("disc params of america", "result two", "gameparamna.parambnd.dcx", "x"), true)});
    auto a = m->analyze(two);
    CHECK_OK(a);
    CHECK_EQ(a->variants.size(), size_t(2));
    CHECK(a->needs_choice);
    InstallRequest rq = rq_of(two);
    rq.variant = 1;
    auto r = m->install_archive(rq);
    CHECK_OK(r);
    CHECK_EQ(th::read_file(env.mods() / path_from_utf8(r->name) / "param/gameparam/gameparamna.parambnd.dcx"), std::string("result two"));

    const auto other = zip_in(env, "other", {file("z.xdelta", th::make_xdelta(std::string(90, 'k'), std::string(90, 'k') + "w", "gameparamna.parambnd.dcx", "x"), true)});
    auto b = m->analyze(other);
    CHECK_OK(b);
    CHECK(b->conversion.kind.empty());
    const CompatFinding* f = b->compat.find(CompatKind::DataPatch);
    CHECK(f && f->action == CompatAction::Warn);

    const auto program = zip_in(env, "program", {file("EBOOT.xdelta", th::make_xdelta("disc params of america", "p", "EBOOT.BIN", "EBOOT.BIN"), true)});
    auto c = m->analyze(program);
    CHECK_OK(c);
    CHECK(c->conversion.kind.empty());
    CHECK(c->compat.find(CompatKind::DataPatch) == nullptr);
}

TEST(adapt_a_locked_copy_of_the_discs_own_file_is_left_out) {
    Env env;
    Game g;
    auto m = std::move(Manager::open(g.options(env)).value());
    const auto zip = zip_in(env, "area", {file("M/PS3_GAME/USRDIR/chr/same.esd.dcx.sdat", std::string("NPD\0locked copy of the disc", 26)),
                                          file("M/PS3_GAME/USRDIR/msg/na_english/item.msgbnd.dcx", "new items")});
    auto a = m->analyze(zip);
    CHECK_OK(a);
    CHECK_EQ(a->conversion.kind, std::string("locked_files"));
    auto r = m->install_archive(rq_of(zip));
    CHECK_OK(r);
    std::string codes, lists;
    for (const InstallNote& n : r->notes) codes += n.code + " ", lists += n.list + " ";
    CHECK(codes.find("locked_left_out") != std::string::npos);   // the files are named to the player
    CHECK(codes.find("locked_same") != std::string::npos);      // and that nothing is lost with a copy of the disc's
    CHECK(codes.find("locked_lost_area") == std::string::npos);
    CHECK(lists.find("chr/same.esd.dcx.sdat") != std::string::npos);
    const fs::path mod = env.mods() / path_from_utf8(r->name);
    CHECK(!fs::exists(mod / "chr/same.esd.dcx.sdat"));
    CHECK_EQ(th::read_file(mod / "msg/na_english/item.msgbnd.dcx"), std::string("new items"));

    // an unknown locked file: nothing is guessed, the package stays as it is
    const auto unknown = zip_in(env, "unknown", {file("chr/other.chresdbnd.dcx.sdat", std::string("NPD\0??", 6)), file("msg/na_english/item.msgbnd.dcx", "i")});
    auto b = m->analyze(unknown);
    CHECK_OK(b);
    CHECK(b->conversion.kind.empty());
}

TEST(adapt_closing_the_archstone_keeps_every_other_byte) {
    const std::string before = "a\n    proxy:OnDistanceAction(    5, 10000, 1005, \"OnEvent_5\")\n--    proxy:OnDistanceAction(    4)\nb";
    std::string s = before;
    CHECK(close_sixth_archstone(s));
    CHECK_EQ(s.size(), before.size());
    CHECK(s.find("--oxy:OnDistanceAction(    5,") != std::string::npos);
    CHECK(!close_sixth_archstone(s));   // no open line left
}
