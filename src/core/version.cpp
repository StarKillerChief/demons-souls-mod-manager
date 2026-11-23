// SPDX-License-Identifier: MIT
#include "desmm/version.hpp"

#include <cctype>
#include <vector>

namespace desmm {
namespace {

struct Parsed {
    bool ok = false;
    std::vector<unsigned long long> core;
    std::vector<std::string> pre;   // dot separated identifiers after '-'
};

Parsed parse(const std::string& in) {
    Parsed p;
    size_t i = 0;
    while (i < in.size() && std::isspace((unsigned char)in[i])) ++i;
    if (i < in.size() && (in[i] == 'v' || in[i] == 'V')) ++i;
    if (i >= in.size() || !std::isdigit((unsigned char)in[i])) return p;
    p.ok = true;
    while (i < in.size()) {
        if (!std::isdigit((unsigned char)in[i])) break;
        unsigned long long v = 0;
        int digits = 0;
        while (i < in.size() && std::isdigit((unsigned char)in[i])) {
            if (digits++ < 18) v = v * 10 + (unsigned long long)(in[i] - '0');
            ++i;
        }
        p.core.push_back(v);
        if (i < in.size() && in[i] == '.' && i + 1 < in.size() && std::isdigit((unsigned char)in[i + 1])) ++i;
        else break;
    }
    if (i < in.size() && (in[i] == '-' || in[i] == '_' || in[i] == ' ')) {
        ++i;
        std::string cur;
        for (; i < in.size() && in[i] != '+'; ++i) {
            if (in[i] == '.' || in[i] == '-') {
                if (!cur.empty()) p.pre.push_back(cur);
                cur.clear();
            } else {
                cur += char(std::tolower((unsigned char)in[i]));
            }
        }
        if (!cur.empty()) p.pre.push_back(cur);
    }
    return p;
}

bool all_digits(const std::string& s) {
    if (s.empty()) return false;
    for (char c : s)
        if (!std::isdigit((unsigned char)c)) return false;
    return true;
}

}  // namespace

int compare_versions(const std::string& a, const std::string& b, bool* comparable) {
    const Parsed pa = parse(a), pb = parse(b);
    if (comparable) *comparable = pa.ok && pb.ok;
    if (!pa.ok || !pb.ok) return 0;
    const size_t n = std::max(pa.core.size(), pb.core.size());
    for (size_t i = 0; i < n; ++i) {
        const unsigned long long x = i < pa.core.size() ? pa.core[i] : 0, y = i < pb.core.size() ? pb.core[i] : 0;
        if (x != y) return x < y ? -1 : 1;
    }
    if (pa.pre.empty() && pb.pre.empty()) return 0;
    if (pa.pre.empty()) return 1;    // a release is newer than its own pre-release
    if (pb.pre.empty()) return -1;
    const size_t m = std::min(pa.pre.size(), pb.pre.size());
    for (size_t i = 0; i < m; ++i) {
        const std::string &x = pa.pre[i], &y = pb.pre[i];
        if (x == y) continue;
        const bool nx = all_digits(x), ny = all_digits(y);
        if (nx && ny) {
            const unsigned long long vx = std::stoull(x.substr(0, 18)), vy = std::stoull(y.substr(0, 18));
            return vx < vy ? -1 : 1;
        }
        if (nx != ny) return nx ? -1 : 1;   // numbers sort before words
        return x < y ? -1 : 1;
    }
    if (pa.pre.size() == pb.pre.size()) return 0;
    return pa.pre.size() < pb.pre.size() ? -1 : 1;
}

bool is_newer_version(const std::string& latest, const std::string& installed) {
    bool ok = false;
    const int c = compare_versions(latest, installed, &ok);
    return ok && c > 0;
}

}  // namespace desmm
