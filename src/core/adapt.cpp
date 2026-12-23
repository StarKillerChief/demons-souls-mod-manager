// SPDX-License-Identifier: MIT
#include "desmm/adapt.hpp"

#include <algorithm>
#include <set>

#include "desmm/despatcher.hpp"
#include "desmm/roots.hpp"
#include "desmm/sha256.hpp"
#include "desmm/texmerge.hpp"
#include "desmm/util.hpp"
#include "desmm/vcdiff.hpp"

namespace fs = std::filesystem;

namespace desmm {
namespace {

constexpr uint64_t kMaxPatch = 64ull << 20, kMaxTarget = 256ull << 20, kMaxLocked = 16ull << 20;
constexpr size_t kMaxPatches = 24, kMaxLockedFiles = 64, kMaxCandidates = 64;

bool ends(const std::string& s, const char* e) {
    const std::string t(e);
    return s.size() >= t.size() && s.compare(s.size() - t.size(), t.size(), t) == 0;
}
std::string base(const std::string& p) {
    const size_t s = p.rfind('/');
    return s == std::string::npos ? p : p.substr(s + 1);
}
std::string dir(const std::string& p) {
    const size_t s = p.rfind('/');
    return s == std::string::npos ? std::string() : p.substr(0, s);
}
std::string stem(const std::string& p) {
    const std::string b = base(p);
    const size_t d = b.rfind('.');
    return d == std::string::npos || d == 0 ? b : b.substr(0, d);
}

// The game's program: patches of it are Soulbrandt's to read (docs/143 4g).
bool program_name(const std::string& low) {
    return low.rfind("eboot", 0) == 0 || ends(low, ".elf") || ends(low, ".self") || ends(low, ".sprx") || ends(low, ".prx");
}

std::vector<std::string> game_files(const fs::path& usr) {
    std::vector<std::string> out;
    std::error_code ec;
    const auto opts = fs::directory_options::skip_permission_denied | fs::directory_options::follow_directory_symlink;
    for (fs::recursive_directory_iterator it(usr, opts, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (it->is_regular_file(e2)) out.push_back(generic_relative(it->path(), usr));
    }
    std::sort(out.begin(), out.end());
    return out;
}

// The one content root of the package, when it has exactly one ("" = the top); false when it has none or several.
bool single_root(const std::vector<std::string>& paths, std::string& root) {
    const RootSearch rs = find_content_roots(subdirs_from_paths(paths));
    if (rs.loose || rs.candidates.size() != 1) return false;
    root = rs.candidates.front();
    return true;
}

bool under(const std::string& path, const std::string& root) { return root.empty() || (path.size() > root.size() + 1 && path.compare(0, root.size(), root) == 0 && path[root.size()] == '/'); }
std::string below(const std::string& path, const std::string& root) { return root.empty() ? path : path.substr(root.size() + 1); }

// ----------------------------------------------------------------------------------------------------------- data patches

struct Made {
    std::string patch, target, sha;
};

void find_patches(ZipArchive& zip, const std::vector<std::string>& paths, const fs::path& usr, GameAdaptation& out) {
    std::vector<std::string> patches;
    for (const std::string& p : paths)
        if (is_vcdiff_name(p) && patches.size() < kMaxPatches) patches.push_back(p);
    if (patches.empty()) return;
    auto bytes = zip.read_files(patches, kMaxPatch);
    if (!bytes.ok()) return;
    std::vector<std::string> files;
    bool listed = false;
    std::vector<Made> made;
    for (const std::string& p : patches) {
        const auto it = bytes->find(p);
        if (it == bytes->end()) continue;
        auto info = vcdiff_inspect(it->second);
        if (!info.ok() || !info->uses_source) continue;
        const std::string source = ascii_lower(info->source_name);
        if (program_name(source) || (source.empty() && ascii_lower(base(p)).find("eboot") != std::string::npos)) continue;
        if (!listed) {
            files = game_files(usr);
            listed = true;
        }
        // the file the patch names; without a name, the parameter archives (what such patches change in practice)
        std::vector<std::string> candidates;
        for (const std::string& f : files) {
            const std::string low = ascii_lower(f);
            if (!source.empty() ? base(low) == source : (low.rfind("param/gameparam/", 0) == 0 && ends(low, ".parambnd.dcx")))
                if (candidates.size() < kMaxCandidates) candidates.push_back(f);
        }
        // the US program loads gameparamna: try it first
        std::stable_sort(candidates.begin(), candidates.end(), [](const std::string& a, const std::string& b) {
            return (ascii_lower(a).find("paramna.") != std::string::npos) > (ascii_lower(b).find("paramna.") != std::string::npos);
        });
        bool applied = false;
        for (const std::string& c : candidates) {
            std::error_code ec;
            const uint64_t size = fs::file_size(usr / path_from_utf8(c), ec);
            if (ec || size < info->source_needed || size > kMaxTarget) continue;
            auto game = read_text_file(usr / path_from_utf8(c), kMaxTarget);
            if (!game.ok()) continue;
            auto result = vcdiff_apply(game.value(), it->second, kMaxTarget);
            if (!result.ok()) continue;
            made.push_back({p, c, sha256_hex(result.value())});
            applied = true;
            break;
        }
        if (!applied) out.unresolved.push_back(p);
    }
    if (made.empty()) return;
    // one result for every file: one mod. Two different results for the same file: the patches are versions.
    std::map<std::string, std::map<std::string, std::string>> results;   // target -> result -> patch
    for (const Made& m : made) results[m.target].emplace(m.sha, m.patch);
    const bool versions = std::any_of(results.begin(), results.end(), [](const auto& r) { return r.second.size() > 1; });
    Conversion& c = out.conversion;
    c.kind = "data_patch";
    if (!versions) {
        ConversionVariant v;
        for (const auto& [target, by] : results) v.deltas.push_back({by.begin()->second, target});
        v.files = v.deltas.size();
        v.dir = dir(v.deltas.front().first);
        c.variants.push_back(std::move(v));
    } else {
        for (const Made& m : made) {
            ConversionVariant v;
            v.name = stem(m.patch);
            v.dir = dir(m.patch);
            v.deltas.push_back({m.patch, m.target});
            v.files = 1;
            c.variants.push_back(std::move(v));
        }
    }
    for (const std::string& p : out.unresolved) c.notes.push_back("not_applied: " + p + " (made for a file your game does not have in that form)");
    c.has_root = single_root(paths, c.root);
}

// ----------------------------------------------------------------------------------------------------------- locked files

// Releases whose locked file is known: what it is, and what has to be taken back so the game does not ask for it.
struct KnownLocked {
    const char* rel;            // below the content root, lower case
    const char* sha256;         // of the locked file in the package
    const char* script;         // the file to edit
    const char* script_sha256;  // of that file in the package
    const char* lost;
};
// Demon's Souls Rusted Embers 0.6.8: the character script of world 7 (the Northern Limit). The mod's own Nexus script opens
// the sixth archstone, which is the only way there; it is closed again, as on the disc.
constexpr KnownLocked kKnown[] = {
    {"chr/m07.chresdbnd.dcx.sdat", "efb19f6bfef6e85f8f5f605687bfab2b19945001ec7950aa5dda8adf566b9bbe", "script/m01.luabnd.dcx.sdat",
     "4b9d83c45faba7a26833077585f8d7cf06873d9e59e104c57744e03efdb77eeb",
     "the new area behind the sixth archstone (the Northern Realm): its archstone stays closed, as on the disc"},
};

void find_locked(ZipArchive& zip, const std::vector<std::string>& paths, const fs::path& usr, GameAdaptation& out) {
    std::string root;
    if (!single_root(paths, root)) return;
    std::vector<std::string> protectedf;
    for (const std::string& p : paths) {
        const std::string low = ascii_lower(p);
        if (under(p, root) && (ends(low, ".sdat") || ends(low, ".edat"))) protectedf.push_back(p);
    }
    if (protectedf.empty() || protectedf.size() > kMaxLockedFiles) return;
    auto bytes = zip.read_files(protectedf, kMaxLocked);
    if (!bytes.ok() || bytes->size() != protectedf.size()) return;
    std::map<std::string, std::string> low_to_path;
    for (const std::string& p : paths)
        if (under(p, root)) low_to_path.emplace(ascii_lower(below(p, root)), p);
    Conversion c;
    c.kind = "locked_files";
    c.root = root;
    c.has_root = true;
    size_t locked = 0, copies = 0;
    for (const std::string& p : protectedf) {
        const std::string& data = bytes->at(p);
        if (data.compare(0, 4, std::string("NPD\0", 4)) != 0) continue;   // not locked: a plain file under that name is read
        ++locked;
        const std::string rel = below(p, root), low = ascii_lower(rel);
        const fs::path disc = usr / path_from_utf8(rel);
        std::error_code ec;
        if (fs::is_regular_file(disc, ec) && fs::file_size(disc, ec) == data.size()) {
            auto own = read_text_file(disc, kMaxLocked);
            if (own.ok() && own.value() == data) {
                c.drop.push_back(rel);
                c.notes.push_back("left_out: " + rel + " (the same as your game's own file: nothing is lost)");
                ++copies;
                continue;
            }
        }
        const std::string sha = sha256_hex(data);
        bool known = false;
        for (const KnownLocked& k : kKnown) {
            if (low != k.rel || sha != k.sha256) continue;
            const auto script = low_to_path.find(k.script);
            if (script == low_to_path.end()) return;
            auto s = zip.read_files({script->second}, kMaxLocked);
            if (!s.ok() || !s->count(script->second) || sha256_hex(s->at(script->second)) != k.script_sha256) return;
            c.drop.push_back(rel);
            c.notes.push_back("left_out: " + rel + " (locked for the PS3)");
            c.notes.push_back(std::string("changed: ") + k.script);
            c.notes.push_back(std::string("lost: ") + k.lost);
            known = true;
        }
        if (!known) return;   // a locked file of no known release: nothing is guessed, the mod stays as it is
    }
    if (!locked) return;
    ConversionVariant v;
    v.dir = root;
    v.files = 0;
    for (const auto& [low, p] : low_to_path) v.files += 1;
    v.files -= std::min(v.files, c.drop.size());
    c.variants.push_back(std::move(v));
    out.conversion = std::move(c);
}

// Extracts the package's own game files, when it has some beside what is built.
Status extract_root(ZipArchive& zip, const Conversion& conv, const fs::path& out, const OpContext& ctx) {
    auto st = zip.extract(out, conv.root, ctx, 0, 80);
    if (!st.ok()) return st.error();
    return ok_status();
}

}  // namespace

Result<GameAdaptation> find_game_adaptation(ZipArchive& zip, const std::vector<std::string>& paths, const fs::path& usr) {
    GameAdaptation out;
    std::error_code ec;
    if (usr.empty() || !fs::is_directory(usr, ec)) return out;
    find_patches(zip, paths, usr, out);
    if (out.conversion.kind.empty()) find_locked(zip, paths, usr, out);
    return out;
}

bool close_sixth_archstone(std::string& plain) {
    const std::string open = "proxy:OnDistanceAction(    5, 10000, 1005,";
    size_t found = std::string::npos, count = 0;
    for (size_t at = plain.find(open); at != std::string::npos; at = plain.find(open, at + 1)) {
        if (at >= 2 && plain.compare(at - 2, 2, "--") == 0) continue;
        found = at;
        ++count;
    }
    if (count != 1) return false;
    plain[found] = '-';
    plain[found + 1] = '-';   // "pr" -> "--": the rest of the line is now a Lua comment; nothing moves
    return true;
}

Status build_without_locked(ZipArchive& zip, const Conversion& conv, const fs::path& usr, const fs::path& out, const std::string& title, const OpContext& ctx) {
    (void)usr;
    if (auto st = extract_root(zip, conv, out, ctx); !st.ok()) return st;
    std::error_code ec;
    for (const std::string& rel : conv.drop) fs::remove(out / path_from_utf8(rel), ec);
    for (const std::string& n : conv.notes) {
        if (n.rfind("changed: ", 0) != 0) continue;
        const fs::path script = out / path_from_utf8(n.substr(9));
        auto file = read_text_file(script, kMaxLocked);
        if (!file.ok()) return file.error();
        auto plain = dcx_decode(file.value());
        if (!plain.ok() || !close_sixth_archstone(plain.value()))
            return make_error(ErrorCode::ConvertDamaged, title, "A script of this mod is not the one the manager knows.", "Nothing was installed.");
        if (auto st = write_file_atomic(script, dcx_encode_edge(plain.value())); !st.ok()) return st;
    }
    std::string lines;
    for (const std::string& n : conv.notes) lines += n + "\n";
    return write_file_atomic(out / kBuiltLocallyNote,
                             "This mod was adapted on this PC by the Demon's Souls Mod Manager: files locked for the PS3, which Soulbrandt does not read,\n"
                             "are left out. Nothing was unlocked.\n\nbuilt_locally: yes\nmod: " +
                                 title + "\n" + lines);
}

Status build_data_patch(ZipArchive& zip, const Conversion& conv, size_t variant, const fs::path& usr, const fs::path& out, const std::string& title, const OpContext& ctx) {
    const ConversionVariant& v = conv.variants[variant];
    if (conv.has_root) {
        if (auto st = extract_root(zip, conv, out, ctx); !st.ok()) return st;
        std::error_code ec;
        for (const auto& [patch, target] : v.deltas)
            if (under(patch, conv.root)) fs::remove(out / path_from_utf8(below(patch, conv.root)), ec);
    }
    std::vector<std::string> wanted;
    for (const auto& [patch, target] : v.deltas) wanted.push_back(patch);
    auto bytes = zip.read_files(wanted, kMaxPatch);
    if (!bytes.ok()) return bytes.error();
    std::string lines;
    size_t done = 0;
    for (const auto& [patch, target] : v.deltas) {
        if (ctx.cancelled()) return make_error(ErrorCode::Cancelled, title, "The build was cancelled.");
        ctx.report_step("convert", 80, 100, done++, v.deltas.size(), target);
        if (!bytes->count(patch)) return make_error(ErrorCode::ConvertDamaged, title, "A patch file of this mod is missing or far too big.", "Download the mod again.");
        auto game = read_text_file(usr / path_from_utf8(target), kMaxTarget);
        if (!game.ok()) return game.error();
        auto result = vcdiff_apply(game.value(), bytes->at(patch), kMaxTarget);
        if (!result.ok()) return result.error();
        const fs::path dest = out / path_from_utf8(target);
        std::error_code ec;
        fs::create_directories(dest.parent_path(), ec);
        if (auto st = write_file_atomic(dest, result.value()); !st.ok()) return st;
        lines += "file: " + target + " (sha256 " + sha256_hex(result.value()) + ", from " + base(patch) + ")\n";
    }
    for (const std::string& n : conv.notes) lines += n + "\n";
    return write_file_atomic(out / kBuiltLocallyNote,
                             "This mod was built on this PC by the Demon's Souls Mod Manager from a mod's patch and your own copy of the game.\n"
                             "Do not share this folder (it contains parts of the game).\n\nbuilt_locally: yes\nmod: " +
                                 title + "\n" + lines);
}

}  // namespace desmm
