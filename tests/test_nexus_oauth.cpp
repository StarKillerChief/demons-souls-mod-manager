// SPDX-License-Identifier: MIT
// Signing in to Nexus through the browser (nexus_oauth.hpp). The "browser" is a socket of this test on 127.0.0.1, Nexus is the
// mock HTTP client: no network, no real account. The tokens are made up.
#include <atomic>
#include <chrono>
#include <future>
#include <mutex>
#include <thread>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>

#include "desmm/json.hpp"
#include "desmm/util.hpp"
#include "desmm/nexus_oauth.hpp"
#include "desmm/manager.hpp"
#include "helpers.hpp"
#include "mock_net.hpp"

using namespace desmm;
using th::Env;
using th::MockHttp;
using th::Route;

namespace {

const std::string kToken = "https://users.nexusmods.com/oauth/token";
const std::string kRevoke = "https://users.nexusmods.com/oauth/revoke";
const std::string kValidate = "https://api.nexusmods.com/v1/users/validate.json";

std::string jwt(const std::string& name = "Tester", const std::string& roles = "\"member\",\"premium\"", int id = 77) {
    return base64url_encode(R"({"alg":"RS256"})") + "." + base64url_encode(R"({"user":{"id":)" + std::to_string(id) + R"(,"username":")" + name + R"(","membership_roles":[)" + roles + "]}}") + ".c2ln";
}
std::string tokens(const std::string& access, const std::string& refresh, int expires = 3600) {
    return R"({"access_token":")" + access + R"(","token_type":"Bearer","expires_in":)" + std::to_string(expires) + R"(,"refresh_token":")" + refresh + "\"}";
}
std::string user_json() { return R"({"user_id":77,"key":"x","name":"Tester","is_premium":true,"is_supporter":false})"; }
std::string header_of(const HttpRequest& r, const std::string& name) {
    for (const auto& [k, v] : r.headers)
        if (ascii_lower(k) == ascii_lower(name)) return v;
    return {};
}
std::string query_of(const std::string& url, const std::string& name) {
    const size_t at = url.find(name + "=");
    if (at == std::string::npos) return {};
    const size_t a = at + name.size() + 1;
    return url.substr(a, url.find('&', a) - a);
}

/// A port that is free right now, so that two test runs do not meet.
uint16_t free_port() {
    WSADATA d{};
    WSAStartup(MAKEWORD(2, 2), &d);
    SOCKET s = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    bind(s, reinterpret_cast<sockaddr*>(&a), sizeof a);
    int n = sizeof a;
    getsockname(s, reinterpret_cast<sockaddr*>(&a), &n);
    closesocket(s);
    return ntohs(a.sin_port);
}

SOCKET dial(uint16_t port) {
    SOCKET s = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    DWORD ms = 5000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&ms), sizeof ms);
    if (connect(s, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0) {
        closesocket(s);
        return INVALID_SOCKET;
    }
    return s;
}

std::string visit(uint16_t port, const std::string& target, const std::string& host = {}) {
    SOCKET s = dial(port);
    if (s == INVALID_SOCKET) return "no connection";
    const std::string rq = "GET " + target + " HTTP/1.1\r\nHost: " + (host.empty() ? "127.0.0.1:" + std::to_string(port) : host) + "\r\nAccept: */*\r\n\r\n";
    send(s, rq.data(), int(rq.size()), 0);
    std::string out;
    char b[2048];
    for (int n; (n = recv(s, b, sizeof b, 0)) > 0;) out.append(b, size_t(n));
    closesocket(s);
    return out;
}

/// The mock client again, safe when two threads ask at once.
class LockedHttp final : public IHttpClient {
public:
    MockHttp m;
    std::mutex mu;
    std::function<void(const HttpRequest&)> before;
    Status get(const HttpRequest& rq, const HttpCallbacks& cb) override {
        if (before) before(rq);
        std::lock_guard<std::mutex> l(mu);
        return m.get(rq, cb);
    }
    int count(const std::string& url) {
        std::lock_guard<std::mutex> l(mu);
        int n = 0;
        for (const auto& r : m.requests) n += r.url == url;
        return n;
    }
};

NexusOAuthConfig config(uint16_t port = 47823) {
    NexusOAuthConfig c;
    c.client_id = "test_client";
    c.port = port;
    return c;
}

struct Signed {
    LockedHttp http;
    MemoryKeyStore keys, sessions;
    int64_t now = 1800000000;
    std::unique_ptr<NexusClient> c;
    explicit Signed(const std::string& access = jwt(), int64_t expires_in = 3600) {
        NexusSession s;
        s.access = access;
        s.refresh = "refresh-1";
        s.expires_at = now + expires_in;
        sessions.save(s.to_json());
        http.m.routes[kValidate] = {Route{200, user_json()}};
        http.m.routes[kRevoke] = {Route{200, "{}"}};
        NexusClientOptions o;
        o.http = &http;
        o.keys = &keys;
        o.sessions = &sessions;
        o.oauth = config();
        o.app_version = "9.8.7";
        o.clock = [this] { return now; };
        o.sleep = [](int) {};
        c = std::make_unique<NexusClient>(o);
    }
};

}  // namespace

TEST(oauth_the_challenge_is_the_one_of_rfc_7636) {
    CHECK_EQ(pkce_challenge("dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk"), std::string("E9Melhoa2OwvFrEMTJguCHaoeK1t8URWbuGJSstw-cM"));
    const std::string a = oauth_random(48), b = oauth_random(48);
    CHECK_EQ(a.size(), size_t(64));
    CHECK(a != b);
    CHECK_EQ(base64url_decode(base64url_encode(std::string("\0\xFF\x10 x", 5))), std::string("\0\xFF\x10 x", 5));
    CHECK_EQ(base64url_decode("a+b/"), std::string());
}

TEST(oauth_the_address_that_opens_carries_no_secret) {
    const std::string u = oauth_authorize_url(config(), "STATE", "CHAL");
    CHECK_EQ(u.compare(0, 44, "https://users.nexusmods.com/oauth/authorize?"), 0);
    CHECK_EQ(query_of(u, "client_id"), std::string("test_client"));
    CHECK_EQ(query_of(u, "code_challenge_method"), std::string("S256"));
    CHECK_EQ(query_of(u, "redirect_uri"), std::string("http%3A%2F%2F127.0.0.1%3A47823%2Fcallback"));
    CHECK(u.find("verifier") == std::string::npos && u.find("secret") == std::string::npos);
}

TEST(oauth_only_our_own_callback_counts) {
    using K = OAuthCallback::Kind;
    const auto kind = [](const std::string& line, const std::string& host = "127.0.0.1:5000", const std::string& more = {}) {
        return parse_oauth_callback(line + "\r\nHost: " + host + more, 5000, "S1").kind;
    };
    const auto good = parse_oauth_callback("GET /callback?code=a%2Db&state=S1 HTTP/1.1\r\nhOsT: 127.0.0.1:5000", 5000, "S1");
    CHECK(good.kind == K::Code);
    CHECK_EQ(good.code, std::string("a-b"));
    CHECK(kind("GET /callback?error=access_denied&state=S1 HTTP/1.1") == K::Denied);
    CHECK(kind("GET /callback?code=a&state=S2 HTTP/1.1") == K::Ignore);               // somebody else's sign-in
    CHECK(kind("GET /callback?error=x&state=S2 HTTP/1.1") == K::Ignore);              // nor can a page cancel ours
    CHECK(kind("GET /callback?code=a HTTP/1.1") == K::Ignore);
    CHECK(kind("GET /callback?code=a&state=S1&state=S1 HTTP/1.1") == K::Ignore);
    CHECK(kind("GET /callback?code=a&code=b&state=S1 HTTP/1.1") == K::Ignore);
    CHECK(kind("GET /callback?code=a%0D%0Ab&state=S1 HTTP/1.1") == K::Ignore);        // no line breaks into a later request
    CHECK(kind("GET /callback?code=" + std::string(3000, 'a') + "&state=S1 HTTP/1.1") == K::Ignore);
    CHECK(kind("POST /callback?code=a&state=S1 HTTP/1.1") == K::Ignore);
    CHECK(kind("GET /other?code=a&state=S1 HTTP/1.1") == K::Ignore);
    CHECK(kind("GET /favicon.ico HTTP/1.1") == K::Ignore);
    CHECK(kind("GET /callback?code=a&state=S1 HTTP/1.1", "evil.example:5000") == K::Ignore);   // DNS rebinding
    CHECK(kind("GET /callback?code=a&state=S1 HTTP/1.1", "127.0.0.1:5000", "\r\nHost: x") == K::Ignore);
    CHECK(parse_oauth_callback("GET /callback?code=a&state= HTTP/1.1\r\nHost: 127.0.0.1:5000", 5000, "").kind == K::Ignore);
    CHECK(parse_oauth_callback("", 5000, "S1").kind == K::Ignore);
}

TEST(oauth_a_whole_sign_in_through_the_browser) {
    Env env;
    LockedHttp http;
    const uint16_t port = free_port();
    http.m.routes[kToken] = {Route{200, tokens(jwt(), "refresh-1")}};
    http.m.routes[kValidate] = {Route{200, user_json()}};
    http.m.routes[kRevoke] = {Route{200, "{}"}};
    MemoryKeyStore keys, sessions;
    keys.save("OLD-PERSONAL-KEY-0123456789");
    ManagerOptions o = env.options();
    o.http = &http;
    o.nexus_keys = &keys;
    o.nexus_sessions = &sessions;
    o.nexus_oauth = config(port);
    o.builtin_catalog = false;
    auto m = Manager::open(o);
    CHECK_OK(m);
    CHECK(m.value()->nexus_status()->sso_available);

    std::string opened, wrong, right;
    std::thread browser;
    NexusOAuthLogin how;
    how.page_ok = "Pronto <b>";
    how.open_browser = [&](const std::string& url) {
        opened = url;
        browser = std::thread([&, url] {
            SOCKET silent = dial(port);                                          // a browser opens spare connections that say nothing
            wrong = visit(port, "/callback?code=evil&state=guess");               // another page tries its luck
            visit(port, "/favicon.ico");
            right = visit(port, "/callback?code=CODE-1&state=" + query_of(url, "state"));
            closesocket(silent);
        });
    };
    auto st = m.value()->nexus_sign_in_sso(how);
    browser.join();
    CHECK_OK(st);
    CHECK(st->signed_in);
    CHECK_EQ(st->user.name, std::string("Tester"));
    CHECK(wrong.find("404") != std::string::npos);
    CHECK(right.find("200 OK") != std::string::npos);
    CHECK(right.find("Pronto &lt;b&gt;") != std::string::npos);
    CHECK(right.find("default-src 'none'") != std::string::npos);
    CHECK(right.find("no-store") != std::string::npos);
    CHECK(right.find("CODE-1") == std::string::npos);

    const HttpRequest& ex = http.m.requests.at(0);
    CHECK_EQ(ex.url, kToken);
    CHECK_EQ(ex.method, std::string("POST"));
    CHECK(ex.no_redirect);
    CHECK_EQ(query_of(ex.body, "code"), std::string("CODE-1"));
    CHECK_EQ(query_of(ex.body, "grant_type"), std::string("authorization_code"));
    CHECK_EQ(pkce_challenge(query_of(ex.body, "code_verifier")), query_of(opened, "code_challenge"));   // the secret stayed here until now
    CHECK(opened.find(query_of(ex.body, "code_verifier")) == std::string::npos);

    CHECK(sessions.load()->find("refresh-1") != std::string::npos);
    CHECK_EQ(keys.load().value(), std::string());                    // the personal key is not needed any more
    CHECK_OK(m.value()->nexus_refresh_user());
    const HttpRequest& v = http.m.requests.back();
    CHECK_EQ(header_of(v, "Authorization"), "Bearer " + jwt());
    CHECK_EQ(header_of(v, "apikey"), std::string());
    CHECK(v.no_redirect);

    CHECK_OK(m.value()->nexus_sign_out());
    CHECK_EQ(sessions.load().value(), std::string());
    CHECK_EQ(http.count(kRevoke), 1);
    CHECK(!m.value()->nexus_status()->signed_in);
}

TEST(oauth_refused_given_up_too_late_and_a_busy_port) {
    LockedHttp http;
    const auto c = config(free_port());
    NexusOAuthLogin how;
    std::thread browser;
    how.open_browser = [&](const std::string& url) { browser = std::thread([&, url] { visit(c.port, "/callback?error=access_denied&state=" + query_of(url, "state")); }); };
    CHECK_ERR(nexus_oauth_login(http, c, how), ErrorCode::Cancelled);
    browser.join();

    std::atomic<bool> cancel{false};
    how.cancel = &cancel;
    how.open_browser = [&](const std::string&) { cancel = true; };
    CHECK_ERR(nexus_oauth_login(http, c, how), ErrorCode::Cancelled);

    how.cancel = nullptr;
    how.total_timeout_ms = 250;
    how.open_browser = nullptr;
    CHECK_ERR(nexus_oauth_login(http, c, how), ErrorCode::Cancelled);

    bool second_opened = false;   // a second copy of the program cannot listen beside the first
    how.total_timeout_ms = 3000;
    how.cancel = &cancel;
    cancel = false;
    how.open_browser = [&](const std::string&) {
        NexusOAuthLogin two;
        two.open_browser = [&](const std::string&) { second_opened = true; };
        CHECK_ERR(nexus_oauth_login(http, c, two), ErrorCode::NexusPortBusy);
        cancel = true;
    };
    CHECK_ERR(nexus_oauth_login(http, c, how), ErrorCode::Cancelled);
    CHECK(!second_opened);
    CHECK(http.m.requests.empty());

    NexusOAuthConfig off;   // no client id: the whole thing is off
    CHECK_ERR(nexus_oauth_login(http, off, how), ErrorCode::NexusNotAvailable);
    off.client_id = "bad id&x=1";
    CHECK(!off.usable());
}

TEST(oauth_an_answer_that_is_not_a_session_is_refused) {
    LockedHttp http;
    const auto c = config();
    const auto with = [&](int status, const std::string& body) {
        http.m.routes[kToken] = {Route{status, body}};
        return oauth_exchange(http, c, "1", "code", "verifier", 1000);
    };
    CHECK_EQ(with(200, tokens("abc.d.e", "r", 100)).value().expires_at, int64_t(1100));
    CHECK_ERR(with(400, "{\"error\":\"invalid_grant\"}"), ErrorCode::NexusSignInRequired);
    CHECK_ERR(with(503, ""), ErrorCode::HttpStatus);
    CHECK_ERR(with(403, "<html>blocked</html>"), ErrorCode::HttpStatus);   // a wall in front of the server: the session is not over
    CHECK_ERR(with(302, tokens("a", "b")), ErrorCode::HttpStatus);
    CHECK_ERR(with(200, "<html>"), ErrorCode::HttpStatus);
    CHECK_ERR(with(200, tokens("a\\r\\nX-Evil: 1", "b")), ErrorCode::HttpStatus);   // never into a header
    CHECK_ERR(with(200, tokens(std::string(20000, 'a'), "b")), ErrorCode::HttpStatus);
    CHECK_ERR(with(200, R"({"access_token":"a","token_type":"mac"})"), ErrorCode::HttpStatus);
    CHECK_ERR(user_from_access_token("a.b"), ErrorCode::HttpStatus);
    CHECK_ERR(user_from_access_token(jwt("Tester", "\"member\"", 0)), ErrorCode::HttpStatus);
    CHECK(!user_from_access_token(jwt("Tester", "\"member\"")).value().premium);
    CHECK(user_from_access_token(jwt("Tester", "\"lifetimepremium\"")).value().premium);
}

TEST(oauth_an_old_token_is_renewed_once_even_when_several_ask) {
    Signed s(jwt("Old"), 30);   // ends in 30 s: too close
    s.http.m.routes[kToken] = {Route{200, tokens(jwt("New"), "refresh-2")}};
    std::vector<std::future<bool>> all;
    for (int i = 0; i < 4; ++i) all.push_back(std::async(std::launch::async, [&] { return s.c->validate().ok(); }));
    for (auto& f : all) CHECK(f.get());
    CHECK_EQ(s.http.count(kToken), 1);
    CHECK(s.sessions.load()->find("refresh-2") != std::string::npos);
    for (const auto& r : s.http.m.requests)
        if (r.url == kValidate) CHECK_EQ(header_of(r, "Authorization"), "Bearer " + jwt("New"));
}

TEST(oauth_a_401_is_renewed_and_asked_again_but_only_once) {
    Signed s;
    s.http.m.routes[kValidate] = {Route{401, ""}, Route{200, user_json()}};
    s.http.m.routes[kToken] = {Route{200, tokens(jwt("New"), "refresh-2")}};
    CHECK_OK(s.c->validate());
    CHECK_EQ(s.http.count(kToken), 1);
    Signed t;
    t.http.m.routes[kValidate] = {Route{401, ""}};
    t.http.m.routes[kToken] = {Route{200, tokens(jwt("New"), "refresh-2")}};
    CHECK_ERR(t.c->validate(), ErrorCode::NexusSignInRequired);
    CHECK_EQ(t.http.count(kToken), 1);
}

TEST(oauth_a_refused_renewal_signs_out_and_a_lost_connection_does_not) {
    Signed s(jwt(), 10);
    s.http.m.routes[kToken] = {Route{400, "{\"error\":\"invalid_grant\"}"}};
    CHECK_ERR(s.c->validate(), ErrorCode::NexusSignInRequired);
    CHECK(!s.c->available());
    CHECK_EQ(s.sessions.load().value(), std::string());

    Signed t(jwt(), 10);
    Route down;
    down.network_error = true;
    t.http.m.routes[kToken] = {down, Route{200, tokens(jwt("New"), "refresh-2")}};
    CHECK_ERR(t.c->validate(), ErrorCode::NetworkError);
    CHECK(t.c->available());
    CHECK_OK(t.c->validate());
}

TEST(oauth_signing_out_during_a_renewal_stays_signed_out) {
    Signed s(jwt(), 10);
    s.http.m.routes[kToken] = {Route{200, tokens(jwt("New"), "refresh-2")}};
    bool once = false;
    s.http.before = [&](const HttpRequest& rq) {
        if (rq.url == kToken && !std::exchange(once, true)) CHECK_OK(s.c->sign_out());
    };
    CHECK_ERR(s.c->validate(), ErrorCode::NexusSignInRequired);
    CHECK(!s.c->available());
    CHECK_EQ(s.sessions.load().value(), std::string());
    CHECK_EQ(s.http.count(kRevoke), 2);   // the old one, and the one that came too late
}

TEST(oauth_a_session_renewed_by_another_copy_is_taken_over) {
    Signed s(jwt("Old"), 3600);
    CHECK_OK(s.c->validate());
    NexusSession newer{jwt("Other"), "refresh-9", s.now + 9000};
    s.sessions.save(newer.to_json());
    s.now += 3590;
    CHECK_OK(s.c->validate());
    CHECK_EQ(s.http.count(kToken), 0);
    CHECK_EQ(header_of(s.http.m.requests.back(), "Authorization"), "Bearer " + jwt("Other"));
}

TEST(oauth_a_personal_key_takes_the_place_of_the_session) {
    Signed s;
    CHECK_OK(s.c->sign_in("PERSONAL-KEY-0123456789-abcdef"));
    CHECK_EQ(s.sessions.load().value(), std::string());
    CHECK_EQ(s.http.count(kRevoke), 1);
    CHECK_OK(s.c->validate());
    CHECK_EQ(header_of(s.http.m.requests.back(), "apikey"), std::string("PERSONAL-KEY-0123456789-abcdef"));
    CHECK_EQ(header_of(s.http.m.requests.back(), "Authorization"), std::string());
}

TEST(oauth_the_session_file_is_not_readable_text) {
    th::TempDir tmp;
    const auto file = tmp.path() / "nexus.session";
    DpapiKeyStore store(file);
    NexusSession s{jwt(), "refresh-secret", 5};
    CHECK_OK(store.save(s.to_json()));
    const std::string raw = th::read_file(file);
    CHECK(!raw.empty());
    CHECK(raw.find("refresh-secret") == std::string::npos && raw.find(jwt()) == std::string::npos);
    auto back = NexusSession::from_json(store.load().value());
    CHECK_OK(back);
    CHECK_EQ(back->refresh, std::string("refresh-secret"));
    CHECK(!NexusSession::from_json("{}").ok());
    CHECK_OK(store.clear());
    CHECK(!std::filesystem::exists(file));
}

TEST(oauth_giving_up_while_nexus_answers_signs_nobody_in) {
    Env env;
    LockedHttp http;
    const uint16_t port = free_port();
    http.m.routes[kToken] = {Route{200, tokens(jwt(), "refresh-1")}};
    http.m.routes[kRevoke] = {Route{200, "{}"}};
    MemoryKeyStore keys, sessions;
    keys.save("OLD-PERSONAL-KEY-0123456789");
    ManagerOptions o = env.options();
    o.http = &http;
    o.nexus_keys = &keys;
    o.nexus_sessions = &sessions;
    o.nexus_oauth = config(port);
    o.builtin_catalog = false;
    auto m = Manager::open(o);
    CHECK_OK(m);
    std::atomic<bool> cancel{false};
    http.before = [&](const HttpRequest& rq) {
        if (rq.url == kToken) cancel = true;
    };
    std::thread browser;
    NexusOAuthLogin how;
    how.open_browser = [&](const std::string& url) { browser = std::thread([&, url] { visit(port, "/callback?code=C&state=" + query_of(url, "state")); }); };
    OpContext ctx;
    ctx.cancel = &cancel;
    CHECK_ERR(m.value()->nexus_sign_in_sso(how, ctx), ErrorCode::Cancelled);
    browser.join();
    CHECK_EQ(sessions.load().value(), std::string());
    CHECK_EQ(keys.load().value(), std::string("OLD-PERSONAL-KEY-0123456789"));
    CHECK_EQ(http.count(kRevoke), 1);
}

TEST(oauth_what_is_saved_on_this_pc_is_shown_without_a_renewal) {
    const std::string url = "https://api.nexusmods.com/v1/games/demonssouls/mods/91/files.json";
    th::TempDir tmp;
    Signed s;
    NexusClientOptions o;
    o.http = &s.http;
    o.keys = &s.keys;
    o.sessions = &s.sessions;
    o.oauth = config();
    o.cache_dir = tmp.path() / "cache";
    o.clock = [&] { return s.now; };
    o.sleep = [](int) {};
    NexusClient c(o);
    s.http.m.routes[url] = {Route{200, R"({"files":[],"file_updates":[]})"}};
    CHECK_OK(c.files(91));
    Route down;
    down.network_error = true;
    s.http.m.routes[kToken] = {down};
    s.http.m.routes[url] = {down};
    s.now += 3600 - 30;          // the token is over
    CHECK_OK(c.files(91));       // old, but better than nothing
    CHECK_EQ(s.http.count(kToken), 1);
}
