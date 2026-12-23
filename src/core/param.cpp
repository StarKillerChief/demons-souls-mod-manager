// SPDX-License-Identifier: MIT
#include "desmm/param.hpp"

#include <cstring>

#include "desmm/util.hpp"

namespace desmm {
namespace {

Diagnostic bad(const std::string& why) {
    return make_error(ErrorCode::ConvertMismatch, "param", "Your game's parameter file could not be read (" + why + ").", "Nothing was installed.");
}

uint32_t be16(std::string_view d, size_t o) { return uint32_t(uint8_t(d[o])) << 8 | uint8_t(d[o + 1]); }
uint32_t be32(std::string_view d, size_t o) { return be16(d, o) << 16 | be16(d, o + 2); }

std::string cstr(std::string_view d, size_t o, size_t max) {
    size_t n = 0;
    while (n < max && o + n < d.size() && d[o + n]) ++n;
    return std::string(d.substr(o, n));
}

size_t type_width(const std::string& t) {
    if (t == "s8" || t == "u8") return 1;
    if (t == "s16" || t == "u16") return 2;
    if (t == "s32" || t == "u32" || t == "f32") return 4;
    return 0;
}

constexpr size_t kMaxEntries = 4096, kMaxRows = 100000, kMaxFields = 4096, kFieldSize = 0xAC, kMaxRow = 1 << 20;

}  // namespace

Result<std::vector<BndEntry>> bnd3_entries(std::string_view b) {
    if (b.size() < 0x20 || b.substr(0, 4) != "BND3") return bad("it is not a BND3 archive");
    const uint32_t n = be32(b, 0x10);
    if (n > kMaxEntries || 0x20 + size_t(n) * 0x18 > b.size()) return bad("its file table is cut short");
    std::vector<BndEntry> out;
    for (uint32_t i = 0; i < n; ++i) {
        const size_t o = 0x20 + size_t(i) * 0x18;
        BndEntry e;
        e.size = be32(b, o + 4);
        e.offset = be32(b, o + 8);
        e.id = be32(b, o + 12);
        const size_t name_at = be32(b, o + 16);
        if (e.offset > b.size() || e.size > b.size() - e.offset || name_at >= b.size()) return bad("an entry points outside it");
        e.name = cstr(b, name_at, 512);
        if (const size_t s = e.name.find_last_of("\\/"); s != std::string::npos) e.name.erase(0, s + 1);
        out.push_back(std::move(e));
    }
    return out;
}

Result<ParamLayout> paramdef_parse(std::string_view d, std::string* type_name) {
    if (d.size() < 0x30) return bad("a table definition is cut short");
    const size_t header = be16(d, 4), count = be16(d, 8), size = be16(d, 10);
    if (size != kFieldSize || header < 0x30 || count > kMaxFields || header + count * size > d.size()) return bad("a table definition of another kind");
    if (type_name) *type_name = cstr(d, 0x0C, 0x20);
    ParamLayout out;
    size_t pos = 0;
    std::string unit;       // the type of the bit field unit being filled
    unsigned used = 0;
    for (size_t i = 0; i < count; ++i) {
        const size_t o = header + i * size;
        ParamField f;
        f.type = cstr(d, o + 0x40, 8);
        std::string name = cstr(d, o + 0x8C, 0x20);
        const size_t bytes = be32(d, o + 0x64);
        size_t repeat = 1;
        unsigned bits = 0;
        if (const size_t colon = name.find(':'); colon != std::string::npos) {
            bits = unsigned(std::strtoul(name.c_str() + colon + 1, nullptr, 10));
            name.erase(colon);
        }
        if (const size_t open = name.find('['); open != std::string::npos) {
            repeat = std::strtoul(name.c_str() + open + 1, nullptr, 10);
            name.erase(open);
        }
        while (!name.empty() && name.back() == ' ') name.pop_back();
        const size_t width = type_width(f.type);
        if (bits) {
            if (!width || bits > width * 8) return bad("a bit field of no known size");
            if (unit != f.type || used + bits > width * 8) {
                unit = f.type;
                used = 0;
                pos += width;
            }
            f.offset = pos - width;
            f.bit_at = used;
            f.bits = bits;
            used += bits;
        } else {
            unit.clear();
            if (repeat == 0 || repeat > kMaxRow) return bad("a field of an impossible size");
            const size_t total = width ? width * repeat : (f.type == "dummy8" ? repeat : bytes);
            if (!total || total > kMaxRow) return bad("a field of no known size");
            f.offset = pos;
            pos += total;
        }
        if (pos > kMaxRow) return bad("a row of an impossible size");
        out.fields.emplace(name, f);
    }
    out.row_size = pos;
    return out;
}

Result<ParamSet> ParamSet::open(std::string bnd, const std::string& paramdef_bnd) {
    auto defs = bnd3_entries(paramdef_bnd);
    if (!defs.ok()) return defs.error();
    std::map<std::string, ParamLayout> layouts;
    for (const BndEntry& e : defs.value()) {
        std::string type;
        auto l = paramdef_parse(std::string_view(paramdef_bnd).substr(e.offset, e.size), &type);
        if (l.ok() && !type.empty()) layouts.emplace(type, std::move(l.value()));   // a definition of another kind is not needed
    }
    auto entries = bnd3_entries(bnd);
    if (!entries.ok()) return entries.error();
    ParamSet set;
    for (const BndEntry& e : entries.value()) {
        const std::string low = ascii_lower(e.name);
        if (low.size() <= 6 || low.compare(low.size() - 6, 6, ".param") != 0 || e.size < 0x30) continue;
        const std::string_view p = std::string_view(bnd).substr(e.offset, e.size);
        const size_t rows = be16(p, 10);
        const auto layout = layouts.find(cstr(p, 0x0C, 0x20));
        if (layout == layouts.end() || rows > kMaxRows || 0x30 + rows * 12 > p.size()) continue;
        Param out;
        out.layout = layout->second;
        bool fits = true;
        for (size_t i = 0; i < rows; ++i) {
            const uint32_t id = be32(p, 0x30 + i * 12);
            const size_t at = be32(p, 0x30 + i * 12 + 4);
            if (at > p.size() || out.layout.row_size > p.size() - at) {
                fits = false;
                break;
            }
            if (out.row_at.emplace(id, e.offset + at).second) out.order.push_back(id);
        }
        // the rows must be exactly as long as the definition says, or the offsets mean nothing
        if (fits && rows > 1) {
            const size_t first = be32(p, 0x30 + 4), second = be32(p, 0x30 + 16);
            fits = second > first && second - first == out.layout.row_size;
        }
        if (fits) set.params_.emplace(e.name.substr(0, e.name.size() - 6), std::move(out));
    }
    set.bnd_ = std::move(bnd);
    return set;
}

std::vector<uint32_t> ParamSet::rows(const std::string& param) const {
    const auto p = params_.find(param);
    return p == params_.end() ? std::vector<uint32_t>() : p->second.order;
}

bool ParamSet::has_field(const std::string& param, const std::string& field) const {
    const auto p = params_.find(param);
    return p != params_.end() && p->second.layout.fields.count(field) != 0;
}

const ParamField* ParamSet::locate(const std::string& param, uint32_t row, const std::string& field, size_t& at) const {
    const auto p = params_.find(param);
    if (p == params_.end()) return nullptr;
    const auto f = p->second.layout.fields.find(field);
    const auto r = p->second.row_at.find(row);
    if (f == p->second.layout.fields.end() || r == p->second.row_at.end() || !type_width(f->second.type)) return nullptr;
    at = r->second + f->second.offset;
    return &f->second;
}

bool ParamSet::get(const std::string& param, uint32_t row, const std::string& field, int64_t& out) const {
    size_t at = 0;
    const ParamField* f = locate(param, row, field, at);
    if (!f || f->type == "f32") return false;
    const size_t w = type_width(f->type);
    uint64_t v = 0;
    for (size_t i = 0; i < w; ++i) v = v << 8 | uint8_t(bnd_[at + i]);
    if (f->bits) {
        out = int64_t((v >> f->bit_at) & ((1ull << f->bits) - 1));
        return true;
    }
    out = f->type[0] == 's' && (v & (1ull << (w * 8 - 1))) ? int64_t(v) - (int64_t(1) << (w * 8)) : int64_t(v);
    return true;
}

bool ParamSet::get_float(const std::string& param, uint32_t row, const std::string& field, float& out) const {
    size_t at = 0;
    const ParamField* f = locate(param, row, field, at);
    if (!f || f->type != "f32") return false;
    const uint32_t v = be32(bnd_, at);
    std::memcpy(&out, &v, 4);
    return true;
}

bool ParamSet::set(const std::string& param, uint32_t row, const std::string& field, int64_t value) {
    size_t at = 0;
    const ParamField* f = locate(param, row, field, at);
    if (!f || f->type == "f32") return false;
    const size_t w = type_width(f->type);
    uint64_t v = 0;
    for (size_t i = 0; i < w; ++i) v = v << 8 | uint8_t(bnd_[at + i]);
    uint64_t next = uint64_t(value);
    if (f->bits) {
        const uint64_t mask = ((1ull << f->bits) - 1) << f->bit_at;
        next = (v & ~mask) | ((uint64_t(value) << f->bit_at) & mask);
    }
    bool moved = false;
    for (size_t i = 0; i < w; ++i) {
        const char c = char(uint8_t(next >> (8 * (w - 1 - i))));
        moved |= c != bnd_[at + i];
        bnd_[at + i] = c;
    }
    changed_ += moved;
    return true;
}

bool ParamSet::set_float(const std::string& param, uint32_t row, const std::string& field, float value) {
    size_t at = 0;
    const ParamField* f = locate(param, row, field, at);
    if (!f || f->type != "f32") return false;
    uint32_t v = 0;
    std::memcpy(&v, &value, 4);
    bool moved = false;
    for (size_t i = 0; i < 4; ++i) {
        const char c = char(uint8_t(v >> (8 * (3 - i))));
        moved |= c != bnd_[at + i];
        bnd_[at + i] = c;
    }
    changed_ += moved;
    return true;
}

}  // namespace desmm
