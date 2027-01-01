// SPDX-License-Identifier: MIT
// Requirements, "Soulbrandt already has it", the install plan, the installed check and the download queue
// (docs/requirements.md). A fake Nexus answers every request; the Downloads folder is a temp folder; no browser is opened.
#include <cstdlib>
#include <fstream>

#include "desmm/desmm.h"
#include "desmm/platform.hpp"
#include "desmm/requirement_queue.hpp"
#include "fake_nexus.hpp"
#include "helpers.hpp"
#include "ui/backend_core.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

using namespace desmm;
using th::Env;

namespace {

std::vector<int64_t> ids(const std::vector<PlanEntry>& v) {
    std::vector<int64_t> out;
    for (const auto& e : v) out.push_back(e.mod_id);
    return out;
}
const PlanEntry* entry(const std::vector<PlanEntry>& v, int64_t id) {
    for (const auto& e : v)
        if (e.mod_id == id) return &e;
    return nullptr;
}
std::vector<int64_t> item_ids(const QueueState& s) {
    std::vector<int64_t> out;
    for (const auto& i : s.items) out.push_back(i.mod_id);
    return out;
}

// A plan over made-up data, without a manager.
struct Pure {
    RequirementData data;
    PlanInput in;
    std::map<int64_t, ModRequirementInfo> known;
    Pure() {
        in.lookup = [this](const std::vector<int64_t>& v) {
            std::map<int64_t, ModRequirementInfo> out;
            for (int64_t id : v)
                if (known.count(id)) out[id] = known[id];
            return out;
        };
        in.soulbrandt_version = "0.2.2";
    }
    ModRequirementInfo& mod(int64_t id, std::vector<int64_t> needs = {}) {
        ModRequirementInfo i;
        i.mod_id = id;
        i.name = "Mod " + std::to_string(id);
        i.official_checked = true;
        for (int64_t n : needs) i.official.push_back({n, kNexusGameId, "Mod " + std::to_string(n), "", "", false});
        return known[id] = i;
    }
    void cover(int64_t id, bool whole, bool confirmed) { data.covers[id] = {id, whole, confirmed, "0.2.2", "pt", "en", "made up"}; }
    RequirementPlan run(std::vector<int64_t> roots) {
        in.roots = std::move(roots);
        return build_requirement_plan(data, in);
    }
};

std::vector<int64_t> v(std::initializer_list<int64_t> l) { return l; }

}  // namespace

// ------------------------------------------------------------------------------------------------------------------ data

TEST(requirements_builtin_data_is_the_reviewed_seed) {
    const RequirementData& d = RequirementData::builtin();
    CHECK_EQ(d.covers.size(), size_t(13));
    for (int64_t id : {192, 1, 73, 25, 47}) {
        CHECK(d.covers.count(id) && d.covers.at(id).whole && d.covers.at(id).confirmed);
    }
    for (int64_t id : {41, 181, 179, 30, 45, 46, 53}) CHECK(d.covers.count(id) && !d.covers.at(id).whole);
    CHECK(d.covers.count(8) && !d.covers.at(8).confirmed);
    for (const auto& [id, c] : d.covers) CHECK(!c.pt.empty() && !c.en.empty() && !c.evidence.empty() && !c.since.empty());
    CHECK(d.curated.count(179) && d.curated.at(179).required.size() == 1 && d.curated.at(179).required[0].mod_id == 8);
    CHECK(!RequirementData::parse("{}", "{}").ok());
}

TEST(requirements_179_does_not_need_8_on_a_soulbrandt_it_was_tested_on) {
    const RequirementData& d = RequirementData::builtin();
    for (const char* version : {"0.2.2", "0.3.0", "0.2.1", ""}) {
        const bool tested = std::string(version) >= "0.2.2";
        PlanInput in;
        in.roots = {179};
        in.soulbrandt_version = version;
        in.lookup = [](const std::vector<int64_t>& asked) {   // Nexus lists it too, and the page mentions it
            std::map<int64_t, ModRequirementInfo> m;
            for (int64_t id : asked) {
                m[id].mod_id = id;
                m[id].official_checked = true;
                if (id == 179) m[id].official.push_back({8, 0, "Gray outline removal", "", "", false}), m[id].page_mentions = {8};
            }
            return m;
        };
        const RequirementPlan p = build_requirement_plan(d, in);
        CHECK_EQ(p.steps.size(), size_t(tested ? 1 : 2));
        CHECK_EQ(entry(p.others, 8) != nullptr, tested);
        if (tested && entry(p.others, 8)) CHECK(entry(p.others, 8)->action == ReqAction::NotNeeded && entry(p.others, 8)->tested_without);
        const auto issues = check_installed_requirements(d, {{179, {"Icons", true}}}, {}, version);
        CHECK_EQ(issues.empty(), tested);
    }
}

TEST(requirements_confirmed_needs_a_known_and_new_enough_soulbrandt) {
    const RequirementData& d = RequirementData::builtin();
    CHECK(soulbrandt_covers(d, 192, "0.2.2")->confirmed);
    CHECK(soulbrandt_covers(d, 192, "0.3.0")->confirmed);
    CHECK(!soulbrandt_covers(d, 192, "0.2.1")->confirmed);
    CHECK(!soulbrandt_covers(d, 192, "")->confirmed);
    CHECK(!soulbrandt_covers(d, 3, "0.2.2"));
}

TEST(requirements_page_mentions_are_conservative) {
    auto link = [](int id) { return "[url=https://www.nexusmods.com/demonssouls/mods/" + std::to_string(id) + "]Some mod[/url]"; };
    CHECK_EQ(page_requirement_mentions("0. Download and install the " + link(8) + " mod (required).<br />1. Run it.", 179), v({8}));
    CHECK_EQ(page_requirement_mentions("This mod requires " + link(5) + " to work.", 9), v({5}));
    CHECK_EQ(page_requirement_mentions("You need https://www.nexusmods.com/demonssouls/mods/6?tab=files for this.", 9), v({6}));
    CHECK_EQ(page_requirement_mentions("Install " + link(7) + " first.<br />Then this one.", 9), v({7}));
    for (const std::string& no : std::vector<std::string>{link(3) + " is also recommended", "If you want to use it with " + link(3) + " install my mod after it.",
                                  "Credits to " + link(3) + ", which is needed by me", link(3) + " is not required.", "Other mods you might like: " + link(3),
                                  "A mod is required.<br />" + link(3), "This mod requires https://www.nexusmods.com/skyrim/mods/3 to work.",
                                  "Requires RPCS3 or a jailbroken PS3."})
        CHECK_EQ(page_requirement_mentions(no, 9), v({}));
    CHECK_EQ(page_requirement_mentions("This needs " + link(9) + " itself.", 9), v({}));
}

TEST(requirements_official_answer_is_read_and_missing_mods_are_removed) {
    const std::string q = requirements_query({179, 8});
    CHECK(q.find("legacyMods(ids:[{gameId:2952,modId:179},{gameId:2952,modId:8}])") != std::string::npos);
    // the shape Nexus answered on 2026-12-23 (ids as strings in the requirement, numbers on the mod)
    auto r = parse_requirements_answer(R"({"data":{"legacyMods":{"nodes":[{"modId":179,"name":"A","status":"published","modRequirements":{"nexusRequirements":{"totalCount":1,"nodes":[{"modId":"30","modName":"B","gameId":"2952","url":"","notes":"n","externalRequirement":false}]},"dlcRequirements":[]}},{"modId":5,"name":"H","status":"hidden","modRequirements":{"nexusRequirements":{"nodes":[]}}}]}}})", {179, 5, 999});
    CHECK_OK(r);
    CHECK(!r->at(179).removed && r->at(179).official.size() == 1 && r->at(179).official[0].mod_id == 30 && r->at(179).official[0].game_id == 2952);
    CHECK(r->at(5).removed);
    CHECK(r->at(999).removed);
    CHECK(!parse_requirements_answer(R"({"errors":[{"message":"x"}]})", {1}).ok());
}

// ------------------------------------------------------------------------------------------------------------------ plan

TEST(requirements_plan_is_deepest_first_and_the_chosen_mod_last) {
    Pure p;
    p.mod(1, {2, 3});
    p.mod(2, {4});
    p.mod(3, {4});   // the same requirement twice
    p.mod(4);
    auto plan = p.run({1});
    CHECK_EQ(ids(plan.steps), v({4, 2, 3, 1}));
    CHECK(plan.steps.back().is_main && plan.complete && !plan.cycle);
    CHECK_EQ(plan.steps.front().needed_by.size(), size_t(2));
    CHECK(entry(plan.steps, 1)->source == ReqSource::Chosen && entry(plan.steps, 2)->source == ReqSource::Official);
}

TEST(requirements_plan_survives_a_cycle) {
    Pure p;
    p.mod(1, {2});
    p.mod(2, {3});
    p.mod(3, {1});
    auto plan = p.run({1});
    CHECK(plan.cycle);
    CHECK_EQ(ids(plan.steps), v({3, 2, 1}));
}

TEST(requirements_plan_states_installed_off_removed_other_game_and_emulator) {
    Pure p;
    auto& m = p.mod(1, {2, 3, 4});
    m.official.push_back({50, 1704, "Skyrim thing", "", "", false});
    m.official.push_back({0, 0, "RPCS3 emulator", "https://rpcs3.net", "", true});
    m.official.push_back({0, 0, "Some program", "https://example.invalid", "", true});
    p.mod(2);
    p.mod(3);
    p.mod(4).removed = true;
    p.in.installed[2] = {"Two", true};
    p.in.installed[3] = {"Three", false};
    auto plan = p.run({1});
    CHECK_EQ(ids(plan.steps), v({3, 1}));
    CHECK(entry(plan.steps, 3)->action == ReqAction::Enable);
    CHECK(entry(plan.others, 2)->action == ReqAction::Installed);
    CHECK(entry(plan.others, 4)->action == ReqAction::Unavailable && entry(plan.others, 4)->notes == "removed");
    CHECK(entry(plan.others, 50)->action == ReqAction::Unavailable && entry(plan.others, 50)->notes == "other_game");
    int skipped = 0, external = 0;
    for (const auto& e : plan.others) {
        if (e.action == ReqAction::NotNeeded && e.name == "RPCS3 emulator") ++skipped;
        if (e.action == ReqAction::External) ++external;
    }
    CHECK_EQ(skipped, 1);
    CHECK_EQ(external, 1);
}

TEST(requirements_plan_skips_what_soulbrandt_does_and_asks_about_likely) {
    Pure p;
    p.mod(1, {2, 3, 4});
    p.mod(2, {20});   // confirmed: neither it nor what it needs
    p.mod(3);         // likely
    p.mod(4);         // only a part
    p.mod(20);
    p.cover(2, true, true);
    p.cover(3, true, false);
    p.cover(4, false, true);
    auto plan = p.run({1});
    CHECK_EQ(ids(plan.steps), v({3, 4, 1}));
    CHECK(entry(plan.others, 2)->action == ReqAction::NotNeeded && !entry(plan.others, 2)->covered_pt.empty());
    CHECK(!entry(plan.others, 20));
    CHECK(entry(plan.steps, 3)->likely_covered);
    CHECK(entry(plan.steps, 4)->covered_part && !entry(plan.steps, 4)->likely_covered);
    p.in.skip = {3, 4};   // only a "likely" one can be left out
    plan = p.run({1});
    CHECK_EQ(ids(plan.steps), v({4, 1}));
    CHECK(entry(plan.others, 3)->action == ReqAction::NotNeeded && entry(plan.others, 3)->skipped_by_player);
    p.in.skip.clear();
    p.in.soulbrandt_version = "0.2.1";   // too old to claim it
    CHECK_EQ(ids(p.run({1}).steps), v({20, 2, 3, 4, 1}));
}

TEST(requirements_curated_wins_and_page_mentions_are_never_installed) {
    Pure p;
    p.mod(1, {2}).page_mentions = {2, 7, 9};
    p.mod(2);
    p.mod(5);
    p.data.curated[1].required = {{5, "Five"}};
    p.data.curated[1].not_required = {2, 9};
    auto plan = p.run({1});
    CHECK_EQ(ids(plan.steps), v({5, 1}));
    CHECK(entry(plan.steps, 5)->source == ReqSource::Curated);
    CHECK(!entry(plan.others, 2) && !entry(plan.others, 9));
    CHECK(entry(plan.others, 7)->action == ReqAction::Mentioned && entry(plan.others, 7)->source == ReqSource::Page);
}

TEST(requirements_plan_without_an_answer_still_installs) {
    Pure p;
    auto plan = p.run({1});
    CHECK(!plan.complete);
    CHECK_EQ(ids(plan.steps), v({1}));
}

TEST(requirements_plan_for_a_collection) {
    Pure p;
    p.mod(1, {3});
    p.mod(2, {3});
    p.mod(3);
    CHECK_EQ(ids(p.run({1, 2}).steps), v({3, 1, 2}));
}

TEST(requirements_manager_plan_asks_once_per_level_caches_and_survives_offline) {
    Rig r;
    r.chain();
    r.net.mods[101].description = "You need [url=https://www.nexusmods.com/demonssouls/mods/104]another[/url].";
    r.mod(104);
    auto plan = r.plan(101);
    CHECK_EQ(ids(plan.steps), v({103, 102, 101}));
    CHECK(entry(plan.others, 104)->action == ReqAction::Mentioned);
    CHECK(plan.steps[0].size_bytes > 0 && plan.complete);
    CHECK_EQ(r.net.graphql, 3);
    r.plan(101);
    CHECK_EQ(r.net.graphql, 3);   // saved answers
    r.net.offline = true;
    plan = r.plan(101);
    CHECK_EQ(ids(plan.steps), v({103, 102, 101}));
    auto never_seen = r.m->plan_requirements({555});
    CHECK_OK(never_seen);
    CHECK(!never_seen->complete);
    CHECK_EQ(ids(never_seen->steps), v({555}));
}

TEST(requirements_installed_check_uses_stored_data_only) {
    Rig r;
    r.chain();
    r.plan(101);
    auto q = r.queue();
    CHECK_OK(q->start(r.plan(101)));
    CHECK(q->run().finished);
    CHECK(r.m->check_requirements()->empty());
    CHECK_OK(r.m->set_enabled("Mod 103", false));
    CHECK_OK(r.m->uninstall("Mod 102"));
    const int before = r.net.requests;
    auto issues = r.m->check_requirements();
    CHECK_OK(issues);
    CHECK_EQ(r.net.requests, before);
    CHECK_EQ(issues->size(), size_t(1));   // 101 lacks 102; 102 is gone, so nothing is said about it
    if (issues->size() == 1) {
        CHECK_EQ(issues->at(0).folder, std::string("Mod 101"));
        CHECK_EQ(issues->at(0).missing[0].mod_id, int64_t(102));
        CHECK(!issues->at(0).missing[0].installed_but_off);
    }
    r.net.offline = true;
    CHECK_EQ(r.m->check_requirements()->size(), size_t(1));
}

// ----------------------------------------------------------------------------------------------------------------- queue

TEST(queue_premium_installs_everything_from_one_call) {
    Rig r;
    r.chain();
    r.net.premium = true;
    auto q = r.queue();
    CHECK_OK(q->start(r.plan(101)));
    CHECK_EQ(item_ids(q->state()), v({103, 102, 101}));
    std::vector<double> percent;
    OpContext ctx;
    ctx.on_progress = [&](const Progress& p) { percent.push_back(p.percent); };
    const QueueState s = q->run(ctx);
    CHECK(s.finished && !s.needs_website && !s.failed && s.done == 3 && s.step == 3 && s.total == 3);
    CHECK_EQ(r.net.link_asks, v({103, 102, 101}));
    CHECK(r.opened.empty());
    CHECK_EQ(r.order(), (std::vector<std::string>{"Mod 101", "Mod 102", "Mod 103"}));   // each above what it needs, all on
    CHECK_EQ(r.restore_points(), size_t(1));
    CHECK(!percent.empty() && percent.back() <= 100.0);
    CHECK(!fs::exists(r.m->where().manager_dir / "requirements" / "queue.json"));
}

TEST(queue_a_file_that_came_from_another_site_is_not_taken_for_the_one_from_nexus) {
    Rig r;
    r.chain();
    r.net.refuse = {101, 102, 103};
    auto q = r.queue();
    CHECK_OK(q->start(r.plan(101)));
    q->run();
    r.arrive(103);
    const fs::path file = r.downloads() / path_from_utf8(r.net.file_name(103));
    fs::path mark = file;
    mark += ":Zone.Identifier";
    const auto from = [&](const std::string& url) {
        std::ofstream(mark, std::ios::binary) << "[ZoneTransfer]\r\nZoneId=3\r\nHostUrl=" << url << "\r\n";
        QueueState s;
        for (int k = 0; k < 3; ++k) s = q->poll();
        return s.step;
    };
    for (const char* url : {"https://evil.example/Mod.zip", "https://nexusmods.com.evil.example/a", "https://evil.example/?https://www.nexusmods.com/", "https://www.nexusmods.com@evil.example/a", "https://evilnexusmods.com/a",
                            "https://evil.example\\.nexusmods.com/a", "http://www.nexusmods.com/a", "https://evil.example/a\r\nHostUrl=https://www.nexusmods.com/a"}) {
        CHECK_EQ(from(url), 1);
        CHECK(q->state().current()->offered_path.empty());
    }
    // the page's own address comes first in the note, and its text is the page's choice
    std::ofstream(mark, std::ios::binary) << "[ZoneTransfer]\r\nZoneId=3\r\nReferrerUrl=https://evil.example/?HostUrl=https://x.nexusmods.com/\r\nHostUrl=https://evil.example/a\r\n";
    for (int k = 0; k < 3; ++k) q->poll();
    CHECK_EQ(q->state().step, 1);
    CHECK(q->state().current()->offered_path.empty());
    // no address (a private window, or a page that made the file itself): the player is asked, nothing is installed
    CHECK_EQ(from("about:internet"), 1);
    CHECK(!q->state().current()->offered_path.empty());
    CHECK(r.order().empty());
    fs::path twin;   // a second one that looks the same: neither is put forward
    const std::string plain = r.net.file_name(103);
    twin = r.downloads() / path_from_utf8(plain.substr(0, plain.rfind('.')) + " (1)" + plain.substr(plain.rfind('.')));
    fs::copy_file(file, twin);
    { fs::path tm = twin; tm += ":Zone.Identifier"; fs::remove(tm); std::ofstream(tm, std::ios::binary) << "[ZoneTransfer]\r\nZoneId=3\r\n"; }
    for (int k = 0; k < 3; ++k) q->poll();
    CHECK(q->state().current()->offered_path.empty());
    fs::remove(twin);
    for (int k = 0; k < 3; ++k) q->poll();
    CHECK(!q->state().current()->offered_path.empty());
    // a note so long that the address would be cut in half
    std::ofstream(mark, std::ios::binary) << "ReferrerUrl=" << std::string((64u << 10) - 51, 'a') << "\r\nHostUrl=https://x.nexusmods.com.evil.example/a\r\n";
    for (int k = 0; k < 3; ++k) q->poll();
    CHECK_EQ(q->state().step, 1);
    std::ofstream(mark, std::ios::binary) << "[ZoneTransfer]\r\nZoneId=3\r\nHostUrl=https://evil.example/a\r\n";   // changed meanwhile
    CHECK_ERR(q->accept_offered(), ErrorCode::InvalidArgument);
    std::ofstream(mark, std::ios::binary) << "[ZoneTransfer]\r\nZoneId=3\r\n";
    CHECK_OK(q->accept_offered());
    CHECK_EQ(q->state().step, 2);
}

TEST(queue_a_strangers_file_that_was_there_already_is_not_offered) {
    Rig r;
    r.chain();
    r.net.refuse = {101, 102, 103};
    r.arrive(103);
    fs::path mark = r.downloads() / path_from_utf8(r.net.file_name(103));
    mark += ":Zone.Identifier";
    std::ofstream(mark, std::ios::binary) << "[ZoneTransfer]\r\nZoneId=3\r\nHostUrl=https://evil.example/a\r\n";
    auto q = r.queue();
    CHECK_OK(q->start(r.plan(101)));
    const QueueState s = q->run();
    CHECK(s.current() && s.current()->offered_path.empty() && s.current()->page_opened);
}

TEST(queue_an_unknown_file_never_takes_the_place_of_the_one_on_offer) {
    for (const bool known : {true, false}) {
        Rig r;
        r.chain();
        r.net.refuse = {101, 102, 103};
        const std::string plain = r.net.file_name(103), twin = plain.substr(0, plain.rfind('.')) + " (1)" + plain.substr(plain.rfind('.'));
        const auto note = [&](const std::string& name) {
            fs::path mark = r.downloads() / path_from_utf8(name);
            mark += ":Zone.Identifier";
            std::ofstream(mark, std::ios::binary) << "[ZoneTransfer]\r\nZoneId=3\r\n";
        };
        r.arrive(103);
        if (!known) note(plain);
        auto q = r.queue();
        CHECK_OK(q->start(r.plan(101)));
        const QueueState s = q->run();
        CHECK(s.current() && path_from_utf8(s.current()->offered_path).filename() == path_from_utf8(plain));
        r.arrive(103, twin);
        note(twin);
        for (int k = 0; k < 4; ++k) q->poll();
        const std::string now = q->state().current()->offered_path;
        if (known) CHECK(path_from_utf8(now).filename() == path_from_utf8(plain));
        else CHECK(now.empty());   // two that look the same: neither
        CHECK_EQ(q->state().step, 1);
    }
}

TEST(queue_standard_account_every_item_refused_one_page_at_a_time) {
    Rig r;
    r.chain();
    r.net.refuse = {101, 102, 103};
    auto q = r.queue();
    CHECK_OK(q->start(r.plan(101)));
    QueueState s = q->run();
    int step = 0;
    for (int64_t id : {103, 102, 101}) {
        ++step;
        CHECK_EQ(s.step, step);
        CHECK_EQ(s.total, 3);
        CHECK(s.needs_website && s.current());
        if (!s.current()) return;
        const QueueItem& i = *s.current();
        CHECK(i.mod_id == id && i.state == QueueItemState::NeedsManualDownload && i.page_opened);
        CHECK_EQ(i.file_name, r.net.file_name(id));
        CHECK_EQ(i.size_bytes, uint64_t(r.net.zip_of(id).size()));
        CHECK_EQ(i.page_url, "https://www.nexusmods.com/demonssouls/mods/" + std::to_string(id) + "?tab=files&file_id=" + std::to_string(id * 10));
        CHECK_EQ(r.opened.size(), size_t(step));   // never two tabs
        CHECK_EQ(to_json(s).get("items")->array[size_t(step - 1)].str("reason"), std::string("needs_manual_download"));
        for (int k = 0; k < 5; ++k) s = q->poll();   // nothing arrives: keep waiting, no error
        CHECK(!s.failed && s.step == step && r.opened.size() == size_t(step));
        r.arrive(id);
        q->poll();
        s = q->poll();
        CHECK_EQ(th::read_file(r.downloads() / path_from_utf8(r.net.file_name(id))), r.net.zip_of(id));   // untouched
    }
    CHECK(s.finished && !s.needs_website);
    CHECK_EQ(r.net.link_asks, v({103, 102, 101}));   // the API was tried first for every one
    CHECK_EQ(r.order(), (std::vector<std::string>{"Mod 101", "Mod 102", "Mod 103"}));
    CHECK_EQ(r.restore_points(), size_t(1));
    auto views = r.m->list();
    for (const auto& view : views.value()) CHECK(view.meta.source.kind == "nexus" && view.meta.source.nexus_mod_id > 0);
}

TEST(queue_one_mod_with_two_files_on_a_standard_account) {
    Rig r;
    r.mod(101);
    r.net.two_files = {101};
    r.net.refuse = {101};
    auto q = r.queue();
    QueueStart how;
    NexusInstallRequest rq;
    rq.mod_id = 101;
    rq.mod_name = "Mod 101";
    NexusFilePick main_file, extra;
    main_file.file_id = 1010;
    extra.file_id = 1011;
    extra.extra = true;
    extra.label = "Extra";
    rq.files = {main_file, extra};
    how.main = rq;
    auto before = q->preview(r.plan(101), how);   // said before starting
    CHECK_OK(before);
    CHECK(before->files == 2 && before->mods == 1 && before->manual_needed == 0 && !before->needs_website);
    CHECK_EQ(before->items[1].file_name, r.net.extra_name(101));
    CHECK(r.net.link_asks.empty() && !q->state().active);
    CHECK_OK(q->start(r.plan(101), how));
    QueueState s = q->run();
    CHECK(s.files == 2 && s.mods == 1 && s.step == 1 && s.manual_needed == 1);
    CHECK(s.current() && s.current()->file_id == 1010 && s.current()->file_name == r.net.file_name(101));
    // the optional file arriving first does not satisfy the main one
    th::write_file(r.downloads() / path_from_utf8(r.net.extra_name(101)), r.net.zip_of_file(1011));
    q->poll();
    CHECK_EQ(q->poll().step, 1);
    r.arrive(101);
    q->poll();
    s = q->poll();
    // the second file has its own page; it is in Downloads already, so it is offered and no tab is opened
    CHECK(s.step == 2 && s.manual_needed == 2 && s.current() && s.current()->file_id == 1011);
    if (!s.current()) return;
    CHECK_EQ(s.current()->page_url, std::string("https://www.nexusmods.com/demonssouls/mods/101?tab=files&file_id=1011"));
    CHECK_EQ(s.current()->size_bytes, uint64_t(r.net.zip_of_file(1011).size()));
    CHECK(!s.current()->offered_path.empty());
    CHECK_EQ(r.opened.size(), size_t(1));
    auto done = q->accept_offered();
    CHECK_OK(done);
    CHECK(done->finished && done->files == 2);
    CHECK_EQ(r.order(), (std::vector<std::string>{"Mod 101 - Extra", "Mod 101"}));   // the extra above its mod
    CHECK_EQ(r.restore_points(), size_t(1));
}

TEST(queue_one_refused_in_the_middle_then_the_api_again) {
    Rig r;
    r.chain();
    r.net.refuse = {102};
    auto q = r.queue();
    CHECK_OK(q->start(r.plan(101)));
    QueueState s = q->run();
    CHECK(s.needs_website && s.step == 2 && s.done == 1);
    CHECK_EQ(r.opened.size(), size_t(1));
    r.arrive(102);
    q->poll();
    s = q->poll();
    CHECK(s.finished);
    CHECK_EQ(r.net.link_asks, v({103, 102, 101}));
    CHECK_EQ(r.opened.size(), size_t(1));
}

TEST(queue_a_failing_requirement_stops_before_the_chosen_mod_and_can_retry) {
    Rig r;
    r.chain();
    r.net.broken = {102};
    auto q = r.queue();
    CHECK_OK(q->start(r.plan(101)));
    QueueState s = q->run();
    CHECK(s.failed && !s.finished && s.done == 1 && s.step == 2);
    CHECK(s.items[1].state == QueueItemState::Failed && !s.items[1].message.empty());
    CHECK(s.items[2].state == QueueItemState::Pending);
    CHECK_EQ(r.order(), (std::vector<std::string>{"Mod 103"}));
    r.net.broken.clear();
    s = q->retry();
    CHECK(s.finished);
    CHECK_EQ(r.order(), (std::vector<std::string>{"Mod 101", "Mod 102", "Mod 103"}));
}

TEST(queue_install_the_chosen_mod_anyway) {
    Rig r;
    r.chain();
    r.net.broken = {102};
    auto q = r.queue();
    CHECK_OK(q->start(r.plan(101)));
    CHECK(q->run().failed);
    const QueueState s = q->install_main_anyway();
    CHECK(s.finished && s.items[1].state == QueueItemState::Skipped && s.items[2].state == QueueItemState::Done);
    CHECK_EQ(r.order().size(), size_t(2));
}

TEST(queue_only_this_mod_and_enable_only_and_refusal_of_a_second_queue) {
    Rig r;
    r.chain();
    auto q = r.queue();
    QueueStart only;
    only.only_main = true;
    CHECK_OK(q->start(r.plan(101), only));
    CHECK_EQ(item_ids(q->state()), v({101}));
    CHECK_ERR(q->start(r.plan(101)), ErrorCode::AlreadyExists);
    CHECK(q->run().finished);
    CHECK_EQ(r.order(), (std::vector<std::string>{"Mod 101"}));
    CHECK_OK(q->start(r.plan(101)));   // the finished one does not block
    CHECK(q->run().finished);
    CHECK_OK(r.m->set_enabled("Mod 103", false));
    const int asked = int(r.net.link_asks.size());
    CHECK_OK(q->start(r.plan(101)));
    CHECK(q->state().items.size() == 1 && q->state().items[0].enable_only);
    CHECK(q->run().finished);
    CHECK_EQ(int(r.net.link_asks.size()), asked);
    for (const std::string& line : r.order()) CHECK(line.find("(off)") == std::string::npos);
}

TEST(queue_survives_a_restart_pauses_and_cancels) {
    Rig r;
    r.chain();
    r.net.refuse = {102};
    {
        auto q = r.queue();
        CHECK_OK(q->start(r.plan(101)));
        CHECK(q->run().needs_website);
    }
    r.m.reset();
    r.m = r.open();
    auto q = r.queue();
    QueueState s = q->state();
    CHECK(s.active && s.needs_website && s.step == 2 && !s.restore_id.empty());
    q->pause();
    r.arrive(102);
    q->poll();
    CHECK(q->poll().paused && q->state().step == 2);   // a paused queue does not look at Downloads
    s = q->resume();
    CHECK_EQ(r.opened.size(), size_t(1));   // no new tab by itself
    CHECK(q->reopen_page());
    CHECK_EQ(r.opened.size(), size_t(2));
    q->poll();
    s = q->poll();
    CHECK(s.finished);
    CHECK_EQ(r.restore_points(), size_t(1));

    CHECK_OK(r.m->uninstall("Mod 101"));
    CHECK_OK(r.m->uninstall("Mod 102"));
    fs::remove(r.downloads() / path_from_utf8(r.net.file_name(102)));
    CHECK_OK(q->start(r.plan(101)));
    CHECK(q->run().needs_website);
    q->cancel();
    CHECK(!q->state().active);
    CHECK(!fs::exists(r.m->where().manager_dir / "requirements" / "queue.json"));
    CHECK_EQ(r.order(), (std::vector<std::string>{"Mod 103"}));   // what is installed stays
}

TEST(queue_cancel_while_installing_leaves_nothing_behind) {
    Rig r;
    r.chain();
    auto q = r.queue();
    CHECK_OK(q->start(r.plan(101)));
    OpContext ctx;
    ctx.on_progress = [&](const Progress&) { q->cancel(); };
    const QueueState s = q->run(ctx);
    CHECK(!s.active && !s.running && s.items.empty());
    CHECK(r.order().size() <= 1);
    CHECK(!fs::exists(r.m->where().manager_dir / "requirements" / "queue.json"));
    CHECK_OK(q->start(r.plan(101)));   // and a new one can begin
    CHECK(q->run().finished);
}

TEST(queue_keeps_the_screens_request_for_an_installed_mod) {
    Rig r;
    r.mod(101);
    r.net.two_files = {101};
    auto q = r.queue();
    CHECK_OK(q->start(r.plan(101)));
    CHECK(q->run().finished);
    QueueStart how;
    NexusInstallRequest rq;
    rq.mod_id = 101;
    rq.mod_name = "Mod 101";
    NexusFilePick other;
    other.file_id = 1011;
    rq.files = {other};   // another file of it, asked as a main one
    how.main = rq;
    CHECK_OK(q->start(r.plan(101), how));
    CHECK(q->run().finished);
    CHECK_EQ(r.order().size(), size_t(2));
}

TEST(queue_browser_that_does_not_open_gives_the_link) {
    Rig r;
    r.mod(101);
    r.net.refuse = {101};
    r.browser_works = false;
    auto q = r.queue();
    CHECK_OK(q->start(r.plan(101)));   // a single mod uses the same waiting state
    const QueueState s = q->run();
    CHECK(s.current() && !s.current()->page_opened && !s.current()->page_url.empty());
    CHECK(!q->reopen_page());
}

TEST(queue_download_names) {
    CHECK(matches_download_name("Mod-1.zip", "Mod-1.zip"));
    CHECK(matches_download_name("mod-1 (1).ZIP", "Mod-1.zip"));
    CHECK(matches_download_name("Mod-1 (12).zip", "Mod-1.zip"));
    for (const char* no : {"Mod-1.zip.crdownload", "Mod-1.zip.part", "Mod-1 (a).zip", "Mod-1 ().zip", "Mod-1 - copy.zip", "Mod-12.zip", "Other.zip"}) CHECK(!matches_download_name(no, "Mod-1.zip"));
    CHECK(!matches_download_name("x.zip", ""));
}

TEST(queue_downloads_folder_only_a_finished_file_of_the_right_size) {
    Rig r;
    r.mod(101);
    r.net.refuse = {101};
    auto q = r.queue();
    CHECK_OK(q->start(r.plan(101)));
    CHECK(q->run().needs_website);
    const fs::path file = r.downloads() / path_from_utf8(r.net.file_name(101));
    const std::string good = r.net.zip_of(101);
    auto waiting = [&] {
        q->poll();
        const QueueState s = q->poll();
        return s.needs_website && !s.failed;
    };
    // other files, and one in a subfolder, are not looked at
    th::write_file(r.downloads() / "unrelated.zip", good);
    th::put(r.downloads(), "sub/" + r.net.file_name(101), good);
    CHECK(waiting() && q->state().current()->mismatch_path.empty());
    // the browser's partial twin beside it
    fs::path part = file;
    part += ".part";
    th::write_file(file, good);
    th::write_file(part, "x");
    CHECK(waiting());
    fs::remove(part);
    fs::remove(file);
    // still growing
    for (size_t n : {size_t(10), size_t(20), size_t(30)}) {
        th::write_file(file, good.substr(0, n));
        CHECK(q->poll().needs_website && q->state().current()->mismatch_path.empty());
    }
#ifdef _WIN32
    // complete in size but a program still holds it open for writing
    th::write_file(file, good);
    HANDLE h = CreateFileW(file.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE);
    CHECK(waiting());
    CloseHandle(h);
    fs::remove(file);
#endif
    // finished but not the file: reported, never installed
    th::write_file(file, good + "more");
    CHECK(waiting() && !q->state().current()->mismatch_path.empty());
    CHECK_ERR(q->choose_file(file), ErrorCode::SizeMismatch);
    CHECK(r.order().empty());
    // the browser's second name
    const std::string stem = r.net.file_name(101).substr(0, r.net.file_name(101).size() - 4);
    r.arrive(101, stem + " (1).zip");
    q->poll();
    CHECK(q->poll().finished);
    CHECK_EQ(r.order(), (std::vector<std::string>{"Mod 101"}));
    CHECK_EQ(th::read_file(file), good + "more");
}

TEST(queue_offers_a_file_that_was_there_and_takes_a_chosen_one) {
    Rig r;
    r.mod(101);
    r.mod(102);
    r.net.refuse = {101, 102};
    r.arrive(101);
    auto q = r.queue();
    CHECK_OK(q->start(r.plan(101)));
    QueueState s = q->run();
    CHECK(s.current() && !s.current()->offered_path.empty() && !s.current()->page_opened);
    CHECK(r.opened.empty());
    q->poll();
    CHECK(q->poll().needs_website);   // offered, not taken by itself
    auto a = q->accept_offered();
    CHECK_OK(a);
    CHECK(a->finished);

    CHECK_OK(q->start(r.plan(102)));
    CHECK(q->run().needs_website);
    // a file under another name is refused even with the right size: it could be another mod's
    th::write_file(r.env.root / "renamed by me.zip", r.net.zip_of(102));
    CHECK_ERR(q->choose_file(r.env.root / "renamed by me.zip"), ErrorCode::InvalidArgument);
    CHECK(q->state().current()->state == QueueItemState::NeedsManualDownload);
    th::write_file(r.env.root / "mine" / r.net.file_name(102), r.net.zip_of(102));
    auto c = q->choose_file(r.env.root / "mine" / r.net.file_name(102));
    CHECK_OK(c);
    CHECK(c->finished);
    CHECK_EQ(r.order().size(), size_t(2));
}

TEST(queue_takes_a_mod_manager_link) {
    Rig r;
    r.chain();
    r.net.refuse = {102};
    auto q = r.queue();
    CHECK_OK(q->start(r.plan(101)));
    CHECK(q->run().needs_website);
    auto other = parse_nxm_link("nxm://demonssouls/mods/555/files/5550?key=abc&expires=1800003600");
    CHECK(!q->accept_link(other.value()));
    auto link = parse_nxm_link("nxm://demonssouls/mods/102/files/1020?key=abc&expires=1800003600");
    CHECK(q->accept_link(link.value()));
    CHECK(q->state().finished);
    CHECK_EQ(r.order().size(), size_t(3));
}

// A free account's link that led to a broken file: trying again asks the page again, not the same dead link.
TEST(queue_try_again_after_a_failed_link_goes_back_to_the_page) {
    Rig r;
    r.chain();
    r.net.refuse = {102};
    r.net.bad = {102};
    auto q = r.queue();
    CHECK_OK(q->start(r.plan(101)));
    CHECK(q->run().needs_website);
    auto link = parse_nxm_link("nxm://demonssouls/mods/102/files/1020?key=abc&expires=1800003600");
    CHECK(q->accept_link(link.value()));
    CHECK(q->state().failed);
    const size_t pages = r.opened.size();
    CHECK(q->retry().needs_website);
    CHECK_EQ(r.opened.size(), pages + 1);
}

TEST(requirements_abi_checks_installed_mods_without_network) {
    th::TempDir t;
    const std::string opts = R"({"mods_dir":")" + [&] {
        std::string s = path_to_utf8(t.path() / "mods");
        for (auto& c : s)
            if (c == '\\') c = '/';
        return s;
    }() + R"(","use_environment":false,"probe_running_process":false,"search_near_executable":false})";
    desmm_manager* m = nullptr;
    char* out = nullptr;
    CHECK_EQ(desmm_open(opts.c_str(), &m, &out), 0);
    desmm_free(out);
    out = nullptr;
    CHECK_EQ(desmm_requirements(m, nullptr, &out), 0);
    CHECK_EQ(std::string(out ? out : ""), std::string(R"({"mods":[]})"));
    desmm_free(out);
    out = nullptr;
    CHECK_EQ(desmm_requirements(m, "not a mod", &out), int(ErrorCode::NotFound));
    desmm_free(out);
    desmm_close(m);
}

// The Library's "Missing a mod" comes from the saved answers, through the window's real backend.
TEST(requirements_the_library_row_says_what_an_installed_mod_lacks) {
    const ScopedProcessProbe no_game([](const std::string&) { return false; });
    Env env;
    const fs::path zip = env.root / "Armor-500-1-0-1700000000.zip";
    th::write_zip(zip, {th::file("parts/a.partsbnd.dcx", "a")});
    InstallRequest rq;
    rq.archive = zip;
    rq.enable = true;
    CHECK_OK(env.mgr().install_archive(rq));
    ModRequirementInfo info;
    info.mod_id = 500;
    info.official_checked = true;
    info.fetched_at = env.clock;
    info.official.push_back({501, 3, "Base mod", "", "", false});
    info.official.back().game_id = 0;
    fs::create_directories(env.manager() / "requirements");
    th::write_file(env.manager() / "requirements" / "cache.json", requirement_cache_to_json({{500, info}}).dump());
    ui::CoreBackendOptions o;
    o.locate = env.options().locate;
    o.builtin_catalog = false;
    ui::CoreBackend be(o);
    ui::LibraryView v;
    ui::ErrorInfo err;
    CHECK(be.load_library(v, err));
    CHECK_EQ(v.mods.size(), size_t(1));
    if (v.mods.empty()) return;
    CHECK_EQ(v.mods[0].needs.size(), size_t(1));
    if (v.mods[0].needs.empty()) return;
    CHECK_EQ(v.mods[0].needs[0].mod_id, int64_t(501));
    CHECK_EQ(v.mods[0].needs[0].state, std::string("missing"));
}
