// SPDX-License-Identifier: MIT
#include "ui/nexus_window_logic.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>

#include "desmm/requirement_queue.hpp"
#include "desmm/util.hpp"

namespace desmm::ui {

namespace {

bool host_is(const std::string& host, const std::string& domain) {
    if (host == domain) return true;
    return host.size() > domain.size() + 1 && host.compare(host.size() - domain.size(), domain.size(), domain) == 0 &&
           host[host.size() - domain.size() - 1] == '.';
}

bool nexus_https(const Address& a, const std::string& domain) {
    return a.scheme == "https" && (a.port.empty() || a.port == "443") && host_is(a.host, domain);
}

int hex_value(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::string percent_decode(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size() && hex_value(s[i + 1]) >= 0 && hex_value(s[i + 2]) >= 0) {
            out += char(hex_value(s[i + 1]) * 16 + hex_value(s[i + 2]));
            i += 2;
        } else {
            out += s[i];
        }
    }
    return out;
}

// the value of one parameter of a header like: attachment; filename="a;b.zip"; filename*=UTF-8''a%3Bb.zip
std::string header_param(const std::string& header, const std::string& name) {
    size_t at = header.find(';');
    while (at != std::string::npos) {
        ++at;
        while (at < header.size() && header[at] == ' ') ++at;
        const size_t eq = header.find('=', at);
        if (eq == std::string::npos) return {};
        std::string key = ascii_lower(header.substr(at, eq - at));
        while (!key.empty() && key.back() == ' ') key.pop_back();
        size_t v = eq + 1;
        while (v < header.size() && header[v] == ' ') ++v;
        std::string value;
        if (v < header.size() && header[v] == '"') {
            for (++v; v < header.size() && header[v] != '"'; ++v) {
                if (header[v] == '\\' && v + 1 < header.size() && header[v + 1] == '"') ++v;
                value += header[v];
            }
            at = header.find(';', v);
        } else {
            at = header.find(';', v);
            value = header.substr(v, at == std::string::npos ? std::string::npos : at - v);
            while (!value.empty() && value.back() == ' ') value.pop_back();
        }
        if (key == name) return value;
    }
    return {};
}

}  // namespace

bool parse_address(const std::string& url, Address& out) {
    out = Address{};
    const size_t sep = url.find("://");
    if (sep == std::string::npos || sep == 0) return false;
    out.scheme = ascii_lower(url.substr(0, sep));
    const size_t start = sep + 3;
    size_t end = url.find_first_of("/?#\\", start);
    if (end == std::string::npos) end = url.size();
    std::string authority = url.substr(start, end - start);
    if (const size_t user = authority.rfind('@'); user != std::string::npos) authority.erase(0, user + 1);
    if (const size_t colon = authority.rfind(':'); colon != std::string::npos && authority.find(']', colon) == std::string::npos) {
        out.port = authority.substr(colon + 1);
        authority.erase(colon);
    }
    while (!authority.empty() && authority.back() == '.') authority.pop_back();
    out.host = ascii_lower(authority);
    if (out.host.empty()) return false;
    const size_t frag = url.find('#', end);
    const std::string rest = url.substr(end, frag == std::string::npos ? std::string::npos : frag - end);
    const size_t q = rest.find('?');
    out.path = rest.substr(0, q);
    if (q != std::string::npos) out.query = rest.substr(q + 1);
    return true;
}

NavVerdict nexus_navigation_verdict(const std::string& url, bool user_gesture) {
    if (ascii_lower(url.substr(0, 4)) == "nxm:") return NavVerdict::Nxm;
    Address a;
    if (!parse_address(url, a)) return NavVerdict::Drop;
    if (nexus_https(a, "nexusmods.com")) return NavVerdict::Load;
    if (nexus_https(a, "nexus-cdn.com")) return NavVerdict::DownloadOnly;
    if (user_gesture && (a.scheme == "https" || a.scheme == "http")) return NavVerdict::External;
    return NavVerdict::Drop;
}

bool nexus_download_allowed(const std::string& url) {
    Address a;
    return parse_address(url, a) && (nexus_https(a, "nexusmods.com") || nexus_https(a, "nexus-cdn.com"));
}

bool is_sign_in_address(const std::string& url) {
    Address a;
    if (!parse_address(url, a) || !host_is(a.host, "nexusmods.com")) return false;
    if (a.path.rfind("/auth/", 0) == 0) return true;
    // the account's own pages are where somebody who is already in ends up
    return a.host == "users.nexusmods.com" && a.path != "/" && !a.path.empty() && a.path.rfind("/account", 0) != 0;
}

std::string sign_in_address(const std::string& then) {
    static const char* hex = "0123456789ABCDEF";
    std::string out = "https://users.nexusmods.com/auth/sign_in?redirect_url=";
    for (const char ch : then) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out += ch;
        else out += '%', out += hex[c >> 4], out += hex[c & 15];
    }
    return out;
}

void pointer_speed(float x, float y, float& vx, float& vy) {
    constexpr float kDead = 0.16f, kFull = 1300.f;
    const float push = std::min(1.f, std::sqrt(x * x + y * y));
    vx = vy = 0;
    if (push <= kDead) return;
    const float t = (push - kDead) / (1.f - kDead), speed = kFull * t * t;   // slow near the middle: small buttons are easy to hit
    vx = x / push * speed;
    vy = y / push * speed;
}

bool is_mod_page(const std::string& url, int64_t mod_id) {
    Address a;
    if (!parse_address(url, a) || !host_is(a.host, "nexusmods.com")) return false;
    const std::string want = "/demonssouls/mods/" + std::to_string(mod_id);
    return a.path == want || a.path == want + "/";
}

std::string redact_address(const std::string& url) {
    Address a;
    if (!parse_address(url, a)) {   // data:, blob:, about: ... - the scheme only
        const size_t colon = url.find(':');
        return colon == std::string::npos ? std::string("(address)") : url.substr(0, std::min<size_t>(colon, 16)) + ":";
    }
    std::string out = a.scheme + "://" + a.host + (a.port.empty() ? "" : ":" + a.port) + a.path;
    size_t at = 0;
    while (at < a.query.size()) {
        size_t amp = a.query.find('&', at);
        if (amp == std::string::npos) amp = a.query.size();
        const std::string part = a.query.substr(at, amp - at);
        if (part.rfind("file_id=", 0) == 0 && part.size() > 8 &&
            std::all_of(part.begin() + 8, part.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; })) {
            out += "?" + part;
            break;
        }
        at = amp + 1;
    }
    return out;
}

std::string safe_file_name(const std::string& name) {
    std::string s = name;
    if (const size_t slash = s.find_last_of("/\\"); slash != std::string::npos) s.erase(0, slash + 1);
    std::string out;
    for (const char c : s) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (u < 32 || u == 127) continue;
        out += std::string("<>:\"|?*").find(c) != std::string::npos ? '_' : c;
    }
    // right-to-left overrides would make "piz.exe" read as "exe.zip"
    for (const char* bidi : {"\xE2\x80\xAA", "\xE2\x80\xAB", "\xE2\x80\xAC", "\xE2\x80\xAD", "\xE2\x80\xAE", "\xE2\x81\xA6", "\xE2\x81\xA7", "\xE2\x81\xA8", "\xE2\x81\xA9"})
        for (size_t p; (p = out.find(bidi)) != std::string::npos;) out.erase(p, 3);
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
    while (!out.empty() && out.front() == ' ') out.erase(0, 1);
    if (out.empty()) return {};
    constexpr size_t kMax = 150;
    if (out.size() > kMax) {
        const size_t dot = out.rfind('.');
        const std::string ext = dot != std::string::npos && out.size() - dot <= 12 ? out.substr(dot) : std::string();
        size_t keep = kMax - ext.size();
        while (keep > 0 && (static_cast<unsigned char>(out[keep]) & 0xC0) == 0x80) --keep;
        out = out.substr(0, keep) + ext;
    }
    std::string stem = ascii_lower(out.substr(0, out.find('.')));
    while (!stem.empty() && stem.back() == ' ') stem.pop_back();
    const bool device = stem == "con" || stem == "prn" || stem == "aux" || stem == "nul" ||
                        (stem.size() == 4 && (stem.compare(0, 3, "com") == 0 || stem.compare(0, 3, "lpt") == 0) && stem[3] >= '0' && stem[3] <= '9');
    return device ? "_" + out : out;
}

std::string download_file_name(const std::string& content_disposition, const std::string& url) {
    std::string name;
    if (std::string ext = header_param(content_disposition, "filename*"); !ext.empty()) {
        const size_t q = ext.find("''");
        if (q != std::string::npos && ascii_lower(ext.substr(0, q)) == "utf-8") name = percent_decode(ext.substr(q + 2));
    }
    if (name.empty()) name = header_param(content_disposition, "filename");
    if (name.empty()) {
        Address a;
        if (parse_address(url, a)) name = percent_decode(a.path.substr(a.path.find_last_of('/') + 1));
    }
    return safe_file_name(name);
}

bool download_name_ok(const std::string& expected, const std::string& name) {
    return !name.empty() && matches_download_name(name, safe_file_name(expected));
}

bool download_size_ok(uint64_t expected, uint64_t slack, uint64_t actual) {
    if (!expected) return false;
    return (actual > expected ? actual - expected : expected - actual) <= slack;
}

}  // namespace desmm::ui
