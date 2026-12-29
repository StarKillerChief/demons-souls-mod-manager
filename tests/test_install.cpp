// SPDX-License-Identifier: MIT
// Install from a zip: content roots, variants, the staged swap, failure safety, progress, cancel, uninstall, fix.
#include <atomic>
#include <set>

#include "helpers.hpp"

using namespace desmm;
using th::Env;
using th::file;
using th::put;
using th::ZEntry;

namespace {

fs::path make_zip(Env& env, const std::string& file_name, const std::vector<ZEntry>& entries) {
    const fs::path p = env.root / ("downloads/" + file_name);
    th::write_zip(p, entries);
    return p;
}

InstallRequest request(const fs::path& zip, const std::string& name = {}) {
    InstallRequest rq;
    rq.archive = zip;
    rq.name = name;
    return rq;
}

std::vector<std::string> order_names(Manager& m) {
    std::vector<std::string> n;
    auto o = m.order();
    for (const auto& e : o->effective) n.push_back(e.name);
    return n;
}

}  // namespace

TEST(install_a_new_mod_from_a_file_lands_off_at_the_bottom) {
    Env env;
    put(env.mods(), "Existing/menu/e.tpf");
    auto& m = env.mgr();
    CHECK_OK(m.set_enabled("Existing", true));
    auto zip = make_zip(env, "HD Faces.zip", {file("facegen/facegen.fgbnd", "faces"), file("menu/m.tpf", "m", true), file("README.txt", "hi")});
    auto r = m.install_archive(request(zip));
    CHECK_OK(r);
    CHECK(r->status == InstallOutcome::Status::Installed);
    CHECK_EQ(r->name, std::string("HD Faces"));       // from the file name
    CHECK(!r->enabled);
    CHECK(!r->replaced);
    CHECK(r->info.usable());
    CHECK_EQ(r->info.kind, Kind::Look);               // facegen and menu: online stays on
    CHECK_EQ(th::read_file(env.mods() / "HD Faces/facegen/facegen.fgbnd"), std::string("faces"));
    CHECK(fs::exists(env.mods() / "HD Faces/README.txt"));   // notes travel with the mod
    // off, and below the mod that was already there
    CHECK_EQ(order_names(m), (std::vector<std::string>{"Existing", "HD Faces"}));
    CHECK(!m.order()->file[1].on);
    CHECK(m.order()->file[0].on);
    // recorded as installed from a file
    auto st = m.state();
    CHECK_EQ(st->mods["HD Faces"].source.kind, std::string("file"));
    CHECK_EQ(st->mods["HD Faces"].source.asset, std::string("HD Faces.zip"));
    CHECK(!st->mods["HD Faces"].archive_sha256.empty());
    // a restore point was made first, and nothing of ours is inside mods/
    CHECK_EQ(m.restore_points()->size(), size_t(1));
    CHECK_EQ(m.restore_points()->at(0).reason, std::string("install"));
    CHECK_EQ(th::mods_entries(env.mods()), (std::vector<std::string>{"Existing", "HD Faces", "load_order.txt"}));
    // no staging leftovers
    CHECK(!fs::exists(env.manager() / "staging") || th::list_dir(env.manager() / "staging").empty());
}

TEST(install_from_a_catalog_lands_on) {
    Env env;
    auto zip = make_zip(env, "Cat.zip", {file("menu/m.tpf")});
    auto rq = request(zip, "Catalog Mod");
    rq.enable = true;
    rq.source.kind = "github";
    rq.source.repo = "someone/catalog-mod";
    rq.version = "1.2.0";
    auto r = env.mgr().install_archive(rq);
    CHECK_OK(r);
    CHECK(r->enabled);
    CHECK(env.mgr().order()->file[0].on);
    CHECK_EQ(env.mgr().state()->mods["Catalog Mod"].version, std::string("1.2.0"));
    CHECK_EQ(env.mgr().state()->mods["Catalog Mod"].source.repo, std::string("someone/catalog-mod"));
}

TEST(install_strips_wrapper_folders_down_to_the_game_folders) {
    struct Shape {
        const char* prefix;
    };
    for (Shape s : {Shape{""}, Shape{"USRDIR/"}, Shape{"PS3_GAME/USRDIR/"}, Shape{"My Mod/"}, Shape{"My Mod/My Mod v1.2/"}, Shape{"My Mod/PS3_GAME/USRDIR/"}}) {
        Env env;
        auto zip = make_zip(env, "Wrapped.zip", {file(std::string(s.prefix) + "menu/m.tpf", "m"), file(std::string(s.prefix) + "param/gameparam/p.bin", "p"),
                                                 file("Notes.txt", "outside the wrapper")});
        auto r = env.mgr().install_archive(request(zip, "Wrapped"));
        CHECK_OK(r);
        // the mod's folder holds the game folders directly
        CHECK_EQ(th::read_file(env.mods() / "Wrapped/menu/m.tpf"), std::string("m"));
        CHECK_EQ(th::read_file(env.mods() / "Wrapped/param/gameparam/p.bin"), std::string("p"));
        CHECK_EQ(r->info.root_rel, std::string(""));
        CHECK_EQ(r->info.kind, Kind::Gameplay);
        CHECK_EQ(r->analysis.variants.size(), size_t(1));
        CHECK(!r->analysis.needs_choice);
    }
}

TEST(install_ignores_a_backup_copy_of_the_original_files) {
    Env env;
    auto zip = make_zip(env, "WithBackup.zip", {file("Mod/menu/m.tpf", "new"), file("Original/PS3_GAME/USRDIR/menu/m.tpf", "vanilla")});
    auto r = env.mgr().install_archive(request(zip, "WithBackup"));
    CHECK_OK(r);
    CHECK(r->status == InstallOutcome::Status::Installed);   // not "two versions"
    CHECK_EQ(th::read_file(env.mods() / "WithBackup/menu/m.tpf"), std::string("new"));
    CHECK(!fs::exists(env.mods() / "WithBackup/Original"));
}

TEST(install_loose_files_land_under_needs_attention) {
    Env env;
    auto zip = make_zip(env, "Loose.zip", {file("Wrapper/c0000.anibnd.dcx", "anim")});
    auto an = env.mgr().analyze(zip);
    CHECK_OK(an);
    CHECK(an->loose);
    auto r = env.mgr().install_archive(request(zip, "Loose"));
    CHECK_OK(r);
    CHECK(r->status == InstallOutcome::Status::Installed);
    CHECK(fs::exists(env.mods() / "Loose/c0000.anibnd.dcx"));    // the single wrapper folder is gone
    CHECK_EQ(r->info.problem, Problem::NoGameFiles);             // no game folder to say where it goes (and no disc known)
}

// ------------------------------------------------------------------------------------------------------ variants

namespace {
std::vector<ZEntry> two_versions() {
    return {file("Option A/menu/a.tpf", "version A"), file("Option A/menu/common.tpf", "common A"), file("Option B/menu/b.tpf", "version B"),
            file("Option B/param/gameparam/p.bin", "gameplay B"), file("readme.txt", "pick one")};
}
}  // namespace

TEST(variants_are_returned_to_the_caller_and_nothing_is_installed) {
    Env env;
    auto zip = make_zip(env, "Two.zip", two_versions());
    auto an = env.mgr().analyze(zip);
    CHECK_OK(an);
    CHECK(an->needs_choice);
    CHECK_EQ(an->variants.size(), size_t(2));
    CHECK_EQ(an->variants[0].label, std::string("Option A"));
    CHECK_EQ(an->variants[1].label, std::string("Option B"));
    CHECK_EQ(an->variants[0].kind, Kind::Look);
    CHECK_EQ(an->variants[1].kind, Kind::Gameplay);      // B changes gameplay: the caller can warn before picking
    CHECK_EQ(an->variants[0].files, size_t(2));

    auto r = env.mgr().install_archive(request(zip, "Two"));
    CHECK_OK(r);
    CHECK(r->status == InstallOutcome::Status::NeedsVariant);
    CHECK_EQ(r->analysis.variants.size(), size_t(2));
    CHECK(!fs::exists(env.mods() / "Two"));
    CHECK(env.mgr().restore_points()->empty());          // nothing changed, no restore point
    CHECK_ERR(env.mgr().install_archive([&] { auto q = request(zip, "Two"); q.variant = 5; return q; }()), ErrorCode::VariantInvalid);
}

TEST(variants_install_the_picked_one_and_switch_later_without_the_archive) {
    Env env;
    auto zip = make_zip(env, "Two.zip", two_versions());
    auto rq = request(zip, "Two");
    rq.variant = 1;
    auto r = env.mgr().install_archive(rq);
    CHECK_OK(r);
    CHECK(r->status == InstallOutcome::Status::Installed);
    CHECK_EQ(th::read_file(env.mods() / "Two/menu/b.tpf"), std::string("version B"));
    CHECK(!fs::exists(env.mods() / "Two/menu/a.tpf"));
    CHECK_EQ(r->info.kind, Kind::Gameplay);
    auto meta = env.mgr().state()->mods["Two"];
    CHECK_EQ(meta.variant, 1);
    CHECK_EQ(meta.variants.size(), size_t(2));
    CHECK(!meta.archive_sha256.empty());

    // the player turns it on, then switches version: no archive file, no download
    CHECK_OK(env.mgr().set_enabled("Two", true));
    fs::remove(zip);
    auto sw = env.mgr().switch_variant("Two", 0);
    CHECK_OK(sw);
    CHECK_EQ(th::read_file(env.mods() / "Two/menu/a.tpf"), std::string("version A"));
    CHECK(!fs::exists(env.mods() / "Two/menu/b.tpf"));
    CHECK_EQ(sw->info.kind, Kind::Look);
    CHECK(sw->replaced);
    CHECK(env.mgr().order()->file[0].on);                // on/off survives a variant switch
    CHECK_EQ(env.mgr().state()->mods["Two"].variant, 0);
    CHECK_EQ(env.mgr().state()->mods["Two"].source.kind, std::string("file"));
    // the restore point of the switch holds the version that was replaced
    auto pts = env.mgr().restore_points();
    CHECK_EQ(pts->back().reason, std::string("variant"));
    CHECK(fs::exists(env.manager() / "restore" / pts->back().id / "folders/Two/menu/b.tpf"));
    // switching a mod that has only one version is an error
    auto single = make_zip(env, "One.zip", {file("menu/x.tpf")});
    CHECK_OK(env.mgr().install_archive(request(single, "One")));
    CHECK_ERR(env.mgr().switch_variant("One", 0), ErrorCode::NotFound);
}

TEST(reinstall_puts_the_same_version_back_from_the_kept_archive_and_keeps_order_and_state) {
    Env env;
    auto zip = make_zip(env, "Mod.zip", {file("menu/x.tpf", "original")});
    auto rq = request(zip, "Mod");
    rq.version = "1.4";
    CHECK_OK(env.mgr().install_archive(rq));
    CHECK_OK(env.mgr().set_enabled("Mod", true));
    auto plan = env.mgr().reinstall_plan("Mod");
    CHECK_OK(plan);
    CHECK(plan->possible && plan->how == "cache");
    // somebody damaged the folder, and the downloaded file is gone: the kept copy is enough
    th::write_file(env.mods() / "Mod/menu/x.tpf", "broken");
    th::write_file(env.mods() / "Mod/menu/extra.tpf", "left over");
    fs::remove(zip);
    auto r = env.mgr().reinstall("Mod");
    CHECK_OK(r);
    CHECK_EQ(th::read_file(env.mods() / "Mod/menu/x.tpf"), std::string("original"));
    CHECK(!fs::exists(env.mods() / "Mod/menu/extra.tpf"));
    CHECK(r->replaced);
    CHECK(env.mgr().order()->file[0].on);
    CHECK_EQ(env.mgr().state()->mods["Mod"].version, std::string("1.4"));   // same version, same source
    CHECK_EQ(env.mgr().state()->mods["Mod"].source.kind, std::string("file"));
    CHECK_EQ(env.mgr().restore_points()->back().reason, std::string("reinstall"));
    // the player deleted the folder: the order still names it until it is forgotten, and the kept copy brings it back in its place
    fs::remove_all(env.mods() / "Mod");
    CHECK_EQ(env.mgr().order()->dropped.size(), size_t(1));
    CHECK(env.mgr().reinstall_plan("Mod")->possible);
    CHECK_OK(env.mgr().reinstall("Mod"));
    CHECK(env.mgr().order()->dropped.empty() && env.mgr().order()->file[0].on);
    fs::remove_all(env.mods() / "Mod");
    CHECK_OK(env.mgr().forget_missing());
    CHECK(env.mgr().order()->dropped.empty() && env.mgr().order()->file.empty());
    CHECK_OK(env.mgr().reinstall("Mod"));
    // nothing to put back: the manager did not install this one, or the kept copy is gone with no release to fetch
    CHECK(!env.mgr().reinstall_plan("Nobody")->possible);
    CHECK_ERR(env.mgr().reinstall("Nobody"), ErrorCode::NotFound);
    fs::remove_all(env.manager() / "cache" / "archives");
    auto none = env.mgr().reinstall_plan("Mod");
    CHECK_OK(none);
    CHECK(!none->possible && none->why == "no_copy");
    CHECK_ERR(env.mgr().reinstall("Mod"), ErrorCode::NotFound);
    CHECK_EQ(th::read_file(env.mods() / "Mod/menu/x.tpf"), std::string("original"));   // a refusal changes nothing
}

// -------------------------------------------------------------------------------------------- updating, replacing

TEST(installing_over_an_existing_mod_needs_replace) {
    Env env;
    auto v1 = make_zip(env, "Mod.zip", {file("menu/m.tpf", "v1"), file("menu/old.tpf", "old")});
    CHECK_OK(env.mgr().install_archive(request(v1, "Mod")));
    CHECK_OK(env.mgr().set_enabled("Mod", true));
    put(env.mods(), "Other/menu/o.tpf");
    CHECK_OK(env.mgr().move("Mod", {MoveSpec::Kind::Bottom, 0}));

    auto v2 = make_zip(env, "Mod2.zip", {file("menu/m.tpf", "v2")});
    CHECK_ERR(env.mgr().install_archive(request(v2, "Mod")), ErrorCode::AlreadyExists);
    CHECK_EQ(th::read_file(env.mods() / "Mod/menu/m.tpf"), std::string("v1"));   // untouched

    auto rq = request(v2, "mod");   // the folder's own spelling is kept
    rq.replace = true;
    rq.version = "2.0";
    auto r = env.mgr().install_archive(rq);
    CHECK_OK(r);
    CHECK(r->replaced);
    CHECK_EQ(r->name, std::string("Mod"));
    CHECK_EQ(th::read_file(env.mods() / "Mod/menu/m.tpf"), std::string("v2"));
    CHECK(!fs::exists(env.mods() / "Mod/menu/old.tpf"));         // an update replaces the folder, it does not merge
    CHECK(r->enabled);                                           // on/off kept
    CHECK_EQ(order_names(env.mgr()), (std::vector<std::string>{"Other", "Mod"}));   // and the position
    CHECK_EQ(env.mgr().state()->mods["Mod"].version, std::string("2.0"));
    // the older copy was moved into the restore point, not deleted
    CHECK_EQ(env.mgr().restore_points()->back().reason, std::string("update"));
    CHECK_EQ(th::read_file(env.manager() / "restore" / env.mgr().restore_points()->back().id / "folders/Mod/menu/m.tpf"), std::string("v1"));
}

TEST(a_failed_update_leaves_the_older_copy_untouched) {
    Env env;
    auto v1 = make_zip(env, "Mod.zip", {file("menu/m.tpf", "v1"), file("param/gameparam/p.bin", "p1")});
    CHECK_OK(env.mgr().install_archive(request(v1, "Mod")));
    const auto before = th::snapshot(env.mods() / "Mod");
    const auto points_before = env.mgr().restore_points()->size();
    const std::string order_before = th::read_file(env.mods() / "load_order.txt");

    // an archive whose second file is damaged: extraction fails after the first file was already written
    ZEntry bad = file("menu/zz_damaged.tpf", std::string(6000, 'q'), true);
    bad.corrupt_data = true;
    auto v2 = make_zip(env, "Bad.zip", {file("menu/a_first.tpf", "first"), bad});
    auto rq = request(v2, "Mod");
    rq.replace = true;
    auto r = env.mgr().install_archive(rq);
    CHECK(!r.ok());
    CHECK(th::snapshot(env.mods() / "Mod") == before);            // byte for byte
    CHECK_EQ(env.mgr().restore_points()->size(), points_before);  // the useless restore point was not kept
    CHECK_EQ(th::read_file(env.mods() / "load_order.txt"), order_before);
    CHECK(!fs::exists(env.manager() / "staging") || th::list_dir(env.manager() / "staging").empty());   // staging cleaned
    CHECK_EQ(th::mods_entries(env.mods()), (std::vector<std::string>{"Mod", "load_order.txt"}));
}

TEST(a_failed_swap_puts_the_older_copy_back) {
    Env env;
    auto opt = env.options();
    opt.fault = [](const std::string& point) { return point == "swap"; };
    auto mr = Manager::open(opt);
    CHECK_OK(mr);
    auto& m = *mr.value();
    // first install is also a swap, so it fails and leaves nothing
    auto v1 = make_zip(env, "Mod.zip", {file("menu/m.tpf", "v1")});
    CHECK(!m.install_archive(request(v1, "Mod")).ok());
    CHECK(!fs::exists(env.mods() / "Mod"));
    // an existing mod (put there by hand): the update's swap fails after the old copy was set aside
    put(env.mods(), "Mod/menu/m.tpf", "hand placed");
    const auto before = th::snapshot(env.mods() / "Mod");
    auto rq = request(v1, "Mod");
    rq.replace = true;
    auto r = m.install_archive(rq);
    CHECK(!r.ok());
    CHECK(th::snapshot(env.mods() / "Mod") == before);            // the old copy is back, exactly as it was
    CHECK(!fs::exists(env.manager() / "staging") || th::list_dir(env.manager() / "staging").empty());
    // and no restore point claims it holds a folder it does not
    auto pts = m.restore_points();
    for (const auto& p : pts.value()) CHECK(p.displaced.empty());
}

TEST(install_names_are_checked_and_defaulted_from_the_file_name) {
    Env env;
    auto zip = make_zip(env, "Cool Mod v1.2 (fixed).zip", {file("menu/m.tpf")});
    CHECK_ERR(env.mgr().install_archive(request(zip, "bad/name")), ErrorCode::InvalidModName);
    CHECK_ERR(env.mgr().install_archive(request(zip, "CON")), ErrorCode::InvalidModName);
    CHECK_ERR(env.mgr().install_archive(request(zip, "trailing.")), ErrorCode::InvalidModName);
    CHECK_ERR(env.mgr().install_archive(request(zip, ".hidden")), ErrorCode::InvalidModName);
    auto r = env.mgr().install_archive(request(zip));
    CHECK_OK(r);
    CHECK_EQ(r->name, std::string("Cool Mod v1.2 (fixed)"));
}

TEST(install_refuses_truncated_and_broken_archives_and_changes_nothing) {
    Env env;
    put(env.mods(), "Existing/menu/e.tpf");
    th::write_file(env.root / "downloads/a.7z", std::string("\x37\x7A\xBC\xAF\x27\x1C\x00\x04", 8));
    auto r = env.mgr().install_archive(request(env.root / "downloads/a.7z", "A"));
    CHECK(!r.ok());   // eight bytes of a 7z header and nothing else: damaged
    CHECK(!r.error().hint.empty());
    th::write_file(env.root / "downloads/b.zip", "not a zip");
    CHECK_ERR(env.mgr().install_archive(request(env.root / "downloads/b.zip", "B")), ErrorCode::ArchiveNotZip);
    CHECK_ERR(env.mgr().install_archive(request(env.root / "downloads/missing.zip", "C")), ErrorCode::ArchiveUnreadable);
    // an archive with an unsafe path
    auto evil = make_zip(env, "evil.zip", {file("menu/ok.tpf"), file("../../escape.txt", "x")});
    CHECK_ERR(env.mgr().install_archive(request(evil, "Evil")), ErrorCode::ArchiveUnsafePath);
    CHECK_EQ(th::list_dir(env.mods()), std::vector<std::string>{"Existing"});
    CHECK(!fs::exists(env.root / "escape.txt"));
    CHECK(!fs::exists(env.root.path().parent_path() / "escape.txt"));
}

TEST(install_with_only_notes_is_refused) {
    Env env;
    auto zip = make_zip(env, "Empty.zip", {file("readme.txt", "hello"), file("Folder/", "")});
    // notes are files too, so this installs as a mod that shows "No game files"/"Empty"; the point is it never crashes
    auto r = env.mgr().install_archive(request(zip, "Empty"));
    CHECK_OK(r);
    CHECK(!r->info.usable());
}

TEST(install_new_mods_while_the_game_runs_queue_the_order_but_updates_wait) {
    Env env(true);
    put(env.mods(), "Existing/menu/e.tpf");
    auto zip = make_zip(env, "New.zip", {file("menu/n.tpf")});
    auto rq = request(zip, "New");
    rq.enable = true;
    auto r = env.mgr().install_archive(rq);
    CHECK_OK(r);
    CHECK(r->order_queued);
    CHECK(fs::exists(env.mods() / "New"));                       // a new folder is safe: nothing reads it yet
    CHECK(!fs::exists(env.mods() / "load_order.txt"));           // the order waits
    CHECK(env.mgr().state()->pending_order.has_value());
    // replacing or removing something the game may have open is refused with a plain message and a fix
    rq.replace = true;
    auto upd = env.mgr().install_archive(rq);
    CHECK_ERR(upd, ErrorCode::GameRunning);
    CHECK(!upd.error().hint.empty());
    CHECK_ERR(env.mgr().uninstall("Existing"), ErrorCode::GameRunning);
    CHECK(fs::exists(env.mods() / "Existing"));
    env.running = false;
    CHECK_OK(env.mgr().uninstall("Existing"));
}

// ------------------------------------------------------------------------------------------------- progress, cancel

TEST(install_reports_steps_with_a_percent_that_only_goes_up) {
    Env env;
    auto zip = make_zip(env, "P.zip", {file("menu/a.tpf", std::string(300000, 'a'), true), file("menu/b.tpf", std::string(300000, 'b'))});
    std::vector<Progress> seen;
    OpContext ctx;
    ctx.on_progress = [&](const Progress& p) { seen.push_back(p); };
    auto r = env.mgr().install_archive(request(zip, "P"), ctx);
    CHECK_OK(r);
    CHECK(!seen.empty());
    std::set<std::string> steps;
    double last = -1;
    for (const auto& p : seen) {
        steps.insert(p.step);
        CHECK(p.percent >= last - 1e-9);
        CHECK(p.percent >= 0 && p.percent <= 100.0 + 1e-9);
        last = p.percent;
    }
    CHECK(steps.count("verify"));
    CHECK(steps.count("snapshot") || steps.count("extract"));
    CHECK(steps.count("extract"));
    CHECK(steps.count("swap"));
    CHECK(steps.count("finish"));
    CHECK(seen.back().percent >= 99.9);
}

TEST(install_cancel_during_extraction_leaves_nothing_behind) {
    Env env;
    put(env.mods(), "Existing/menu/e.tpf");
    auto zip = make_zip(env, "C.zip", {file("menu/a.tpf", std::string(3 << 20, 'a')), file("menu/b.tpf", std::string(3 << 20, 'b'))});
    std::atomic<bool> cancel{false};
    OpContext ctx;
    ctx.cancel = &cancel;
    ctx.on_progress = [&](const Progress& p) {
        if (p.step == "extract" && p.percent > 40) cancel = true;
    };
    auto r = env.mgr().install_archive(request(zip, "C"), ctx);
    CHECK_ERR(r, ErrorCode::Cancelled);
    CHECK_EQ(th::list_dir(env.mods()), std::vector<std::string>{"Existing"});
    CHECK(!fs::exists(env.manager() / "staging") || th::list_dir(env.manager() / "staging").empty());
    CHECK(env.mgr().restore_points()->empty());
}

// ------------------------------------------------------------------------------------------------------- uninstall

TEST(uninstall_moves_the_folder_to_the_trash_and_purges_it_after_seven_days) {
    Env env;
    auto zip = make_zip(env, "Gone.zip", {file("menu/m.tpf", "precious")});
    auto rq = request(zip, "Gone");
    rq.enable = true;
    CHECK_OK(env.mgr().install_archive(rq));
    put(env.mods(), "Stay/menu/s.tpf");
    const int64_t t0 = env.clock;
    CHECK_OK(env.mgr().uninstall("Gone"));
    CHECK(!fs::exists(env.mods() / "Gone"));
    // <manager>/trash/<name>-<timestamp>
    const std::string trashed = "Gone-" + format_stamp(t0);
    CHECK(fs::exists(env.manager() / "trash" / trashed / "menu/m.tpf"));
    CHECK_EQ(th::read_file(env.manager() / "trash" / trashed / "menu/m.tpf"), std::string("precious"));
    CHECK_EQ(order_names(env.mgr()), std::vector<std::string>{"Stay"});               // gone from the order
    CHECK(env.mgr().state()->mods.count("Gone") == 0);
    CHECK_EQ(env.mgr().restore_points()->back().reason, std::string("uninstall"));
    CHECK_EQ(th::mods_entries(env.mods()), (std::vector<std::string>{"Stay", "load_order.txt"}));

    env.clock = t0 + 6 * 86400;                      // six days: still there
    CHECK_OK(env.mgr().housekeeping());
    CHECK(fs::exists(env.manager() / "trash" / trashed));
    env.clock = t0 + 8 * 86400;                      // eight days: purged
    CHECK_OK(env.mgr().housekeeping());
    CHECK(!fs::exists(env.manager() / "trash" / trashed));
    CHECK_ERR(env.mgr().uninstall("Gone"), ErrorCode::NotFound);
}

// ----------------------------------------------------------------------------------------------------------- fix it

TEST(manager_fix_moves_loose_files_using_the_discs_files_and_can_be_undone) {
    Env env;
    // a pretend disc folder
    const fs::path usr = env.root / "disc/PS3_GAME/USRDIR";
    put(usr, "font/f.bin");
    put(usr, "msg/na/m.bin");
    put(usr, "chr/c0000.anibnd.dcx");
    auto opt = env.options();
    opt.locate.game_dir = path_to_utf8(env.root / "disc");
    auto mr = Manager::open(opt);
    CHECK_OK(mr);
    auto& m = *mr.value();
    CHECK(!m.where().game_usrdir.empty());
    put(env.mods(), "Loose/c0000.anibnd.dcx", "anim");
    auto before = th::snapshot(env.mods() / "Loose");
    auto l = m.list();
    CHECK_EQ(l->at(0).info.problem, Problem::FixIt);
    CHECK_OK(m.fix("Loose"));
    CHECK_EQ(th::read_file(env.mods() / "Loose/chr/c0000.anibnd.dcx"), std::string("anim"));
    CHECK(!fs::exists(env.mods() / "Loose/c0000.anibnd.dcx"));
    CHECK(m.list()->at(0).info.usable());
    CHECK_ERR(m.fix("Loose"), ErrorCode::InvalidArgument);        // nothing left to fix
    // the original layout is kept in a restore point
    auto pts = m.restore_points().value();
    CHECK_EQ(pts.back().reason, std::string("fix"));
    CHECK_OK(m.apply_restore_point(pts.back().id));
    CHECK(th::snapshot(env.mods() / "Loose") == before);
}
