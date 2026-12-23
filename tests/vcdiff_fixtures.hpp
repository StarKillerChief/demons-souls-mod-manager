// SPDX-License-Identifier: MIT
// A tiny VCDIFF writer for the tests (made-up bytes only): enough of RFC 3284 and xdelta3's extensions to exercise the decoder.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace th {

inline std::string vint(uint64_t v) {
    std::string o(1, char(v & 0x7f));
    while (v >>= 7) o.insert(o.begin(), char(0x80 | (v & 0x7f)));
    return o;
}
inline std::string be32(uint32_t v) { return {char(v >> 24), char(v >> 16), char(v >> 8), char(v)}; }
inline uint32_t adler(const std::string& s) {
    uint32_t a = 1, b = 0;
    for (unsigned char c : s) {
        a = (a + c) % 65521;
        b = (b + a) % 65521;
    }
    return (b << 16) | a;
}

struct VcWindow {
    uint8_t indicator = 0x05;   // source + adler32
    uint64_t seg_len = 0, seg_pos = 0;
    std::string target;         // what the window makes (for the checksum)
    std::string data, inst, addr;
    uint8_t delta_indicator = 0;
};

inline std::string vc_header(const std::string& app, uint8_t secondary = 0) {
    std::string h = {char(0xD6), char(0xC3), char(0xC4), 0};
    uint8_t flags = 0;
    if (secondary) flags |= 1;
    if (!app.empty()) flags |= 4;
    h += char(flags);
    if (secondary) h += char(secondary);
    if (!app.empty()) h += vint(app.size()) + app;
    return h;
}
inline std::string vc_window(const VcWindow& w) {
    std::string o(1, char(w.indicator));
    if (w.indicator & 3) o += vint(w.seg_len) + vint(w.seg_pos);
    std::string body = vint(w.target.size());
    body += char(w.delta_indicator);
    body += vint(w.data.size()) + vint(w.inst.size()) + vint(w.addr.size());
    if (w.indicator & 4) body += be32(adler(w.target));
    body += w.data + w.inst + w.addr;
    return o + vint(body.size()) + body;
}

/// One window: the common start and end of `source` and `target` are copied from the source, the middle is added.
inline VcWindow vc_diff_window(const std::string& source, const std::string& target) {
    VcWindow w;
    w.seg_len = source.size();
    w.target = target;
    size_t p = 0;
    while (p < source.size() && p < target.size() && source[p] == target[p]) ++p;
    size_t s = 0;
    while (s < source.size() - p && s < target.size() - p && source[source.size() - 1 - s] == target[target.size() - 1 - s]) ++s;
    if (p) {
        w.inst += char(19);   // COPY, size in the stream, mode 0 (absolute address)
        w.inst += vint(p);
        w.addr += vint(0);
    }
    const std::string mid = target.substr(p, target.size() - p - s);
    if (!mid.empty()) {
        w.inst += char(1);   // ADD, size in the stream
        w.inst += vint(mid.size());
        w.data += mid;
    }
    if (s) {
        w.inst += char(19);
        w.inst += vint(s);
        w.addr += vint(source.size() - s);
    }
    return w;
}

/// An xdelta3-like patch from `source` to `target`, naming both in its application header.
inline std::string make_xdelta(const std::string& source, const std::string& target, const std::string& source_name = "a.bin", const std::string& target_name = "a.bin") {
    const std::string app = source_name.empty() ? std::string() : "C:\\mod\\out\\" + target_name + "//C:\\game\\USRDIR\\" + source_name + "/";
    return vc_header(app) + vc_window(vc_diff_window(source, target));
}

}  // namespace th
