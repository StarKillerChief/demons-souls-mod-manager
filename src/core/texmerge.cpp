// SPDX-License-Identifier: MIT
#include "desmm/texmerge.hpp"

#include <algorithm>
#include <cstring>
#include <map>

#include "miniz.h"

namespace desmm {

namespace {

uint32_t be32(const std::string& d, size_t o) {
    return (uint32_t(uint8_t(d[o])) << 24) | (uint32_t(uint8_t(d[o + 1])) << 16) | (uint32_t(uint8_t(d[o + 2])) << 8) | uint32_t(uint8_t(d[o + 3]));
}
void put32(std::string& d, size_t o, uint32_t v) {
    d[o] = char(v >> 24);
    d[o + 1] = char(v >> 16);
    d[o + 2] = char(v >> 8);
    d[o + 3] = char(v);
}
void append32(std::string& d, uint32_t v) {
    d.resize(d.size() + 4);
    put32(d, d.size() - 4, v);
}
constexpr size_t kChunk = 0x10000;
constexpr uint64_t kMaxPlain = 512ull << 20;   // far above any texture pack

Diagnostic bad(const std::string& what) { return make_error(ErrorCode::InvalidArgument, "tpf", what, ""); }

// A raw deflate chunk that must give `expect` bytes; some writers leave extra bytes at the end, which the game ignores.
bool inflate_chunk(const char* src, size_t n, std::string& out, size_t expect) {
    // some community tools pack the last chunk as a whole 64 KB block; the header says how much of it counts
    std::string tmp(std::max<size_t>(expect, 0x10000) + 4096, '\0');
    const size_t got = tinfl_decompress_mem_to_mem(tmp.data(), tmp.size(), src, n, 0);
    if (got == size_t(-1) || got < expect) return false;
    out.assign(tmp, 0, expect);
    return true;
}

}  // namespace

// ------------------------------------------------------------------------------------------------------------ DCX

Result<std::string> dcx_decode(const std::string& d) {
    if (d.size() < 4 || std::memcmp(d.data(), "DCX\0", 4) != 0) return d;
    if (d.size() < 0x4C || std::memcmp(d.data() + 0x18, "DCS\0", 4) != 0 || std::memcmp(d.data() + 0x24, "DCP\0", 4) != 0) return bad("A texture file is wrapped in a DCX the manager cannot read.");
    const uint32_t usize = be32(d, 0x1C), csize = be32(d, 0x20);
    // deflate cannot give more than about 1032 bytes for one: a header that promises more is lying
    if (usize > kMaxPlain || usize > uint64_t(d.size()) * 1040 + kChunk) return bad("A texture file is far bigger than the game's own.");
    const std::string method = d.substr(0x28, 4);
    if (method == "DFLT") {
        const size_t payload = 0x4C;
        if (payload + csize > d.size() || csize < 2) return bad("A texture file's DCX is cut short.");
        std::string out(usize, '\0');
        const size_t got = tinfl_decompress_mem_to_mem(out.data(), usize, d.data() + payload, d.size() - payload, TINFL_FLAG_PARSE_ZLIB_HEADER);
        if (got != usize) return bad("A texture file's DCX does not unpack.");
        return out;
    }
    if (method != "EDGE") return bad("A texture file uses a DCX kind (" + method + ") the manager does not read.");
    if (d.size() < 0x6C || std::memcmp(d.data() + 0x44, "DCA\0", 4) != 0 || std::memcmp(d.data() + 0x4C, "EgdT", 4) != 0) return bad("A texture file's DCX has no chunk table.");
    const size_t payload = 0x44 + be32(d, 0x48);
    const uint32_t hdr = be32(d, 0x54), esz = be32(d, 0x58), chunk = be32(d, 0x5C), last = be32(d, 0x60), tsz = be32(d, 0x64), n = be32(d, 0x68);
    if (esz != 16 || n == 0 || chunk == 0 || chunk > kChunk || uint64_t(hdr) + uint64_t(n) * esz != tsz || 0x4C + uint64_t(hdr) + uint64_t(n) * esz > d.size()) return bad("A texture file's DCX has a broken chunk table.");
    std::string out;
    out.reserve(usize);
    for (uint32_t i = 0; i < n; ++i) {
        const size_t e = 0x4C + hdr + size_t(i) * esz;
        const uint32_t off = be32(d, e + 4), size = be32(d, e + 8), flag = be32(d, e + 12);
        const uint32_t ulen = i + 1 == n ? last : chunk;
        if (flag > 1 || ulen > kChunk || payload + uint64_t(off) + size > d.size() || out.size() + ulen > usize) return bad("A texture file's DCX has a bad chunk.");
        if (flag) {
            std::string part;
            if (!inflate_chunk(d.data() + payload + off, size, part, ulen)) return bad("A texture file's DCX does not unpack.");
            out += part;
        } else {
            if (size < ulen) return bad("A texture file's DCX has a short chunk.");
            out.append(d, payload + off, ulen);
        }
    }
    if (out.size() != usize) return bad("A texture file's DCX unpacked to the wrong size.");
    return out;
}

std::string dcx_encode_edge(const std::string& data) {
    const size_t n = std::max<size_t>(1, (data.size() + kChunk - 1) / kChunk);
    size_t last = data.size() - (n - 1) * kChunk;
    if (!data.empty() && last == 0) last = kChunk;
    struct Ent { uint32_t off, size, flag; };
    std::vector<Ent> table;
    std::string payload;
    const int flags = int(tdefl_create_comp_flags_from_zip_params(9, -15, MZ_DEFAULT_STRATEGY));
    for (size_t i = 0; i < n; ++i) {
        const size_t pos = i * kChunk, len = std::min(kChunk, data.size() - std::min(data.size(), pos));
        std::string comp(len + len / 8 + 1024, '\0');
        size_t clen = len ? tdefl_compress_mem_to_mem(comp.data(), comp.size(), data.data() + pos, len, flags) : 0;
        uint32_t flag = 1;
        if (len == 0 || clen == 0 || clen >= len) {
            comp.assign(data, pos, len);
            clen = len;
            flag = 0;
        } else {
            comp.resize(clen);
        }
        table.push_back({uint32_t(payload.size()), uint32_t(clen), flag});
        payload += comp;
        payload.append((16 - payload.size() % 16) % 16, '\0');
    }
    const uint32_t tsz = uint32_t(0x24 + 16 * n), dca = 8 + tsz;
    std::string h = std::string("DCX\0", 4);
    for (uint32_t v : {0x10000u, 0x18u, 0x24u, 0x24u, 0x24u + dca}) append32(h, v);
    h += std::string("DCS\0", 4);
    append32(h, uint32_t(data.size()));
    append32(h, uint32_t(payload.size()));
    h += std::string("DCP\0EDGE", 8);
    for (uint32_t v : {0x20u, 0x09000000u, 0x00010000u, 0u, 0u, 0x00100100u}) append32(h, v);
    h += std::string("DCA\0", 4);
    append32(h, dca);
    h += "EgdT";
    for (uint32_t v : {0x00010100u, 0x24u, 0x10u, uint32_t(kChunk), uint32_t(last), tsz, uint32_t(n), 0x00100000u}) append32(h, v);
    for (const Ent& e : table) {
        append32(h, 0);
        append32(h, e.off);
        append32(h, e.size);
        append32(h, e.flag);
    }
    return h + payload;
}

// ------------------------------------------------------------------------------------------------------------ TPF

const TpfTexture* TpfFile::find(const std::string& name) const {
    for (const TpfTexture& t : textures)
        if (t.name == name) return &t;
    return nullptr;
}

Result<TpfFile> tpf_parse(const std::string& d) {
    if (d.size() < 16 || std::memcmp(d.data(), "TPF\0", 4) != 0) return bad("A texture file is not a texture pack.");
    const uint32_t n = be32(d, 8);
    if (n > 20000 || 16 + uint64_t(n) * 32 > d.size()) return bad("A texture pack's table is cut short.");
    TpfFile f;
    f.header = d.substr(0, 16);
    uint64_t taken = 0;   // entries that overlap could otherwise ask for thousands of copies of the whole file
    for (uint32_t i = 0; i < n; ++i) {
        const size_t o = 16 + size_t(i) * 32;
        const uint32_t off = be32(d, o), size = be32(d, o + 4), noff = be32(d, o + 24);
        if (uint64_t(off) + size > d.size() || noff >= d.size()) return bad("A texture pack has an entry outside the file.");
        taken += size;
        if (taken > uint64_t(d.size()) * 2) return bad("A texture pack's entries take more than the file holds.");
        const size_t end = d.find('\0', noff);
        if (end == std::string::npos || end - noff > 512) return bad("A texture pack has an unfinished name.");
        TpfTexture t;
        t.name = d.substr(noff, end - noff);
        t.entry = d.substr(o, 32);
        t.data = d.substr(off, size);
        f.textures.push_back(std::move(t));
    }
    return f;
}

std::string tpf_write(const TpfFile& f) {
    const size_t n = f.textures.size();
    std::string names;
    std::vector<uint32_t> noff;
    const size_t table_end = 16 + 32 * n;
    for (const TpfTexture& t : f.textures) {
        noff.push_back(uint32_t(table_end + names.size()));
        names += t.name;
        names.push_back('\0');
    }
    const size_t first = (table_end + names.size() + 255) / 256 * 256;
    std::string out = f.header;
    uint64_t total = 0;
    std::string body;
    std::string table;
    for (size_t i = 0; i < n; ++i) {
        std::string e = f.textures[i].entry;
        put32(e, 0, uint32_t(first + body.size()));
        put32(e, 4, uint32_t(f.textures[i].data.size()));
        put32(e, 24, noff[i]);
        table += e;
        body += f.textures[i].data;
        body.append((16 - body.size() % 16) % 16, '\0');
        total += f.textures[i].data.size();
    }
    put32(out, 4, uint32_t(total));
    put32(out, 8, uint32_t(n));
    out += table;
    out += names;
    out.append(first - out.size(), '\0');
    return out + body;
}

Result<TpfFile> tpf_read_file(const std::string& bytes) {
    auto plain = dcx_decode(bytes);
    if (!plain.ok()) return plain.error();
    return tpf_parse(plain.value());
}

namespace {
// the entry's bytes without the three fields that depend on where it sits in the file
std::string entry_shape(const std::string& e) {
    std::string s = e;
    std::memset(&s[0], 0, 8);
    std::memset(&s[24], 0, 4);
    return s;
}
}  // namespace

std::vector<std::string> tpf_changed(const TpfFile& base, const TpfFile& mod) {
    std::vector<std::string> out;
    for (const TpfTexture& t : mod.textures) {
        const TpfTexture* b = base.find(t.name);
        if (!b || b->data != t.data || entry_shape(b->entry) != entry_shape(t.entry)) out.push_back(t.name);
    }
    return out;
}

bool copy_reticle(std::string& into, const std::string& from) {
    constexpr size_t kSize = 512 * 512, kRow = 128 * 16;        // DXT5: 128 blocks of 16 bytes in a row
    constexpr size_t kTop = 100, kBottom = 128, kWidth = 40;    // in blocks: x 0..160, y 400..512
    if (into.size() != kSize || from.size() != kSize) return false;
    auto dark = [](const std::string& s, size_t x, size_t y) {   // both colour ends of the block are all but black
        for (size_t at = y * kRow + x * 16 + 8, end = at + 4; at < end; at += 2) {
            const unsigned c = unsigned(static_cast<unsigned char>(s[at])) | unsigned(static_cast<unsigned char>(s[at + 1])) << 8;
            if ((c >> 11) > 2 || ((c >> 5) & 63) > 4 || (c & 31) > 2) return false;
        }
        return true;
    };
    for (const std::string* s : {static_cast<const std::string*>(&into), &from}) {
        for (size_t x = 0; x < kWidth; ++x)
            if (!dark(*s, x, kTop)) return false;
        for (size_t y = kTop; y < kBottom; ++y)
            if (!dark(*s, kWidth - 1, y)) return false;
    }
    for (size_t y = kTop; y < kBottom; ++y) into.replace(y * kRow, kWidth * 16, from, y * kRow, kWidth * 16);
    return true;
}

bool changes_reticle(const TpfTexture* game, const TpfTexture& mine) {
    if (!game || mine.name != "Menu00") return false;
    std::string back = mine.data;
    return copy_reticle(back, game->data) && back != mine.data;
}

Survives change_survives(const TpfTexture* game, const TpfTexture& mine, const TpfTexture& result) {
    if (mine.data == result.data && entry_shape(mine.entry) == entry_shape(result.entry)) return Survives::All;
    if (!game || mine.name != "Menu00" || entry_shape(mine.entry) != entry_shape(result.entry)) return Survives::None;
    std::string mine_with_their_mark = mine.data;
    if (copy_reticle(mine_with_their_mark, result.data) && mine_with_their_mark == result.data)   // only the mark differs
        return changes_reticle(game, mine) ? Survives::AllButReticle : Survives::All;
    std::string only_mark = game->data, result_with_my_mark = result.data;
    if (copy_reticle(only_mark, mine.data) && only_mark == mine.data && copy_reticle(result_with_my_mark, mine.data) && result_with_my_mark == result.data)
        return Survives::All;   // the mod changes nothing but the mark, and the mark is its
    return Survives::None;
}

TpfMerge tpf_merge(const TpfFile& base, const std::vector<TpfLayer>& layers) {
    TpfMerge r;
    r.merged = base;
    r.given.resize(layers.size());
    std::map<std::string, size_t> owner;   // texture -> layer that last set it
    for (size_t li = 0; li < layers.size(); ++li) {
        const TpfFile& mod = *layers[li].file;
        const std::vector<std::string> changed = tpf_changed(base, mod);
        for (const std::string& name : changed) {
            const TpfTexture* src = mod.find(name);
            auto it = std::find_if(r.merged.textures.begin(), r.merged.textures.end(), [&](const TpfTexture& t) { return t.name == name; });
            // a Menu00 that only brings a new reticle goes on top of what a lower mod drew in the rest of that picture
            if (name == "Menu00" && it != r.merged.textures.end() && owner.count(name)) {
                const TpfTexture* game = base.find(name);
                std::string only = game ? game->data : std::string(), both = it->data;
                if (game && copy_reticle(only, src->data) && only == src->data && copy_reticle(both, src->data)) {
                    it->data = std::move(both);
                    r.clashes.push_back({name, layers[li].label});
                    r.given[li].push_back(name);
                    continue;
                }
            }
            if (it != r.merged.textures.end()) {
                *it = *src;
            } else {
                // after the texture that came before it in the mod's own file
                std::string prev;
                for (const TpfTexture& t : mod.textures) {
                    if (t.name == name) break;
                    prev = t.name;
                }
                auto at = r.merged.textures.end();
                if (!prev.empty()) {
                    auto p = std::find_if(r.merged.textures.begin(), r.merged.textures.end(), [&](const TpfTexture& t) { return t.name == prev; });
                    if (p != r.merged.textures.end()) at = p + 1;
                }
                r.merged.textures.insert(at, *src);
            }
            if (auto o = owner.find(name); o != owner.end()) {
                auto& g = r.given[o->second];
                g.erase(std::remove(g.begin(), g.end(), name), g.end());
                r.clashes.push_back({name, layers[li].label});
            }
            owner[name] = li;
            r.given[li].push_back(name);
        }
    }
    return r;
}

}  // namespace desmm
