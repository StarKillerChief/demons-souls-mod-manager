// SPDX-License-Identifier: MIT
// Nexus Mods: parsers, the client (headers, cache, rate limits, download links), signing in, installing and updating Nexus
// files, nxm links, the protocol registration, the mailbox and the browser sign-in. Everything goes through a mock HTTP client
// and a mock socket: no network, no real key, no change to the real nxm handler. The answers are synthetic and shaped like the
// ones documented at api.nexusmods.com (v1 and v3), see docs/nexus.md.
#include <chrono>
#include <ctime>
#include <future>

#include "desmm/desmm.h"
#include "desmm/json.hpp"
#include "desmm/nexus.hpp"
#include "desmm/despatcher.hpp"
#include "desmm/sha256.hpp"
#include "helpers.hpp"
#include "mock_net.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

using namespace desmm;
using th::Env;
using th::file;
using th::MockHttp;
using th::Route;

namespace {

const char* kKey = "TESTKEY-0123456789-abcdefghijklmnop";
const std::string kV1 = "https://api.nexusmods.com/v1";
const std::string kV3 = "https://api.nexusmods.com/v3";
const std::string kGame = "demonssouls";

std::string iso(int64_t t) {
    std::time_t tt = std::time_t(t);
    std::tm tm{};
    gmtime_s(&tm, &tt);
    char b[40];
    std::strftime(b, sizeof b, "%Y-%m-%dT%H:%M:%S+00:00", &tm);
    return b;
}

std::string header_of(const HttpRequest& r, const std::string& name) {
    for (const auto& [k, v] : r.headers)
        if (ascii_lower(k) == ascii_lower(name)) return v;
    return {};
}

std::string search_json(const std::string& mods, int total = 2) {
    return R"({"data":{"mods":[)" + mods + R"(]},"meta":{"page":1,"page_size":20,"total_count":)" + std::to_string(total) + R"(,"type":"page"}})";
}

std::string summary_json(int id, const std::string& name, bool vortex = false, const std::string& thumb = "https://staticdelivery.nexusmods.com/mods/2952/images/thumbnails/1/t.jpeg") {
    return R"({"id":"1267874345)" + std::to_string(7000 + id) + R"(","game_scoped_id":")" + std::to_string(id) + R"(","game":{"id":"2952","domain_name":"demonssouls","name":"Demon's Souls"},"name":")" + name +
           R"(","summary":"A made-up mod.","version":"1.2","author":{"id":"5","name":"someone"},"category":{"id":"4","name":"Visuals and Graphics"},"thumbnail_url":")" + thumb +
           R"(","blurred_thumbnail_url":"https://images.nexusmods.com/b.jpeg","endorsements":12,"downloads":3456,"unique_downloads":3000,"file_size_kilobytes":208,"created_at":"2019-09-18T19:08:20Z","updated_at":"2020-05-04T05:30:45Z","adult":false,"supports_vortex":)" +
           (vortex ? "true" : "false") + "}";
}

std::string mod_json(int id, const std::string& name, const std::string& description = "[b]Bold[/b] text\\n[list][*]one[*]two[/list][img]https://x.invalid/a.png[/img]") {
    return R"({"data":{"id":"1267874345)" + std::to_string(7000 + id) + R"(","game_scoped_id":")" + std::to_string(id) + R"(","game_id":"2952","name":")" + name + R"(","description":")" + description +
           R"(","version":"1.2","author":"someone","adult_content":false,"uploader":{"id":"5","name":"uploader"},"category":{"id":"4","name":"Visuals"},"stats":{"downloads":99,"unique_downloads":90,"views":500,"endorsements":7},"tags":[],"status":"published","primary_image":{"url":"https://staticdelivery.nexusmods.com/p.jpeg","thumbnail_url":"https://staticdelivery.nexusmods.com/pt.jpeg","large_thumbnail_url":"https://staticdelivery.nexusmods.com/pl.jpeg","blurred_thumbnail_url":"b","blurred_large_thumbnail_url":"b"},"gallery_images":[{"id":"1","title":"","url":"u","thumbnail_url":"https://staticdelivery.nexusmods.com/g1.jpeg","large_thumbnail_url":"l","blurred_thumbnail_url":"b","blurred_large_thumbnail_url":"b"}],"main_file_version":{"id":"9","game_scoped_id":"1001","is_primary":true,"supports_mod_managers":true,"count":1}}})";
}

struct F {
    int64_t id;
    std::string name, file_name, version, category;
    bool primary = false;
    uint64_t size = 100;
};

std::string files_json(const std::vector<F>& fs_, const std::vector<std::pair<int64_t, int64_t>>& updates = {}) {
    std::string a;
    for (size_t i = 0; i < fs_.size(); ++i) {
        const F& f = fs_[i];
        a += std::string(i ? "," : "") + R"({"id":[)" + std::to_string(f.id) + R"(,2952],"uid":1,"file_id":)" + std::to_string(f.id) + R"(,"name":")" + f.name + R"(","version":")" + f.version + R"(","category_id":1,"category_name":")" + f.category +
             R"(","is_primary":)" + (f.primary ? "true" : "false") + R"(,"size":1,"file_name":")" + f.file_name + R"(","uploaded_timestamp":1700000000,"mod_version":")" + f.version + R"(","description":"<p>About &amp; more</p>","size_kb":1,"size_in_bytes":)" +
             std::to_string(f.size) + "}";
    }
    std::string u;
    for (size_t i = 0; i < updates.size(); ++i) u += std::string(i ? "," : "") + R"({"old_file_id":)" + std::to_string(updates[i].first) + R"(,"new_file_id":)" + std::to_string(updates[i].second) + "}";
    return R"({"files":[)" + a + R"(],"file_updates":[)" + u + "]}";
}

std::string link_json(const std::string& url) { return R"([{"name":"Nexus CDN","short_name":"Nexus CDN","URI":")" + url + R"("}])"; }

std::string user_json(bool premium = false) { return std::string(R"({"user_id":77,"key":"x","name":"Tester","is_premium":)") + (premium ? "true" : "false") + R"(,"is_supporter":false,"email":"t@example.invalid","profile_url":"https://x.invalid"})"; }

std::string files_url(int mod) { return kV1 + "/games/" + kGame + "/mods/" + std::to_string(mod) + "/files.json"; }
std::string link_url(int mod, int file, const std::string& query = "") { return kV1 + "/games/" + kGame + "/mods/" + std::to_string(mod) + "/files/" + std::to_string(file) + "/download_link.json" + query; }
std::string cdn_url(int mod, int file) { return "https://cf-files.nexusmods.com/cdn/2952/" + std::to_string(mod) + "/f" + std::to_string(file) + ".zip?expires=1"; }

struct Client {
    MockHttp http;
    MemoryKeyStore keys;
    int64_t now = 1800000000;
    std::vector<int> sleeps;
    th::TempDir tmp;
    std::unique_ptr<NexusClient> c;
    explicit Client(bool signed_in = true) {
        if (signed_in) keys.save(kKey);
        NexusClientOptions o;
        o.http = &http;
        o.keys = &keys;
        o.cache_dir = tmp.path() / "cache" / "nexus";
        o.app_version = "9.8.7";
        o.clock = [this] { return now; };
        o.sleep = [this](int ms) { sleeps.push_back(ms); };
        c = std::make_unique<NexusClient>(o);
    }
};

}  // namespace

// ------------------------------------------------------------------------------------------------------ small parsers

TEST(nexus_nxm_links_are_parsed_strictly) {
    auto ok = parse_nxm_link("nxm://demonssouls/mods/91/files/1234?key=AbC-123_x&expires=1800003600&user_id=77");
    CHECK_OK(ok);
    CHECK_EQ(ok->game, kGame);
    CHECK_EQ(ok->mod_id, int64_t(91));
    CHECK_EQ(ok->file_id, int64_t(1234));
    CHECK_EQ(ok->key, std::string("AbC-123_x"));
    CHECK_EQ(ok->expires, int64_t(1800003600));
    CHECK_EQ(ok->user_id, int64_t(77));
    CHECK(ok->has_key());
    CHECK_OK(parse_nxm_link("NXM://DemonsSouls/mods/1/files/2"));   // no key: valid link, no download key
    CHECK(!parse_nxm_link("nxm://demonssouls/mods/1/files/2").value().has_key());
    for (const char* bad : {"", "https://demonssouls/mods/1/files/2", "nxm://demonssouls/mods/1", "nxm://demonssouls/mods/x/files/2", "nxm://demonssouls/mods/1/files/2/extra",
                            "nxm://demonssouls/collections/abc/revisions/3", "nxm://oauth/callback?code=1", "nxm://demonssouls/mods/1/files/2?key=a b&expires=1",
                            "nxm://demonssouls/mods/1/files/2?key=a%20b&expires=1", "nxm://demonssouls/mods/1/files/2?expires=12x", "nxm:///mods/1/files/2", "nxm://de mons/mods/1/files/2",
                            "nxm://demonssouls/mods/0/files/2"})
        CHECK_ERR(parse_nxm_link(bad), ErrorCode::InvalidArgument);
    CHECK_ERR(parse_nxm_link("nxm://demonssouls/mods/1/files/2?key=" + std::string(300, 'a') + "&expires=1"), ErrorCode::InvalidArgument);
    CHECK_ERR(parse_nxm_link("nxm://x/" + std::string(3000, 'a')), ErrorCode::InvalidArgument);
}

TEST(nexus_page_addresses_and_file_name_guesses) {
    CHECK_EQ(nexus_mod_page(91), std::string("https://www.nexusmods.com/demonssouls/mods/91"));
    CHECK_EQ(nexus_mod_page(91, 1234), std::string("https://www.nexusmods.com/demonssouls/mods/91?tab=files&file_id=1234"));
    CHECK_EQ(parse_nexus_mod_url("https://www.nexusmods.com/demonssouls/mods/91").value(), int64_t(91));
    CHECK_EQ(parse_nexus_mod_url("https://www.nexusmods.com/demonssouls/mods/91?tab=files").value(), int64_t(91));
    CHECK_EQ(parse_nexus_mod_url("nexusmods.com/DemonsSouls/mods/7/").value(), int64_t(7));
    CHECK_EQ(parse_nexus_mod_url("  42 ").value(), int64_t(42));
    CHECK(!parse_nexus_mod_url("https://www.nexusmods.com/skyrim/mods/91"));
    CHECK(!parse_nexus_mod_url("https://evil.invalid/demonssouls/mods/91"));
    CHECK(!parse_nexus_mod_url("https://www.nexusmods.com/demonssouls/mods/91x"));
    CHECK(!parse_nexus_mod_url("0"));
    CHECK(!parse_nexus_mod_url(""));
    CHECK_EQ(guess_mod_id_from_file_name("Cool Fog-91-1-0-1700000000.zip"), int64_t(91));
    CHECK_EQ(guess_mod_id_from_file_name("Cool-Fog-91-2-1-3-1700000000.zip"), int64_t(91));
    CHECK_EQ(guess_mod_id_from_file_name("fog.zip"), int64_t(0));
    CHECK_EQ(guess_mod_id_from_file_name("Fog-v2.zip"), int64_t(0));
}

TEST(nexus_markup_becomes_plain_text) {
    CHECK_EQ(markup_to_text("[b]Bold[/b] and [url=https://x.invalid]a link[/url]"), std::string("Bold and a link"));
    CHECK_EQ(markup_to_text("a[img]https://x.invalid/a.png[/img]b"), std::string("ab"));
    CHECK_EQ(markup_to_text("[list][*]one[*]two[/list]"), std::string("- one\n- two"));
    CHECK_EQ(markup_to_text("<p>x &amp; y</p><p>z</p>"), std::string("x & y\nz"));
    CHECK_EQ(markup_to_text("BLES00932&#92;PS3 &#x41;&#233; &#; &#8364;"), std::string("BLES00932\\PS3 A\xC3\xA9 &#; \xE2\x82\xAC"));
    CHECK_EQ(markup_to_text("Needs [1.0] or newer"), std::string("Needs [1.0] or newer"));   // not a tag
    CHECK_EQ(markup_to_text("1 < 2 and 3 > 2"), std::string("1 < 2 and 3 > 2"));
}

TEST(nexus_answers_are_parsed_like_the_documented_shapes) {
    auto s = parse_nexus_search(search_json(summary_json(11, "Fog") + "," + summary_json(12, "Icons", true)));
    CHECK_OK(s);
    CHECK_EQ(s->mods.size(), size_t(2));
    CHECK_EQ(s->mods[0].mod_id, int64_t(11));
    CHECK_EQ(s->mods[0].name, std::string("Fog"));
    CHECK_EQ(s->mods[0].author, std::string("someone"));
    CHECK_EQ(s->mods[0].category, std::string("Visuals and Graphics"));
    CHECK_EQ(s->mods[0].downloads, uint64_t(3456));
    CHECK_EQ(s->mods[0].size_kb, uint64_t(208));
    CHECK(!s->mods[0].supports_manager);
    CHECK(s->mods[1].supports_manager);
    CHECK_EQ(s->total, int64_t(2));
    CHECK_ERR(parse_nexus_search("{}"), ErrorCode::NexusBadAnswer);
    CHECK_ERR(parse_nexus_search("nope"), ErrorCode::NexusBadAnswer);

    auto m = parse_nexus_mod(mod_json(91, "Cool Fog"));
    CHECK_OK(m);
    CHECK_EQ(m->info.mod_id, int64_t(91));
    CHECK_EQ(m->info.author, std::string("someone"));
    CHECK(m->info.supports_manager);
    CHECK_EQ(m->info.thumbnail_url, std::string("https://staticdelivery.nexusmods.com/pl.jpeg"));
    CHECK_EQ(m->gallery.size(), size_t(1));
    CHECK_EQ(m->description, std::string("Bold text\n\n- one\n- two"));
    CHECK_EQ(m->page_url, nexus_mod_page(91));

    auto f = parse_nexus_files(files_json({{1001, "Fog", "fog-91-1-0-1700000000.zip", "1.0", "MAIN", true, 500}, {1002, "Sky", "sky.part1.rar", "1.0", "OPTIONAL"}, {1003, "Fog 1.1", "fog-91-1-1-1700000001.zip", "1.1", "UPDATE"}}, {{1001, 1003}}));
    CHECK_OK(f);
    CHECK_EQ(f->files.size(), size_t(3));
    CHECK_EQ(f->files[0].category, std::string("main"));
    CHECK(f->files[0].is_main());
    CHECK(f->files[0].primary);
    CHECK_EQ(f->files[0].size_bytes, uint64_t(500));
    CHECK(f->files[0].can_open);
    CHECK(!f->files[1].can_open);            // one part of a split archive
    CHECK(!f->files[1].is_main());
    CHECK_EQ(f->files[0].description, std::string("About & more"));
    CHECK_EQ(f->latest_of(1001), int64_t(1003));
    CHECK_EQ(f->latest_of(1002), int64_t(1002));
    CHECK(f->find(1003) != nullptr);
    CHECK(f->find(9) == nullptr);

    auto u = parse_nexus_user(user_json(true));
    CHECK_OK(u);
    CHECK_EQ(u->name, std::string("Tester"));
    CHECK(u->premium);
    CHECK_ERR(parse_nexus_user("[]"), ErrorCode::NexusBadAnswer);
}

// ---------------------------------------------------------------------------------------------------------- the client

TEST(nexus_requests_carry_the_application_headers_and_the_key_only_where_it_belongs) {
    Client t;
    t.http.routes[kV3 + "/mods/search"] = {Route{200, search_json(summary_json(11, "Fog"))}};
    t.http.routes[files_url(91)] = {Route{200, files_json({{1001, "Fog", "f.zip", "1.0", "MAIN", true}})}};
    t.http.routes["https://staticdelivery.nexusmods.com/t.jpg"] = {Route{200, std::string("\xFF\xD8\xFF\xE0", 4) + "jpeg"}};

    NexusSearchQuery q;
    q.text = " fog ";
    q.sort = "updated";
    q.page = 2;
    auto s = t.c->search(q);
    CHECK_OK(s);
    const HttpRequest& r0 = t.http.requests.at(0);
    CHECK_EQ(r0.method, std::string("POST"));
    CHECK_EQ(header_of(r0, "Application-Name"), std::string("Demons Souls Mod Manager"));
    CHECK_EQ(header_of(r0, "Application-Version"), std::string("9.8.7"));
    CHECK(!header_of(r0, "User-Agent").empty());
    CHECK_EQ(header_of(r0, "Content-Type"), std::string("application/json"));
    CHECK_EQ(header_of(r0, "apikey"), std::string());                 // browsing never sends the key
    auto body = Json::parse(r0.body);
    CHECK_OK(body);
    CHECK_EQ(body->get("query")->string, std::string("fog"));
    CHECK_EQ(body->get("filters")->get("games")->array[0].string, kGame);
    CHECK_EQ(body->get("filters")->str("adult"), std::string("exclude"));
    CHECK_EQ(body->get("sort")->str("field"), std::string("updated"));
    CHECK_EQ(body->get("pagination")->int_or("page"), int64_t(2));

    auto f = t.c->files(91);
    CHECK_OK(f);
    const HttpRequest& r1 = t.http.requests.at(1);
    CHECK_EQ(r1.method, std::string("GET"));
    CHECK_EQ(header_of(r1, "apikey"), std::string(kKey));
    CHECK_EQ(header_of(r1, "Application-Name"), std::string("Demons Souls Mod Manager"));

    auto th = t.c->thumbnail("https://staticdelivery.nexusmods.com/t.jpg");
    CHECK_OK(th);
    const HttpRequest& r2 = t.http.requests.at(2);
    CHECK_EQ(header_of(r2, "apikey"), std::string());                 // the picture servers never see it
    CHECK_EQ(header_of(r2, "Application-Name"), std::string());
}

TEST(nexus_a_search_with_no_words_or_odd_values_is_still_a_valid_request) {
    Client t;
    t.http.routes[kV3 + "/mods/search"] = {Route{200, search_json("")}};
    NexusSearchQuery q;
    q.text = "a";               // too short for Nexus: sent without a text filter
    q.sort = "bogus";
    q.page = 500;
    q.page_size = 0;
    CHECK_OK(t.c->search(q));
    auto body = Json::parse(t.http.requests.at(0).body);
    CHECK(body->get("query") == nullptr);
    CHECK_EQ(body->get("sort")->str("field"), std::string("downloads"));
    CHECK_EQ(body->get("pagination")->int_or("page"), int64_t(100));
    CHECK_EQ(body->get("pagination")->int_or("page_size"), int64_t(1));
}

TEST(nexus_answers_are_cached_on_disk_and_a_saved_copy_covers_a_dead_connection) {
    Client t;
    t.http.routes[kV3 + "/mods/search"] = {Route{200, search_json(summary_json(11, "Fog"))}};
    NexusSearchQuery q;
    auto a = t.c->search(q);
    CHECK_OK(a);
    CHECK(!a->from_cache);
    auto b = t.c->search(q);
    CHECK_OK(b);
    CHECK(b->from_cache);
    CHECK_EQ(t.http.requests.size(), size_t(1));                      // the second one never left the PC
    CHECK_EQ(b->mods.size(), size_t(1));

    t.now += 31 * 60;                                                 // past the 30 minutes
    t.http.routes[kV3 + "/mods/search"] = {Route{.status = 200, .network_error = true}};   // the connection is down
    auto c = t.c->search(q);
    CHECK_OK(c);                                                      // the saved copy is used
    CHECK(c->stale);
    CHECK_EQ(c->mods.size(), size_t(1));

    NexusSearchQuery other;
    other.text = "never searched";
    CHECK_ERR(t.c->search(other), ErrorCode::NetworkError);           // nothing saved for this one
}

TEST(nexus_calls_that_need_the_key_stop_before_sending_anything) {
    Client t(false);
    CHECK_ERR(t.c->files(91), ErrorCode::NexusSignInRequired);
    CHECK_ERR(t.c->validate(), ErrorCode::NexusSignInRequired);
    NexusRequest r;
    r.mod_id = 91;
    r.file_id = 1001;
    CHECK_ERR(t.c->resolve(r), ErrorCode::NexusSignInRequired);
    CHECK(!t.c->available());
    CHECK(t.http.requests.empty());
}

TEST(nexus_rate_limit_headers_are_read_and_a_blocked_account_is_left_alone) {
    Client t;
    const int64_t reset = t.now + 1800;
    t.http.routes[files_url(91)] = {Route{200, files_json({{1001, "Fog", "f.zip", "1.0", "MAIN", true}}), true, -1, "", "",
                                          {{"x-rl-hourly-limit", "100"}, {"x-rl-hourly-remaining", "0"}, {"x-rl-hourly-reset", iso(reset)}, {"x-rl-daily-limit", "2500"}, {"x-rl-daily-remaining", "2000"}}}};
    t.http.routes[files_url(92)] = {Route{200, files_json({})}};
    CHECK_OK(t.c->files(91));
    NexusRate r = t.c->rate();
    CHECK_EQ(r.hourly_limit, 100);
    CHECK_EQ(r.hourly_remaining, 0);
    CHECK_EQ(r.daily_limit, 2500);
    CHECK_EQ(r.daily_remaining, 2000);
    CHECK_EQ(r.blocked_until, reset);
    const size_t before = t.http.requests.size();
    auto blocked = t.c->files(92);                                    // the budget is gone: no request, a plain message
    CHECK_ERR(blocked, ErrorCode::NexusRateLimited);
    CHECK_EQ(t.http.requests.size(), before);
    CHECK_EQ(blocked.error().related[0], std::string("1800"));
    CHECK(blocked.error().message.find("30 minutes") != std::string::npos);
    CHECK(t.c->files(91).ok());                                       // a saved answer is still served while blocked
    t.now = reset + 1;
    CHECK_OK(t.c->files(92));                                         // the reset time passed
}

TEST(nexus_a_429_with_a_short_wait_is_waited_out_once_and_a_long_one_is_reported) {
    Client t;
    t.http.routes[files_url(91)] = {Route{429, "slow down", true, -1, "", "", {{"x-rl-hourly-remaining", "0"}, {"x-rl-hourly-reset", iso(t.now + 2)}}},
                                    Route{200, files_json({{1001, "Fog", "f.zip", "1.0", "MAIN", true}})}};
    auto a = t.c->files(91);
    CHECK_OK(a);
    CHECK_EQ(t.http.requests.size(), size_t(2));
    CHECK(std::find(t.sleeps.begin(), t.sleeps.end(), 2000) != t.sleeps.end());   // it waited the time Nexus asked for
    CHECK_EQ(t.c->rate().blocked_until, int64_t(0));

    t.http.routes[files_url(92)] = {Route{429, "slow down", true, -1, "", "", {{"x-rl-hourly-remaining", "0"}, {"x-rl-hourly-reset", iso(t.now + 1200)}}}};
    auto b = t.c->files(92);
    CHECK_ERR(b, ErrorCode::NexusRateLimited);
    CHECK_EQ(b.error().related[0], std::string("1200"));
    CHECK_EQ(t.http.requests.size(), size_t(3));                      // one try, no retry
    CHECK_EQ(t.c->rate().blocked_until, t.now + 1200);
}

TEST(nexus_a_nearly_empty_budget_only_serves_what_the_player_needs_to_download) {
    Client t;
    t.http.routes[files_url(91)] = {Route{200, files_json({}), true, -1, "", "", {{"x-rl-hourly-remaining", "3"}, {"x-rl-daily-remaining", "2000"}}}};
    CHECK_OK(t.c->files(91));
    t.http.routes[files_url(92)] = {Route{200, files_json({})}};
    CHECK_ERR(t.c->files(92), ErrorCode::NexusRateLimited);           // browsing is held back ...
    t.http.routes[link_url(91, 1001)] = {Route{200, link_json("https://cf-files.nexusmods.com/x.zip")}};
    NexusRequest r;
    r.mod_id = 91;
    r.file_id = 1001;
    CHECK_OK(t.c->resolve(r));                                        // ... a download the player asked for is not
}

TEST(nexus_signing_in_checks_the_key_before_keeping_it_and_never_echoes_it) {
    Client t(false);
    CHECK_ERR(t.c->sign_in("short"), ErrorCode::NexusSignInRequired);
    CHECK_ERR(t.c->sign_in("has a space inside the key 123456"), ErrorCode::NexusSignInRequired);
    CHECK(t.http.requests.empty());

    t.http.routes[kV1 + "/users/validate.json"] = {Route{401, "{\"message\":\"Please provide a valid API Key\"}"}};
    auto bad = t.c->sign_in(kKey);
    CHECK_ERR(bad, ErrorCode::NexusSignInRequired);
    CHECK(bad.error().message.find(kKey) == std::string::npos);
    CHECK(bad.error().hint.find(kKey) == std::string::npos);
    CHECK_EQ(t.keys.load().value(), std::string());                   // a refused key is not kept
    CHECK(!t.c->available());

    t.http.routes[kV1 + "/users/validate.json"] = {Route{200, user_json(true)}};
    auto good = t.c->sign_in(std::string("  ") + kKey + "\n");
    CHECK_OK(good);
    CHECK_EQ(good->name, std::string("Tester"));
    CHECK(good->premium);
    CHECK_EQ(t.keys.load().value(), std::string(kKey));               // trimmed, kept
    CHECK(t.c->available());
    CHECK_EQ(header_of(t.http.requests.back(), "apikey"), std::string(kKey));
    CHECK(t.c->user().has_value());

    t.http.routes[files_url(91)] = {Route{200, files_json({})}};
    CHECK_OK(t.c->files(91));
    CHECK_OK(t.c->sign_out());
    CHECK_EQ(t.keys.load().value(), std::string());
    CHECK(!t.c->available());
    CHECK(!t.c->user().has_value());
    CHECK_ERR(t.c->files(91), ErrorCode::NexusSignInRequired);        // and the saved answer is gone too
}

TEST(nexus_a_key_that_nexus_stops_accepting_asks_to_sign_in_again) {
    Client t;
    t.http.routes[files_url(91)] = {Route{401, "{}"}};
    auto r = t.c->files(91);
    CHECK_ERR(r, ErrorCode::NexusSignInRequired);
    CHECK(r.error().message.find(kKey) == std::string::npos);
}

TEST(nexus_download_links_premium_free_and_expired) {
    Client t;
    NexusRequest r;
    r.mod_id = 91;
    r.file_id = 1001;
    // an account that may download through the API (Premium, or a file open for direct download)
    t.http.routes[link_url(91, 1001)] = {Route{200, R"([{"name":"Nexus CDN","short_name":"CDN","URI":"http://insecure.invalid/x.zip"},{"name":"Nexus CDN 2","short_name":"CDN2","URI":"https://cf-files.nexusmods.com/x.zip"}])"}};
    auto ok = t.c->resolve(r);
    CHECK_OK(ok);
    CHECK_EQ(ok->url, std::string("https://cf-files.nexusmods.com/x.zip"));   // an http link is never taken
    CHECK_EQ(header_of(t.http.requests.back(), "apikey"), std::string(kKey));
    CHECK_EQ(header_of(t.http.requests.back(), "Application-Version"), std::string("9.8.7"));

    // a free account without a link from the website
    t.http.routes[link_url(91, 1001)] = {Route{403, "{}"}};
    auto free = t.c->resolve(r);
    CHECK_ERR(free, ErrorCode::NexusNeedsWebsite);
    CHECK(!free.error().hint.empty());

    // with the key and expiry of an nxm link they go on the query, in order
    r.key = "AbC-123_x";
    r.expires = 1800003600;
    t.http.routes[link_url(91, 1001, "?key=AbC-123_x&expires=1800003600")] = {Route{200, link_json("https://cf-files.nexusmods.com/y.zip")}};
    auto keyed = t.c->resolve(r);
    CHECK_OK(keyed);
    CHECK_EQ(keyed->url, std::string("https://cf-files.nexusmods.com/y.zip"));
    // the key is refused or expired
    t.http.routes[link_url(91, 1001, "?key=AbC-123_x&expires=1800003600")] = {Route{410, "{}"}};
    CHECK_ERR(t.c->resolve(r), ErrorCode::NexusLinkExpired);
    t.http.routes[link_url(91, 1001, "?key=AbC-123_x&expires=1800003600")] = {Route{400, "{}"}};
    CHECK_ERR(t.c->resolve(r), ErrorCode::NexusLinkExpired);
    t.http.routes[link_url(91, 1001, "?key=AbC-123_x&expires=1800003600")] = {Route{403, "{}"}};
    CHECK_ERR(t.c->resolve(r), ErrorCode::NexusLinkExpired);
    // gone
    t.http.routes[link_url(91, 1001)] = {Route{404, "{}"}};
    r.key.clear();
    r.expires = 0;
    CHECK_ERR(t.c->resolve(r), ErrorCode::NotFound);
    // a hostile key never reaches the URL
    r.key = "a&b=c";
    r.expires = 5;
    CHECK_ERR(t.c->resolve(r), ErrorCode::InvalidArgument);
    // an answer with no usable link
    r.key.clear();
    r.expires = 0;
    t.http.routes[link_url(91, 1001)] = {Route{200, "[]"}};
    CHECK_ERR(t.c->resolve(r), ErrorCode::NexusBadAnswer);   // not a connection problem: the window must not say "no internet"
}

TEST(nexus_pictures_only_come_from_nexus_servers_and_only_as_jpeg_png_or_webp) {
    Client t;
    const std::string jpg = std::string("\xFF\xD8\xFF\xE0", 4) + "data", png = std::string("\x89PNG\r\n\x1a\n", 8) + "data";
    t.http.routes["https://staticdelivery.nexusmods.com/a.jpeg"] = {Route{200, jpg}};
    t.http.routes["https://images.nexusmods.com/b.png"] = {Route{200, png}};
    t.http.routes["https://staticdelivery.nexusmods.com/c.webp"] = {Route{200, "RIFFxxxxWEBPVP8 "}};
    t.http.routes["https://evil.invalid/d.jpeg"] = {Route{200, jpg}};
    t.http.routes["https://nexusmods.com.evil.invalid/e.jpeg"] = {Route{200, jpg}};
    auto a = t.c->thumbnail("https://staticdelivery.nexusmods.com/a.jpeg");
    CHECK_OK(a);
    CHECK_EQ(a->extension().string(), std::string(".jpg"));
    CHECK_EQ(th::read_file(a.value()), jpg);
    auto again = t.c->thumbnail("https://staticdelivery.nexusmods.com/a.jpeg");
    CHECK_OK(again);
    CHECK_EQ(t.http.requests.size(), size_t(1));                      // downloaded once
    auto b = t.c->thumbnail("https://images.nexusmods.com/b.png");
    CHECK_OK(b);
    CHECK_EQ(b->extension().string(), std::string(".png"));
    auto w = t.c->thumbnail("https://staticdelivery.nexusmods.com/c.webp");   // Nexus's servers send WebP
    CHECK_OK(w);
    CHECK_EQ(w->extension().string(), std::string(".webp"));
    t.http.routes["https://staticdelivery.nexusmods.com/g.gif"] = {Route{200, "GIF89a..."}};
    CHECK_ERR(t.c->thumbnail("https://staticdelivery.nexusmods.com/g.gif"), ErrorCode::Unsupported);
    CHECK_ERR(t.c->thumbnail("https://evil.invalid/d.jpeg"), ErrorCode::InsecureUrl);
    CHECK_ERR(t.c->thumbnail("https://nexusmods.com.evil.invalid/e.jpeg"), ErrorCode::InsecureUrl);
    CHECK_ERR(t.c->thumbnail("http://staticdelivery.nexusmods.com/a.jpeg"), ErrorCode::InsecureUrl);
    t.http.routes["https://staticdelivery.nexusmods.com/big.jpeg"] = {Route{200, std::string("\xFF\xD8\xFF", 3) + std::string(5u << 20, 'x')}};
    CHECK(!t.c->thumbnail("https://staticdelivery.nexusmods.com/big.jpeg").ok());
}

TEST(nexus_pictures_check_every_redirect_before_asking_it) {
    Client t;
    const std::string jpg = std::string("\xFF\xD8\xFF\xE0", 4) + "data";
    auto to = [](const std::string& where) {
        Route r{302, ""};
        r.headers = {{"location", where}};
        return r;
    };
    t.http.routes["https://github.com/o/m/raw/HEAD/a.jpg"] = {to("https://raw.githubusercontent.com/o/m/HEAD/a.jpg")};
    t.http.routes["https://raw.githubusercontent.com/o/m/HEAD/a.jpg"] = {to("/o/m/HEAD/b.jpg")};
    t.http.routes["https://raw.githubusercontent.com/o/m/HEAD/b.jpg"] = {Route{200, jpg}};
    CHECK_OK(t.c->thumbnail("https://github.com/o/m/raw/HEAD/a.jpg"));
    const size_t before = t.http.requests.size();
    for (const char* bad : {"https://evil.invalid/x.jpg", "http://127.0.0.1/x.jpg", "//evil.invalid/x.jpg", "https://evil.invalid\\.nexusmods.com/x.jpg", "file:///c:/x.jpg"}) {
        t.http.routes["https://i.ytimg.com/r.jpg"] = {to(bad)};
        CHECK(!t.c->thumbnail("https://i.ytimg.com/r.jpg").ok());
    }
    CHECK_EQ(t.http.requests.size(), before + 5);   // the five first addresses, and none of the places they pointed to
    t.http.routes["https://i.ytimg.com/loop.jpg"] = {to("https://i.ytimg.com/loop.jpg")};
    CHECK(!t.c->thumbnail("https://i.ytimg.com/loop.jpg").ok());
}

TEST(addresses_with_an_ambiguous_host_are_refused) {
    for (const char* bad : {"https://evil.invalid\\.nexusmods.com/a", "https://evil.invalid%5c.nexusmods.com/a", "https://a@b.com/", "https://:443/", "https://a.com:/", "https://a.com:12x/", "https://a.com:123456/", "https://[::1]/"})
        CHECK_ERR(validate_url(bad, {}), ErrorCode::InsecureUrl);
    for (const char* ok : {"https://a-b.example.com/x\\y", "https://a.com:8443/x", "https://xn--bcher-kva.example/"}) CHECK_OK(validate_url(ok, {}));
}

// ------------------------------------------------------------------------------------------- installing and updating

namespace {

struct Nx {
    Env env;
    MockHttp http;
    MemoryKeyStore keys;
    std::vector<int> sleeps;
    std::unique_ptr<Manager> m;
    std::string zip1 = th::build_zip({file("menu/a.tpf", "fog v1")});
    std::string zip2 = th::build_zip({file("menu/b.tpf", "sky pack")});
    std::string zip11 = th::build_zip({file("menu/a.tpf", "fog v1.1")});

    explicit Nx(bool signed_in = true, const std::string& game_dir = std::string()) {
        if (signed_in) keys.save(kKey);
        ManagerOptions o = env.options();
        if (!game_dir.empty()) o.locate.game_dir = game_dir;
        o.http = &http;
        o.nexus_keys = &keys;
        o.nexus_sleep = [this](int ms) { sleeps.push_back(ms); };
        o.builtin_catalog = false;
        o.app_version = "9.8.7";
        auto r = Manager::open(o);
        if (!r.ok()) testing::report_failure(__FILE__, __LINE__, "open failed: " + r.error().message);
        else m = std::move(r.value());
        http.routes[files_url(91)] = {Route{200, files_json({{1001, "Cool Fog", "Cool Fog-91-1-0-1700000000.zip", "1.0", "MAIN", true, zip1.size()}, {1002, "Sky pack", "Sky-91-1-0-1700000001.zip", "1.0", "OPTIONAL", false, zip2.size()}, {1003, "Old stuff", "old.7z.001", "0.5", "OPTIONAL", false, 10}})}};
        http.routes[kV3 + "/games/demonssouls/mods/91"] = {Route{200, mod_json(91, "Cool Fog")}};
        http.routes[link_url(91, 1001)] = {Route{200, link_json(cdn_url(91, 1001))}};
        http.routes[link_url(91, 1002)] = {Route{200, link_json(cdn_url(91, 1002))}};
        http.routes[cdn_url(91, 1001)] = {Route{200, zip1}};
        http.routes[cdn_url(91, 1002)] = {Route{200, zip2}};
    }
    NexusInstallRequest request(bool with_extra) {
        NexusInstallRequest rq;
        rq.mod_id = 91;
        rq.mod_name = "Cool Fog";
        NexusFilePick p;
        p.file_id = 1001;
        rq.files.push_back(p);
        if (with_extra) {
            NexusFilePick x;
            x.file_id = 1002;
            x.extra = true;
            x.label = "Sky pack";
            rq.files.push_back(x);
        }
        return rq;
    }
};

}  // namespace

TEST(nexus_a_premium_install_downloads_verifies_the_size_and_records_where_it_came_from) {
    Nx t;
    std::vector<double> pct;
    std::vector<std::string> steps;
    OpContext ctx;
    ctx.on_progress = [&](const Progress& p) {
        pct.push_back(p.percent);
        if (steps.empty() || steps.back() != p.step) steps.push_back(p.step);
    };
    auto r = t.m->install_nexus(t.request(true), ctx);
    CHECK_OK(r);
    CHECK_EQ(r->names, std::vector<std::string>({"Cool Fog", "Cool Fog - Sky pack"}));
    CHECK(fs::exists(t.env.mods() / "Cool Fog" / "menu" / "a.tpf"));
    CHECK(fs::exists(t.env.mods() / "Cool Fog - Sky pack" / "menu" / "b.tpf"));
    auto st = t.m->state();
    const ModMeta& main = st->mods["Cool Fog"];
    CHECK_EQ(main.source.kind, std::string("nexus"));
    CHECK_EQ(main.source.nexus_mod_id, int64_t(91));
    CHECK_EQ(main.source.nexus_file_id, int64_t(1001));
    CHECK_EQ(main.source.catalog, std::string("nexus-91"));
    CHECK_EQ(main.source.variant_id, std::string("1001"));
    CHECK_EQ(main.source.url, nexus_mod_page(91, 1001));              // the page; the signed link is never stored
    CHECK(main.source.url.find("cf-files") == std::string::npos);
    CHECK_EQ(main.version, std::string("1.0"));
    CHECK(!main.archive_sha256.empty());
    CHECK_EQ(st->mods["Cool Fog - Sky pack"].source.extra, std::string("1002"));
    // the steps the UI shows, and one bar that never goes back
    CHECK(std::find(steps.begin(), steps.end(), "download") != steps.end());
    CHECK(std::find(steps.begin(), steps.end(), "verify") != steps.end());
    CHECK(std::find(steps.begin(), steps.end(), "extract") != steps.end());
    CHECK(std::find(steps.begin(), steps.end(), "swap") != steps.end());
    for (size_t i = 1; i < pct.size(); ++i) CHECK(pct[i] + 1e-9 >= pct[i - 1]);
    CHECK_EQ(pct.back(), 100.0);
    // the extra sits just above its mod
    auto order = t.m->order();
    CHECK(!order.value().effective.empty());
    size_t main_at = 99, extra_at = 99;
    for (size_t i = 0; i < order->effective.size(); ++i) {
        if (order->effective[i].name == "Cool Fog") main_at = i;
        if (order->effective[i].name == "Cool Fog - Sky pack") extra_at = i;
    }
    CHECK(extra_at < main_at);
    // the key went to the API, never to the download server
    for (const HttpRequest& q : t.http.requests) {
        if (q.url.find("cf-files.nexusmods.com") != std::string::npos) CHECK_EQ(header_of(q, "apikey"), std::string());
        else if (q.url.find("api.nexusmods.com/v1") != std::string::npos) CHECK_EQ(header_of(q, "apikey"), std::string(kKey));
    }
    // nothing of the key or of the signed link is on disk in our records
    const std::string state_text = th::read_file(t.env.manager() / "state.json");
    CHECK(state_text.find(kKey) == std::string::npos);
    CHECK(state_text.find("expires=") == std::string::npos);
}

TEST(nexus_an_install_that_cannot_work_stops_before_downloading_and_changes_nothing) {
    Nx t;
    // a split archive (.7z.001)
    NexusInstallRequest rq;
    rq.mod_id = 91;
    rq.mod_name = "Cool Fog";
    NexusFilePick p;
    p.file_id = 1003;
    p.extra = true;
    p.label = "Old stuff";
    rq.files.push_back(p);
    auto a = t.m->install_nexus(rq);
    CHECK_ERR(a, ErrorCode::ArchiveMultiVolume);
    CHECK_EQ(a.error().related[0], nexus_mod_page(91, 1003));
    for (const HttpRequest& q : t.http.requests) CHECK(q.url.find("download_link") == std::string::npos);
    // a free account
    t.http.routes[link_url(91, 1001)] = {Route{403, "{}"}};
    auto b = t.m->install_nexus(t.request(false));
    CHECK_ERR(b, ErrorCode::NexusNeedsWebsite);
    CHECK_EQ(b.error().related[0], nexus_mod_page(91, 1001));
    // a file whose size is not the one Nexus announced
    t.http.routes[link_url(91, 1001)] = {Route{200, link_json(cdn_url(91, 1001))}};
    t.http.routes[cdn_url(91, 1001)] = {Route{200, t.zip1 + "tampered"}};
    CHECK_ERR(t.m->install_nexus(t.request(false)), ErrorCode::SizeMismatch);
    CHECK(th::list_dir(t.env.mods()).empty());
    CHECK(t.m->state()->mods.empty());
    // not signed in
    Nx u(false);
    CHECK_ERR(u.m->install_nexus(u.request(false)), ErrorCode::NexusSignInRequired);
    CHECK(u.http.requests.empty());
    // the folder is in the way
    th::put(t.env.mods(), "Cool Fog/menu/mine.tpf");
    t.http.routes[cdn_url(91, 1001)] = {Route{200, t.zip1}};
    CHECK_ERR(t.m->install_nexus(t.request(false)), ErrorCode::AlreadyExists);
}

TEST(nexus_updates_follow_the_authors_update_chain_and_install_into_the_same_folder) {
    Nx t;
    CHECK_OK(t.m->install_nexus(t.request(true)));
    t.env.clock += 3600;   // past the cached file list

    // the author uploads 1.1 and links it as the update of 1.0
    t.http.routes[files_url(91)] = {Route{200, files_json({{1004, "Cool Fog 1.1", "Cool Fog-91-1-1-1700001000.zip", "1.1", "UPDATE", true, t.zip11.size()}, {1001, "Cool Fog", "Cool Fog-91-1-0-1700000000.zip", "1.0", "OLD_VERSION", false, t.zip1.size()},
                                                          {1002, "Sky pack", "Sky-91-1-0-1700000001.zip", "1.0", "OPTIONAL", false, t.zip2.size()}},
                                                         {{1001, 1004}})}};
    t.http.routes[link_url(91, 1004)] = {Route{200, link_json(cdn_url(91, 1004))}};
    t.http.routes[cdn_url(91, 1004)] = {Route{200, t.zip11}};
    // the startup check never asks Nexus; the button does
    auto quiet = t.m->check_updates({}, false);
    CHECK_OK(quiet);
    CHECK(quiet->empty());
    auto ups = t.m->check_updates({}, true);
    CHECK_OK(ups);
    CHECK_EQ(ups->size(), size_t(2));
    const UpdateInfo* fog = nullptr;
    const UpdateInfo* sky = nullptr;
    for (const UpdateInfo& u : ups.value()) {
        if (u.name == "Cool Fog") fog = &u;
        if (u.name == "Cool Fog - Sky pack") sky = &u;
    }
    CHECK(fog && fog->update_available);
    CHECK(sky && !sky->update_available);
    CHECK_EQ(fog->source_kind, std::string("nexus"));
    CHECK_EQ(fog->installed_version, std::string("1.0"));
    CHECK_EQ(fog->latest_version, std::string("1.1"));
    CHECK_EQ(fog->nexus_file_id, int64_t(1004));
    CHECK(!fog->digest_missing);                                      // Nexus gives no checksum: not a question for the player every time
    CHECK_EQ(fog->release_url, nexus_mod_page(91, 1004));

    auto up = t.m->update_mod("Cool Fog");
    CHECK_OK(up);
    CHECK_EQ(th::read_file(t.env.mods() / "Cool Fog" / "menu" / "a.tpf"), std::string("fog v1.1"));
    CHECK_EQ(t.m->state()->mods["Cool Fog"].source.nexus_file_id, int64_t(1004));
    CHECK_EQ(t.m->state()->mods["Cool Fog"].version, std::string("1.1"));
    CHECK(!t.m->restore_points()->empty());                            // the old copy can come back
    auto after = t.m->check_updates({}, true);
    CHECK(!after->at(0).update_available);
}

TEST(nexus_the_newest_main_file_counts_as_an_update_when_the_author_did_not_link_it) {
    Nx t;
    CHECK_OK(t.m->install_nexus(t.request(false)));
    t.env.clock += 3600;
    t.http.routes[files_url(91)] = {Route{200, files_json({{1009, "Cool Fog", "Cool Fog-91-2-0-1700002000.zip", "2.0", "MAIN", true, t.zip11.size()}, {1001, "Cool Fog", "Cool Fog-91-1-0-1700000000.zip", "1.0", "MAIN", false, t.zip1.size()}})}};
    auto ups = t.m->check_updates({}, true);
    CHECK_OK(ups);
    CHECK_EQ(ups->size(), size_t(1));
    CHECK(ups->at(0).update_available);
    CHECK_EQ(ups->at(0).nexus_file_id, int64_t(1009));
}

TEST(nexus_checking_updates_without_a_key_or_with_the_site_down_says_so_in_plain_words) {
    Nx t;
    CHECK_OK(t.m->install_nexus(t.request(false)));
    t.env.clock += 3600;
    t.http.routes[files_url(91)] = {Route{500, "oops"}};
    auto a = t.m->check_updates({}, true);
    CHECK_OK(a);
    CHECK_EQ(a->size(), size_t(1));
    CHECK(!a->at(0).update_available);
    CHECK(a->at(0).error.empty());   // Nexus is down, so the saved list answers: no false alarm, no update
    CHECK_OK(t.m->nexus_sign_out());
    auto b = t.m->check_updates({}, true);
    CHECK_OK(b);
    CHECK(b->at(0).error.find("Sign in") != std::string::npos);
}

// The file behind the link holds several versions: the answer is the question (with the page's name, not the kept file's SHA-256),
// nothing is installed yet, and the chosen version goes on without a second download.
TEST(nexus_a_link_to_a_file_with_several_versions_asks_and_then_goes_on) {
    Nx t;
    const std::string zip = th::build_zip({file("Low/menu/a.tpf", "low"), file("High/menu/a.tpf", "high")});
    t.http.routes[files_url(91)] = {Route{200, files_json({{1001, "Cool Fog", "Cool Fog-91-1-0-1700000000.zip", "1.0", "MAIN", true, zip.size()}})}};
    t.http.routes[cdn_url(91, 1001)] = {Route{200, zip}};
    const std::string qs = "?key=AbC-123_x&expires=" + std::to_string(t.env.clock + 600);
    t.http.routes[link_url(91, 1001, qs)] = {Route{200, link_json(cdn_url(91, 1001))}};
    auto r = t.m->install_nexus_link(parse_nxm_link("nxm://demonssouls/mods/91/files/1001" + qs).value());
    CHECK_OK(r);
    CHECK(r->status == CatalogInstallOutcome::Status::NeedsVariant);
    CHECK_EQ(r->needs_variant.suggested_name, std::string("Cool Fog"));
    CHECK_EQ(r->needs_variant.variants.size(), size_t(2));
    CHECK(subfolder_names(t.env.mods()).empty());
    CHECK(r->resume.has_value());
    const size_t asked = t.http.requests.size();
    InstallRequest go = *r->resume;
    for (const ArchiveVariant& v : r->needs_variant.variants)
        if (v.label == "High") go.variant = v.index;
    auto done = t.m->install_archive(go);
    CHECK_OK(done);
    CHECK_EQ(t.http.requests.size(), asked);
    CHECK_EQ(done->name, std::string("Cool Fog"));
    CHECK_EQ(th::read_file(t.env.mods() / "Cool Fog/menu/a.tpf"), std::string("high"));
    const ModMeta meta = t.m->state()->mods["Cool Fog"];
    CHECK_EQ(meta.source.nexus_mod_id, int64_t(91));
    CHECK_EQ(meta.source.nexus_file_id, int64_t(1001));
    CHECK_EQ(meta.version, std::string("1.0"));
}

TEST(nexus_the_website_download_link_installs_one_file_and_checks_the_link_first) {
    Nx t;
    const std::string good_qs = "?key=AbC-123_x&expires=" + std::to_string(t.env.clock + 600);
    auto mk = [&](const std::string& tail) { return parse_nxm_link("nxm://demonssouls/mods/91/files/1001" + tail).value(); };
    // expired before it is even tried
    CHECK_ERR(t.m->install_nexus_link(parse_nxm_link("nxm://demonssouls/mods/91/files/1001?key=AbC&expires=5").value()), ErrorCode::NexusLinkExpired);
    // no key in it
    CHECK_ERR(t.m->install_nexus_link(mk("")), ErrorCode::NexusLinkExpired);
    // another game
    NxmLink other = mk(good_qs);
    other.game = "skyrim";
    CHECK_ERR(t.m->install_nexus_link(other), ErrorCode::InvalidArgument);
    CHECK(t.http.requests.empty());

    t.http.routes[link_url(91, 1001, good_qs + "&user_id=0")] = {Route{200, link_json(cdn_url(91, 1001))}};
    t.http.routes[link_url(91, 1001, "?key=AbC-123_x&expires=" + std::to_string(t.env.clock + 600))] = {Route{200, link_json(cdn_url(91, 1001))}};
    auto r = t.m->install_nexus_link(mk(good_qs));
    CHECK_OK(r);
    CHECK_EQ(r->names, std::vector<std::string>({"Cool Fog"}));        // the folder's name comes from the page
    auto st = t.m->state();
    CHECK_EQ(st->mods["Cool Fog"].source.nexus_file_id, int64_t(1001));
    // the same mod's newer file goes into the same folder
    t.env.clock += 3600;
    t.http.routes[files_url(91)] = {Route{200, files_json({{1004, "Cool Fog 1.1", "x.zip", "1.1", "UPDATE", true, t.zip11.size()}, {1001, "Cool Fog", "y.zip", "1.0", "OLD_VERSION", false, t.zip1.size()}}, {{1001, 1004}})}};
    const std::string qs2 = "?key=ZZZ&expires=" + std::to_string(t.env.clock + 600);
    t.http.routes[link_url(91, 1004, qs2)] = {Route{200, link_json(cdn_url(91, 1004))}};
    t.http.routes[cdn_url(91, 1004)] = {Route{200, t.zip11}};
    auto up = t.m->install_nexus_link(parse_nxm_link("nxm://demonssouls/mods/91/files/1004" + qs2).value());
    CHECK_OK(up);
    CHECK_EQ(up->names, std::vector<std::string>({"Cool Fog"}));
    CHECK_EQ(subfolder_names(t.env.mods()), std::vector<std::string>({"Cool Fog"}));
    CHECK_EQ(t.m->state()->mods["Cool Fog"].version, std::string("1.1"));
    // not signed in
    Nx u(false);
    CHECK_ERR(u.m->install_nexus_link(parse_nxm_link("nxm://demonssouls/mods/91/files/1001" + good_qs).value()), ErrorCode::NexusSignInRequired);
}

TEST(nexus_a_mod_installed_from_a_downloaded_file_can_be_linked_to_its_page) {
    Nx t;
    const fs::path zip = t.env.root / "Cool Fog-91-1-0-1700000000.zip";
    th::write_file(zip, t.zip1);
    InstallRequest ir;
    ir.archive = zip;
    ir.name = "Cool Fog";
    CHECK_OK(t.m->install_archive(ir));
    CHECK_EQ(t.m->state()->mods["Cool Fog"].source.kind, std::string("file"));
    CHECK_EQ(t.m->nexus_guess_mod("Cool Fog"), int64_t(91));         // the file name already says it
    CHECK_EQ(t.m->nexus_guess_mod("No such mod"), int64_t(0));
    CHECK_ERR(t.m->link_nexus("Cool Fog", 0), ErrorCode::InvalidArgument);
    CHECK_ERR(t.m->link_nexus("Missing", 91), ErrorCode::NotFound);
    auto l = t.m->link_nexus("Cool Fog", 91);
    CHECK_OK(l);
    CHECK_EQ(l->file_id, int64_t(1001));                              // matched by the file's name
    CHECK_EQ(l->matched_by, std::string("name"));
    auto st = t.m->state();
    CHECK_EQ(st->mods["Cool Fog"].source.kind, std::string("nexus"));
    CHECK_EQ(st->mods["Cool Fog"].source.nexus_mod_id, int64_t(91));
    CHECK_EQ(st->mods["Cool Fog"].source.nexus_file_id, int64_t(1001));
    CHECK_EQ(st->mods["Cool Fog"].source.catalog, std::string("nexus-91"));
    CHECK_ERR(t.m->link_nexus("Cool Fog", 91), ErrorCode::InvalidArgument);   // already linked
    // and it takes part in the update check from now on
    t.env.clock += 3600;
    t.http.routes[files_url(91)] = {Route{200, files_json({{1004, "Cool Fog 1.1", "x.zip", "1.1", "UPDATE", true, 5}, {1001, "Cool Fog", "Cool Fog-91-1-0-1700000000.zip", "1.0", "OLD_VERSION", false, 5}}, {{1001, 1004}})}};
    auto ups = t.m->check_updates({}, true);
    CHECK_OK(ups);
    CHECK_EQ(ups->size(), size_t(1));
    CHECK(ups->at(0).update_available);
    // a page that has nothing like it
    Nx u;
    th::write_file(u.env.root / "Other.zip", u.zip2);
    InstallRequest ir2;
    ir2.archive = u.env.root / "Other.zip";
    ir2.name = "Other";
    CHECK_OK(u.m->install_archive(ir2));
    u.http.routes[files_url(5)] = {Route{200, files_json({})}};
    CHECK_ERR(u.m->link_nexus("Other", 5), ErrorCode::NotFound);
    // signed out
    Nx v(false);
    th::write_file(v.env.root / "Other.zip", v.zip2);
    InstallRequest ir3;
    ir3.archive = v.env.root / "Other.zip";
    ir3.name = "Other";
    CHECK_OK(v.m->install_archive(ir3));
    CHECK_ERR(v.m->link_nexus("Other", 91), ErrorCode::NexusSignInRequired);
}

TEST(nexus_collections_carry_nexus_mods_and_free_accounts_get_a_page_to_open) {
    Nx t;
    CHECK_OK(t.m->install_nexus(t.request(true)));
    auto c = t.m->export_collection("My game", "me");
    CHECK_OK(c);
    CHECK_EQ(c->items.size(), size_t(1));
    CHECK_EQ(c->items[0].id, std::string("nexus-91"));
    CHECK_EQ(c->items[0].variant, std::string("1001"));
    CHECK_EQ(c->items[0].extras, std::vector<std::string>({"1002"}));
    CHECK_EQ(c->items[0].homepage, nexus_mod_page(91, 1001));
    const std::string code = collection_to_code(c.value());
    CHECK(!code.empty());
    // somebody else, signed in: it installs; signed out: the page opens
    Nx a;
    auto cc = collection_from_code(code);
    CHECK_OK(cc);
    auto plan = a.m->plan_collection(cc.value());
    CHECK_OK(plan);
    CHECK_EQ(plan->items[0].state, std::string("install"));
    CHECK_EQ(plan->to_install, size_t(1));
    auto done = a.m->install_collection(cc.value());
    CHECK_OK(done);
    CHECK_EQ(done->names, std::vector<std::string>({"Cool Fog", "Cool Fog - Sky pack"}));
    CHECK(fs::exists(a.env.mods() / "Cool Fog" / "menu" / "a.tpf"));
    CHECK(fs::exists(a.env.mods() / "Cool Fog - Sky pack" / "menu" / "b.tpf"));
    CHECK_EQ(a.m->state()->mods["Cool Fog"].source.nexus_file_id, int64_t(1001));
    Nx b(false);
    auto plan_b = b.m->plan_collection(cc.value());
    CHECK_EQ(plan_b->items[0].state, std::string("page"));
    CHECK_EQ(plan_b->items[0].homepage, nexus_mod_page(91));
    CHECK_EQ(plan_b->to_install, size_t(0));
    // a free account: that mod is skipped with a note, the rest of the collection still installs
    Nx f;
    f.http.routes[link_url(91, 1001)] = {Route{403, "{}"}};
    auto skipped = f.m->install_collection(cc.value());
    CHECK_OK(skipped);
    CHECK(skipped->names.empty());
    CHECK_EQ(skipped->notes.size(), size_t(1));
    CHECK(subfolder_names(f.env.mods()).empty());
}

TEST(nexus_collection_order_and_on_off_use_the_folder_the_install_made_when_the_name_is_changed) {
    Nx t;
    CHECK_OK(t.m->install_nexus(t.request(true)));
    auto c = t.m->export_collection("My game", "me");
    CHECK_OK(c);
    Collection odd = c.value();
    odd.items[0].name = "Cool: Fog?";      // ':' and '?' cannot be in a folder name, so the folder is not called the same
    odd.items[0].on = false;               // the collection says: installed, but switched off
    CollectionItem other;                  // a mod the receiver has already, after the new one in the collection
    other.name = "Other";
    other.on = true;
    odd.items.push_back(other);
    Nx a;
    th::write_file(a.env.root / "Other.zip", a.zip2);
    InstallRequest have;
    have.archive = a.env.root / "Other.zip";
    have.name = "Other";
    CHECK_OK(a.m->install_archive(have));  // installed, off, and first in the order
    auto done = a.m->install_collection(odd);
    CHECK_OK(done);
    CHECK(!done->names.empty());
    const std::string folder = done->names.empty() ? std::string() : done->names.front();
    CHECK(folder != "Cool: Fog?");
    CHECK(fs::exists(a.env.mods() / folder));
    auto ord = a.m->order();
    CHECK_OK(ord);
    size_t at_new = 99, at_other = 99;
    bool new_on = true, other_on = false;
    for (size_t i = 0; i < ord->file.size(); ++i) {
        if (ord->file[i].name == folder) { at_new = i; new_on = ord->file[i].on; }
        if (ord->file[i].name == "Other") { at_other = i; other_on = ord->file[i].on; }
    }
    CHECK(at_new < at_other);              // the collection's order: the new mod first, although it was installed last
    CHECK(!new_on);
    CHECK(other_on);
}

TEST(nexus_collection_gives_a_friend_the_same_converted_version) {
    th::TempDir game;
    const fs::path usr = game.path() / "PS3_GAME" / "USRDIR";
    th::put(usr, "font/a.ccm", "f");
    th::put(usr, "msg/na_english/item.msgbnd.dcx", "items");
    th::put(usr, "sfx/fx.ffxbnd.dcx", "effects");
    auto patch = [](const std::string& before, const std::string& after) {
        const std::string a = hex_encode(before), b = hex_encode(after);
        return "@@ -1," + std::to_string(a.size()) + " +1," + std::to_string(b.size()) + " @@\r\n-" + a + "\r\n+" + b + "\r\n";
    };
    std::vector<th::ZEntry> entries;
    for (const std::string v : {"alpha", "beta"}) {
        const std::string after = "new effects " + v;
        entries.push_back(file("mods/" + v + "/data.json", "{\"files\":{\"sfx\":{\"fx.ffxbnd.dcx\":[\"" + sha256_hex("effects") + "\",\"" + sha256_hex(after) + "\"]}}}", true));
        entries.push_back(file("mods/" + v + "/sfx---fx.ffxbnd.dcx.patch", patch("effects", after), true));
    }
    const std::string zip = th::build_zip(entries);
    auto serve = [&](Nx& n) {
        n.http.routes[files_url(91)] = {Route{200, files_json({{1001, "Cool Fog", "Cool Fog-91-1-0-1700000000.zip", "1.0", "MAIN", true, zip.size()}})}};
        n.http.routes[cdn_url(91, 1001)] = {Route{200, zip}};
    };
    Nx t(true, path_to_utf8(game.path()));
    serve(t);
    NexusInstallRequest rq = t.request(false);
    rq.archive_variant_label = "beta";
    CHECK_OK(t.m->install_nexus(rq));
    auto c = t.m->export_collection("My game", "me");
    CHECK_OK(c);
    Nx a(true, path_to_utf8(game.path()));
    serve(a);
    auto cc = collection_from_code(collection_to_code(c.value()));
    CHECK_OK(cc);
    auto done = a.m->install_collection(cc.value());
    CHECK_OK(done);
    CHECK_EQ(th::read_file(a.env.mods() / "Cool Fog/sfx/fx.ffxbnd.dcx"), std::string("new effects beta"));
    CHECK(a.m->state().value().mods.at("Cool Fog").adapted);
}

TEST(nexus_an_entry_without_a_file_takes_the_main_file_even_when_the_page_marks_none) {
    const auto install = [](const std::vector<F>& files) {
        Nx t;
        t.http.routes[files_url(91)] = {Route{200, files_json(files)}};
        th::write_file(t.env.root / "index.json", R"({"schema":1,"mods":[{"id":"fog","name":"Cool Fog","source":{"kind":"nexus","mod_id":91}}]})");
        ManagerOptions o = t.env.options();
        o.http = &t.http;
        o.nexus_keys = &t.keys;
        o.builtin_catalog = false;
        o.default_catalog_urls = {path_to_utf8(t.env.root / "index.json")};
        auto mr = Manager::open(o);
        auto& m = *mr.value();
        (void)m.catalog_refresh(false);
        CatalogInstallRequest rq;
        rq.id = "fog";
        auto r = m.install_catalog(rq);
        return r.ok() ? ErrorCode::Ok : r.error().code;
    };
    CHECK(install({{1002, "Sky pack", "sky.zip", "1.0", "OPTIONAL"}}) == ErrorCode::NothingToInstall);
    CHECK(install({{1002, "Sky pack", "sky.zip", "1.0", "OPTIONAL"}, {1001, "Cool Fog", "Cool Fog-91-1-0-1700000000.zip", "1.0", "MAIN", false, th::build_zip({file("menu/a.tpf", "fog v1")}).size()}}) == ErrorCode::Ok);
}

TEST(nexus_a_catalog_entry_from_nexus_installs_through_the_client) {
    Nx t;
    th::write_file(t.env.root / "index.json", R"({"schema":1,"mods":[{"id":"fog","name":"Cool Fog","source":{"kind":"nexus","mod_id":91,"file_ids":[1001]},"variants":[{"id":"sky","label":"Sky pack","file_id":1002,"optional":true}]}]})");
    ManagerOptions o = t.env.options();
    o.http = &t.http;
    o.nexus_keys = &t.keys;
    o.builtin_catalog = false;
    o.default_catalog_urls = {path_to_utf8(t.env.root / "index.json")};
    auto mr = Manager::open(o);
    CHECK_OK(mr);
    auto& m = *mr.value();
    CHECK_OK(m.catalog_refresh(false));
    CatalogInstallRequest rq;
    rq.id = "fog";
    rq.extras = {"sky"};
    auto r = m.install_catalog(rq);
    CHECK_OK(r);
    CHECK_EQ(r->names, std::vector<std::string>({"Cool Fog", "Cool Fog - Sky pack"}));
    CHECK_EQ(m.state()->mods["Cool Fog"].source.kind, std::string("nexus"));
}

// ------------------------------------------------------------------------------------------------ the operating system

#ifdef _WIN32

TEST(nexus_the_key_is_kept_encrypted_for_this_windows_user) {
    th::TempDir tmp;
    DpapiKeyStore store(tmp.path() / "mods-manager" / "nexus.key");
    CHECK_EQ(store.load().value(), std::string());                    // nothing yet
    CHECK_OK(store.save(kKey));
    const std::string raw = th::read_file(tmp.path() / "mods-manager" / "nexus.key");
    CHECK(!raw.empty());
    CHECK(raw.find(kKey) == std::string::npos);                       // not in plain text
    CHECK(raw.find("TESTKEY") == std::string::npos);
    DpapiKeyStore again(tmp.path() / "mods-manager" / "nexus.key");
    CHECK_EQ(again.load().value(), std::string(kKey));
    th::write_file(tmp.path() / "mods-manager" / "nexus.key", "garbage");
    CHECK_ERR(again.load(), ErrorCode::NexusSignInRequired);          // damaged: asks to sign in again, no crash
    CHECK_OK(again.clear());
    CHECK_EQ(again.load().value(), std::string());
    CHECK_OK(again.clear());                                          // clearing twice is fine
}

TEST(nexus_a_manager_keeps_its_key_in_its_own_folder_and_signs_out_cleanly) {
    Env env;
    MockHttp http;
    http.routes[kV1 + "/users/validate.json"] = {Route{200, user_json()}};
    ManagerOptions o = env.options();
    o.http = &http;
    o.builtin_catalog = false;
    auto mr = Manager::open(o);
    auto& m = *mr.value();
    CHECK(!m.nexus_status()->signed_in);
    auto in = m.nexus_sign_in(kKey);
    CHECK_OK(in);
    CHECK(in->signed_in);
    CHECK(in->user_known);
    CHECK_EQ(in->user.name, std::string("Tester"));
    CHECK(fs::exists(env.manager() / "nexus.key"));
    CHECK(th::read_file(env.manager() / "nexus.key").find(kKey) == std::string::npos);
    CHECK(th::list_dir(env.mods()).empty());                          // nothing in the mods folder
    auto mr2 = Manager::open(o);                                      // a later run finds it
    CHECK(mr2.value()->nexus_status()->signed_in);
    CHECK_OK(m.nexus_sign_out());
    CHECK(!fs::exists(env.manager() / "nexus.key"));
    CHECK(!m.nexus_status()->signed_in);
}

namespace {
std::string test_classes_root() { return "Software\\DesmmTest\\" + std::to_string(GetCurrentProcessId()) + "\\Classes"; }
void drop_test_root() {
    RegDeleteTreeW(HKEY_CURRENT_USER, (L"Software\\DesmmTest\\" + std::to_wstring(GetCurrentProcessId())).c_str());
}
}  // namespace

TEST(nexus_the_nxm_handler_is_set_under_hkcu_only_when_asked_and_removed_only_if_it_is_ours) {
    const fs::path ours = "C:\\Test Folder\\desmm-ui.exe", theirs = "C:\\Other\\vortex.exe";
    const NxmRegistration real_before = NxmProtocol().query(ours);    // read only: the real handler is never written by a test
    NxmProtocol p(test_classes_root());
    CHECK(!p.query(ours).registered);
    CHECK_OK(p.register_for(ours));
    NxmRegistration q = p.query(ours);
    CHECK(q.registered);
    CHECK(q.ours);
    CHECK_EQ(q.command, std::string("\"C:\\Test Folder\\desmm-ui.exe\" --nxm-link \"%1\""));
    CHECK(!p.query(theirs).ours);
    CHECK_ERR(p.unregister(theirs), ErrorCode::AlreadyExists);        // someone else's handler is left alone
    CHECK(p.query(ours).registered);
    CHECK_OK(p.unregister(ours));
    CHECK(!p.query(ours).registered);
    CHECK_OK(p.unregister(ours));                                     // already gone: fine
    CHECK_ERR(NxmProtocol("..\\Evil").register_for(ours), ErrorCode::InvalidArgument);
    CHECK_ERR(NxmProtocol("\\HKEY_LOCAL_MACHINE").register_for(ours), ErrorCode::InvalidArgument);
    drop_test_root();
    const NxmRegistration real_after = NxmProtocol().query(ours);
    CHECK_EQ(real_before.registered, real_after.registered);
    CHECK_EQ(real_before.command, real_after.command);
}


namespace {
// Plays another manager (Mod Organizer 2, Vortex): writes a handler under the TEST root only.
void put_value(const std::wstring& key, const wchar_t* name, const std::wstring& v, const char* what = "") {
    HKEY k = nullptr;
    CHECK(RegCreateKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) == ERROR_SUCCESS);
    CHECK(RegSetValueExW(k, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(v.c_str()), DWORD((v.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS);
    RegCloseKey(k);
    (void)what;
}
std::wstring test_nxm_key() { return std::wstring(L"Software\\DesmmTest\\") + std::to_wstring(GetCurrentProcessId()) + L"\\Classes\\nxm"; }
void install_other_handler(const std::wstring& command) {
    put_value(test_nxm_key(), nullptr, L"URL:NXM Protocol");
    put_value(test_nxm_key(), L"URL Protocol", L"");
    put_value(test_nxm_key() + L"\\DefaultIcon", nullptr, L"C:\\Modding\\icon.ico,0");
    put_value(test_nxm_key() + L"\\shell\\open\\command", nullptr, command);
}
}  // namespace

TEST(nexus_the_nxm_switch_saves_another_programs_handler_and_gives_it_back_exactly) {
    const fs::path ours = "C:\\Test Folder\\desmm-ui.exe";
    const std::wstring mo2 = L"\"C:\\Modding\\The Best of Times\\nxmhandler.exe\" \"%1\"";
    NxmProtocol p(test_classes_root());
    install_other_handler(mo2);
    const NxmPrevious before = p.snapshot();
    CHECK(before.existed && before.has_default && before.has_url_protocol && before.has_icon);
    CHECK(before.command.find("nxmhandler.exe") != std::string::npos);
    CHECK(!p.query(ours).ours);
    NxmPrevious saved;
    CHECK_OK(p.register_for(ours, &saved));
    CHECK(p.query(ours).ours);
    CHECK_EQ(saved.to_json(), before.to_json());                       // everything it had was kept before we wrote
    // it survives a round trip through the file the program keeps
    auto reread = NxmPrevious::from_json(saved.to_json());
    CHECK_OK(reread);
    // turning it on again while already ours must not overwrite what was saved
    NxmPrevious again;
    CHECK_OK(p.register_for(ours, &again));
    CHECK(!again.existed);
    CHECK_OK(p.restore(ours, reread.value()));
    CHECK_EQ(p.snapshot().to_json(), before.to_json());                // byte for byte (every value as it was)
    CHECK(!p.query(ours).ours);
    CHECK(p.query(ours).registered);
    drop_test_root();
}

TEST(nexus_the_nxm_switch_changes_nothing_when_someone_else_took_over_meanwhile) {
    const fs::path ours = "C:\\Test Folder\\desmm-ui.exe";
    NxmProtocol p(test_classes_root());
    install_other_handler(L"\"C:\\Other\\old.exe\" \"%1\"");
    NxmPrevious saved;
    CHECK_OK(p.register_for(ours, &saved));
    install_other_handler(L"\"C:\\Vortex\\Vortex.exe\" -d \"%1\"");   // another manager takes the links
    const NxmPrevious now = p.snapshot();
    CHECK_ERR(p.restore(ours, saved), ErrorCode::AlreadyExists);
    CHECK_EQ(p.snapshot().to_json(), now.to_json());                   // untouched
    CHECK_ERR(p.unregister(ours), ErrorCode::AlreadyExists);
    drop_test_root();
}

TEST(nexus_the_nxm_switch_with_no_previous_handler_removes_its_key_on_restore) {
    const fs::path ours = "C:\\Test Folder\\desmm-ui.exe";
    NxmProtocol p(test_classes_root());
    NxmPrevious saved;
    CHECK(!p.snapshot().existed);
    CHECK_OK(p.register_for(ours, &saved));
    CHECK(!saved.existed);                                             // nothing to keep
    CHECK(p.query(ours).ours);
    CHECK_OK(p.restore(ours, saved));
    CHECK(!p.query(ours).registered);
    CHECK(!p.snapshot().existed);
    CHECK_OK(p.restore(ours, saved));                                  // already gone: fine
    drop_test_root();
}

#endif

TEST(nexus_a_second_copy_hands_its_link_to_the_first_through_the_mailbox) {
    th::TempDir tmp;
    const std::string name = "DesmmTest.Nxm." + std::to_string(unix_now()) + "." + std::to_string(reinterpret_cast<uintptr_t>(&tmp));
    NxmInbox first(tmp.path() / "inbox", name);
    std::promise<void> ready;
    std::atomic<int> calls{0};
    first.listen([&] {
        if (calls++ == 0) ready.set_value();
    });
    NxmInbox second(tmp.path() / "inbox", name);
    CHECK_OK(second.post("nxm://demonssouls/mods/91/files/1001?key=a&expires=9"));
    CHECK_OK(second.post("nxm://demonssouls/mods/91/files/1002?key=b&expires=9"));
    CHECK_ERR(second.post(""), ErrorCode::InvalidArgument);
    CHECK_ERR(second.post(std::string(5000, 'x')), ErrorCode::InvalidArgument);
#ifdef _WIN32
    CHECK(ready.get_future().wait_for(std::chrono::seconds(10)) == std::future_status::ready);   // the first copy was woken
#endif
    auto links = first.drain();
    CHECK_EQ(links.size(), size_t(2));
    CHECK(links[0].find("1001") != std::string::npos);                 // oldest first
    CHECK(links[1].find("1002") != std::string::npos);
    CHECK(first.drain().empty());
    first.stop();
    for (int i = 0; i < 30; ++i) CHECK_OK(second.post("nxm://demonssouls/mods/1/files/" + std::to_string(i + 1)));
    CHECK_EQ(first.drain().size(), size_t(20));                        // a flood is capped
}

// ----------------------------------------------------------------------------------------------------------- sign-in by the website

namespace {
class MockSocket final : public IWebSocket {
public:
    std::vector<std::string> sent;
    std::vector<std::string> incoming;   // "" = a timeout
    bool connected = false;
    std::string url;
    Status connect(const std::string& u) override {
        connected = true;
        url = u;
        return ok_status();
    }
    Status send(const std::string& t) override {
        sent.push_back(t);
        return ok_status();
    }
    Result<std::string> receive(int) override {
        if (incoming.empty()) return make_error(ErrorCode::NetworkError, "ws", "closed", "");
        std::string m = incoming.front();
        incoming.erase(incoming.begin());
        return m;
    }
};
}  // namespace

TEST(nexus_the_browser_sign_in_follows_the_documented_exchange) {
    MockSocket sock;
    sock.incoming = {R"({"success":true,"data":{"connection_token":"tok"},"error":null})", "", R"({"success":true,"data":{"api_key":"KEY-FROM-SSO-123456"},"error":null})"};
    std::string opened;
    NexusSsoOptions o;
    o.slug = "demons-souls-mm";
    o.make_uuid = [] { return std::string("11111111-2222-4333-8444-555555555555"); };
    o.open_browser = [&](const std::string& u) { opened = u; };
    auto key = nexus_sso_login(sock, o);
    CHECK_OK(key);
    CHECK_EQ(key.value(), std::string("KEY-FROM-SSO-123456"));
    CHECK_EQ(sock.url, std::string("wss://sso.nexusmods.com"));
    CHECK_EQ(opened, std::string("https://www.nexusmods.com/sso?id=11111111-2222-4333-8444-555555555555&application=demons-souls-mm"));
    auto hello = Json::parse(sock.sent.at(0));
    CHECK_OK(hello);
    CHECK_EQ(hello->str("id"), std::string("11111111-2222-4333-8444-555555555555"));
    CHECK(hello->get("token")->is_null());
    CHECK_EQ(hello->int_or("protocol"), int64_t(2));

    MockSocket refused;
    refused.incoming = {R"({"success":false,"data":null,"error":"Application not found"})"};
    CHECK_ERR(nexus_sso_login(refused, o), ErrorCode::NexusSignInRequired);

    MockSocket dropped;
    CHECK_ERR(nexus_sso_login(dropped, o), ErrorCode::NetworkError);

    std::atomic<bool> cancel{true};
    MockSocket waiting;
    waiting.incoming = {""};
    NexusSsoOptions oc = o;
    oc.cancel = &cancel;
    CHECK_ERR(nexus_sso_login(waiting, oc), ErrorCode::Cancelled);

    // no slug (Nexus has not issued one): the flow is off and never connects
    MockSocket off;
    NexusSsoOptions none;
    CHECK_ERR(nexus_sso_login(off, none), ErrorCode::NexusNotAvailable);
    CHECK(!off.connected);
    CHECK_EQ(nexus_sso_hello("u", "tok").find("\"token\":\"tok\"") != std::string::npos, true);
}

TEST(nexus_a_manager_without_a_slug_has_no_browser_sign_in_and_with_one_it_stores_the_key) {
    Env env;
    MockHttp http;
    http.routes[kV1 + "/users/validate.json"] = {Route{200, user_json()}};
    MemoryKeyStore keys;
    ManagerOptions o = env.options();
    o.http = &http;
    o.nexus_keys = &keys;
    o.builtin_catalog = false;
    auto mr = Manager::open(o);
    CHECK(!mr.value()->nexus_status()->sso_available);
    CHECK_ERR(mr.value()->nexus_sign_in_sso([](const std::string&) {}), ErrorCode::NexusNotAvailable);

    o.nexus_sso_slug = "demons-souls-mm";
    o.websocket = [] {
        auto s = std::make_unique<MockSocket>();
        s->incoming = {R"({"success":true,"data":{"api_key":"KEY-FROM-SSO-123456"},"error":null})"};
        return std::unique_ptr<IWebSocket>(std::move(s));
    };
    auto m2 = Manager::open(o);
    CHECK(m2.value()->nexus_status()->sso_available);
    std::string opened;
    auto st = m2.value()->nexus_sign_in_sso([&](const std::string& u) { opened = u; });
    CHECK_OK(st);
    CHECK(st->signed_in);
    CHECK_EQ(keys.load().value(), std::string("KEY-FROM-SSO-123456"));
    CHECK(opened.find("application=demons-souls-mm") != std::string::npos);
}

// ------------------------------------------------------------------------------------------------------------ the C ABI

TEST(nexus_the_c_abi_reports_status_and_refuses_bad_keys_and_links_without_touching_the_network) {
    Env env;
    Json o = Json::object_();
    o.set("mods_dir", path_to_utf8(env.mods()));
    o.set("data_dir", path_to_utf8(env.root.path()));
    o.set("use_environment", false);
    o.set("probe_running_process", false);
    o.set("search_near_executable", false);
    desmm_manager* m = nullptr;
    char* out = nullptr;
    const std::string opts = o.dump(0);
    CHECK_EQ(desmm_open(opts.c_str(), &m, &out), 0);
    desmm_free(out);
    auto take = [&](char* s) {
        auto j = Json::parse(s ? s : "{}");
        desmm_free(s);
        return j.ok() ? j.value() : Json();
    };
    CHECK_EQ(desmm_nexus_status(m, &out), 0);
    Json st = take(out);
    CHECK(!st.bool_or("signed_in"));
    CHECK(st.get("rate") != nullptr);
    CHECK_EQ(desmm_nexus_sign_in(m, "short", &out), DESMM_ERR_NEXUS_SIGN_IN);   // refused before any request
    const std::string err = Json::parse(out).value().dump(0);
    desmm_free(out);
    CHECK(err.find("short") == std::string::npos);                            // the key is never echoed
    CHECK_EQ(desmm_nexus_install_link(m, "nonsense", nullptr, nullptr, nullptr, &out), DESMM_ERR_INVALID_ARGUMENT);
    take(out);
    CHECK_EQ(desmm_nexus_install_link(m, "nxm://demonssouls/mods/1/files/2?key=a&expires=5", nullptr, nullptr, nullptr, &out), DESMM_ERR_NEXUS_LINK_EXPIRED);
    take(out);
    CHECK_EQ(desmm_nexus_sign_out(m, &out), 0);
    CHECK(!take(out).bool_or("signed_in"));
    CHECK_EQ(desmm_check_updates_nexus(m, nullptr, nullptr, nullptr, &out), 0);
    CHECK_EQ(take(out).get("updates")->array.size(), size_t(0));
    desmm_close(m);
}

// ------------------------------------------------------------------------------------- the two bugs found with a real account

namespace {

// A files.json entry the way Nexus really sends big files: size_in_bytes null (or 0), only the rounded kilobytes.
std::string raw_file(int id, const std::string& name, const std::string& file_name, bool primary, const std::string& category, const std::string& kb, const std::string& bytes) {
    return R"({"id":[)" + std::to_string(id) + R"(,2952],"uid":1,"file_id":)" + std::to_string(id) + R"(,"name":")" + name + R"(","version":"1","category_id":1,"category_name":")" + category + R"(","is_primary":)" +
           (primary ? "true" : "false") + R"(,"size":)" + kb + R"(,"file_name":")" + file_name + R"(","uploaded_timestamp":1700000000,"mod_version":"1","description":"","size_kb":)" + kb + R"(,"size_in_bytes":)" + bytes + "}";
}

}  // namespace

TEST(nexus_a_size_given_only_in_rounded_kilobytes_is_checked_with_the_rounding_allowed) {
    auto f = parse_nexus_files(R"({"files":[)" + raw_file(725, "PC Remaster", "a b.zip", false, "MAIN", "409598", "null") + "," + raw_file(712, "x", "x.zip", false, "OLD_VERSION", "226453", "0") + "," +
                               raw_file(736, "r", "r.zip", false, "MAIN", "0", "922") + "," + raw_file(740, "z", "z.zip", false, "MAIN", "0", "null") + R"(],"file_updates":[]})");
    CHECK_OK(f);
    CHECK_EQ(f->find(725)->size_bytes, uint64_t(409598) * 1024);
    CHECK_EQ(f->find(725)->size_slack, uint64_t(1024));
    CHECK_EQ(f->find(712)->size_slack, uint64_t(1024));
    CHECK_EQ(f->find(736)->size_bytes, uint64_t(922));   // exact bytes: no slack
    CHECK_EQ(f->find(736)->size_slack, uint64_t(0));
    CHECK_EQ(f->find(740)->size_bytes, uint64_t(0));     // nothing known: no size check at all
}

TEST(nexus_a_normal_file_is_not_called_a_mismatch_when_nexus_only_gave_rounded_kilobytes) {
    Nx t;
    // zip1 is a few hundred bytes: "1 KB" is within the rounding; "3 KB" is not
    t.http.routes[files_url(91)] = {Route{200, R"({"files":[)" + raw_file(1001, "Cool Fog", "Cool Fog 91 1 2026-07-31T23-13Z n107fkQpx.zip", true, "MAIN", "1", "null") + R"(],"file_updates":[]})"}};
    auto ok = t.m->install_nexus(t.request(false));
    CHECK_OK(ok);
    Nx u;
    u.http.routes[files_url(91)] = {Route{200, R"({"files":[)" + raw_file(1001, "Cool Fog", "Cool Fog.zip", true, "MAIN", "3", "null") + R"(],"file_updates":[]})"}};
    CHECK_ERR(u.m->install_nexus(u.request(false)), ErrorCode::SizeMismatch);
}

TEST(nexus_a_download_with_no_content_length_is_still_checked_against_the_announced_size) {
    Nx t;
    t.http.routes[cdn_url(91, 1001)] = {Route{.status = 200, .body = t.zip1, .hide_length = true}};   // chunked, right bytes
    CHECK_OK(t.m->install_nexus(t.request(false)));
    Nx u;
    u.http.routes[cdn_url(91, 1001)] = {Route{.status = 200, .body = u.zip1 + "tampered", .hide_length = true}};   // chunked, wrong bytes
    CHECK_ERR(u.m->install_nexus(u.request(false)), ErrorCode::SizeMismatch);
    CHECK(u.m->state()->mods.empty());
}

TEST(nexus_a_download_address_with_spaces_and_accents_is_encoded_not_refused) {
    // the real cause of "Royal HUD": its file name has spaces, and the CDN address carried them
    Nx t;
    t.http.routes[link_url(91, 1001)] = {Route{200, link_json("https://cf-files.nexusmods.com/cdn/2952/91/Royal HUD-91-1-5-2 \xC3\xA9.zip?md5=a_b&expires=1")}};
    const std::string enc = "https://cf-files.nexusmods.com/cdn/2952/91/Royal%20HUD-91-1-5-2%20%C3%A9.zip?md5=a_b&expires=1";
    t.http.routes[enc] = {Route{200, t.zip1}};
    CHECK_OK(t.m->install_nexus(t.request(false)));
    bool asked = false;
    for (const HttpRequest& q : t.http.requests) asked = asked || q.url == enc;
    CHECK(asked);
    // an address that is already encoded is left alone
    Nx u;
    u.http.routes[link_url(91, 1001)] = {Route{200, link_json("https://cf-files.nexusmods.com/cdn/a%20b.zip")}};
    u.http.routes["https://cf-files.nexusmods.com/cdn/a%20b.zip"] = {Route{200, u.zip1}};
    CHECK_OK(u.m->install_nexus(u.request(false)));
    // an answer with no usable address is the answer's fault, not the connection's
    Nx v;
    v.http.routes[link_url(91, 1001)] = {Route{200, link_json("http://insecure.example/x.zip")}};
    CHECK_ERR(v.m->install_nexus(v.request(false)), ErrorCode::NexusBadAnswer);
}

TEST(nexus_a_refusing_download_server_is_reported_with_its_status_not_as_no_internet) {
    for (int status : {403, 404, 429, 503}) {
        Nx t;
        t.http.routes[cdn_url(91, 1001)] = {Route{status, ""}};
        auto r = t.m->install_nexus(t.request(false));
        CHECK_ERR(r, ErrorCode::HttpStatus);
        CHECK(r.error().message.find(status == 404 ? "no longer available" : std::to_string(status)) != std::string::npos);
    }
    Nx n;   // really no connection
    n.http.routes[cdn_url(91, 1001)] = {Route{.status = 200, .network_error = true}};
    CHECK_ERR(n.m->install_nexus(n.request(false)), ErrorCode::NetworkError);
}

TEST(nexus_a_second_main_file_of_the_same_mod_gets_its_own_folder) {
    Nx t;
    const std::string zipb = th::build_zip({file("menu/c.tpf", "preset")});
    t.http.routes[files_url(91)] = {Route{200, files_json({{1001, "Cool Fog", "Cool Fog-91-1-0-1700000000.zip", "1.0", "MAIN", true, t.zip1.size()}, {1005, "Preset", "Preset-91-1-0-1700000005.zip", "1.0", "MAIN", false, zipb.size()}})}};
    t.http.routes[link_url(91, 1005)] = {Route{200, link_json(cdn_url(91, 1005))}};
    t.http.routes[cdn_url(91, 1005)] = {Route{200, zipb}};
    CHECK_OK(t.m->install_nexus(t.request(false)));
    NexusInstallRequest rq = t.request(false);
    rq.files[0].file_id = 1005;
    rq.files[0].label = "Preset";
    CHECK_OK(t.m->install_nexus(rq));
    CHECK_EQ(t.m->state()->mods.size(), size_t(2));
    CHECK(t.m->state()->mods.count("Cool Fog") == 1);
    CHECK(t.m->state()->mods.count("Cool Fog - Preset") == 1);
    // installing the first one again updates its own folder, not the other
    CHECK_OK(t.m->install_nexus(t.request(false)));
    CHECK_EQ(t.m->state()->mods.size(), size_t(2));
}
