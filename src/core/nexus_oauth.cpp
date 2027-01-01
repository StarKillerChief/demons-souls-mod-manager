// SPDX-License-Identifier: MIT
#include "desmm/nexus_oauth.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <optional>
#include <thread>
#include <vector>

#include "desmm/json.hpp"
#include "desmm/sources.hpp"
#include "desmm/sha256.hpp"
#include "desmm/util.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#endif

namespace desmm {
namespace {

std::vector<std::string> split(const std::string& s, char sep) {
    std::vector<std::string> out{std::string()};
    for (char c : s) {
        if (c == sep) out.emplace_back();
        else out.back().push_back(c);
    }
    return out;
}

std::string trim_copy(const std::string& s) {
    const char* blank = " \t\r\n";
    const size_t a = s.find_first_not_of(blank), b = s.find_last_not_of(blank);
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

constexpr size_t kMaxToken = 16u << 10;
constexpr size_t kMaxRequest = 8u << 10;    // one request to the listener

Diagnostic over(const std::string& why) { return make_error(ErrorCode::NexusSignInRequired, "nexus", why, "Sign in to Nexus again."); }
Diagnostic strange() { return make_error(ErrorCode::HttpStatus, "nexus", "Nexus answered the sign-in with something this program does not understand.", "Try again in a few minutes."); }

/// A token goes into a request header: printable ASCII only, no spaces.
bool plausible_token(const std::string& t) {
    return !t.empty() && t.size() <= kMaxToken && std::all_of(t.begin(), t.end(), [](unsigned char c) { return c > 32 && c < 127; });
}

std::string form(const std::vector<std::pair<std::string, std::string>>& fields) {
    std::string out;
    for (const auto& [k, v] : fields) out += (out.empty() ? "" : "&") + k + "=" + url_encode(v);
    return out;
}

Result<std::pair<int, std::string>> post(IHttpClient& http, const NexusOAuthConfig& c, const std::string& app_version, const char* path, std::string body, int timeout_ms) {
    HttpRequest rq;
    rq.url = c.base + path;
    if (auto st = validate_url(rq.url, c.url_policy); !st.ok()) return st.error();
    rq.method = "POST";
    rq.body = std::move(body);
    rq.timeout_ms = timeout_ms;
    rq.no_redirect = true;                   // what is in the body is for this address and no other
    rq.headers = nexus_headers(app_version);
    rq.headers.emplace_back("User-Agent", "DemonsSoulsModManager/" + app_version + " (Windows)");
    rq.headers.emplace_back("Accept", "application/json");
    rq.headers.emplace_back("Content-Type", "application/x-www-form-urlencoded");
    std::pair<int, std::string> r{0, {}};
    HttpCallbacks cb;
    cb.on_head = [&](const HttpHead& h) {
        r.first = h.status;
        return true;
    };
    cb.on_data = [&](const void* d, size_t n) {
        r.second.append(static_cast<const char*>(d), n);
        return r.second.size() <= (64u << 10);
    };
    const Status st = http.get(rq, cb);
    std::fill(rq.body.begin(), rq.body.end(), '\0');
    if (!st.ok()) return st.error();
    return r;
}

Result<NexusSession> session_from(const Result<std::pair<int, std::string>>& answer, int64_t now, const std::string& old_refresh) {
    if (!answer.ok()) return answer.error();
    const int status = answer->first;
    if (status == 400 || status == 401 || status == 403) {   // the sign-in server says why; a refusal without a reason is a wall in front of it
        auto why = Json::parse(answer->second, 64u << 10);
        if (why.ok() && why->is_object() && !why->str("error").empty()) return over("Nexus did not accept the sign-in.");
    }
    if (status != 200) return make_error(ErrorCode::HttpStatus, "nexus", "Nexus is having trouble right now (error " + std::to_string(status) + ").", "Try again in a few minutes.");
    auto j = Json::parse(answer->second, 64u << 10);
    if (!j.ok() || !j->is_object()) return strange();
    NexusSession s;
    s.access = j->str("access_token");
    s.refresh = j->str("refresh_token");
    if (s.refresh.empty()) s.refresh = old_refresh;
    if (!plausible_token(s.access) || (!s.refresh.empty() && !plausible_token(s.refresh))) return strange();
    if (const std::string type = ascii_lower(j->str("token_type")); !type.empty() && type != "bearer") return strange();
    s.expires_at = now + std::clamp<int64_t>(j->int_or("expires_in", 3600), 60, 366LL * 24 * 3600);
    return s;
}

/// The value of one query field; nullopt when it is missing or there twice.
std::optional<std::string> field(const std::string& query, const std::string& name) {
    std::optional<std::string> found;
    for (const std::string& part : split(query, '&')) {
        const size_t eq = part.find('=');
        if (part.substr(0, eq) != name) continue;
        if (found) return std::nullopt;
        found = eq == std::string::npos ? std::string() : part.substr(eq + 1);
    }
    return found;
}

std::string unescape(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size() && std::isxdigit((unsigned char)s[i + 1]) && std::isxdigit((unsigned char)s[i + 2])) {
            out.push_back(char(std::stoi(s.substr(i + 1, 2), nullptr, 16)));
            i += 2;
        } else {
            out.push_back(s[i]);
        }
    }
    return out;
}

bool same_text(const std::string& a, const std::string& b) {   // takes as long whatever differs
    if (a.size() != b.size()) return false;
    unsigned char d = 0;
    for (size_t i = 0; i < a.size(); ++i) d |= (unsigned char)(a[i] ^ b[i]);
    return d == 0;
}

int64_t system_now() { return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count(); }

}  // namespace

bool NexusOAuthConfig::usable() const {
    return !client_id.empty() && client_id.size() <= 64 && std::all_of(client_id.begin(), client_id.end(), [](unsigned char c) { return std::isalnum(c) || c == '-' || c == '_' || c == '.'; });
}

std::string NexusOAuthConfig::redirect_uri() const { return "http://127.0.0.1:" + std::to_string(port) + "/callback"; }

std::string NexusSession::to_json() const {
    Json j = Json::object_();
    j.set("access", access);
    j.set("refresh", refresh);
    j.set("expires_at", expires_at);
    return j.dump(0);
}

Result<NexusSession> NexusSession::from_json(const std::string& text) {
    auto j = Json::parse(text, 64u << 10);
    NexusSession s;
    if (j.ok() && j->is_object()) {
        s.access = j->str("access");
        s.refresh = j->str("refresh");
        s.expires_at = j->int_or("expires_at", 0);
    }
    if (!plausible_token(s.access) || (!s.refresh.empty() && !plausible_token(s.refresh))) return over("The saved Nexus session cannot be read.");
    return s;
}

std::string base64url_encode(const std::string& in) {
    static const char* abc = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string out;
    uint32_t acc = 0;
    int bits = 0;
    for (unsigned char c : in) {
        acc = (acc << 8) | c;
        bits += 8;
        while (bits >= 6) out.push_back(abc[(acc >> (bits -= 6)) & 63]);
    }
    if (bits > 0) out.push_back(abc[(acc << (6 - bits)) & 63]);
    return out;
}

std::string base64url_decode(const std::string& in) {
    std::string out;
    uint32_t acc = 0;
    int bits = 0;
    for (char c : in) {
        int v;
        if (c >= 'A' && c <= 'Z') v = c - 'A';
        else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
        else if (c >= '0' && c <= '9') v = c - '0' + 52;
        else if (c == '-') v = 62;
        else if (c == '_') v = 63;
        else return {};
        acc = (acc << 6) | uint32_t(v);
        bits += 6;
        if (bits >= 8) out.push_back(char((acc >> (bits -= 8)) & 0xFF));
    }
    return out;
}

std::string pkce_challenge(const std::string& verifier) {
    const std::string hex = sha256_hex(verifier);
    std::string raw;
    for (size_t i = 0; i + 1 < hex.size(); i += 2) raw.push_back(char(std::stoi(hex.substr(i, 2), nullptr, 16)));
    return base64url_encode(raw);
}

std::string oauth_authorize_url(const NexusOAuthConfig& c, const std::string& state, const std::string& challenge) {
    return c.base + "/oauth/authorize?" +
           form({{"client_id", c.client_id}, {"response_type", "code"}, {"scope", ""}, {"redirect_uri", c.redirect_uri()}, {"state", state}, {"code_challenge_method", "S256"}, {"code_challenge", challenge}});
}

OAuthCallback parse_oauth_callback(const std::string& head, uint16_t port, const std::string& state) {
    OAuthCallback none;
    const auto lines = split(head, '\n');
    if (lines.empty() || state.empty()) return none;
    std::string first = trim_copy(lines[0]);
    if (first.compare(0, 14, "GET /callback?") != 0) return none;
    const size_t end = first.find(' ', 14);
    if (end == std::string::npos || first.compare(end, 8, " HTTP/1.") != 0) return none;
    const std::string query = first.substr(14, end - 14);
    int hosts = 0;
    for (size_t i = 1; i < lines.size(); ++i) {
        const size_t colon = lines[i].find(':');
        if (colon == std::string::npos || ascii_lower(lines[i].substr(0, colon)) != "host") continue;
        ++hosts;
        if (trim_copy(lines[i].substr(colon + 1)) != "127.0.0.1:" + std::to_string(port)) return none;   // another name that leads here
    }
    if (hosts != 1) return none;
    const auto got = field(query, "state");
    if (!got || !same_text(unescape(*got), state)) return none;
    OAuthCallback r;
    if (field(query, "error")) {
        r.kind = OAuthCallback::Kind::Denied;
        return r;
    }
    const auto code = field(query, "code");
    if (!code) return none;
    r.code = unescape(*code);
    if (!plausible_token(r.code) || r.code.size() > 2048) return none;
    r.kind = OAuthCallback::Kind::Code;
    return r;
}

Result<NexusSession> oauth_exchange(IHttpClient& http, const NexusOAuthConfig& c, const std::string& app_version, const std::string& code, const std::string& verifier, int64_t now) {
    return session_from(post(http, c, app_version, "/oauth/token",
                             form({{"grant_type", "authorization_code"}, {"client_id", c.client_id}, {"redirect_uri", c.redirect_uri()}, {"code", code}, {"code_verifier", verifier}}), 8000),
                        now, {});
}

Result<NexusSession> oauth_refresh(IHttpClient& http, const NexusOAuthConfig& c, const std::string& app_version, const NexusSession& old, int64_t now) {
    if (!c.usable() || old.refresh.empty()) return over("The Nexus session has ended.");
    return session_from(post(http, c, app_version, "/oauth/token", form({{"grant_type", "refresh_token"}, {"client_id", c.client_id}, {"refresh_token", old.refresh}}), 20000), now, old.refresh);
}

void oauth_revoke(IHttpClient& http, const NexusOAuthConfig& c, const std::string& app_version, const NexusSession& s) {
    if (!c.usable() || s.empty()) return;
    const bool refresh = !s.refresh.empty();
    (void)post(http, c, app_version, "/oauth/revoke",
               form({{"client_id", c.client_id}, {"token", refresh ? s.refresh : s.access}, {"token_type_hint", refresh ? "refresh_token" : "access_token"}}), 5000);
}

Result<NexusUser> user_from_access_token(const std::string& jwt) {
    const auto parts = split(jwt, '.');
    if (parts.size() != 3 || jwt.size() > kMaxToken) return strange();
    auto j = Json::parse(base64url_decode(parts[1]), 64u << 10);
    if (!j.ok() || !j->is_object()) return strange();
    const Json* u = j->get("user");
    if (!u || !u->is_object()) return strange();
    NexusUser out;
    out.id = u->int_or("id", 0);
    out.name = u->str("username").substr(0, 100);
    if (const Json* roles = u->get("membership_roles"); roles && roles->is_array())
        for (const Json& r : roles->array) {
            if (!r.is_string()) continue;
            if (r.string == "premium" || r.string == "lifetimepremium") out.premium = true;
            if (r.string == "supporter") out.supporter = true;
        }
    if (out.id <= 0 || out.name.empty() || !is_valid_utf8(out.name)) return strange();
    return out;
}

#ifdef _WIN32

std::string oauth_random(size_t bytes) {
    std::string raw(bytes, '\0');
    if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(raw.data()), ULONG(raw.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) return {};
    return base64url_encode(raw);
}

namespace {

struct Socket {
    SOCKET s = INVALID_SOCKET;
    Socket() = default;
    explicit Socket(SOCKET v) : s(v) {}
    ~Socket() {
        if (s != INVALID_SOCKET) closesocket(s);
    }
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;
};

struct Winsock {
    bool ok = false;
    Winsock() {
        WSADATA d{};
        ok = WSAStartup(MAKEWORD(2, 2), &d) == 0;
    }
    ~Winsock() {
        if (ok) WSACleanup();
    }
};

bool readable(SOCKET s, int ms) {
    fd_set set;
    FD_ZERO(&set);
    FD_SET(s, &set);
    timeval tv{ms / 1000, (ms % 1000) * 1000};
    return select(0, &set, nullptr, nullptr, &tv) > 0;
}

std::string escape_text(const std::string& s) {
    std::string o;
    for (char c : s) o += c == '&' ? "&amp;" : c == '<' ? "&lt;" : c == '>' ? "&gt;" : std::string(1, c);
    return o;
}

void answer(SOCKET s, int status, const std::string& text) {
    const std::string body = "<!doctype html><meta charset=\"utf-8\"><title>Demon's Souls Mod Manager</title><style>body{background:#0d0f13;color:#dfe3ea;font:22px Georgia,serif;display:flex;"
                             "align-items:center;justify-content:center;height:90vh;text-align:center}</style><p>" + escape_text(text) + "</p>";
    const std::string all = "HTTP/1.1 " + std::to_string(status) + (status == 200 ? " OK" : " Not Found") +
                            "\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: " + std::to_string(body.size()) +
                            "\r\nCache-Control: no-store\r\nReferrer-Policy: no-referrer\r\nContent-Security-Policy: default-src 'none'; style-src 'unsafe-inline'\r\nX-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n" + body;
    send(s, all.data(), int(all.size()), 0);
    shutdown(s, SD_SEND);
}

/// One open connection. Several are read side by side: a browser opens spare ones, and a silent one must not hold up the real one.
struct Peer {
    std::unique_ptr<Socket> sock;
    std::string head;
    std::chrono::steady_clock::time_point since;
};

}  // namespace

Result<NexusSession> nexus_oauth_login(IHttpClient& http, const NexusOAuthConfig& c, const NexusOAuthLogin& o) {
    using clock = std::chrono::steady_clock;
    if (!c.usable()) return make_error(ErrorCode::NexusNotAvailable, "nexus", "Signing in through the website is not available yet.", "Use your personal key for now.");
    const std::string verifier = oauth_random(48), state = oauth_random(32);
    if (verifier.size() < 43 || state.size() < 43) return make_error(ErrorCode::IoError, "nexus", "Windows could not make the secret for the sign-in.", "Try again.");

    Winsock net;
    const auto no_port = [&] {
        return make_error(ErrorCode::NexusPortBusy, "nexus", "The sign-in could not start: another program is using the port " + std::to_string(c.port) + " of this computer.", "Close the other copy of the program, or restart the computer, and try again.");
    };
    if (!net.ok) return no_port();
    Socket listener(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    if (listener.s == INVALID_SOCKET) return no_port();
    BOOL only_us = TRUE;   // nobody else may listen on the same port beside us
    setsockopt(listener.s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&only_us), sizeof only_us);
    sockaddr_in at{};
    at.sin_family = AF_INET;
    at.sin_port = htons(c.port);
    at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);   // this computer only
    for (int tries = 0; bind(listener.s, reinterpret_cast<sockaddr*>(&at), sizeof at) != 0; ++tries) {
        if (tries >= 20) return no_port();   // the last attempt's connections may still be closing
        if (o.cancel && o.cancel->load()) return make_error(ErrorCode::Cancelled, "nexus", "Sign-in cancelled.", "");
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    if (listen(listener.s, 8) != 0) return no_port();

    if (o.open_browser) o.open_browser(oauth_authorize_url(c, state, pkce_challenge(verifier)));

    const auto start = clock::now();
    std::vector<Peer> peers;
    for (;;) {
        if (o.cancel && o.cancel->load()) return make_error(ErrorCode::Cancelled, "nexus", "Sign-in cancelled.", "");
        if (clock::now() - start > std::chrono::milliseconds(o.total_timeout_ms))
            return make_error(ErrorCode::Cancelled, "nexus", "The sign-in was not finished in the browser.", "Try again, and agree on the Nexus page that opens.");
        fd_set set;
        FD_ZERO(&set);
        FD_SET(listener.s, &set);
        for (const Peer& p : peers) FD_SET(p.sock->s, &set);
        timeval tv{0, 200 * 1000};
        if (select(0, &set, nullptr, nullptr, &tv) == SOCKET_ERROR) return no_port();
        for (size_t i = 0; i < peers.size();) {
            Peer& p = peers[i];
            bool drop = clock::now() - p.since > std::chrono::seconds(10);
            if (FD_ISSET(p.sock->s, &set)) {
                char buf[2048];
                const int n = recv(p.sock->s, buf, sizeof buf, 0);
                if (n <= 0) drop = true;
                else p.head.append(buf, size_t(n));
                if (const size_t end = p.head.find("\r\n\r\n"); end != std::string::npos) {
                    const OAuthCallback r = parse_oauth_callback(p.head.substr(0, end), c.port, state);
                    if (r.kind == OAuthCallback::Kind::Denied) {
                        answer(p.sock->s, 200, o.page_denied.empty() ? "Sign-in cancelled. You can close this page." : o.page_denied);
                        return make_error(ErrorCode::Cancelled, "nexus", "Sign-in cancelled.", "");
                    }
                    if (r.kind == OAuthCallback::Kind::Code) {
                        answer(p.sock->s, 200, o.page_ok.empty() ? "Done. You can close this page and go back to the Mod Manager." : o.page_ok);
                        return oauth_exchange(http, c, o.app_version, r.code, verifier, o.clock ? o.clock() : system_now());
                    }
                    answer(p.sock->s, 404, "Not found.");
                    drop = true;
                } else if (p.head.size() > kMaxRequest) {
                    drop = true;
                }
            }
            if (drop) peers.erase(peers.begin() + std::ptrdiff_t(i));
            else ++i;
        }
        if (FD_ISSET(listener.s, &set) && readable(listener.s, 0)) {
            auto s = std::make_unique<Socket>(accept(listener.s, nullptr, nullptr));
            if (s->s != INVALID_SOCKET) {
                if (peers.size() >= 16) peers.erase(peers.begin());   // the oldest silent one makes room
                DWORD ms = 2000;
                setsockopt(s->s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&ms), sizeof ms);
                peers.push_back(Peer{std::move(s), {}, clock::now()});
            }
        }
    }
}

#else

std::string oauth_random(size_t) { return {}; }
Result<NexusSession> nexus_oauth_login(IHttpClient&, const NexusOAuthConfig&, const NexusOAuthLogin&) {
    return make_error(ErrorCode::Unsupported, "nexus", "Signing in through the website is not supported on this system.", "");
}

#endif

}  // namespace desmm
