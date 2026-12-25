// SPDX-License-Identifier: MIT
#include "desmm/convert.hpp"
#include "desmm/adapt.hpp"

#include <algorithm>
#include <cctype>
#include <set>

#include "desmm/delta.hpp"
#include "desmm/despatcher.hpp"
#include "desmm/json.hpp"
#include "desmm/sha256.hpp"
#include "desmm/texmerge.hpp"
#include "desmm/util.hpp"

namespace fs = std::filesystem;

namespace desmm {

namespace {

constexpr uint64_t kMaxCopyFile = 32ull << 20;
constexpr uint64_t kMaxCopyTotal = 512ull << 20;
constexpr uint64_t kMaxPackageFile = 64ull << 20;

bool ends_with_(const std::string& s, const char* e) {
    const std::string t(e);
    return s.size() > t.size() && s.compare(s.size() - t.size(), t.size(), t) == 0;
}

bool plain_name(const std::string& n) {
    if (n.empty() || n.size() > 80 || n.front() == '.' || n.back() == '.') return false;
    return std::all_of(n.begin(), n.end(), [](unsigned char c) { return c < 128 && (std::isalnum(c) || c == '_' || c == '-' || c == '.'); });
}

bool game_archive_name(const std::string& n) {
    const std::string l = ascii_lower(n);
    for (const char* e : {".partsbnd", ".partsbnd.dcx", ".parambnd", ".parambnd.dcx", ".msgbnd", ".msgbnd.dcx"})
        if (ends_with_(l, e)) return true;
    return false;
}

Diagnostic bad_list(size_t line, const std::string& why) {
    return make_error(ErrorCode::ConvertDamaged, "line " + std::to_string(line), "The mod's list of copies cannot be used (" + why + ").", "Nothing was installed.");
}

std::string dir_of(const std::string& p) {
    const size_t s = p.rfind('/');
    return s == std::string::npos ? std::string() : p.substr(0, s);
}
std::string base_name(const std::string& p) {
    const size_t s = p.rfind('/');
    return s == std::string::npos ? p : p.substr(s + 1);
}
std::string joined(const std::string& d, const std::string& n) { return d.empty() ? n : d + "/" + n; }

}  // namespace

Result<std::vector<CopyStep>> parse_copy_list(const std::string& text) {
    if (text.size() > kCopyListMaxBytes) return bad_list(0, "it is too long");
    std::vector<CopyStep> steps;
    std::vector<std::string> cwd;
    std::set<std::string> targets;
    size_t pos = 0, line_no = 0;
    while (pos < text.size()) {
        size_t nl = text.find('\n', pos);
        if (nl == std::string::npos) nl = text.size();
        std::string line = text.substr(pos, nl - pos);
        pos = nl + 1;
        ++line_no;
        while (!line.empty() && std::isspace(static_cast<unsigned char>(line.back()))) line.pop_back();
        while (!line.empty() && std::isspace(static_cast<unsigned char>(line.front()))) line.erase(line.begin());
        if (line.empty()) continue;
        if (line.find('\\') != std::string::npos) {   // a folder change, relative to the folder before
            if (line.front() == '\\' || line.find(':') != std::string::npos || line.find('/') != std::string::npos) return bad_list(line_no, "a folder that is not a relative one");
            size_t a = 0;
            while (a <= line.size()) {
                size_t b = line.find('\\', a);
                if (b == std::string::npos) b = line.size();
                const std::string seg = line.substr(a, b - a);
                a = b + 1;
                if (seg.empty() || seg == ".") continue;
                if (seg == "..") {
                    if (cwd.empty()) return bad_list(line_no, "a folder outside the game's folders");
                    cwd.pop_back();
                    continue;
                }
                if (!plain_name(seg) || cwd.size() >= 4) return bad_list(line_no, "a folder name the game does not use");
                cwd.push_back(ascii_lower(seg));
            }
            continue;
        }
        const size_t sp = line.find_first_of(" \t");
        if (sp == std::string::npos) return bad_list(line_no, "a line that is not two file names");
        const std::string first = line.substr(0, sp);
        std::string second = line.substr(line.find_first_not_of(" \t", sp));
        if (second.find_first_of(" \t") != std::string::npos) return bad_list(line_no, "a line that is not two file names");
        if (cwd.empty() || (cwd[0] != "parts" && cwd[0] != "param" && cwd[0] != "msg")) return bad_list(line_no, "a folder this kind of mod may not write to");
        if (!plain_name(first) || !plain_name(second) || !game_archive_name(second)) return bad_list(line_no, "a file name that is not one of the game's");
        std::string dir;
        for (const std::string& s : cwd) dir = joined(dir, s);
        CopyStep step;
        step.from_package = ascii_lower(first) == ascii_lower(second) + ".mod";
        if (!step.from_package && !game_archive_name(first)) return bad_list(line_no, "a file name that is not one of the game's");
        step.src_rel = joined(dir, first);
        step.dst_rel = joined(dir, second);
        if (!targets.insert(ascii_lower(step.dst_rel)).second) return bad_list(line_no, "the same file written twice");
        if (steps.size() >= kCopyListMaxSteps) return bad_list(line_no, "too many files");
        steps.push_back(std::move(step));
    }
    if (steps.empty()) return bad_list(0, "it names no files");
    return steps;
}

std::string find_copy_list(const std::vector<std::string>& paths, const std::map<std::string, std::string>& probes) {
    std::set<std::string> have;
    for (const std::string& p : paths) have.insert(ascii_lower(p));
    for (const std::string& p : paths) {
        const std::string b = ascii_lower(base_name(p));
        if (b.compare(0, 8, "filelist") != 0 || !ends_with_(b, ".txt") || std::count(p.begin(), p.end(), '/') > 2) continue;
        auto it = probes.find(p);
        if (it == probes.end()) continue;
        auto steps = parse_copy_list(it->second);
        if (!steps.ok()) continue;
        size_t mods = 0, missing = 0;
        for (const CopyStep& s : steps.value())
            if (s.from_package) {
                ++mods;
                if (!have.count(ascii_lower(joined(dir_of(p), s.src_rel)))) ++missing;
            }
        if (mods && !missing) return p;
    }
    return {};
}

std::string find_menu_templates(const std::vector<std::string>& paths) {
    static const std::string kReticle = "program/resources/templates/menu backup/grey fix + reticle/menu-tpf-dcx/menu00.dds";
    bool bat = false;
    std::string base;
    for (const std::string& p : paths) {
        const std::string l = ascii_lower(p);
        bat |= ends_with_(l, ".bat");
        if (l.size() >= kReticle.size() && l.compare(l.size() - kReticle.size(), kReticle.size(), kReticle) == 0 && (l.size() == kReticle.size() || l[l.size() - kReticle.size() - 1] == '/'))
            base = dir_of(dir_of(dir_of(p)));
    }
    if (!bat || base.empty()) return {};
    const std::string grey = ascii_lower(base) + "/grey fix/menu-tpf-dcx/";
    for (const std::string& p : paths)
        if (ascii_lower(p).compare(0, grey.size(), grey) == 0 && ends_with_(ascii_lower(p), ".dds")) return base;
    return {};
}

Conversion find_conversion(const std::vector<std::string>& paths, const std::vector<uint64_t>& sizes, const std::map<std::string, std::string>& probes) {
    Conversion c;
    const std::string list = find_copy_list(paths, probes);
    if (!list.empty()) {
        c.kind = "copy_list";
        c.list_path = list;
        ConversionVariant v;
        v.dir = dir_of(list);
        const auto steps = parse_copy_list(probes.at(list));
        v.files = steps.ok() ? steps->size() : 0;
        c.variants.push_back(std::move(v));
        return c;
    }
    if (auto it = probes.find(kDeltaManifest); it != probes.end()) {   // at the root of the package only
        auto m = parse_delta_manifest(it->second);
        // a package that says it is a difference package and cannot be used is refused by the build step, never installed as plain files
        if (!m.ok() && it->second.find("desmm-difference") != std::string::npos) c.kind = "difference", c.variants.emplace_back();   // one empty choice, so the build runs and says why
        if (m.ok()) {
            c.kind = "difference";
            c.title = m->name;
            ConversionVariant v;
            v.files = m->files.size();
            for (const DeltaFile& f : m->files) {
                v.bytes += f.result_size;
                c.outputs.push_back(f.path);
            }
            c.variants.push_back(std::move(v));
        }
        return c;
    }
    if (const std::string templates = find_menu_templates(paths); !templates.empty()) {
        c.kind = "menu_textures";
        c.outputs = {"menu/menu.tpf.dcx", "menu/menu.tpf"};
        c.list_path = templates;
        for (const char* name : {"reticle", "reticle_greyfix", "greyfix"}) {   // the first is the one selected
            ConversionVariant v;
            v.name = name;
            v.dir = templates;
            v.files = 2;
            c.variants.push_back(std::move(v));
        }
        return c;
    }
    for (const std::string& p : paths) {
        if (ascii_lower(base_name(p)) != "data.json") continue;
        const std::string dir = dir_of(p);
        if (ascii_lower(base_name(dir_of(dir))) != "mods") continue;
        ConversionVariant v;
        v.name = base_name(dir);
        v.dir = dir;
        const std::string pre = dir + "/";
        for (size_t i = 0; i < paths.size(); ++i)
            if (paths[i].compare(0, pre.size(), pre) == 0 && ends_with_(ascii_lower(paths[i]), ".patch")) {
                ++v.files;
                v.bytes += sizes[i] / 2;   // the patches are over hex text
            }
        if (v.files) c.variants.push_back(std::move(v));
    }
    // the first one is what the window has selected: normal progress before unlocks, without the extra move before with it
    auto rank = [](const std::string& n) {
        const std::string l = ascii_lower(n);
        const int extra = l.find('+') != std::string::npos ? 3 : 0;
        if (l.find("nocheat") != std::string::npos) return extra;
        return extra + (l.find("cheat") != std::string::npos ? 2 : 1);
    };
    std::sort(c.variants.begin(), c.variants.end(), [&](const ConversionVariant& a, const ConversionVariant& b) {
        return rank(a.name) != rank(b.name) ? rank(a.name) < rank(b.name) : compare_ci(a.name, b.name) < 0;
    });
    if (!c.variants.empty()) c.kind = "despatcher";
    return c;
}

namespace {

Status build_copy_list(ZipArchive& zip, const Conversion& conv, const fs::path& usr, const fs::path& out, const std::string& title, const OpContext& ctx) {
    auto list = zip.read_files({conv.list_path}, kCopyListMaxBytes);
    if (!list.ok()) return list.error();
    if (!list->count(conv.list_path)) return bad_list(0, "it is missing or too long");
    auto steps = parse_copy_list(list->at(conv.list_path));
    if (!steps.ok()) return steps.error();
    const std::string root = dir_of(conv.list_path);
    std::vector<std::string> wanted;
    for (const CopyStep& s : steps.value())
        if (s.from_package) wanted.push_back(joined(root, s.src_rel));
    auto own = zip.read_files(wanted, kMaxPackageFile);
    if (!own.ok()) return own.error();
    std::error_code ec;
    uint64_t total = 0;
    size_t done = 0;
    std::string made;
    for (const CopyStep& s : steps.value()) {
        if (ctx.cancelled()) return make_error(ErrorCode::Cancelled, title, "The build was cancelled.");
        ctx.report_step("convert", 0, 100, done++, steps->size(), s.dst_rel);
        // what the player must already have: the file to copy, or the file the package's version replaces
        const fs::path disc = usr / path_from_utf8(s.from_package ? s.dst_rel : s.src_rel);
        if (!fs::is_regular_file(disc, ec))
            return make_error(ErrorCode::ConvertMismatch, s.from_package ? s.dst_rel : s.src_rel, "Your copy of the game does not have a file this mod needs (another region or game update).",
                              "Nothing was installed.");
        std::string bytes;
        if (s.from_package) {
            auto it = own->find(joined(root, s.src_rel));
            if (it == own->end() || it->second.empty()) return bad_list(0, "a file of the mod is missing, empty or too big");
            bytes = it->second;
        } else {
            auto b = read_text_file(disc, kMaxCopyFile);
            if (!b.ok()) return b.error();
            bytes = std::move(b.value());
        }
        total += bytes.size();
        if (total > kMaxCopyTotal) return bad_list(0, "it would write far more than a mod of this kind needs");
        const fs::path dest = out / path_from_utf8(s.dst_rel);
        fs::create_directories(dest.parent_path(), ec);
        if (auto st = write_file_atomic(dest, bytes); !st.ok()) return st;
        made += "file: " + s.dst_rel + (s.from_package ? " (from the mod)" : " (a copy of your " + base_name(s.src_rel) + ")") + "\n";
    }
    ctx.report_step("convert", 0, 100, steps->size(), steps->size(), "");
    const std::string note = "This mod was built on this PC by the Demon's Souls Mod Manager from a package's list of copies and from your own copy of the game.\n"
                             "Do not share this folder (it contains parts of the game).\n\nbuilt_locally: yes\nmod: " + title + "\n" + made;
    return write_file_atomic(out / kBuiltLocallyNote, note);
}

// What the .bat copies, laid over the player's own menu pack: the "GREY FIX" textures (black where the game has white or grey
// see-through areas) and, for the reticle, only that corner of Menu00. The rest of the templates' Menu00 is the author's own
// keys, and Menu08 of the reticle set is the keyboard picture: neither is used (Soulbrandt picks icons by the device in use).
Status build_menu_textures(ZipArchive& zip, const Conversion& conv, size_t variant, const fs::path& usr, const fs::path& out, const std::string& title, const OpContext& ctx) {
    const std::string& kind = conv.variants[variant].name;
    const bool grey = kind != "reticle", reticle = kind != "greyfix";
    auto damaged = [&](const char* what) { return make_error(ErrorCode::ConvertDamaged, title, std::string("A texture of this mod ") + what + ".", "Download the mod again."); };
    std::error_code ec;
    std::string made, skipped;
    size_t done = 0;
    for (const bool packed : {true, false}) {
        const std::string rel = packed ? "menu/menu.tpf.dcx" : "menu/menu.tpf";
        const std::string folder = packed ? "menu-tpf-dcx/" : "menu-tpf/";
        if (ctx.cancelled()) return make_error(ErrorCode::Cancelled, title, "The build was cancelled.");
        ctx.report_step("convert", 0, 100, done++, 2, rel);
        const fs::path disc = usr / path_from_utf8(rel);
        if (!fs::is_regular_file(disc, ec)) {
            if (!packed) continue;   // the game reads the packed one
            return make_error(ErrorCode::ConvertMismatch, rel, "Your copy of the game does not have the file " + rel + ", which this mod changes.", "Nothing was installed.");
        }
        auto bytes = read_text_file(disc, kMaxCopyFile);
        if (!bytes.ok()) return bytes.error();
        auto tpf = tpf_read_file(bytes.value());
        if (!tpf.ok())
            return make_error(ErrorCode::ConvertMismatch, rel, "Your copy of " + rel + " could not be read as a texture pack.", "Nothing was installed.");
        const std::string greys = ascii_lower(conv.list_path + "/grey fix/" + folder);
        const std::string ret = ascii_lower(conv.list_path + "/grey fix + reticle/" + folder + "menu00.dds");
        std::vector<std::string> wanted;
        for (const std::string& p : zip.file_paths()) {
            const std::string l = ascii_lower(p);
            if ((grey && l.compare(0, greys.size(), greys) == 0 && l.find('/', greys.size()) == std::string::npos && ends_with_(l, ".dds")) || (reticle && l == ret)) wanted.push_back(p);
        }
        auto own = zip.read_files(wanted, kMaxPackageFile);
        if (!own.ok()) return own.error();
        if (own->size() != wanted.size() || wanted.empty()) return damaged("is missing or far too big");
        size_t changed = 0;
        bool reticle_done = false;
        for (const auto& [path, dds] : own.value()) {
            if (dds.size() <= 128 || dds.compare(0, 4, "DDS ") != 0 || dds.compare(84, 4, "DX10") == 0) return damaged("is damaged");
            std::string data = dds.substr(128);
            const bool is_reticle = ascii_lower(path) == ret;
            const std::string stem = base_name(path).substr(0, base_name(path).size() - 4);
            const std::string name = is_reticle ? "Menu00" : stem;
            auto t = std::find_if(tpf->textures.begin(), tpf->textures.end(), [&](const TpfTexture& x) { return x.name == name; });
            if (is_reticle) {
                if (t == tpf->textures.end() || !copy_reticle(t->data, data))
                    return make_error(ErrorCode::ConvertMismatch, rel, "The reticle picture of your game is not the one this mod was made for. Your game was not changed.", "Nothing was installed.");
                reticle_done = true;
                ++changed;
                continue;
            }
            // a texture the player's pack does not have, or one in another size or format, keeps the game's own
            if (t == tpf->textures.end() || t->data.size() != data.size()) {
                if (packed) skipped += "kept_from_the_game: " + name + "\n";
                continue;
            }
            if (t->data != data) {
                t->data = std::move(data);
                ++changed;
            }
        }
        if (reticle && !reticle_done) return damaged("is missing");
        if (!changed) return make_error(ErrorCode::ConvertMismatch, rel, "This mod would change nothing in your copy of the game.", "Nothing was installed.");
        const std::string plain = tpf_write(tpf.value());
        const std::string result = packed ? dcx_encode_edge(plain) : plain;
        const fs::path dest = out / path_from_utf8(rel);
        fs::create_directories(dest.parent_path(), ec);
        if (auto st = write_file_atomic(dest, result); !st.ok()) return st;
        made += "file: " + rel + " (" + std::to_string(changed) + " textures changed)\n";
    }
    ctx.report_step("convert", 0, 100, 2, 2, "");
    const std::string note = "This mod was built on this PC by the Demon's Souls Mod Manager from a mod's texture templates and from your own copy of the game.\n"
                             "The mod's script was not run, and its keyboard key icons are not included: Soulbrandt shows the icons of the device in use.\n"
                             "Do not share this folder (it contains parts of the game).\n\nbuilt_locally: yes\nmod: " +
                             title + "\nversion_of_mod: " + kind + "\n" + made + skipped;
    return write_file_atomic(out / kBuiltLocallyNote, note);
}

// A difference package: every file is made from the player's own, which must be the very file the author had.
Status build_difference(ZipArchive& zip, const fs::path& usr, const fs::path& out, const std::string& title, const OpContext& ctx) {
    auto text = zip.read_files({kDeltaManifest}, 4u << 20);
    if (!text.ok()) return text.error();
    if (!text->count(kDeltaManifest)) return make_error(ErrorCode::ConvertDamaged, title, "The package's description is missing or too big.", "Download it again.");
    auto m = parse_delta_manifest(text->at(kDeltaManifest));
    if (!m.ok()) return m.error();
    std::error_code ec;
    std::string made;
    size_t done = 0;
    for (const DeltaFile& f : m->files) {
        if (ctx.cancelled()) return make_error(ErrorCode::Cancelled, title, "The build was cancelled.");
        ctx.report_step("convert", 0, 100, done++, m->files.size(), f.path);
        const fs::path disc = delta_source_path(usr, f.path);
        Diagnostic other = make_error(ErrorCode::ConvertMismatch, f.path,
                                      "Your copy of " + f.path + " is not the one this package was made from (another region, another game update or a changed file). Your game was not changed.",
                                      "Look for a version of the mod made for your copy of the game.");
        if (!fs::is_regular_file(disc, ec)) return other;
        auto bytes = read_text_file(disc, kDeltaMaxFile);
        if (!bytes.ok()) return bytes.error();
        if (sha256_hex(bytes.value()) != f.source_sha256) return other;
        auto plain = dcx_decode(bytes.value());
        if (!plain.ok()) return other;
        auto ops = zip.read_files({f.patch}, f.result_size + (64u << 20));
        if (!ops.ok()) return ops.error();
        if (!ops->count(f.patch)) return make_error(ErrorCode::ConvertDamaged, f.patch, "A part of this package is missing or too big.", "Download it again.");
        auto result = apply_delta(plain.value(), ops->at(f.patch), f.result_size);
        if (!result.ok()) return result.error();
        if (sha256_hex(result.value()) != f.result_sha256)
            return make_error(ErrorCode::ConvertDamaged, f.path, "The file built for " + f.path + " does not match the package's checksum. Nothing was installed.", "Download it again.");
        const fs::path dest = out / path_from_utf8(f.path);
        fs::create_directories(dest.parent_path(), ec);
        if (auto st = write_file_atomic(dest, f.dcx ? dcx_encode_edge(result.value()) : result.value()); !st.ok()) return st;
        made += "file: " + f.path + "\n";
    }
    ctx.report_step("convert", 0, 100, m->files.size(), m->files.size(), "");
    const std::string note = "This mod was built on this PC by the Demon's Souls Mod Manager from a difference package and from your own copy of the game.\n"
                             "Do not share this folder (it contains parts of the game).\n\nbuilt_locally: yes\nmod: " +
                             m->name + "\nauthor: " + m->author + "\nversion: " + m->version + "\nlink: " + m->link + "\ncredit: " + m->credit + "\n" + made;
    return write_file_atomic(out / kBuiltLocallyNote, note);
}

Status build_despatcher(ZipArchive& zip, const Conversion& conv, size_t variant, const fs::path& usr, const fs::path& out, const fs::path& scratch, const std::string& title,
                        const OpContext& ctx) {
    const ConversionVariant& cv = conv.variants[variant];
    const std::string pre = cv.dir + "/";
    std::vector<std::string> wanted;
    for (const std::string& p : zip.file_paths())
        if (p.compare(0, pre.size(), pre) == 0) {
            const std::string rest = ascii_lower(p.substr(pre.size()));
            const bool own = rest.find('/') == std::string::npos && (rest == "data.json" || ends_with_(rest, ".patch"));
            // the author's ready made copies, only to compare the results with (despatcher.cpp)
            const bool ready = rest.compare(0, 7, "script/") == 0 && rest.find('/', 7) == std::string::npos && ends_with_(rest, ".luabnd.dcx.sdat") && plain_name(base_name(p));
            if (own || ready) wanted.push_back(p);
        }
    auto files = zip.read_files(wanted, kMaxPackageFile);
    if (!files.ok()) return files.error();
    if (files->size() != wanted.size()) return make_error(ErrorCode::ConvertDamaged, title, "A patch file of this mod is far too big to be one.", "Download the mod again.");
    // only the data files are written, under mods/<variant>: the package's program never reaches the disk
    const fs::path vdir = scratch / "mods" / path_from_utf8(cv.name);
    std::error_code ec;
    fs::create_directories(vdir, ec);
    for (const auto& [path, bytes] : files.value()) {
        const bool ready = ascii_lower(path.substr(pre.size())).compare(0, 7, "script/") == 0;
        if (ready) fs::create_directories(vdir / "script", ec);
        if (auto st = write_file_atomic(ready ? vdir / "script" / path_from_utf8(ascii_lower(base_name(path))) : vdir / path_from_utf8(base_name(path)), bytes); !st.ok()) return st;
    }
    auto pkg = read_despatcher_package(scratch);
    if (!pkg.ok() || pkg->variants.size() != 1)
        return make_error(ErrorCode::ConvertDamaged, title, "The mod's data.json could not be read.", "Download the mod again.");
    const DesPatcherVariant& v = pkg->variants.front();
    ConvertOptions co;
    co.game_usrdir = usr;
    co.mod_title = title;
    co.tool_version = "desmm";
    auto r = convert_despatcher_variant(scratch, pkg.value(), v, out, co, ctx);
    if (!r.ok()) {
        Diagnostic d = r.error();
        if (d.code == ErrorCode::InvalidArgument) d.code = ErrorCode::ConvertDamaged;
        if (d.code == ErrorCode::GameFilesMissing) d.code = ErrorCode::ConvertMismatch;   // the game folder is known: this file is not in it
        return d;
    }
    return ok_status();
}

}  // namespace

Status build_conversion(ZipArchive& zip, const Conversion& conv, size_t variant, const fs::path& usr, const fs::path& out, const fs::path& scratch, const std::string& title,
                        const OpContext& ctx) {
    std::error_code ec;
    if (usr.empty() || !fs::is_directory(usr, ec))
        return make_error(ErrorCode::GameFilesMissing, title, "This mod is built from your own copy of the game, and the manager does not know where it is yet.",
                          "Open Soulbrandt once and finish its setup (it asks for the game folder), then try again.");
    if (variant >= conv.variants.size()) return make_error(ErrorCode::VariantInvalid, title, "That version is not one of the mod's choices.", "");
    remove_all_quiet(scratch);
    remove_all_quiet(out);
    fs::create_directories(out, ec);
    Status st = conv.kind == "data_patch"      ? build_data_patch(zip, conv, variant, usr, out, title, ctx)
                : conv.kind == "locked_files"  ? build_without_locked(zip, conv, usr, out, title, ctx)
                : conv.kind == "copy_list"     ? build_copy_list(zip, conv, usr, out, title, ctx)
                : conv.kind == "difference"    ? build_difference(zip, usr, out, title, ctx)
                : conv.kind == "menu_textures" ? build_menu_textures(zip, conv, variant, usr, out, title, ctx)
                                               : build_despatcher(zip, conv, variant, usr, out, scratch, title, ctx);
    remove_all_quiet(scratch);
    if (!st.ok()) remove_all_quiet(out);
    return st;
}

}  // namespace desmm
