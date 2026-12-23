// SPDX-License-Identifier: MIT
#include "desmm/vcdiff.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <memory>
#include <vector>

#include "desmm/util.hpp"

#ifdef DESMM_HAVE_LZMA
#include <lzma.h>
#endif

namespace desmm {
namespace {

constexpr uint8_t kHdrSecondary = 0x01, kHdrCodeTable = 0x02, kHdrAppHeader = 0x04;
constexpr uint8_t kWinSource = 0x01, kWinTarget = 0x02, kWinAdler32 = 0x04;
constexpr uint8_t kSecondaryLzma = 2;
constexpr size_t kMaxWindows = 200000;

Diagnostic damaged(const std::string& why) {
    return make_error(ErrorCode::ConvertDamaged, "xdelta", "The patch file of this mod cannot be used: " + why + ".", "Nothing was installed.");
}
Diagnostic mismatch(const std::string& why) {
    return make_error(ErrorCode::ConvertMismatch, "xdelta", "Your file is not the one this patch was made from (" + why + ").", "Nothing was installed.");
}

// A bounds-checked cursor; `bad` stays set once anything runs past the end.
struct Reader {
    std::string_view d;
    size_t at = 0;
    bool bad = false;
    bool done() const { return at >= d.size(); }
    uint8_t byte() {
        if (at >= d.size()) {
            bad = true;
            return 0;
        }
        return uint8_t(d[at++]);
    }
    uint64_t varint() {
        uint64_t v = 0;
        for (int i = 0; i < 10; ++i) {
            const uint8_t b = byte();
            if (v > (UINT64_MAX >> 7)) break;
            v = (v << 7) | (b & 0x7f);
            if (!(b & 0x80) || bad) return v;
        }
        bad = true;
        return 0;
    }
    std::string_view take(uint64_t n) {
        if (n > d.size() - std::min(at, d.size())) {
            bad = true;
            at = d.size();
            return {};
        }
        std::string_view s = d.substr(at, size_t(n));
        at += size_t(n);
        return s;
    }
};

struct Window {
    uint8_t indicator = 0, delta_indicator = 0;
    uint64_t seg_len = 0, seg_pos = 0, target_len = 0;
    uint32_t adler = 0;
    std::string_view data, inst, addr;
};

struct Header {
    uint8_t secondary = 0;
    std::string app;
};

Status read_header(Reader& r, Header& h) {
    if (r.d.size() < 5 || !is_vcdiff(r.d)) return damaged("it is not a VCDIFF (xdelta3) file");
    r.at = 4;
    const uint8_t indicator = r.byte();
    if (indicator & ~(kHdrSecondary | kHdrCodeTable | kHdrAppHeader)) return damaged("its header has unknown flags");
    if (indicator & kHdrSecondary) h.secondary = r.byte();
    if (indicator & kHdrCodeTable) return damaged("it has a code table of its own, which is not supported");
    if (indicator & kHdrAppHeader) {
        const uint64_t n = r.varint();
        if (n > 64 * 1024) return damaged("its application header is far too long");
        h.app = std::string(r.take(n));
    }
    return r.bad ? Status(damaged("it is cut short")) : ok_status();
}

Status read_window(Reader& r, Window& w) {
    w = Window{};
    w.indicator = r.byte();
    if (w.indicator & ~(kWinSource | kWinTarget | kWinAdler32)) return damaged("a window has unknown flags");
    if ((w.indicator & kWinSource) && (w.indicator & kWinTarget)) return damaged("a window copies from two places at once");
    if (w.indicator & (kWinSource | kWinTarget)) {
        w.seg_len = r.varint();
        w.seg_pos = r.varint();
        if (w.seg_len > (1ull << 40) || w.seg_pos > (1ull << 40)) return damaged("a window names an impossible place");
    }
    const uint64_t body_len = r.varint();
    Reader body{r.take(body_len)};
    if (r.bad) return damaged("it is cut short");
    w.target_len = body.varint();
    w.delta_indicator = body.byte();
    const uint64_t data_len = body.varint(), inst_len = body.varint(), addr_len = body.varint();
    if (w.indicator & kWinAdler32) {
        for (int i = 0; i < 4; ++i) w.adler = (w.adler << 8) | body.byte();
    }
    w.data = body.take(data_len);
    w.inst = body.take(inst_len);
    w.addr = body.take(addr_len);
    if (body.bad || !body.done()) return damaged("a window's sizes do not add up");
    return ok_status();
}

uint32_t adler32_of(const char* p, size_t n) {
    uint32_t a = 1, b = 0;
    while (n) {
        const size_t k = std::min<size_t>(n, 5552);
        for (size_t i = 0; i < k; ++i) {
            a += uint8_t(p[i]);
            b += a;
        }
        a %= 65521;
        b %= 65521;
        p += k;
        n -= k;
    }
    return (b << 16) | a;
}

// xdelta3's application header: "<target>/<decompressor>/<source>/<decompressor>/" (or only the target's pair). The names
// may be whole paths of the author's computer: only the base name is kept.
void names_from_app(const std::string& app, VcdiffInfo& info) {
    std::vector<std::string> part(1);
    for (char c : app) {
        if (c == '/')
            part.emplace_back();
        else if (c != '\0')
            part.back() += c;
    }
    auto base = [](std::string s) {
        const size_t i = s.find_last_of('\\');
        if (i != std::string::npos) s.erase(0, i + 1);
        return s.size() <= 120 && is_valid_utf8(s) ? s : std::string();
    };
    if (!part.empty()) info.target_name = base(part[0]);
    if (part.size() >= 3) info.source_name = base(part[2]);
}

// --- the default code table (RFC 3284 section 5.6) -------------------------------------------------------------------------

enum : uint8_t { kNoop, kAdd, kRun, kCopy };
struct Code {
    uint8_t type1 = kNoop, size1 = 0, mode1 = 0, type2 = kNoop, size2 = 0, mode2 = 0;
};

std::array<Code, 256> default_table() {
    std::array<Code, 256> t{};
    size_t i = 0;
    t[i++] = {kRun};
    for (int size = 0; size <= 17; ++size) t[i++] = {kAdd, uint8_t(size)};
    for (int mode = 0; mode < 9; ++mode) {
        t[i++] = {kCopy, 0, uint8_t(mode)};
        for (int size = 4; size <= 18; ++size) t[i++] = {kCopy, uint8_t(size), uint8_t(mode)};
    }
    for (int mode = 0; mode < 6; ++mode)
        for (int add = 1; add <= 4; ++add)
            for (int copy = 4; copy <= 6; ++copy) t[i++] = {kAdd, uint8_t(add), 0, kCopy, uint8_t(copy), uint8_t(mode)};
    for (int mode = 6; mode < 9; ++mode)
        for (int add = 1; add <= 4; ++add) t[i++] = {kAdd, uint8_t(add), 0, kCopy, 4, uint8_t(mode)};
    for (int mode = 0; mode < 9; ++mode) t[i++] = {kCopy, 4, uint8_t(mode), kAdd, 1};
    return t;
}

struct AddressCache {
    static constexpr int kNear = 4, kSame = 3;
    uint64_t near_[kNear] = {};
    uint64_t same[kSame * 256] = {};
    int next = 0;
    // mode 0 = absolute, 1 = back from here, 2..5 = near, 6..8 = same
    bool decode(int mode, uint64_t here, Reader& r, uint64_t& out) {
        if (mode == 0) {
            out = r.varint();
        } else if (mode == 1) {
            const uint64_t back = r.varint();
            if (back > here) return false;
            out = here - back;
        } else if (mode < 2 + kNear) {
            out = near_[mode - 2] + r.varint();
        } else {
            out = same[size_t(mode - 2 - kNear) * 256 + r.byte()];
        }
        if (r.bad || out >= here) return false;
        near_[next] = out;
        next = (next + 1) % kNear;
        same[out % (kSame * 256)] = out;
        return true;
    }
};

// --- secondary compression ---------------------------------------------------------------------------------------------------

// xdelta3 keeps one liblzma (.xz) stream per kind of section for the whole patch, flushed at each window.
class SecondaryStream {
public:
    SecondaryStream() = default;
    SecondaryStream(const SecondaryStream&) = delete;
    SecondaryStream& operator=(const SecondaryStream&) = delete;
#ifdef DESMM_HAVE_LZMA
    ~SecondaryStream() {
        if (open_) lzma_end(&s_);
    }
    bool decode(std::string_view section, std::string& out, uint64_t max) {
        Reader r{section};
        const uint64_t n = r.varint();
        if (r.bad || n > max) return false;
        if (!open_) {
            if (lzma_stream_decoder(&s_, 128ull << 20, 0) != LZMA_OK) return false;
            open_ = true;
        }
        out.assign(size_t(n), '\0');
        s_.next_in = reinterpret_cast<const uint8_t*>(section.data()) + r.at;
        s_.avail_in = section.size() - r.at;
        s_.next_out = reinterpret_cast<uint8_t*>(out.data());
        s_.avail_out = out.size();
        while (s_.avail_out > 0 || s_.avail_in > 0) {
            const size_t in = s_.avail_in, room = s_.avail_out;
            const lzma_ret rc = lzma_code(&s_, LZMA_RUN);
            if (rc != LZMA_OK && rc != LZMA_STREAM_END) return false;
            if (rc == LZMA_STREAM_END || (s_.avail_in == in && s_.avail_out == room)) break;
        }
        return s_.avail_out == 0;
    }

private:
    lzma_stream s_ = LZMA_STREAM_INIT;
    bool open_ = false;
#else
    bool decode(std::string_view, std::string&, uint64_t) { return false; }
#endif
};

Status apply_window(const Window& w, std::string_view source, std::string_view data, std::string_view inst, std::string_view addr, std::string& out) {
    static const std::array<Code, 256> table = default_table();
    std::string segment_copy;   // VCD_TARGET: an earlier part of the output, kept apart because the output grows
    std::string_view segment;
    if (w.indicator & kWinSource) {
        if (w.seg_pos > source.size() || w.seg_len > source.size() - w.seg_pos) return mismatch("your file is shorter");
        segment = source.substr(size_t(w.seg_pos), size_t(w.seg_len));
    } else if (w.indicator & kWinTarget) {
        if (w.seg_pos > out.size() || w.seg_len > out.size() - w.seg_pos) return damaged("a window reads past what it built");
        segment_copy = out.substr(size_t(w.seg_pos), size_t(w.seg_len));
        segment = segment_copy;
    }
    const size_t start = out.size();
    out.resize(start + size_t(w.target_len));
    char* target = out.data() + start;
    size_t done = 0;
    Reader d{data}, i{inst}, a{addr};
    auto cache = std::make_unique<AddressCache>();
    while (!i.done()) {
        const Code& c = table[i.byte()];
        for (int half = 0; half < 2; ++half) {
            const uint8_t type = half ? c.type2 : c.type1;
            if (type == kNoop) continue;
            uint64_t size = half ? c.size2 : c.size1;
            if (size == 0) size = i.varint();
            if (i.bad || size > w.target_len - done) return damaged("an instruction goes past the end of its window");
            if (type == kAdd) {
                const std::string_view s = d.take(size);
                if (d.bad) return damaged("its data is cut short");
                std::memcpy(target + done, s.data(), s.size());
            } else if (type == kRun) {
                const uint8_t b = d.byte();
                if (d.bad) return damaged("its data is cut short");
                std::memset(target + done, b, size_t(size));
            } else {
                uint64_t from = 0;
                if (!cache->decode(half ? c.mode2 : c.mode1, segment.size() + done, a, from)) return damaged("a copy points nowhere");
                for (uint64_t k = 0; k < size; ++k) {   // may overlap what it is writing
                    const uint64_t p = from + k;
                    target[done + size_t(k)] = p < segment.size() ? segment[size_t(p)] : target[size_t(p - segment.size())];
                }
            }
            done += size_t(size);
        }
    }
    if (done != w.target_len) return damaged("a window is shorter than it says");
    return ok_status();
}

}  // namespace

bool is_vcdiff(std::string_view b) { return b.size() >= 4 && uint8_t(b[0]) == 0xD6 && uint8_t(b[1]) == 0xC3 && uint8_t(b[2]) == 0xC4 && b[3] == 0; }

bool is_vcdiff_name(const std::string& name) {
    const std::string l = ascii_lower(name);
    for (const char* e : {".xdelta", ".xdelta3", ".vcdiff"}) {
        const size_t n = std::strlen(e);
        if (l.size() > n && l.compare(l.size() - n, n, e) == 0) return true;
    }
    return false;
}

Result<VcdiffInfo> vcdiff_inspect(std::string_view patch) {
    Reader r{patch};
    Header h;
    if (auto st = read_header(r, h); !st.ok()) return st.error();
    VcdiffInfo info;
    names_from_app(h.app, info);
    info.checksummed = true;
    size_t windows = 0;
    Window w;
    while (!r.done()) {
        if (auto st = read_window(r, w); !st.ok()) return st.error();
        if (++windows > kMaxWindows || w.target_len > (1ull << 40)) return damaged("it has an impossible size");
        info.target_size += w.target_len;
        if (info.target_size > (1ull << 40)) return damaged("it has an impossible size");
        if (w.indicator & kWinSource) {
            info.uses_source = true;
            info.source_needed = std::max(info.source_needed, w.seg_pos + w.seg_len);
        }
        if (!(w.indicator & kWinAdler32)) info.checksummed = false;
    }
    if (!windows) return damaged("it changes nothing");
    return info;
}

Result<std::string> vcdiff_apply(std::string_view source, std::string_view patch, uint64_t max_target) {
    auto info = vcdiff_inspect(patch);
    if (!info.ok()) return info.error();
    if (!info->checksummed) return damaged("it has no checksums, so your file cannot be verified");
    if (info->target_size > max_target) return damaged("its result would be far too big");
    if (info->source_needed > source.size()) return mismatch("your file is shorter");
    Reader r{patch};
    Header h;
    if (auto st = read_header(r, h); !st.ok()) return st.error();
    SecondaryStream data_s, inst_s, addr_s;
    std::string out;
    out.reserve(size_t(info->target_size));
    Window w;
    while (!r.done()) {
        if (auto st = read_window(r, w); !st.ok()) return st.error();
        std::string data_b, inst_b, addr_b;
        std::string_view data = w.data, inst = w.inst, addr = w.addr;
        if (w.delta_indicator) {
            if (!(h.secondary == kSecondaryLzma)) return damaged("it is packed in a way this manager does not read (xdelta3 DJW or FGK)");
            const uint64_t room = 3 * w.target_len + (1u << 20);
            auto unpack = [&](uint8_t bit, SecondaryStream& s, std::string& buf, std::string_view& view) {
                if (!(w.delta_indicator & bit)) return true;
                if (!s.decode(view, buf, room)) return false;
                view = buf;
                return true;
            };
            if (!unpack(0x01, data_s, data_b, data) || !unpack(0x02, inst_s, inst_b, inst) || !unpack(0x04, addr_s, addr_b, addr))
                return damaged("its compressed part cannot be read");
        }
        const size_t start = out.size();
        if (auto st = apply_window(w, source, data, inst, addr, out); !st.ok()) return st.error();
        if (adler32_of(out.data() + start, out.size() - start) != w.adler) return mismatch("the checksum does not match");
    }
    return out;
}

}  // namespace desmm
