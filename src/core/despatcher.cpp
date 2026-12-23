// SPDX-License-Identifier: MIT
#include "desmm/despatcher.hpp"

#include <algorithm>
#include <cstdio>
#include <regex>
#include <set>

#include "desmm/json.hpp"
#include "desmm/classify.hpp"
#include "desmm/sha256.hpp"
#include "desmm/util.hpp"

namespace fs = std::filesystem;

namespace desmm {

namespace {

constexpr uint64_t kMaxPatchBytes = 64ull << 20;
constexpr uint64_t kMaxTargetBytes = 256ull << 20;

int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool all_digits(const std::string& s) { return !s.empty() && std::all_of(s.begin(), s.end(), [](unsigned char c) { return c >= '0' && c <= '9'; }); }

bool is_sha256_hex(const std::string& s) {
    return s.size() == 64 && std::all_of(s.begin(), s.end(), [](char c) { return hexval(c) >= 0; });
}

// "%XX" escapes of diff-match-patch's encodeURI; the result must be ASCII (positions are in characters).
bool url_decode_ascii(const std::string& in, std::string* out) {
    out->clear();
    out->reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(in[i]);
        if (c == '%') {
            if (i + 2 >= in.size()) return false;
            const int a = hexval(in[i + 1]), b = hexval(in[i + 2]);
            if (a < 0 || b < 0) return false;
            c = static_cast<unsigned char>(a * 16 + b);
            i += 2;
        }
        if (c >= 0x80) return false;
        out->push_back(char(c));
    }
    return true;
}

Diagnostic bad_patch(const std::string& subject, const std::string& why) {
    return make_error(ErrorCode::InvalidArgument, subject, "The patch file is not in the format this manager reads (" + why + ").",
                      "Open the mod's page and follow the author's own instructions.");
}

}  // namespace

std::string hex_encode(const std::string& bytes) {
    static const char* d = "0123456789abcdef";
    std::string out;
    out.resize(bytes.size() * 2);
    for (size_t i = 0; i < bytes.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(bytes[i]);
        out[2 * i] = d[c >> 4];
        out[2 * i + 1] = d[c & 15];
    }
    return out;
}

Result<std::string> hex_decode(const std::string& text) {
    if (text.size() % 2) return make_error(ErrorCode::InvalidArgument, "hex", "The text has an odd number of hex digits.");
    std::string out;
    out.resize(text.size() / 2);
    for (size_t i = 0; i < out.size(); ++i) {
        const int a = hexval(text[2 * i]), b = hexval(text[2 * i + 1]);
        if (a < 0 || b < 0) return make_error(ErrorCode::InvalidArgument, "hex", "The text has a character that is not a hex digit.");
        out[i] = char(a * 16 + b);
    }
    return out;
}

Result<std::vector<DmpHunk>> parse_dmp_patch(const std::string& patch_text) {
    std::vector<DmpHunk> hunks;
    size_t pos = 0;
    DmpHunk* cur = nullptr;
    size_t line_no = 0;
    while (pos <= patch_text.size()) {
        size_t nl = patch_text.find('\n', pos);
        if (nl == std::string::npos) nl = patch_text.size();
        std::string line = patch_text.substr(pos, nl - pos);
        pos = nl + 1;
        ++line_no;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        if (line[0] == '@') {
            // "@@ -S[,L] +S[,L] @@": a missing length means 1, a length of 0 keeps the start as is, otherwise the start is 1-based
            static const std::regex re(R"(^@@ -(\d+)(?:,(\d+))? \+(\d+)(?:,(\d+))? @@$)");
            std::smatch m;
            if (line.size() > 64 || !std::regex_match(line, m, re)) return bad_patch("line " + std::to_string(line_no), "a hunk header that is not '@@ -a,b +c,d @@'");
            auto coords = [&](size_t g, size_t* start, size_t* len) -> bool {
                if (m[g].length() > 9 || m[g + 1].length() > 9) return false;
                const size_t s = size_t(std::stoull(m[g].str()));
                if (!m[g + 1].matched) {
                    if (s == 0) return false;
                    *start = s - 1;
                    *len = 1;
                } else {
                    const size_t l = size_t(std::stoull(m[g + 1].str()));
                    if (l == 0) {
                        *start = s;
                        *len = 0;
                    } else {
                        if (s == 0) return false;
                        *start = s - 1;
                        *len = l;
                    }
                }
                return true;
            };
            if (hunks.size() >= 20000) return bad_patch("", "far too many hunks");
            hunks.emplace_back();
            cur = &hunks.back();
            if (!coords(1, &cur->start1, &cur->len1) || !coords(3, &cur->start2, &cur->len2)) return bad_patch("line " + std::to_string(line_no), "hunk numbers out of range");
            continue;
        }
        if (!cur) return bad_patch("line " + std::to_string(line_no), "text before the first '@@' header");
        const char sign = line[0];
        std::string body;
        if (sign != ' ' && sign != '-' && sign != '+') return bad_patch("line " + std::to_string(line_no), "a line that does not start with space, '-' or '+'");
        if (!url_decode_ascii(line.substr(1), &body)) return bad_patch("line " + std::to_string(line_no), "text that is not plain ASCII; this reader only handles patches over hex text");
        if (sign != '+') cur->source += body;
        if (sign != '-') cur->result += body;
    }
    if (hunks.empty()) return bad_patch("", "no hunks");
    for (const DmpHunk& h : hunks)
        if (h.source.size() != h.len1 || h.result.size() != h.len2) return bad_patch("", "a hunk whose lengths do not match its text");
    return hunks;
}

Result<std::string> apply_dmp_strict(const std::string& text, const std::vector<DmpHunk>& hunks, size_t* failed_hunk) {
    std::string cur = text;
    for (size_t i = 0; i < hunks.size(); ++i) {
        const DmpHunk& h = hunks[i];
        if (h.start2 > cur.size() || cur.size() - h.start2 < h.source.size() || cur.compare(h.start2, h.source.size(), h.source) != 0) {
            if (failed_hunk) *failed_hunk = i;
            return make_error(ErrorCode::ConvertMismatch, "hunk " + std::to_string(i + 1), "The file is not the one this patch was made for.",
                              "The mod was made for another version of the game file.");
        }
        cur.replace(h.start2, h.source.size(), h.result);
        if (cur.size() > text.size() * 2 + (16u << 20)) return make_error(ErrorCode::InvalidArgument, "patch", "The patch file would make a file far bigger than the game's.", "");
    }
    return cur;
}

std::string despatcher_target_rel(int map) {
    char buf[64];
    std::snprintf(buf, sizeof buf, "script/m%02d.luabnd.dcx.sdat", map);
    return buf;
}

// --- reading the package -------------------------------------------------------------------------------------------------------

namespace {

bool safe_target_name(const std::string& n) {
    const std::string low = ascii_lower(n);
    if (n.empty() || n.size() > 100 || n.front() == '.') return false;
    for (const unsigned char ch : n)
        if (!(std::isalnum(ch) || ch == '_' || ch == '-' || ch == '.') || ch >= 128) return false;
    for (const char* e : {".sdat", ".dcx", ".luabnd", ".ffxbnd", ".parambnd", ".msgbnd", ".partsbnd", ".lua", ".param", ".fmg", ".emevd", ".msb"}) {
        const std::string x(e);
        if (low.size() > x.size() && low.compare(low.size() - x.size(), x.size(), x) == 0) return true;
    }
    return false;
}

bool read_variant(const fs::path& package, const fs::path& vdir, const std::string& rel, DesPatcherVariant* out) {
    auto txt = read_text_file(vdir / "data.json", 1u << 20);
    if (!txt.ok()) return false;
    auto js = Json::parse(txt.value());
    if (!js.ok() || !js->is_object()) return false;
    const Json* hashes = js->get("hashes");
    if (const Json* files = js->get("files"); !hashes && files && files->is_object() && !files->object.empty()) {
        // the second layout: "files": { "<game folder>": { "<file>": [sha256 before, sha256 after] } }, patches "<folder>---<file>.patch"
        out->folder_rel = rel;
        out->name = path_to_utf8(vdir.filename());
        out->description = js->str("description");
        for (const auto& [dir, list] : files->object) {
            if (!list.is_object() || !is_game_folder(ascii_lower(dir))) return false;
            for (const auto& [file, pair] : list.object) {
                if (!safe_target_name(file) || !pair.is_array() || pair.array.size() != 2 || !pair.array[0].is_string() || !pair.array[1].is_string() ||
                    !is_sha256_hex(pair.array[0].string) || !is_sha256_hex(pair.array[1].string))
                    return false;
                DesPatcherTarget t;
                t.map = -1;
                t.target_rel = ascii_lower(dir) + "/" + file;
                t.source_sha256 = ascii_lower(pair.array[0].string);
                t.expected_sha256 = ascii_lower(pair.array[1].string);
                const std::string nm = dir + "---" + file + ".patch";
                std::error_code ec;
                if (!fs::is_regular_file(vdir / path_from_utf8(nm), ec)) return false;   // half a mod is not installed
                t.patch_rel = rel + "/" + nm;
                out->targets.push_back(std::move(t));
            }
        }
        std::sort(out->targets.begin(), out->targets.end(), [](const DesPatcherTarget& a, const DesPatcherTarget& b) { return a.target_rel < b.target_rel; });
        return !out->targets.empty();
    }
    if (!hashes || !hashes->is_object() || hashes->object.empty()) return false;
    out->folder_rel = rel;
    out->name = path_to_utf8(vdir.filename());
    out->description = js->str("description");
    for (const auto& [key, val] : hashes->object) {
        if (!all_digits(key) || key.size() > 2 || !val.is_string()) {
            out->notes.push_back("data.json has an entry \"" + key + "\" that is not a map number with a checksum.");
            continue;
        }
        DesPatcherTarget t;
        t.map = std::atoi(key.c_str());
        char nm[32];
        std::snprintf(nm, sizeof nm, "m%02d.patch", t.map);
        std::error_code ec;
        if (fs::is_regular_file(vdir / nm, ec)) t.patch_rel = rel + "/" + nm;
        else out->notes.push_back(std::string("data.json lists map ") + std::to_string(t.map) + " but " + nm + " is not in the folder: that map is skipped.");
        t.target_rel = despatcher_target_rel(t.map);
        if (is_sha256_hex(val.string)) t.expected_sha256 = ascii_lower(val.string);
        else out->notes.push_back("The checksum for map " + std::to_string(t.map) + " is not a SHA-256.");
        out->targets.push_back(std::move(t));
    }
    std::sort(out->targets.begin(), out->targets.end(), [](const DesPatcherTarget& a, const DesPatcherTarget& b) { return a.map < b.map; });
    (void)package;
    return true;
}

}  // namespace

Result<DesPatcherPackage> read_despatcher_package(const fs::path& folder) {
    std::error_code ec;
    if (!fs::is_directory(folder, ec)) return make_error(ErrorCode::NotFound, path_to_utf8(folder), "The mod's folder is not there.");
    // find the folder that holds "mods/" : the package folder itself or up to 3 levels down
    fs::path found;
    std::string found_rel;
    std::vector<std::pair<fs::path, std::string>> level{{folder, ""}};
    for (int depth = 0; depth < 4 && found.empty(); ++depth) {
        std::vector<std::pair<fs::path, std::string>> next;
        for (const auto& [dir, rel] : level) {
            for (auto it = fs::directory_iterator(dir, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
                if (!it->is_directory(ec)) continue;
                const std::string name = path_to_utf8(it->path().filename());
                if (ascii_lower(name) == "mods") {
                    // a "mods" folder with sub folders that have a data.json
                    for (auto v = fs::directory_iterator(it->path(), ec); !ec && v != fs::directory_iterator(); v.increment(ec))
                        if (v->is_directory(ec) && fs::is_regular_file(v->path() / "data.json", ec)) {
                            found = dir;
                            found_rel = rel;
                            break;
                        }
                    if (!found.empty()) break;
                }
                next.emplace_back(it->path(), rel.empty() ? name : rel + "/" + name);
            }
            if (!found.empty()) break;
        }
        level = std::move(next);
    }
    if (found.empty()) return make_error(ErrorCode::NotFound, path_to_utf8(folder), "This folder does not hold a DeSPatcher mod (no mods/<name>/data.json).");
    DesPatcherPackage pkg;
    pkg.root_rel = found_rel;
    pkg.program_present = fs::is_regular_file(found / "DeSPatcher.exe", ec);
    fs::path mods_dir;
    for (auto it = fs::directory_iterator(found, ec); !ec && it != fs::directory_iterator(); it.increment(ec))
        if (it->is_directory(ec) && ascii_lower(path_to_utf8(it->path().filename())) == "mods") mods_dir = it->path();
    std::vector<fs::path> dirs;
    for (auto it = fs::directory_iterator(mods_dir, ec); !ec && it != fs::directory_iterator(); it.increment(ec))
        if (it->is_directory(ec)) dirs.push_back(it->path());
    std::sort(dirs.begin(), dirs.end(), [](const fs::path& a, const fs::path& b) { return compare_ci(path_to_utf8(a.filename()), path_to_utf8(b.filename())) < 0; });
    const std::string mods_rel = (found_rel.empty() ? std::string() : found_rel + "/") + path_to_utf8(mods_dir.filename());
    for (const fs::path& d : dirs) {
        DesPatcherVariant v;
        if (read_variant(found, d, mods_rel + "/" + path_to_utf8(d.filename()), &v)) pkg.variants.push_back(std::move(v));
    }
    if (pkg.variants.empty()) return make_error(ErrorCode::NotFound, path_to_utf8(folder), "This folder has no DeSPatcher variant with a readable data.json.");
    return pkg;
}

// --- building a mod ------------------------------------------------------------------------------------------------------------

namespace {

void remove_quiet(const fs::path& p) {
    std::error_code ec;
    fs::remove_all(p, ec);
}

}  // namespace

Result<ConvertedVariant> convert_despatcher_variant(const fs::path& package_folder, const DesPatcherPackage& package, const DesPatcherVariant& variant,
                                                    const fs::path& out_folder, const ConvertOptions& options, const OpContext& ctx) {
    std::error_code ec;
    if (options.game_usrdir.empty() || !fs::is_directory(options.game_usrdir, ec))
        return make_error(ErrorCode::GameFilesMissing, path_to_utf8(options.game_usrdir), "The manager does not know where your copy of the game is.",
                          "Tell it the game's folder (the one that has PS3_GAME) and try again.");
    if (fs::exists(out_folder, ec) && !fs::is_empty(out_folder, ec))
        return make_error(ErrorCode::AlreadyExists, path_to_utf8(out_folder), "The folder for the new mod already exists and is not empty.", "Pick another folder.");
    const fs::path pkg_root = package_folder / path_from_utf8(package.root_rel);
    (void)pkg_root;

    ConvertedVariant out;
    out.variant = variant.name;
    out.folder = out_folder;
    fs::create_directories(out_folder, ec);
    if (ec) return make_error(ErrorCode::IoError, path_to_utf8(out_folder), "The new mod's folder could not be created.", "Check free disk space and permissions.");
    auto fail = [&](Diagnostic d) -> Result<ConvertedVariant> {
        remove_quiet(out_folder);
        return d;
    };

    size_t done = 0, total = 0;
    for (const auto& t : variant.targets)
        if (!t.patch_rel.empty()) ++total;
    if (total == 0) return fail(make_error(ErrorCode::InvalidArgument, variant.name, "This version of the mod has no patch files, so there is nothing to build."));
    for (const DesPatcherTarget& t : variant.targets) {
        if (t.patch_rel.empty()) continue;
        if (ctx.cancelled()) return fail(make_error(ErrorCode::Cancelled, variant.name, "The build was cancelled."));
        ctx.report_step("convert", 0, 100, done, total, t.target_rel);
        auto patch_txt = read_text_file(package_folder / path_from_utf8(t.patch_rel), kMaxPatchBytes);
        if (!patch_txt.ok()) return fail(patch_txt.error());
        auto hunks = parse_dmp_patch(patch_txt.value());
        if (!hunks.ok()) return fail(hunks.error());
        const fs::path src = options.game_usrdir / path_from_utf8(t.target_rel);
        if (!fs::is_regular_file(src, ec))
            return fail(make_error(ErrorCode::GameFilesMissing, t.target_rel, "Your copy of the game does not have the file " + t.target_rel + ", which this mod changes.",
                                   "Check the game folder the manager uses, or that the game was set up completely."));
        auto bytes = read_text_file(src, kMaxTargetBytes);   // binary read; the name is historical
        if (!bytes.ok()) return fail(bytes.error());
        if (!t.source_sha256.empty() && sha256_hex(bytes.value()) != t.source_sha256)
            return fail(make_error(ErrorCode::ConvertMismatch, t.target_rel,
                                   "Your copy of " + t.target_rel + " is not the version this mod was made for (the region or the game update may differ). Your game was not changed.",
                                   "Use the version of the mod made for your copy of the game."));
        auto applied = apply_dmp_strict(hex_encode(bytes.value()), hunks.value());
        if (!applied.ok() && !t.source_sha256.empty())   // the file is the right one, so the patch is not
            return fail(make_error(ErrorCode::ConvertDamaged, t.patch_rel, "A patch file of this mod is damaged. Nothing was installed.", "Download the mod again."));
        if (!applied.ok())
            return fail(make_error(ErrorCode::ConvertMismatch, t.target_rel,
                                   "Your copy of " + t.target_rel + " is not the version this mod was made for (the region or the game update may differ). Your game was not changed.",
                                   "Use the version of the mod made for your copy of the game, or install the mod the way its author describes."));
        auto result = hex_decode(applied.value());
        if (!result.ok()) return fail(make_error(ErrorCode::ConvertMismatch, t.target_rel, "The patched file would not be a whole number of bytes. Your game was not changed."));
        ConvertedFile f;
        f.rel = t.target_rel;
        f.bytes = result->size();
        f.sha256 = sha256_hex(result.value());
        // Some releases list checksums that match none of their files (Better Archstones 0.3) but also ship each result ready
        // made beside the patches. The same bytes as the author's own copy are as good a proof as the checksum.
        bool as_shipped = false;
        if (!t.expected_sha256.empty() && f.sha256 != t.expected_sha256 && t.source_sha256.empty()) {
            const fs::path ready = (package_folder / path_from_utf8(t.patch_rel)).parent_path() / path_from_utf8(t.target_rel);
            if (fs::is_regular_file(ready, ec)) {
                auto copy = read_text_file(ready, kMaxTargetBytes);
                as_shipped = copy.ok() && copy.value() == result.value();
            }
        }
        if (!t.expected_sha256.empty() && !as_shipped) {
            if (f.sha256 != t.expected_sha256)
                return fail(make_error(t.source_sha256.empty() ? ErrorCode::ConvertMismatch : ErrorCode::ConvertDamaged, t.target_rel,
                                       "The file built for " + t.target_rel + " does not match the checksum the mod's author gave. Nothing was installed.",
                                       "Download the mod again; if it keeps happening, tell the author."));
            f.checked_against_author = true;
        }
        f.matches_shipped_copy = as_shipped;
        const fs::path dest = out_folder / path_from_utf8(t.target_rel);
        fs::create_directories(dest.parent_path(), ec);
        if (auto st = write_file_atomic(dest, result.value()); !st.ok()) return fail(st.error());
        out.files.push_back(std::move(f));
        ++done;
    }
    ctx.report_step("convert", 0, 100, total, total, "");

    // the note: a .txt, which the game ignores. First lines are key: value for tools.
    std::string note;
    note += "This mod was built on this PC by the Demon's Souls Mod Manager from the files of a DeSPatcher mod and from your own copy of the game.\n";
    note += "Nothing here was downloaded as game data; do not share this folder (it contains parts of the game).\n\n";
    note += "built_locally: yes\n";
    note += "mod: " + options.mod_title + "\n";
    note += "version_of_mod: " + variant.name + "\n";
    if (!options.source_label.empty()) note += "source: " + options.source_label + "\n";
    if (!options.tool_version.empty()) note += "built_with: " + options.tool_version + "\n";
    if (!variant.description.empty()) {
        std::string d = variant.description;
        std::replace(d.begin(), d.end(), '\n', ' ');
        note += "author_description: " + d + "\n";
    }
    for (const ConvertedFile& f : out.files) note += "file: " + f.rel + " sha256 " + f.sha256 + (f.checked_against_author ? " (matches the author's checksum)" : f.matches_shipped_copy ? " (matches the copy the author ships; the listed checksum is out of date)" : "") + "\n";
    if (auto st = write_file_atomic(out_folder / kBuiltLocallyNote, note); !st.ok()) return fail(st.error());
    return out;
}

}  // namespace desmm
