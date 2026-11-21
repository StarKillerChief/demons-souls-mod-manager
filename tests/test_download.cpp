// SPDX-License-Identifier: MIT
// Downloads (HTTPS only, SHA-256, resume, cache), the GitHub Releases resolver and the Nexus stub.
// Everything goes through a mock IHttpClient: these tests never touch the network.
#include <algorithm>
#include <atomic>
#include <deque>
#include <set>

#include "helpers.hpp"
#include "desmm/download.hpp"
#include "desmm/sha256.hpp"
#include "desmm/sources.hpp"

using namespace desmm;
using th::Env;
using th::file;

namespace {

struct Route {
    int status = 200;
    std::string body;
    bool honor_range = true;
    int fail_after = -1;          // send this many body bytes, then drop the connection (a NetworkError)
    std::string content_range_total_override;
};

class MockHttp final : public IHttpClient {
public:
    std::map<std::string, std::deque<Route>> routes;
    std::vector<HttpRequest> requests;

    Status get(const HttpRequest& rq, const HttpCallbacks& cb) override {
        requests.push_back(rq);
        auto it = routes.find(rq.url);
        if (it == routes.end() || it->second.empty()) {
            HttpHead h;
            h.status = 404;
            if (cb.on_head) cb.on_head(h);
            return ok_status();
        }
        Route r = it->second.front();
        if (it->second.size() > 1) it->second.pop_front();   // the last route repeats
        std::string body = r.body;
        HttpHead h;
        h.status = r.status;
        h.total_length = r.body.size();
        if (r.status == 200 && rq.range_from && r.honor_range && *rq.range_from > 0) {
            if (*rq.range_from >= r.body.size()) {
                h.status = 416;
            } else {
                h.status = 206;
                h.range_start = *rq.range_from;
                body = r.body.substr(size_t(*rq.range_from));
            }
        }
        h.content_length = body.size();
        if (cb.on_head && !cb.on_head(h)) return ok_status();
        size_t sent = 0;
        while (sent < body.size()) {
            const size_t n = std::min<size_t>(1000, body.size() - sent);
            if (r.fail_after >= 0 && int(sent + n) > r.fail_after) {
                const size_t part = size_t(r.fail_after) > sent ? size_t(r.fail_after) - sent : 0;
                if (part && cb.on_data) cb.on_data(body.data() + sent, part);
                return make_error(ErrorCode::NetworkError, rq.url, "The connection was lost while downloading.", "Check your internet connection.");
            }
            if (cb.on_data && !cb.on_data(body.data() + sent, n)) return ok_status();
            sent += n;
        }
        return ok_status();
    }
};

std::string payload(size_t n = 5000) {
    std::string s;
    for (size_t i = 0; i < n; ++i) s.push_back(char('a' + (i * 7 + i / 13) % 26));
    return s;
}

DownloadOptions opts(const th::TempDir& d) {
    DownloadOptions o;
    o.cache_dir = d / "cache";
    o.retry_delay_ms = 0;
    return o;
}

DownloadRequest req(const std::string& url, const std::string& body, bool with_hash = true) {
    DownloadRequest r;
    r.url = url;
    r.sha256 = with_hash ? sha256_hex(body) : std::string();
    r.size = body.size();
    r.label = "Test Mod";
    return r;
}

const char* kUrl = "https://example.invalid/mods/test.zip";

}  // namespace

TEST(download_verifies_sha256_and_caches_by_content) {
    th::TempDir d;
    MockHttp http;
    const std::string body = payload();
    http.routes[kUrl] = {Route{200, body}};
    auto r = download_to_cache(http, req(kUrl, body), opts(d));
    CHECK_OK(r);
    CHECK(r->verified);
    CHECK(!r->from_cache);
    CHECK_EQ(r->sha256, sha256_hex(body));
    CHECK_EQ(th::read_file(r->path), body);
    CHECK_EQ(path_to_utf8(r->path.filename()), sha256_hex(body) + ".zip");
    CHECK(!fs::exists(d / "cache/partial") || th::list_dir(d / "cache/partial").empty());
    // the second time nothing is downloaded
    auto again = download_to_cache(http, req(kUrl, body), opts(d));
    CHECK_OK(again);
    CHECK(again->from_cache);
    CHECK_EQ(http.requests.size(), size_t(1));
}

TEST(download_with_a_wrong_checksum_is_refused_and_not_kept) {
    th::TempDir d;
    MockHttp http;
    http.routes[kUrl] = {Route{200, payload()}};
    DownloadRequest r = req(kUrl, "something else entirely");
    r.size = 0;   // (the size check is not what is being tested)
    auto res = download_to_cache(http, r, opts(d));
    CHECK_ERR(res, ErrorCode::HashMismatch);
    CHECK(!res.error().hint.empty());
    CHECK(!fs::exists(d / "cache/archives") || th::list_dir(d / "cache/archives").empty());
    CHECK(!fs::exists(d / "cache/partial") || th::list_dir(d / "cache/partial").empty());
}

TEST(download_only_over_https) {
    th::TempDir d;
    MockHttp http;
    for (const char* bad : {"http://example.invalid/a.zip", "ftp://example.invalid/a.zip", "file:///C:/a.zip", "https://user:pw@example.invalid/a.zip",
                            "//example.invalid/a.zip", "example.invalid/a.zip", "https://", "http://127.0.0.1/a.zip", "http://localhost/a.zip"}) {
        auto res = download_to_cache(http, req(bad, "x"), opts(d));
        CHECK_ERR(res, ErrorCode::InsecureUrl);
    }
    CHECK(http.requests.empty());   // nothing was even attempted
    // plain http to the local machine is a test-only switch that is off by default
    DownloadOptions o = opts(d);
    o.url_policy.allow_loopback_http = true;
    http.routes["http://127.0.0.1/a.zip"] = {Route{200, "x"}};
    CHECK_OK(download_to_cache(http, req("http://127.0.0.1/a.zip", "x"), o));
}

TEST(download_without_a_checksum_needs_an_explicit_choice) {
    th::TempDir d;
    MockHttp http;
    const std::string body = payload();
    http.routes[kUrl] = {Route{200, body}};
    DownloadRequest r = req(kUrl, body, false);
    CHECK_ERR(download_to_cache(http, r, opts(d)), ErrorCode::HashRequired);
    CHECK(http.requests.empty());
    r.allow_unverified = true;
    auto ok = download_to_cache(http, r, opts(d));
    CHECK_OK(ok);
    CHECK(!ok->verified);
    CHECK_EQ(ok->sha256, sha256_hex(body));   // the digest is recorded locally
    DownloadRequest bad = req(kUrl, body);
    bad.sha256 = "not-a-digest";
    CHECK_ERR(download_to_cache(http, bad, opts(d)), ErrorCode::InvalidArgument);
}

TEST(download_resumes_a_dropped_connection_with_a_range_request) {
    th::TempDir d;
    MockHttp http;
    const std::string body = payload(8000);
    Route drop{200, body};
    drop.fail_after = 3500;
    http.routes[kUrl] = {drop, Route{200, body}};
    std::vector<uint64_t> seen_done;
    OpContext ctx;
    ctx.on_progress = [&](const Progress& p) {
        if (p.step == "download") seen_done.push_back(p.done);
    };
    auto r = download_to_cache(http, req(kUrl, body), opts(d), ctx);
    CHECK_OK(r);
    CHECK_EQ(th::read_file(r->path), body);
    CHECK_EQ(http.requests.size(), size_t(2));
    CHECK(!http.requests[0].range_from.has_value());
    CHECK_EQ(http.requests[1].range_from.value_or(0), uint64_t(3500));   // asked only for the rest
    CHECK(!seen_done.empty());
}

TEST(download_restarts_when_the_server_ignores_range) {
    th::TempDir d;
    MockHttp http;
    const std::string body = payload(6000);
    Route drop{200, body};
    drop.fail_after = 2000;
    Route full{200, body};
    full.honor_range = false;
    http.routes[kUrl] = {drop, full};
    auto r = download_to_cache(http, req(kUrl, body), opts(d));
    CHECK_OK(r);
    CHECK_EQ(th::read_file(r->path), body);   // not a 2000-byte prefix repeated
}

TEST(download_retries_server_errors_then_gives_up_with_a_plain_message) {
    th::TempDir d;
    MockHttp http;
    const std::string body = payload();
    http.routes[kUrl] = {Route{503, ""}, Route{200, body}};
    CHECK_OK(download_to_cache(http, req(kUrl, body), opts(d)));
    CHECK_EQ(http.requests.size(), size_t(2));

    th::TempDir d2;
    MockHttp down;
    down.routes[kUrl] = {Route{500, ""}};
    DownloadOptions o = opts(d2);
    o.max_attempts = 3;
    auto r = download_to_cache(down, req(kUrl, body), o);
    CHECK(!r.ok());
    CHECK_EQ(down.requests.size(), size_t(3));
    CHECK(r.error().message.find("Test Mod") != std::string::npos);
    CHECK(!r.error().hint.empty());
}

TEST(download_does_not_retry_a_missing_file) {
    th::TempDir d;
    MockHttp http;
    http.routes[kUrl] = {Route{404, ""}};
    auto r = download_to_cache(http, req(kUrl, "x"), opts(d));
    CHECK_ERR(r, ErrorCode::HttpStatus);
    CHECK_EQ(http.requests.size(), size_t(1));
    CHECK(r.error().message.find("no longer available") != std::string::npos);
}

TEST(download_refuses_a_size_that_is_not_the_announced_one) {
    th::TempDir d;
    MockHttp http;
    http.routes[kUrl] = {Route{200, payload(3000)}};
    DownloadRequest r = req(kUrl, payload(3000));
    r.size = 9999;
    CHECK_ERR(download_to_cache(http, r, opts(d)), ErrorCode::SizeMismatch);
}

TEST(download_cancel_keeps_the_partial_file_for_resuming) {
    th::TempDir d;
    MockHttp http;
    const std::string body = payload(9000);
    http.routes[kUrl] = {Route{200, body}};
    std::atomic<bool> cancel{false};
    OpContext ctx;
    ctx.cancel = &cancel;
    ctx.on_progress = [&](const Progress& p) {
        if (p.step == "download" && p.done >= 3000) cancel = true;
    };
    auto r = download_to_cache(http, req(kUrl, body), opts(d), ctx);
    CHECK_ERR(r, ErrorCode::Cancelled);
    CHECK(!th::list_dir(d / "cache/partial").empty());
    cancel = false;
    auto resumed = download_to_cache(http, req(kUrl, body), opts(d));
    CHECK_OK(resumed);
    CHECK(http.requests.back().range_from.has_value());
    CHECK_EQ(th::read_file(resumed->path), body);
}

TEST(download_progress_is_one_bar_from_download_to_verify) {
    th::TempDir d;
    MockHttp http;
    const std::string body = payload(20000);
    http.routes[kUrl] = {Route{200, body}};
    std::vector<Progress> seen;
    OpContext ctx;
    ctx.on_progress = [&](const Progress& p) { seen.push_back(p); };
    CHECK_OK(download_to_cache(http, req(kUrl, body), opts(d), ctx, 10, 60));
    double last = 0;
    bool dl = false, verify = false;
    for (auto& p : seen) {
        CHECK(p.percent >= 10 - 1e-9 && p.percent <= 60 + 1e-9);
        CHECK(p.percent >= last - 1e-9);
        last = p.percent;
        dl = dl || p.step == "download";
        verify = verify || p.step == "verify";
    }
    CHECK(dl && verify);
    CHECK(last >= 59.9);
}

TEST(cache_local_archive_copies_once_by_content) {
    th::TempDir d;
    th::write_file(d / "a.zip", "same bytes");
    th::write_file(d / "b.zip", "same bytes");
    auto a = cache_local_archive(d / "a.zip", d / "cache");
    auto b = cache_local_archive(d / "b.zip", d / "cache");
    CHECK_OK(a);
    CHECK_OK(b);
    CHECK(a->path == b->path);
    CHECK(b->from_cache);
    CHECK_EQ(th::list_dir(d / "cache/archives").size(), size_t(1));
}

// ----------------------------------------------------------------------------------------------------------- GitHub

namespace {
std::string release_json(const std::string& tag, const std::string& zip_url, const std::string& digest, uint64_t size) {
    return R"({"tag_name":")" + tag + R"(","name":"Release )" + tag + R"(","body":"Changelog\nline","published_at":"2026-11-01T10:00:00Z","prerelease":false,"draft":false,"assets":[)" +
           R"({"name":"mod.zip","browser_download_url":")" + zip_url + R"(","size":)" + std::to_string(size) + R"(,"content_type":"application/zip","digest":")" + digest + R"("},)" +
           R"({"name":"source.tar.gz","browser_download_url":"https://example.invalid/src.tgz","size":10,"digest":null}]})";
}
}  // namespace

TEST(github_release_parsing_and_asset_choice) {
    const std::string zip_url = "https://github.com/o/r/releases/download/v1.2.0/mod.zip";
    auto rel = parse_github_release(release_json("v1.2.0", zip_url, "sha256:" + sha256_hex("abc"), 3), "o/r");
    CHECK_OK(rel);
    CHECK_EQ(rel->tag, std::string("v1.2.0"));
    CHECK_EQ(rel->body, std::string("Changelog\nline"));
    CHECK_EQ(rel->assets.size(), size_t(2));
    CHECK_EQ(rel->assets[0].sha256, sha256_hex("abc"));   // from the API's digest
    CHECK(rel->assets[1].sha256.empty());
    auto a = pick_asset(rel.value());
    CHECK_OK(a);
    CHECK_EQ(a->name, std::string("mod.zip"));
    CHECK_EQ(pick_asset(rel.value(), "MOD.ZIP")->name, std::string("mod.zip"));
    auto missing = pick_asset(rel.value(), "other.zip");
    CHECK_ERR(missing, ErrorCode::AssetNotFound);
    CHECK_EQ(missing.error().related.size(), size_t(2));   // the choices, for the caller to ask

    ReleaseInfo two = rel.value();
    two.assets.push_back({"mod-lite.zip", "https://example.invalid/l.zip", 1, "", ""});
    auto ambiguous = pick_asset(two);
    CHECK_ERR(ambiguous, ErrorCode::AssetNotFound);
    CHECK_EQ(ambiguous.error().related.size(), size_t(2));
    ReleaseInfo sevenz;
    sevenz.repo = "o/r";
    sevenz.assets.push_back({"mod.7z", "https://example.invalid/m.7z", 1, "", ""});
    CHECK_ERR(pick_asset(sevenz), ErrorCode::Unsupported);
    CHECK(!parse_github_release("not json", "o/r").ok());
    CHECK(!parse_github_releases("{}", "o/r").ok());
}

TEST(github_resolver_asks_the_api_with_the_right_headers_and_urls) {
    MockHttp http;
    http.routes["https://api.github.com/repos/owner/my-mod/releases/latest"] = {Route{200, release_json("v2.0.0", "https://x.invalid/m.zip", "", 1)}};
    http.routes["https://api.github.com/repos/owner/my-mod/releases/tags/v1.0.0"] = {Route{200, release_json("v1.0.0", "https://x.invalid/m1.zip", "", 1)}};
    http.routes["https://api.github.com/repos/owner/my-mod/releases?per_page=30"] = {Route{200, "[" + release_json("v2.0.0", "https://x.invalid/m.zip", "", 1) + "]"}};
    http.routes["https://api.github.com/repos/owner/gone/releases/latest"] = {Route{404, ""}};
    http.routes["https://api.github.com/repos/owner/busy/releases/latest"] = {Route{403, ""}};
    GitHubResolver gh(http);
    CHECK_EQ(gh.latest("owner/my-mod")->tag, std::string("v2.0.0"));
    CHECK_EQ(gh.by_tag("owner/my-mod", "v1.0.0")->tag, std::string("v1.0.0"));
    CHECK_EQ(gh.list("owner/my-mod")->size(), size_t(1));
    bool accept = false;
    for (const auto& h : http.requests[0].headers)
        if (h.first == "Accept" && h.second == "application/vnd.github+json") accept = true;
    CHECK(accept);
    CHECK_ERR(gh.latest("owner/gone"), ErrorCode::ReleaseNotFound);
    auto busy = gh.latest("owner/busy");
    CHECK_ERR(busy, ErrorCode::HttpStatus);
    CHECK(busy.error().message.find("limiting") != std::string::npos);
    // a tag is escaped; a bad repo name never reaches the network
    const size_t before = http.requests.size();
    (void)gh.by_tag("owner/my-mod", "v1/../x y");
    CHECK(http.requests.back().url.find("v1%2F..%2Fx%20y") != std::string::npos);
    for (const char* bad : {"", "owner", "owner/", "/name", "a/b/c", "o wner/name", "owner/na me", "../x", "owner/..", "owner/na?me", "own#er/name"})
        CHECK_ERR(gh.latest(bad), ErrorCode::InvalidArgument);
    CHECK_EQ(http.requests.size(), before + 1);
    CHECK(valid_github_repo("Some-Owner/my_mod.v2"));
}

TEST(github_install_end_to_end_with_a_mock_server) {
    Env env;
    MockHttp http;
    th::write_zip(env.root / "build/release.zip", {file("menu/m.tpf", "from github"), file("param/gameparam/p.bin", "gp")});
    const std::string zip = th::read_file(env.root / "build/release.zip");
    const std::string url = "https://github.com/owner/my-mod/releases/download/v2.0.0/my-mod.zip";
    http.routes["https://api.github.com/repos/owner/my-mod/releases/latest"] = {Route{200, release_json("v2.0.0", url, "sha256:" + sha256_hex(zip), zip.size())}};
    http.routes[url] = {Route{200, zip}};
    auto opt = env.options();
    opt.http = &http;
    auto mr = Manager::open(opt);
    CHECK_OK(mr);
    auto& m = *mr.value();

    std::vector<Progress> seen;
    OpContext ctx;
    ctx.on_progress = [&](const Progress& p) { seen.push_back(p); };
    GithubInstallRequest rq;
    rq.repo = "owner/my-mod";
    rq.asset = "mod.zip";
    rq.name = "My Mod";
    auto r = m.install_github(rq, ctx);
    CHECK_OK(r);
    CHECK(r->enabled);                                      // a catalog's mod lands on
    CHECK_EQ(r->info.kind, Kind::Gameplay);
    CHECK_EQ(th::read_file(env.mods() / "My Mod/menu/m.tpf"), std::string("from github"));
    auto st = m.state();
    CHECK_EQ(st->mods["My Mod"].source.kind, std::string("github"));
    CHECK_EQ(st->mods["My Mod"].source.repo, std::string("owner/my-mod"));
    CHECK_EQ(st->mods["My Mod"].source.tag, std::string("v2.0.0"));
    CHECK_EQ(st->mods["My Mod"].version, std::string("v2.0.0"));
    CHECK(m.order()->file[0].on);
    // one bar through resolve -> download -> verify -> extract -> swap -> finish
    std::set<std::string> steps;
    double last = -1;
    for (auto& p : seen) {
        steps.insert(p.step);
        CHECK(p.percent >= last - 1e-9);
        last = p.percent;
    }
    for (const char* s : {"resolve", "download", "verify", "snapshot", "extract", "swap", "finish"}) CHECK(steps.count(s));
    // every request was HTTPS
    for (const auto& q : http.requests) CHECK_EQ(q.url.compare(0, 8, "https://"), 0);
    // updating from the cache: the archive is already there, so no second download of the asset
    GithubInstallRequest up = rq;
    up.replace = true;
    const size_t asset_requests = std::count_if(http.requests.begin(), http.requests.end(), [&](const HttpRequest& q) { return q.url == url; });
    CHECK_OK(m.install_github(up));
    const size_t asset_requests2 = std::count_if(http.requests.begin(), http.requests.end(), [&](const HttpRequest& q) { return q.url == url; });
    CHECK_EQ(asset_requests, size_t(1));
    CHECK_EQ(asset_requests2, size_t(1));
}

TEST(github_install_refuses_a_tampered_or_unverifiable_asset) {
    Env env;
    MockHttp http;
    const std::string good = "the real archive bytes";
    const std::string url = "https://github.com/o/r/releases/download/v1/a.zip";
    http.routes["https://api.github.com/repos/o/r/releases/latest"] = {Route{200, release_json("v1", url, "sha256:" + sha256_hex(good), good.size())}};
    std::string tampered = good;
    tampered[3] = 'X';
    http.routes[url] = {Route{200, tampered}};   // same length, other bytes
    auto opt = env.options();
    opt.http = &http;
    auto mr = Manager::open(opt);
    auto& m = *mr.value();
    GithubInstallRequest rq;
    rq.repo = "o/r";
    rq.asset = "mod.zip";
    rq.name = "M";
    CHECK_ERR(m.install_github(rq), ErrorCode::HashMismatch);
    CHECK(!fs::exists(env.mods() / "M"));

    // no digest in the listing: refused unless the caller says otherwise
    th::write_zip(env.root / "build/ok.zip", {file("menu/x.tpf")});
    const std::string zip = th::read_file(env.root / "build/ok.zip");
    http.routes["https://api.github.com/repos/o/r/releases/latest"] = {Route{200, release_json("v1", url, "", zip.size())}};
    http.routes[url] = {Route{200, zip}};
    CHECK_ERR(m.install_github(rq), ErrorCode::HashRequired);
    rq.allow_unverified = true;
    CHECK_OK(m.install_github(rq));
    CHECK(fs::exists(env.mods() / "M/menu/x.tpf"));
}

TEST(github_install_rejects_a_bad_repo_name_without_touching_the_network) {
    Env env;
    GithubInstallRequest rq;
    rq.repo = "../bad";
    // a bad repo name is reported as such, with no network involved
    auto opt = env.options();
    MockHttp http;
    opt.http = &http;
    auto mr = Manager::open(opt);
    CHECK_ERR(mr.value()->install_github(rq), ErrorCode::InvalidArgument);
    CHECK(http.requests.empty());
}

// ------------------------------------------------------------------------------------------------------------ Nexus

TEST(nexus_is_an_interface_only_and_never_calls_out) {
    NexusUnavailable nx;
    CHECK(!nx.available());
    auto r = nx.resolve({12345, 678});
    CHECK_ERR(r, ErrorCode::NexusNotAvailable);
    CHECK(!r.error().hint.empty());
    // the headers every future Nexus request must carry
    auto h = nexus_headers("1.2.3");
    CHECK_EQ(h.size(), size_t(2));
    CHECK_EQ(h[0].first, std::string("Application-Name"));
    CHECK_EQ(h[0].second, std::string("Demons Souls Mod Manager"));
    CHECK_EQ(std::string(kNexusApplicationName), std::string("Demons Souls Mod Manager"));
    CHECK_EQ(h[1].first, std::string("Application-Version"));
    CHECK_EQ(h[1].second, std::string("1.2.3"));
}
