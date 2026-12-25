// SPDX-License-Identifier: MIT
#include "desmm/delta.hpp"

#include <algorithm>
#include <fstream>
#include <cstring>
#include <unordered_map>

#include "desmm/classify.hpp"
#include "desmm/json.hpp"
#include "desmm/sha256.hpp"
#include "desmm/texmerge.hpp"
#include "desmm/util.hpp"
#include "desmm/write_plan.hpp"
#include "desmm/zip_reader.hpp"
#include "miniz.h"

namespace fs = std::filesystem;

namespace desmm {

namespace {

constexpr size_t kBlock = 16;
const char kMagic[] = "DSD1";

void put32(std::string& s, uint64_t v) {
    for (int i = 3; i >= 0; --i) s.push_back(char((v >> (8 * i)) & 0xFF));
}
uint32_t get32(const std::string& s, size_t at) {
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i) v = (v << 8) | static_cast<unsigned char>(s[at + i]);
    return v;
}

Diagnostic damaged(const std::string& why) {
    return make_error(ErrorCode::ConvertDamaged, "difference package", "This difference package is damaged or not one the manager can use (" + why + "). Nothing was installed.",
                      "Download it again.");
}

// start of every 16 byte block of the source, by its content
std::unordered_map<std::string_view, uint32_t> blocks_of(const std::string& src) {
    std::unordered_map<std::string_view, uint32_t> idx;
    idx.reserve(src.size() / kBlock + 1);
    for (size_t i = 0; i + kBlock <= src.size(); i += kBlock) idx.emplace(std::string_view(src).substr(i, kBlock), uint32_t(i));
    return idx;
}

bool one_byte(std::string_view v) { return v.find_first_not_of(v.front()) == std::string_view::npos; }

}  // namespace

bool delta_path_ok(const std::string& rel) {
    if (check_archive_path(rel, false)) return false;
    const size_t slash = rel.find('/');
    if (slash == std::string::npos || !is_game_folder(ascii_lower(rel.substr(0, slash)))) return false;
    for (size_t at = 0; at < rel.size();) {
        size_t next = rel.find('/', at);
        if (next == std::string::npos) next = rel.size();
        if (is_short_name_form(std::string_view(rel).substr(at, next - at))) return false;
        at = next + 1;
    }
    return true;
}

Result<DeltaManifest> parse_delta_manifest(const std::string& text) {
    auto j = Json::parse(text, 4u << 20);
    if (!j.ok() || !j->is_object() || j->str("format") != "desmm-difference") return damaged("no description of its files");
    const Json* v = j->get("format_version");
    if (!v || v->number != 1) return damaged("made for a newer version of the manager");
    DeltaManifest m;
    auto line = [&](const char* k) {
        std::string s = j->str(k).substr(0, 300);
        std::replace_if(s.begin(), s.end(), [](unsigned char c) { return c < 32; }, ' ');
        return s;
    };
    m.name = line("name");
    m.author = line("author");
    m.version = line("version");
    m.link = line("link");
    m.credit = line("credit");
    const Json* files = j->get("files");
    if (m.name.empty() || !files || !files->is_array() || files->array.empty() || files->array.size() > kDeltaMaxFiles) return damaged("no name or no files");
    for (const Json& f : files->array) {
        DeltaFile d;
        d.path = f.str("path");
        d.source_sha256 = ascii_lower(f.str("source_sha256"));
        d.result_sha256 = ascii_lower(f.str("result_sha256"));
        d.patch = f.str("patch");
        const Json* size = f.get("result_size");
        const std::string wrap = f.str("wrap");
        if (!delta_path_ok(d.path) || d.source_sha256.size() != 64 || d.result_sha256.size() != 64 || (wrap != "dcx" && wrap != "none") || !size ||
            !(size->number > 0 && size->number <= double(kDeltaMaxFile)) || check_archive_path(d.patch, false))
            return damaged("a file it names cannot be used");
        d.result_size = uint64_t(size->number);
        d.dcx = wrap == "dcx";
        for (const DeltaFile& other : m.files)
            if (ascii_lower(other.path) == ascii_lower(d.path)) return damaged("the same file twice");
        m.files.push_back(std::move(d));
    }
    return m;
}

std::string delta_manifest_json(const DeltaManifest& m) {
    Json j = Json::object_();
    j.set("format", "desmm-difference");
    j.set("format_version", 1);
    j.set("name", m.name);
    j.set("author", m.author);
    j.set("version", m.version);
    j.set("link", m.link);
    j.set("credit", m.credit);
    Json files = Json::array_();
    for (const DeltaFile& f : m.files) {
        Json o = Json::object_();
        o.set("path", f.path);
        o.set("source_sha256", f.source_sha256);
        o.set("result_sha256", f.result_sha256);
        o.set("result_size", int(f.result_size));
        o.set("wrap", f.dcx ? "dcx" : "none");
        o.set("patch", f.patch);
        files.push(std::move(o));
    }
    j.set("files", std::move(files));
    return j.dump(2) + "\n";
}

// "DSD1", then operations: 0 + offset + length (copy from the source), 1 + length + that many bytes. Numbers are 32 bit big endian.
std::string make_delta(const std::string& src, const std::string& dst, std::string* literal) {
    const auto idx = blocks_of(src);
    std::string out(kMagic, 4);
    size_t i = 0, start = 0;
    auto flush = [&](size_t end) {
        if (end <= start) return;
        out.push_back(1);
        put32(out, end - start);
        out.append(dst, start, end - start);
        if (literal) literal->append(dst, start, end - start);
    };
    const std::string_view s(src), d(dst);
    while (i < dst.size()) {
        size_t c = std::string::npos;
        if (i + kBlock <= dst.size()) {
            if (i + kBlock <= src.size() && s.substr(i, kBlock) == d.substr(i, kBlock)) c = i;
            else if (auto it = idx.find(d.substr(i, kBlock)); it != idx.end()) c = it->second;
        }
        if (c == std::string::npos) {
            ++i;
            continue;
        }
        size_t k = kBlock;
        while (i + k < dst.size() && c + k < src.size() && src[c + k] == dst[i + k]) ++k;
        while (i > start && c > 0 && src[c - 1] == dst[i - 1]) --i, --c, ++k;
        flush(i);
        out.push_back(0);
        put32(out, c);
        put32(out, k);
        i += k;
        start = i;
    }
    flush(dst.size());
    return out;
}

Result<std::string> apply_delta(const std::string& src, const std::string& ops, uint64_t result_size) {
    if (result_size > kDeltaMaxFile || ops.size() < 4 || ops.compare(0, 4, kMagic) != 0) return damaged("its operations cannot be read");
    std::string out;
    out.reserve(size_t(std::min<uint64_t>(result_size, uint64_t(src.size()) + ops.size())));
    size_t at = 4;
    while (at < ops.size()) {
        const unsigned char op = static_cast<unsigned char>(ops[at++]);
        if (op == 0) {
            if (ops.size() - at < 8) return damaged("cut short");
            const uint64_t off = get32(ops, at), len = get32(ops, at + 4);
            at += 8;
            if (!len || off + len > src.size() || out.size() + len > result_size) return damaged("a copy outside the file");
            out.append(src, size_t(off), size_t(len));
        } else if (op == 1) {
            if (ops.size() - at < 4) return damaged("cut short");
            const uint64_t len = get32(ops, at);
            at += 4;
            if (!len || len > ops.size() - at || out.size() + len > result_size) return damaged("more data than it declares");
            out.append(ops, at, size_t(len));
            at += size_t(len);
        } else {
            return damaged("an unknown operation");
        }
    }
    if (out.size() != result_size) return damaged("the result has the wrong size");
    return out;
}

// Stricter than the search make_delta copies with (which looks only for the source's aligned blocks), so that it can find
// what that one left in: every 16 byte run of the literal data, against every position of the source.
uint64_t bytes_also_in_source(const std::string& literal, const std::string& src) {
    if (literal.size() < kBlock || src.size() < kBlock) return 0;
    const std::hash<std::string_view> hash;
    std::vector<uint64_t> seen;
    seen.reserve(src.size() - kBlock + 1);
    for (size_t i = 0; i + kBlock <= src.size(); ++i) seen.push_back(hash(std::string_view(src).substr(i, kBlock)));
    std::sort(seen.begin(), seen.end());
    uint64_t found = 0;
    size_t counted = 0;   // literal bytes before this are already counted
    for (size_t i = 0; i + kBlock <= literal.size(); ++i) {
        const std::string_view key = std::string_view(literal).substr(i, kBlock);
        if (one_byte(key) || !std::binary_search(seen.begin(), seen.end(), uint64_t(hash(key)))) continue;
        found += i + kBlock - std::max(i, counted);
        counted = i + kBlock;
    }
    return found;
}

fs::path delta_source_path(const fs::path& usr, const std::string& rel) {
    const fs::path disc = usr / path_from_utf8(rel);
    const std::string low = ascii_lower(rel), ext = ".sdat";
    if (low.size() <= ext.size() || low.compare(low.size() - ext.size(), ext.size(), ext) != 0) return disc;
    char head[4] = {};
    std::ifstream f(disc, std::ios::binary);
    if (f && f.read(head, 4) && std::string(head, 4) != std::string("NPD\0", 4)) return disc;   // an open file under this name
    const fs::path open = usr / path_from_utf8(rel.substr(0, rel.size() - ext.size()));
    std::error_code ec;
    return fs::is_regular_file(open, ec) ? open : disc;
}

Result<DeltaBuild> write_delta_package(const fs::path& mod, const fs::path& usr, const fs::path& out_zip, const DeltaManifest& info) {
    std::error_code ec;
    if (!fs::is_directory(mod, ec)) return make_error(ErrorCode::NotFound, path_to_utf8(mod), "That mod folder does not exist.", "");
    if (usr.empty() || !fs::is_directory(usr, ec)) return make_error(ErrorCode::GameFilesMissing, path_to_utf8(usr), "The game's folder is needed to make a package.", "Give it with --game.");
    std::vector<fs::path> found;
    for (fs::recursive_directory_iterator it(mod, ec), end; !ec && it != end; it.increment(ec))
        if (it->is_regular_file(ec) && !is_reparse_point(it->path())) found.push_back(it->path());
    std::sort(found.begin(), found.end());
    DeltaManifest m = info;
    m.files.clear();
    DeltaBuild build;
    std::vector<std::string> patches;
    for (const fs::path& p : found) {
        const std::string rel = path_to_utf8(p.lexically_relative(mod).generic_wstring()), low = ascii_lower(rel);
        if (low.find('/') == std::string::npos) {   // readme, preview, the manager's note: not game files
            build.skipped.push_back(rel + " (not a game file)");
            continue;
        }
        if (!delta_path_ok(rel)) return make_error(ErrorCode::InvalidArgument, rel, "A difference package cannot name the file " + rel + ".", "");
        const fs::path disc = delta_source_path(usr, rel);
        if (!fs::is_regular_file(disc, ec))
            return make_error(ErrorCode::InvalidArgument, rel, "Your game has no file " + rel + ". A difference package only carries changes to the game's files.",
                              "A new file is the author's own: share it as an ordinary mod.");
        auto src = read_text_file(disc, kDeltaMaxFile), res = read_text_file(p, kDeltaMaxFile);
        if (!src.ok()) return src.error();
        if (!res.ok()) return res.error();
        auto a = dcx_decode(src.value()), b = dcx_decode(res.value());
        if (!a.ok()) return a.error();
        if (!b.ok()) return b.error();
        if (a.value() == b.value()) {
            build.skipped.push_back(rel + " (the same as the game's)");
            continue;
        }
        DeltaFile f;
        f.path = rel;
        f.source_sha256 = sha256_hex(src.value());
        f.result_sha256 = sha256_hex(b.value());
        f.result_size = b->size();
        f.dcx = res->compare(0, 4, std::string("DCX\0", 4)) == 0;
        char name[32];
        std::snprintf(name, sizeof name, "delta/%03u.bin", unsigned(patches.size()));
        f.patch = name;
        std::string literal;
        patches.push_back(make_delta(a.value(), b.value(), &literal));
        build.files.push_back({rel, f.result_size, literal.size(), bytes_also_in_source(literal, a.value())});
        m.files.push_back(std::move(f));
    }
    if (m.files.empty()) return make_error(ErrorCode::InvalidArgument, path_to_utf8(mod), "Nothing in that folder changes a file of the game.", "");
    const std::string json = delta_manifest_json(m);
    if (auto check = parse_delta_manifest(json); !check.ok()) return check.error();

    mz_zip_archive zip{};
    if (!mz_zip_writer_init_heap(&zip, 0, 0)) return make_error(ErrorCode::IoError, path_to_utf8(out_zip), "The package could not be made.", "");
    bool ok = mz_zip_writer_add_mem(&zip, kDeltaManifest, json.data(), json.size(), MZ_BEST_COMPRESSION);
    for (size_t i = 0; ok && i < patches.size(); ++i) ok = mz_zip_writer_add_mem(&zip, m.files[i].patch.c_str(), patches[i].data(), patches[i].size(), MZ_BEST_COMPRESSION);
    void* data = nullptr;
    size_t size = 0;
    ok = ok && mz_zip_writer_finalize_heap_archive(&zip, &data, &size);
    Status st = ok ? write_file_atomic(out_zip, std::string_view(static_cast<const char*>(data), size))
                   : Status(make_error(ErrorCode::IoError, path_to_utf8(out_zip), "The package could not be made.", ""));
    mz_free(data);
    mz_zip_writer_end(&zip);
    if (!st.ok()) return st.error();
    return build;
}

}  // namespace desmm
