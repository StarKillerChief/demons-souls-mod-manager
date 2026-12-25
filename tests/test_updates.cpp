// SPDX-License-Identifier: MIT
// Newer versions (Soulbrandt's and this program's), the program's own update and the problem report's mod list. No network.
#include <algorithm>

#include "desmm/report_set.hpp"
#include "desmm/sha256.hpp"
#include "desmm/updates.hpp"
#include "helpers.hpp"
#include "mock_net.hpp"
#include "desmm/zip_reader.hpp"
#include "ui/backend_core.hpp"
#include "ui/loc.hpp"
#include "ui/views_updates.hpp"

using namespace desmm;
namespace up = desmm::updates;
using th::TempDir;

namespace {

std::string fake_exe(const std::string& tail) {
    std::string s(70, '\0');
    s[0] = 'M';
    s[1] = 'Z';
    s[60] = 64;
    s[64] = 'P';
    s[65] = 'E';
    s[68] = 0x64;
    s[69] = static_cast<char>('\x86');
    return s + tail;
}

/// A release package of `version` and the manifest that describes it.
struct Package {
    fs::path zip;
    up::Manifest manifest;
};

Package package(const TempDir& t, const std::string& version, const std::vector<th::ZEntry>& more = {}) {
    std::vector<th::ZEntry> entries = {th::file("desmm-ui.exe", fake_exe("program " + version)), th::file("assets/lang/en.json", "{\"v\":\"" + version + "\"}", true),
                                       th::file("assets/new.txt", "added in " + version)};
    entries.insert(entries.end(), more.begin(), more.end());
    Package p;
    p.zip = t / "package.zip";
    th::write_zip(p.zip, entries);
    p.manifest.version = version;
    p.manifest.file = "package.zip";
    p.manifest.size = fs::file_size(p.zip);
    p.manifest.sha256 = sha256_file(p.zip).value();
    return p;
}

/// An installed program folder, with things of the player's in it.
fs::path installed(const TempDir& t, const std::string& name = "program") {
    const fs::path dir = t / name;
    th::put(dir, "desmm-ui.exe", fake_exe("program 0.1.0"));
    th::put(dir, "assets/lang/en.json", "{\"v\":\"0.1.0\"}");
    th::put(dir, "settings.txt", "mine");
    th::put(dir, "portable.txt", "");
    th::put(dir, "nexus.key", "secret");
    th::put(dir, "mods/A/menu/a.tpf", "a mod");
    return dir;
}

std::map<std::string, std::string> files_of(const fs::path& dir) {
    auto all = th::snapshot(dir);
    for (auto it = all.begin(); it != all.end();)
        if (it->first.rfind(".update", 0) == 0) it = all.erase(it);
        else ++it;
    return all;
}

up::StageOptions options(const fs::path& dir) {
    up::StageOptions o;
    o.program_dir = dir;
    o.current_version = "0.1.0";
    return o;
}

/// apply_update with a new program that does or does not start.
int apply(const fs::path& dir, bool starts, std::vector<std::string>* started = nullptr) {
    up::ApplyHooks h;
    h.wait_for_program = [] { return true; };
    h.start_and_confirm = [&](const fs::path&, const std::vector<std::string>& args, const fs::path&) {
        if (started && starts) *started = args;
        return starts;
    };
    h.start = [&](const fs::path&, const std::vector<std::string>& args) {
        if (started) *started = args;
    };
    return up::apply_update(dir, h);
}

const std::string kApi = std::string("https://api.github.com/repos/") + up::kManagerRepo + "/releases?per_page=100";

std::string manifest_json(const up::Manifest& m) {
    return R"({"schema":1,"version":")" + m.version + R"(","file":")" + m.file + R"(","size":)" + std::to_string(m.size) + R"(,"sha256":")" + m.sha256 +
           R"(","notes":{"en":["One"],"pt-BR":["Um"]}})";
}

/// A GitHub with one release of this program.
up::ManagerRelease publish(th::MockHttp& http, const Package& p, bool prerelease = false, const std::string& tag = "") {
    const std::string base = "https://github.com/x/download/";
    const std::string bytes = th::read_file(p.zip);
    const std::string name = tag.empty() ? "v" + p.manifest.version : tag;
    http.routes[kApi] = {th::Route{200, "[" + th::release_json_named(name, {{up::kManifestName, base + "m.json", "", 10}, {p.manifest.file, base + p.manifest.file, "", bytes.size()}}, prerelease) + "]"}};
    http.routes[base + "m.json"] = {th::Route{200, manifest_json(p.manifest)}};
    http.routes[base + p.manifest.file] = {th::Route{200, bytes}};
    up::ManagerRelease r;
    r.manifest = p.manifest;
    r.url = base + p.manifest.file;
    return r;
}

Collection mods(std::initializer_list<std::pair<const char*, bool>> list) {
    Collection c;
    c.name = "My game";
    for (const auto& [name, on] : list) {
        CollectionItem it;
        it.name = name;
        it.on = on;
        c.items.push_back(it);
    }
    return c;
}

ui::Localizer strings(const char* lang) {
    ui::Localizer l;
    l.set_fallback("en");
    CHECK(l.load_dir(fs::path(DESMM_SOURCE_DIR) / "assets" / "lang") >= 2);
    l.set_language(lang);
    return l;
}

std::string url_decode(const std::string& s) {
    std::string o;
    for (size_t i = 0; i < s.size(); ++i)
        if (s[i] == '%' && i + 2 < s.size()) o += char(std::stoi(s.substr(i + 1, 2), nullptr, 16)), i += 2;
        else o += s[i];
    return o;
}

}  // namespace

// --- what counts as newer ---------------------------------------------------------------------------------------------

TEST(updates_only_stable_version_tags_count) {
    CHECK_EQ(up::stable_version_of_tag("v0.2.2"), std::string("0.2.2"));
    CHECK_EQ(up::stable_version_of_tag("0.3"), std::string("0.3"));
    for (const char* no : {"ffx-pack-1", "ffx-2", "v0.3.0-rc1", "v1.0-beta", "nightly", "v", ""}) CHECK_EQ(up::stable_version_of_tag(no), std::string());
    std::vector<ReleaseInfo> r(4);
    r[0].tag = "ffx-9";
    r[1].tag = "v0.3.0";
    r[2].tag = "v0.4.0";
    r[2].prerelease = true;
    r[3].tag = "v0.2.2";
    const auto best = up::newest_soulbrandt(r);
    CHECK(best.has_value());
    CHECK_EQ(best->version, std::string("0.3.0"));
    CHECK_EQ(best->page_url, std::string("https://github.com/JonathanDC64/Soulbrandt/releases/tag/v0.3.0"));
    CHECK(up::newer_than_tested("0.3.0"));
    CHECK(!up::newer_than_tested(up::kSoulbrandtTested));
    CHECK(!up::newer_than_tested("0.2.0"));
    CHECK(!up::newer_than_tested(""));
}

TEST(updates_only_github_https_addresses_are_followed) {
    const up::Server real;
    for (const char* ok : {"https://github.com/a/b", "https://api.github.com/x", "https://objects.githubusercontent.com/y?z", "https://github.com:443/a"}) CHECK(up::allowed_url(ok, real));
    for (const char* no : {"http://github.com/a", "https://github.com.evil.example/a", "https://evilgithubusercontent.com/a", "https://user@github.com/a", "https://github.com:8443/a",
                           "http://127.0.0.1:80/a", "file:///c:/x"})
        CHECK(!up::allowed_url(no, real));
    const up::Server test{"http://127.0.0.1:8123"};
    CHECK(up::allowed_url("http://127.0.0.1:8123/repos", test));
    CHECK(!up::allowed_url("https://github.com/a", test));
    CHECK(!up::valid_test_base("http://example.com:80"));
    CHECK(!up::valid_test_base("http://127.0.0.1:80/x"));
}

TEST(updates_find_a_newer_release_and_never_an_older_one) {
    TempDir t;
    const Package p = package(t, "0.2.0");
    th::MockHttp http;
    publish(http, p);
    auto found = up::find_manager_update(http, {}, "0.1.0");
    CHECK_OK(found);
    CHECK(found->has_value());
    CHECK_EQ(found.value()->manifest.version, std::string("0.2.0"));
    CHECK_EQ(found.value()->manifest.notes_pt.size(), size_t(1));
    for (const char* current : {"0.2.0", "0.2", "0.3.0", "1.0"}) {
        auto none = up::find_manager_update(http, {}, current);
        CHECK_OK(none);
        CHECK(!none->has_value());
    }
    publish(http, p, true);   // a pre-release
    CHECK(!up::find_manager_update(http, {}, "0.1.0")->has_value());
    publish(http, p, false, "v0.2.0-rc1");
    CHECK(!up::find_manager_update(http, {}, "0.1.0")->has_value());
    th::MockHttp offline;
    th::Route down;
    down.network_error = true;
    offline.routes[kApi] = {down};
    CHECK(!up::find_manager_update(offline, {}, "0.1.0").ok());
}

TEST(updates_a_manifest_with_a_bad_field_is_refused) {
    const std::string sha(64, 'a');
    auto m = [&](const std::string& body) { return up::parse_manifest(body).ok(); };
    CHECK(m(R"({"schema":1,"version":"0.2","file":"a.zip","size":5,"sha256":")" + sha + R"("})"));
    CHECK(!m(R"({"schema":2,"version":"0.2","file":"a.zip","size":5,"sha256":")" + sha + R"("})"));
    CHECK(!m(R"({"schema":1,"version":"0.2-rc","file":"a.zip","size":5,"sha256":")" + sha + R"("})"));
    CHECK(!m(R"({"schema":1,"version":"0.2","file":"../a.zip","size":5,"sha256":")" + sha + R"("})"));
    CHECK(!m(R"({"schema":1,"version":"0.2","file":"a.exe","size":5,"sha256":")" + sha + R"("})"));
    CHECK(!m(R"({"schema":1,"version":"0.2","file":"a.zip","size":0,"sha256":")" + sha + R"("})"));
    CHECK(!m(R"({"schema":1,"version":"0.2","file":"a.zip","size":5,"sha256":"abc"})"));
}

// --- replacing the program --------------------------------------------------------------------------------------------

TEST(selfupdate_downloads_verifies_and_replaces_only_its_own_files) {
    TempDir t;
    const fs::path dir = installed(t, "pasta com espa\xC3\xA7o e acentua\xC3\xA7\xC3\xA3o");
    const auto before = files_of(dir);
    const Package p = package(t, "0.2.0");
    th::MockHttp http;
    const up::ManagerRelease rel = publish(http, p);
    std::vector<std::string> steps;
    const auto r = up::stage_update(http, {}, rel, options(dir), [&](const std::string& s, uint64_t, uint64_t) { if (steps.empty() || steps.back() != s) steps.push_back(s); }, nullptr);
    CHECK(r.ok());
    CHECK_EQ(files_of(dir) == before, true);   // staging touches nothing of the program
    CHECK(std::find(steps.begin(), steps.end(), "download") != steps.end());
    auto j = up::read_journal(dir);
    CHECK(j.has_value());
    CHECK_EQ(j->state, std::string("staged"));
    CHECK_EQ(j->files.back().first, std::string("desmm-ui.exe"));   // the program goes last
    std::vector<std::string> args;
    CHECK_EQ(apply(dir, true, &args), 0);
    CHECK_EQ(args.back(), std::string("--after-update"));
    CHECK_EQ(th::read_file(dir / "desmm-ui.exe"), fake_exe("program 0.2.0"));
    CHECK_EQ(th::read_file(dir / "assets" / "new.txt"), std::string("added in 0.2.0"));
    for (const char* mine : {"settings.txt", "nexus.key"}) CHECK_EQ(th::read_file(dir / mine), std::string(mine[0] == 's' ? "mine" : "secret"));
    CHECK_EQ(th::read_file(dir / "mods" / "A" / "menu" / "a.tpf"), std::string("a mod"));
    CHECK(up::clean_up(dir));
    CHECK(!fs::exists(up::work_dir(dir)));
}

TEST(selfupdate_a_new_version_that_does_not_start_is_rolled_back) {
    TempDir t;
    const fs::path dir = installed(t);
    const auto before = files_of(dir);
    const Package p = package(t, "0.2.0");
    CHECK(up::stage_package(p.zip, p.manifest, options(dir), {}, nullptr).ok());
    std::vector<std::string> args;
    CHECK_EQ(apply(dir, false, &args), 1);
    CHECK_EQ(args.back(), std::string("--update-failed"));
    CHECK_EQ(files_of(dir) == before, true);
    CHECK(up::recover_on_start(dir, "0.1.0", false, true) == up::Startup::Failed);
    CHECK(!fs::exists(up::work_dir(dir)));
}

TEST(selfupdate_survives_a_stop_at_every_point_of_the_swap) {
    for (size_t after = 0; after < 3; ++after) {   // 3 files: a stop before each of them
        TempDir t;
        const fs::path dir = installed(t);
        const auto before = files_of(dir);
        const Package p = package(t, "0.2.0");
        CHECK(up::stage_package(p.zip, p.manifest, options(dir), {}, nullptr).ok());
        CHECK(!up::swap_in(dir, nullptr, after));
        CHECK(fs::exists(dir / "desmm-ui.exe"));   // never missing
        CHECK(up::recover_on_start(dir, "0.1.0", false, false) == up::Startup::Recovered);
        CHECK_EQ(files_of(dir) == before, true);
    }
    TempDir t;   // everything moved, the power went out before the journal said "done": the new program keeps itself
    const fs::path dir = installed(t);
    const Package p = package(t, "0.2.0");
    CHECK(up::stage_package(p.zip, p.manifest, options(dir), {}, nullptr).ok());
    CHECK(up::swap_in(dir));
    CHECK(up::recover_on_start(dir, "0.2.0", false, false) == up::Startup::Updated);
    CHECK_EQ(th::read_file(dir / "desmm-ui.exe"), fake_exe("program 0.2.0"));
}

TEST(selfupdate_refuses_damaged_cut_cancelled_full_and_read_only) {
    TempDir t;
    const fs::path dir = installed(t);
    const auto before = files_of(dir);
    const Package p = package(t, "0.2.0");

    up::Manifest wrong = p.manifest;
    wrong.sha256 = std::string(64, '0');
    CHECK(up::stage_package(p.zip, wrong, options(dir), {}, nullptr).fail == up::Fail::Damaged);
    wrong = p.manifest;
    wrong.size += 1;
    CHECK(up::stage_package(p.zip, wrong, options(dir), {}, nullptr).fail == up::Fail::Damaged);

    th::MockHttp http;
    up::ManagerRelease rel = publish(http, p);
    http.routes[rel.url].front().fail_after = 100;   // the connection drops, every time
    CHECK(up::stage_update(http, {}, rel, options(dir), {}, nullptr).fail == up::Fail::Network);

    publish(http, p);
    std::atomic<bool> cancel{true};
    CHECK(up::stage_update(http, {}, rel, options(dir), {}, &cancel).fail == up::Fail::Cancelled);

    up::StageOptions full = options(dir);
    full.free_space = [](const fs::path&) { return uint64_t(1000); };
    CHECK(up::stage_update(http, {}, rel, full, {}, nullptr).fail == up::Fail::Space);

    up::StageOptions same = options(dir);
    same.current_version = "0.2.0";
    CHECK(up::stage_package(p.zip, p.manifest, same, {}, nullptr).fail == up::Fail::Package);
    CHECK_EQ(files_of(dir) == before, true);
    CHECK(!up::read_journal(dir).has_value());

    TempDir ro;
    const fs::path locked = installed(ro);
    th::put(locked, ".update", "a file where the work folder would go");
    CHECK(!up::folder_writable(locked));
    CHECK(up::stage_update(http, {}, rel, options(locked), {}, nullptr).fail == up::Fail::ReadOnly);
}

TEST(selfupdate_refuses_a_package_that_holds_the_players_files_or_no_program) {
    TempDir t;
    const fs::path dir = installed(t);
    for (const char* bad : {"settings.txt", "nexus.key", "mods/A/menu/a.tpf", "assets/load_order.txt", "run.bat"}) {
        const Package p = package(t, "0.2.0", {th::file(bad, "x")});
        CHECK(up::stage_package(p.zip, p.manifest, options(dir), {}, nullptr).fail == up::Fail::Package);
    }
    Package p = package(t, "0.2.0");
    th::write_zip(p.zip, {th::file("desmm-ui.exe", "not a program")});
    p.manifest.size = fs::file_size(p.zip);
    p.manifest.sha256 = sha256_file(p.zip).value();
    CHECK(up::stage_package(p.zip, p.manifest, options(dir), {}, nullptr).fail == up::Fail::Package);
}

// --- the report's mod list --------------------------------------------------------------------------------------------

TEST(report_names_a_saved_collection_that_still_matches_what_is_on) {
    Collection saved = mods({{"A", true}, {"B", true}});
    saved.name = "Visual";
    const ReportSet r = make_report_set(mods({{"A", true}, {"C", false}, {"B", true}}), {saved});
    CHECK(r.any);
    CHECK_EQ(r.on, 2);
    CHECK_EQ(r.collection, std::string("Visual"));
    CHECK_EQ(r.code, collection_to_code(saved));
}

TEST(report_makes_its_own_code_when_the_set_changed_or_was_never_saved) {
    Collection saved = mods({{"A", true}, {"B", true}});
    saved.name = "Visual";
    for (const Collection& now : {mods({{"A", true}, {"B", false}}), mods({{"B", true}, {"A", true}}), mods({{"A", true}, {"B", true}, {"C", true}})}) {
        const ReportSet r = make_report_set(now, {saved});
        CHECK_EQ(r.collection, std::string());
        auto back = collection_from_code(r.code);
        CHECK_OK(back);
        CHECK_EQ(back->items.size(), now.items.size());
        CHECK_EQ(back->items.front().on, now.items.front().on);
    }
    const ReportSet never = make_report_set(mods({{"A", true}}), {});
    CHECK(!never.code.empty());
    CHECK_EQ(never.collection, std::string());
    CHECK_EQ(never.from_file.size(), size_t(1));   // no catalog id: named in the issue too
}

TEST(report_leaves_out_path_like_names_and_says_when_there_are_no_mods) {
    const ReportSet r = make_report_set(mods({{"C:\\Users\\Someone\\mod", true}, {"Fine", true}, {"a/b", true}}), {});
    CHECK_EQ(r.on, 1);
    CHECK_EQ(r.from_file.size(), size_t(1));
    auto back = collection_from_code(r.code);
    CHECK_OK(back);
    CHECK_EQ(back->items.size(), size_t(1));
    CHECK(!make_report_set(Collection{}, {}).any);
}

TEST(report_remembers_installed_collections_outside_the_collections_page) {
    TempDir t;
    const std::string file = path_to_utf8(t / "recent.json");
    CHECK(read_recent_collections(file).empty());
    Collection a = mods({{"A", true}});
    a.name = "First";
    Collection b = mods({{"B", true}});
    b.name = "Second";
    CHECK(remember_recent_collection(file, collection_to_file_text(a)));
    CHECK(remember_recent_collection(file, collection_to_file_text(b)));
    CHECK(remember_recent_collection(file, collection_to_file_text(a)));
    const auto all = read_recent_collections(file);
    CHECK_EQ(all.size(), size_t(2));
    CHECK_EQ(all.front().name, std::string("First"));
    CHECK(!remember_recent_collection(file, "not a collection"));
}

TEST(report_issue_carries_the_code_and_fits_the_address) {
    const ui::Localizer loc = strings("pt-BR");
    ui::IssueFacts f;
    f.manager_version = "0.1.0";
    f.game_version = "0.3.0";
    f.report_file = "report.zip";
    f.mod_name = "Better Archstones";
    f.mod_version = "1.2";
    f.nexus_mod_id = 4821;
    f.mods = make_report_set(mods({{"Better Archstones", true}, {"Outro", false}}), {});
    const ui::Issue i = ui::build_issue(loc, f);
    CHECK(i.url.size() <= ui::kMaxIssueUrl);
    CHECK(i.clipboard.empty());
    const std::string body = url_decode(i.url);
    CHECK(body.find(f.mods.code) != std::string::npos);
    CHECK(body.find("Mods em uso") != std::string::npos);
    CHECK(body.find("Mods ligados: 1") != std::string::npos);
    CHECK(body.find("mods/4821") != std::string::npos);
    CHECK(body.find("0.3.0") != std::string::npos);
    CHECK(body.find("Users") == std::string::npos);

    f.mods = ReportSet{};   // unticked, or no mods: no section
    CHECK(url_decode(ui::build_issue(loc, f).url).find("Mods em uso") == std::string::npos);
}

TEST(report_issue_with_a_very_long_set_goes_to_the_clipboard_instead) {
    Collection many;
    many.name = "My game";
    for (int i = 0; i < 300; ++i) {
        CollectionItem it;
        it.name = "Um mod com um nome bem comprido e acentuado n\xC3\xBAmero " + std::to_string(i * 7919 % 1009);
        many.items.push_back(it);
    }
    for (const char* lang : {"pt-BR", "en"}) {
        const ui::Localizer loc = strings(lang);
        ui::IssueFacts f;
        f.manager_version = "0.1.0";
        f.report_file = "report.zip";
        f.mods = make_report_set(many, {});
        CHECK(f.mods.code.empty());
        const ui::Issue i = ui::build_issue(loc, f);
        CHECK(i.url.size() <= ui::kMaxIssueUrl);
        CHECK_EQ(i.clipboard, f.mods.file_text);
        CHECK(url_decode(i.url).find(loc.tr("rep.mods.paste")) != std::string::npos);
    }
    // a set whose code fits, with names too long for the address: every length stays under the cap
    for (int n = 1; n <= 40; ++n) {
        Collection c;
        c.name = "My game";
        for (int i = 0; i < n; ++i) {
            CollectionItem it;
            it.name = std::string(90, 'a') + std::to_string(i);
            c.items.push_back(it);
        }
        ui::IssueFacts f;
        f.mods = make_report_set(c, {});
        const ui::Issue i = ui::build_issue(strings("pt-BR"), f);
        CHECK(i.url.size() <= ui::kMaxIssueUrl);
        CHECK(i.url.size() > 100);
    }
}

TEST(report_zip_from_the_real_backend_carries_the_code_and_a_remembered_collection_is_named) {
    TempDir t;
    th::put(t / "mods", "A/menu/a.tpf");
    th::put(t / "mods", "B/menu/b.tpf");
    ui::CoreBackendOptions o;
    o.app_version = "0.1.0";
    o.locate.mods_dir = path_to_utf8(t / "mods");
    o.locate.data_dir = path_to_utf8(t / "data");
    o.locate.program_dir = path_to_utf8(t / "no-soulbrandt");
    o.nxm_root = "Software\\DesmmTest\\Classes";
    ui::CoreBackend be(o);
    ReportSet r;
    CHECK(be.report_set(r));
    CHECK(r.any);
    CHECK(!r.code.empty());
    CHECK_EQ(r.collection, std::string());
    const fs::path zip = t / "report.zip";
    CHECK(be.make_report(path_to_utf8(zip), r.code).ok);
    auto a = ZipArchive::open(zip);
    CHECK_OK(a);
    const auto names = a->file_paths();
    CHECK(std::find(names.begin(), names.end(), "collection-code.txt") != names.end());
    CHECK(be.make_report(path_to_utf8(t / "without.zip"), "").ok);
    auto b = ZipArchive::open(t / "without.zip");
    CHECK_OK(b);
    const auto other = b->file_paths();
    CHECK(std::find(other.begin(), other.end(), "collection-code.txt") == other.end());
    Collection mine = collection_from_file_text(r.file_text).value();
    mine.name = "Shared with friends";
    for (auto& i : mine.items) i.on = true;
    be.remember_collection(collection_to_file_text(mine));
    CHECK(be.report_set(r));
    CHECK_EQ(r.collection, std::string());   // nothing is on: a collection with mods on does not match
}
TEST(help_sends_each_problem_to_the_right_place) {
    const ui::Localizer loc = strings("pt-BR");
    ui::AppState s;
    s.program_version = "0.2.2";
    ui::ModRow nexus, own, loose;
    nexus.name = "Espada";
    nexus.version = "1.2";
    nexus.nexus_mod_id = 200;
    own.name = "Texto";
    own.adapted = true;
    own.nexus_mod_id = 143;
    loose.name = "Solto";
    loose.page_url = "file:///C:/Users/x";   // only a real https page may be opened
    s.lib.mods = {nexus, own, loose};
    CHECK(ui::mod_page_of(nexus).find("nexusmods.com/demonssouls/mods/200") != std::string::npos);
    CHECK_EQ(ui::mod_page_of(loose), std::string());
    const std::string msg = ui::author_message(s, loc, nexus);
    CHECK(msg.find("Espada (1.2)") != std::string::npos && msg.find("Soulbrandt: 0.2.2") != std::string::npos);
    s.modal.kind = ui::ModalKind::HelpMods;
    const std::string h = ui::help_modal_html(s, loc);
    CHECK(h.find("data-act=\"helpmod|Espada\"") != std::string::npos);
    CHECK(h.find("data-act=\"report|Texto\"") != std::string::npos);   // adapted by us: not the author's fault
    CHECK(h.find("|Solto\"") == std::string::npos);
    const std::string url = ui::build_request_url(s, loc);
    CHECK(url.find("https://github.com/StarKillerChief/demons-souls-mod-manager/issues/new?title=") == 0);
    CHECK(url.size() < ui::kMaxIssueUrl && url.find("Espada") == std::string::npos);
}
