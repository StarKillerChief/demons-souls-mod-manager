// SPDX-License-Identifier: MIT
// Install, update, variants, uninstall and "Fix it": every change to a mod folder goes through here, each with a
// restore point first, extraction into a staging folder on the same volume, and a swap that leaves any older copy
// untouched when something fails.
#include <atomic>
#include <algorithm>
#include <map>
#include <set>

#include "desmm/adapt.hpp"
#include "desmm/recipes.hpp"
#include "desmm/manager.hpp"
#include "desmm/roots.hpp"
#include "desmm/util.hpp"
#include "desmm/write_plan.hpp"

namespace fs = std::filesystem;

namespace desmm {
namespace {

/// A name for a working folder that no other job has, also when two mods are installed within the same second.
std::string work_tag(int64_t now) {
    static std::atomic<unsigned> n{0};
    return std::to_string(now) + "-" + std::to_string(++n);
}

bool counted_rel(const std::string& rel) {
    const std::string low = ascii_lower(rel);
    const size_t slash = low.rfind('/');
    const std::string name = slash == std::string::npos ? low : low.substr(slash + 1);
    return !is_note_file(low) && !is_junk_file(low, name);
}

std::string stem_of(const fs::path& p) { return path_to_utf8(p.stem()); }

// The wrapper folders of a loose archive: while a folder holds exactly one folder and no file of the mod's, go in.
std::string strip_wrappers(const std::vector<std::string>& paths) {
    const SubdirsFn subdirs = subdirs_from_paths(paths);
    std::string prefix;
    for (int guard = 0; guard < 16; ++guard) {
        const std::string want = prefix.empty() ? std::string() : prefix + "/";
        bool has_file = false;
        for (const std::string& p : paths) {
            if (p.compare(0, want.size(), want) != 0) continue;
            const std::string rest = p.substr(want.size());
            if (!rest.empty() && rest.find('/') == std::string::npos && counted_rel(rest)) has_file = true;
        }
        std::vector<std::string> dirs;
        for (const std::string& d : subdirs(prefix))
            if (ascii_lower(d) != "__macosx") dirs.push_back(d);
        if (has_file || dirs.size() != 1) break;
        prefix = prefix.empty() ? dirs[0] : prefix + "/" + dirs[0];
    }
    return prefix;
}

// A program, patch or plugin file of Soulbrandt 0.2.2 (docs/143 4c, 4g, 8): not one of the game's files, but it makes the mod gameplay.
bool is_extra_rel(const std::string& rel) {
    const std::string low = ascii_lower(rel);
    const size_t last = low.rfind('/');
    const std::string name = last == std::string::npos ? low : low.substr(last + 1);
    const size_t depth = size_t(std::count(low.begin(), low.end(), '/'));
    if (depth <= 1 && is_program_file_name(name) && (depth == 0 || !is_game_folder(low.substr(0, low.find('/'))))) return true;
    if (depth == 0 && (is_patch_file_name(name) || name == kProgramProblemFile)) return true;
    const bool plugin = name.size() > 4 && (name.compare(name.size() - 4, 4, ".dll") == 0 || name.compare(name.size() - 3, 3, ".so") == 0);
    return plugin && (depth == 0 || !is_game_folder(low.substr(0, low.find('/'))));
}

ArchiveVariant describe(const std::vector<std::string>& paths, const std::vector<uint64_t>& sizes, const std::string& root, int index, const std::string& fallback) {
    ArchiveVariant v;
    v.index = index;
    v.path = root;
    v.label = root_label(root, fallback);
    const std::string want = root.empty() ? std::string() : root + "/";
    for (size_t i = 0; i < paths.size(); ++i) {
        if (paths[i].compare(0, want.size(), want) != 0 || paths[i].size() <= want.size()) continue;
        const std::string rel = paths[i].substr(want.size());
        if (!counted_rel(rel)) continue;
        v.bytes += sizes[i];
        if (is_extra_rel(rel)) {
            v.kind = Kind::Gameplay;
            ++v.extras;
            continue;
        }
        ++v.files;
        if (is_gameplay_file(rel)) v.kind = Kind::Gameplay;
    }
    return v;
}

// Folders with game files that no version on offer installs: backups of the game's files, and anything beside the versions.
std::vector<LeftOut> find_left_out(const std::vector<std::string>& paths, const std::vector<std::string>& roots) {
    std::map<std::string, LeftOut> found;
    for (const std::string& path : paths) {
        if (!counted_rel(path)) continue;
        std::vector<std::string> parts;
        for (size_t pos = 0;;) {
            const size_t slash = path.find('/', pos);
            parts.push_back(path.substr(pos, slash == std::string::npos ? std::string::npos : slash - pos));
            if (slash == std::string::npos) break;
            pos = slash + 1;
        }
        std::string folder, reason, prefix;
        bool game_shaped = false, marked = false;
        for (size_t i = 0; i + 1 < parts.size(); ++i) {
            const std::string low = ascii_lower(parts[i]);
            const bool game = is_game_folder(low) || low == "usrdir";   // the disc's own PARAM.SFO and pictures are not a folder left out
            if ((game || low == "ps3_game") && !marked) folder = prefix, marked = true;
            game_shaped = game_shaped || game;
            prefix += (i ? "/" : "") + parts[i];
            if (is_backup_folder_name(parts[i])) {
                folder = prefix;
                reason = "backup";
                break;
            }
        }
        if (reason.empty()) {
            if (!game_shaped) continue;
            bool inside = false;
            for (const std::string& r : roots)
                inside = inside || r.empty() || (path.size() > r.size() && path.compare(0, r.size(), r) == 0 && path[r.size()] == '/');
            if (inside) continue;
            reason = "not_in_version";
            if (folder.empty()) folder = parts.front();   // the game folder itself sits beside the versions
        }
        LeftOut& l = found[folder];
        l.folder = folder;
        l.reason = reason;
        ++l.files;
    }
    std::vector<LeftOut> out;
    for (auto& [name, l] : found) out.push_back(std::move(l));
    return out;
}

// What is told about an adaptation that needed the player's game to be recognised (adapt.hpp).
CompatFinding adaptation_finding(const Conversion& c, const std::vector<std::string>& unresolved) {
    CompatFinding f;
    const bool locked = c.kind == "locked_files";
    f.kind = locked ? CompatKind::LockedFiles : CompatKind::DataPatch;
    f.code = compat_kind_code(f.kind);
    f.confidence = Confidence::High;
    f.action = c.kind.empty() ? CompatAction::Warn : CompatAction::Convert;
    if (locked) {
        f.reason = "Files locked for the PS3 (NPD), which Soulbrandt does not read. The manager installs the mod without them (docs/compatibility.md section 14).";
        f.message_pt = "Este mod traz arquivos travados para PS3, que o Soulbrandt n\xC3\xA3o l\xC3\xAA. O Mod Manager instala sem eles.";
        for (const std::string& n : c.notes)
            if (n.rfind("lost: ", 0) == 0) f.message_pt += " Fica de fora a \xC3\xA1rea nova atr\xC3\xA1s da sexta Archstone, que continua fechada como no jogo original.";
        f.evidence.assign(c.drop.begin(), c.drop.begin() + std::min<size_t>(c.drop.size(), 6));
    } else if (!c.kind.empty()) {
        f.reason = "xdelta patches of game files. The manager applies them to your own copy, checked by the patch's own checksums (docs/compatibility.md section 13).";
        f.message_pt = "Este mod traz um patch (xdelta) para um arquivo do jogo. O Mod Manager aplica na sua c\xC3\xB3pia e instala o resultado.";
        if (!unresolved.empty()) f.message_pt += " S\xC3\xB3 parte se aplica: h\xC3\xA1 patches feitos para arquivos diferentes dos seus.";
        for (const ConversionVariant& v : c.variants)
            for (const auto& [patch, target] : v.deltas)
                if (f.evidence.size() < 6) f.evidence.push_back(patch + " -> " + target);
    } else {
        f.reason = "xdelta patches that do not fit your copy of the game (made for another version or another file).";
        f.message_pt = "O patch deste mod foi feito para um arquivo diferente do seu (outra vers\xC3\xA3o do jogo). Ele n\xC3\xA3o ser\xC3\xA1 aplicado.";
        f.evidence.assign(unresolved.begin(), unresolved.begin() + std::min<size_t>(unresolved.size(), 6));
    }
    return f;
}

std::string joined(const std::vector<std::string>& v) {
    std::string s;
    for (size_t i = 0; i < v.size() && i < 4; ++i) s += (i ? ", " : "") + v[i];
    if (v.size() > 4) s += ", ... (" + std::to_string(v.size()) + ")";
    return s;
}

std::vector<InstallNote> install_notes(const ArchiveAnalysis& a, const ModInfo& info, const ModMeta& meta) {
    std::vector<InstallNote> out;
    auto add = [&](const char* code, const std::vector<std::string>& names, const std::string& en, const std::string& pt) {
        const std::string list = joined(names);
        out.push_back({code, list, en + (list.empty() ? "" : ": " + list + "."), pt + (list.empty() ? "" : ": " + list + ".")});
    };
    std::vector<std::string> backups, others;
    for (const LeftOut& l : a.left_out) (l.reason == "backup" ? backups : others).push_back(l.folder);
    if (!backups.empty()) add("left_out_backup", backups, "Not installed, a backup of the game's own files", "N\xC3\xA3o instalado, c\xC3\xB3pia de seguran\xC3\xA7" "a dos arquivos do jogo");
    if (!others.empty()) add("left_out_other", others, "Not installed, not part of the version chosen", "N\xC3\xA3o instalado, n\xC3\xA3o faz parte da vers\xC3\xA3o escolhida");
    if (a.conversion.kind == "locked_files") {
        std::vector<std::string> same, locked;
        bool lost_area = false;
        for (const std::string& n : a.conversion.notes) {
            if (n.rfind("left_out: ", 0) == 0) {
                const std::string rel = n.substr(10, n.find(" (") == std::string::npos ? std::string::npos : n.find(" (") - 10);
                (n.find("nothing is lost") != std::string::npos ? same : locked).push_back(rel);
            }
            lost_area = lost_area || n.rfind("lost: ", 0) == 0;
        }
        std::vector<std::string> all = locked;
        all.insert(all.end(), same.begin(), same.end());
        if (!all.empty()) add("locked_left_out", all, "Left out, locked for the PS3 (the manager never unlocks files)", "Ficaram de fora, travados para PS3 (o Mod Manager n\xC3\xA3o destrava arquivos)");
        if (!same.empty()) add("locked_same", same, "The same as your game's own file, so nothing is lost with it", "Igual ao arquivo do seu jogo, ent\xC3\xA3o nada se perde com ele");
        if (lost_area)
            add("locked_lost_area", {}, "Lost: the new area behind the sixth Archstone. The Archstone stays closed, as in the original game.",
                "Perde-se a \xC3\xA1rea nova atr\xC3\xA1s da sexta Archstone, que continua fechada como no jogo original.");
    }
    if (!info.needs_compressed.empty())
        add("uncompressed_only", info.needs_compressed,
            info.problem == Problem::FixIt ? "Nothing of this mod shows yet: the game opens only the compressed .dcx form of these files (\"Fix it\" makes it)"
                                           : "These files change nothing: the game opens only their compressed .dcx form (\"Fix it\" makes it)",
            info.problem == Problem::FixIt ? "Nada deste mod aparece ainda: o jogo abre s\xC3\xB3 a vers\xC3\xA3o compactada (.dcx) destes arquivos (\"Corrigir\" cria essa vers\xC3\xA3o)"
                                           : "Estes arquivos n\xC3\xA3o mudam nada: o jogo abre s\xC3\xB3 a vers\xC3\xA3o compactada (.dcx) deles (\"Corrigir\" cria essa vers\xC3\xA3o)");
    if (no_visible_difference(meta)) add("no_visible_difference", {}, kNoDifferenceEn, kNoDifferencePt);
    return out;
}

}  // namespace

// ------------------------------------------------------------------------------------------------------ analyzing

VirusScan Manager::virus_scan() const { return opt_.virus_scan ? opt_.virus_scan : opt_.ask_antivirus ? system_virus_scan() : VirusScan(); }

WriteScope Manager::write_scope() const {
    WriteScope s;
    s.mods_dir = loc_.mods_dir;
    s.off_limits = {loc_.manager_dir, loc_.program_dir, loc_.game_usrdir};
    if (!loc_.program_dir.empty()) s.off_limits.push_back(loc_.program_dir / "setup");
    if (!loc_.data_dir.empty()) s.off_limits.push_back(loc_.data_dir / "savedata");
    return s;
}

Result<ArchiveAnalysis> Manager::analyze_unlocked(const fs::path& archive, ZipArchive* out_zip) {
    auto zr = ZipArchive::open(archive, opt_.zip_limits);
    if (!zr.ok()) return zr.error();
    ZipArchive& zip = zr.value();
    std::vector<std::string> paths;
    std::vector<uint64_t> sizes;
    for (const ZipEntry& e : zip.entries())
        if (!e.is_dir) {
            paths.push_back(e.path);
            sizes.push_back(e.size);
        }
    ArchiveAnalysis a;
    a.archive = path_to_utf8(archive.filename());
    a.suggested_name = sanitize_mod_name(mod_title_of_file(stem_of(archive)));
    // an install made under the file's whole name keeps it: a new copy of that file is that mod, not a second one
    const std::string whole = sanitize_mod_name(stem_of(archive));
    std::error_code named;
    if (whole != a.suggested_name && fs::is_directory(loc_.mods_dir / path_from_utf8(whole), named) && !fs::is_directory(loc_.mods_dir / path_from_utf8(a.suggested_name), named))
        a.suggested_name = whole;
    const RootSearch rs = find_content_roots(subdirs_from_paths(paths));
    std::vector<std::string> roots = rs.candidates;
    if (rs.loose || roots.empty()) {
        a.loose = true;
        roots = {strip_wrappers(paths)};
    }
    std::set<std::string> labels;
    for (size_t i = 0; i < roots.size(); ++i) {
        ArchiveVariant v = describe(paths, sizes, roots[i], int(i), a.suggested_name);
        if (!labels.insert(v.label).second) v.label += " (" + std::to_string(i + 1) + ")";
        a.variants.push_back(std::move(v));
    }
    a.needs_choice = a.variants.size() > 1;
    if (!a.loose) a.left_out = find_left_out(paths, roots);
    // what Soulbrandt cannot load in this package (docs/compatibility.md): the names, plus a few small files read as evidence
    {
        CompatInput ci;
        for (size_t i = 0; i < paths.size(); ++i) ci.files.push_back({paths[i], sizes[i]});
        auto probes = zip.read_files(compat_probe_paths(ci.files), compat_probe_limit());
        if (probes.ok()) ci.probes = std::move(probes.value());
        a.compat = analyze_compat(ci);
    }
    // a package the manager builds from the player's own game: its versions are the choices
    if (a.compat.worst == CompatAction::Convert) {
        std::map<std::string, std::string> probes;
        if (auto p = zip.read_files(compat_probe_paths([&] {
                std::vector<CompatFile> f;
                for (size_t i = 0; i < paths.size(); ++i) f.push_back({paths[i], sizes[i]});
                return f;
            }()), compat_probe_limit()); p.ok())
            probes = std::move(p.value());
        a.conversion = find_conversion(paths, sizes, probes);
    } else if (auto found = find_game_adaptation(zip, paths, loc_.game_usrdir); found.ok()) {
        // recognised only with the player's game at hand: patches of game files, files locked for the PS3
        a.conversion = std::move(found->conversion);
        CompatReport more;
        if (!a.conversion.kind.empty() || !found->unresolved.empty()) more.findings.push_back(adaptation_finding(a.conversion, found->unresolved));
        if (!more.findings.empty()) merge_compat(a.compat, more);
    }
    if (!a.conversion.kind.empty() && a.conversion.kind != "locked_files") a.left_out.clear();   // the package is only read to build the mod
    if (a.conversion.kind == "locked_files") {   // the package's own files, minus what is left out
        for (ArchiveVariant& v : a.variants)
            if (v.path == a.conversion.root) {
                ArchiveVariant only = v;
                only.index = 0;
                only.files = a.conversion.variants.front().files;
                a.variants = {only};
                break;
            }
        a.loose = false;
        a.needs_choice = false;
    } else if (!a.conversion.kind.empty()) {
        a.variants.clear();
        for (size_t i = 0; i < a.conversion.variants.size(); ++i) {
            const ConversionVariant& cv = a.conversion.variants[i];
            ArchiveVariant v;
            v.index = int(i);
            v.path = cv.dir;
            v.label = cv.name.empty() ? a.suggested_name : cv.name;
            v.files = cv.files;
            v.bytes = cv.bytes;
            v.kind = Kind::Gameplay;
            if (a.conversion.kind == "data_patch") {
                v.kind = Kind::Look;
                for (const auto& [patch, target] : cv.deltas) {
                    if (is_gameplay_file(target)) v.kind = Kind::Gameplay;
                    std::error_code none;
                    const auto size = fs::file_size(loc_.game_usrdir / path_from_utf8(target), none);
                    if (!none) v.bytes += size;
                }
            }
            if (!a.conversion.outputs.empty()) {   // what it makes is known: the classifier's word on those names
                v.kind = Kind::Look;
                for (const std::string& rel : a.conversion.outputs)
                    if (is_gameplay_file(rel)) v.kind = Kind::Gameplay;
                if (a.conversion.kind == "menu_textures") {
                    v.bytes = 0;
                    for (const std::string& rel : a.conversion.outputs) {
                        std::error_code none;
                        const auto size = fs::file_size(loc_.game_usrdir / path_from_utf8(rel), none);
                        if (!none && !loc_.game_usrdir.empty()) v.bytes += size;
                    }
                }
            }
            a.variants.push_back(std::move(v));
        }
        a.loose = false;
        a.needs_choice = a.variants.size() > 1;
        if (!a.conversion.title.empty()) a.suggested_name = sanitize_mod_name(a.conversion.title);
    }
    // an archive of only a patch file, a changed program or a plugin is a valid mod, not "loose files"
    if (a.loose && std::all_of(a.variants.begin(), a.variants.end(), [](const ArchiveVariant& v) { return v.files == 0 && v.extras > 0; })) a.loose = false;
    for (const ArchiveVariant& v : a.variants) {
        a.files = std::max(a.files, v.files);
        a.bytes = std::max(a.bytes, v.bytes);
    }
    if (out_zip) *out_zip = std::move(zip);
    return a;
}

Result<ArchiveAnalysis> Manager::analyze(const fs::path& archive) {
    std::lock_guard<std::mutex> lock(mu_);
    return analyze_unlocked(archive);
}

Result<CompatReport> Manager::compat(const fs::path& what) {
    std::lock_guard<std::mutex> lock(mu_);
    std::error_code ec;
    if (fs::is_directory(what, ec)) return analyze_compat_folder(what);
    auto a = analyze_unlocked(what);
    if (!a.ok()) return a.error();
    return a->compat;
}

// ------------------------------------------------------------------------------------------------------- converting

Result<ConvertOutcome> Manager::convert_mod(const ConvertRequest& rq, const OpContext& ctx) {
    std::lock_guard<std::mutex> lock(mu_);
    const bool build_only = !rq.out_dir.empty();
    ProcessLock plock_;
    if (!build_only)
        if (Diagnostic why_; !lock_for_change(plock_, &why_)) return why_;
    if (!build_only) ++proc_lock_depth_;
    struct Depth_ { int& d; bool on; ~Depth_() { if (on) --d; } } depth_{proc_lock_depth_, !build_only};
    if (!build_only) (void)apply_pending_unlocked();
    std::error_code ec;
    const fs::path usr = rq.game_usrdir.empty() ? loc_.game_usrdir : rq.game_usrdir;
    if (usr.empty() || !fs::is_directory(usr, ec))
        return make_error(ErrorCode::GameFilesMissing, path_to_utf8(usr), "This mod is built from your own copy of the game, and the manager does not know where it is yet.",
                          "Open Soulbrandt once and finish its setup (it asks for the game folder), then try again.");

    // the package as a folder: unpacked into the manager's staging area when it is an archive
    fs::path folder = rq.package;
    fs::path scratch;
    auto cleanup = [&] {
        if (!scratch.empty()) remove_all_quiet(scratch);
    };
    std::string base = rq.name;
    if (fs::is_directory(rq.package, ec)) {
        if (base.empty()) base = sanitize_mod_name(path_to_utf8(rq.package.filename()));
    } else {
        if (base.empty()) base = sanitize_mod_name(mod_title_of_file(stem_of(rq.package)));
        auto zr = ZipArchive::open(rq.package, opt_.zip_limits);
        if (!zr.ok()) return zr.error();
        scratch = (build_only ? rq.out_dir : staging_dir()) / path_from_utf8("convert-src-" + work_tag(now()));
        remove_all_quiet(scratch);
        auto ex = zr->extract(scratch, "", slice(ctx, 0, 20), 0, 100);
        if (!ex.ok()) {
            cleanup();
            return ex.error();
        }
        folder = scratch;
    }
    auto pkg = read_despatcher_package(folder);
    if (!pkg.ok()) {
        cleanup();
        return make_error(ErrorCode::Unsupported, base, "This package is not a DeSPatcher mod, so there is nothing the manager can build from it.", "Install it the way its author describes.");
    }
    std::vector<const DesPatcherVariant*> chosen;
    for (const DesPatcherVariant& v : pkg->variants)
        if (rq.variant.empty() || ascii_lower(v.name) == ascii_lower(rq.variant)) chosen.push_back(&v);
    if (chosen.empty()) {
        cleanup();
        return make_error(ErrorCode::VariantInvalid, rq.variant, "The mod has no version called \"" + rq.variant + "\".", "Pick one from the list.");
    }
    ConvertOutcome out;
    ConvertOptions co;
    co.game_usrdir = usr;
    co.mod_title = base;
    co.source_label = path_to_utf8(rq.package.filename());
    co.tool_version = std::string("desmm ") + "convert";
    fs::create_directories(build_only ? rq.out_dir : staging_dir(), ec);
    for (size_t i = 0; i < chosen.size(); ++i) {
        const DesPatcherVariant& v = *chosen[i];
        const double lo = 20 + 80.0 * double(i) / double(chosen.size()), hi = 20 + 80.0 * double(i + 1) / double(chosen.size());
        const std::string mod_name = sanitize_mod_name(base + " - " + v.name);
        const fs::path built = build_only ? rq.out_dir / path_from_utf8(mod_name) : staging_dir() / path_from_utf8("convert-" + work_tag(now()) + "-" + std::to_string(i));
        if (!build_only) remove_all_quiet(built);
        else if (auto st = check_mod_write(WriteScope{rq.out_dir, write_scope().off_limits}, mod_name, {}); !st.ok()) {   // "--out" is a write too
            cleanup();
            return st.error();
        }
        auto cv = convert_despatcher_variant(folder, pkg.value(), v, built, co, slice(ctx, lo, lo + (hi - lo) * 0.6));
        if (!cv.ok()) {
            cleanup();
            return cv.error();
        }
        if (build_only) {
            out.built.push_back(std::move(cv.value()));
            continue;
        }
        InstallRequest ir;
        ir.staged_folder = built;
        ir.name = mod_name;
        ir.enable = rq.enable;
        ir.replace = rq.replace;
        ir.allow_incompatible = true;
        ir.adapted = true;
        auto r = install_unlocked(ir, ctx, lo + (hi - lo) * 0.6, hi);
        if (!r.ok()) {
            remove_all_quiet(built);
            cleanup();
            return r.error();
        }
        out.built.push_back(std::move(cv.value()));
        out.installed.push_back(std::move(r.value()));
    }
    cleanup();
    return out;
}

Result<InstallOutcome> Manager::make_recipe(const RecipeRequest& rq, const OpContext& ctx) {
    std::lock_guard<std::mutex> lock(mu_);
    const Recipe* recipe = find_recipe(rq.id);
    if (!recipe) return make_error(ErrorCode::InvalidArgument, rq.id, "There is no recipe with that name.", "See: desmm recipes.");
    const fs::path usr = rq.game_usrdir.empty() ? loc_.game_usrdir : rq.game_usrdir;
    if (!rq.out_dir.empty()) {
        const fs::path out = rq.out_dir / path_from_utf8(recipe->name);
        if (auto st = check_mod_write(WriteScope{rq.out_dir, write_scope().off_limits}, recipe->name, {}); !st.ok()) return st.error();   // "--out" is a write too
        auto built = build_recipe(rq.id, usr, out, ctx);
        if (!built.ok()) return built.error();
        InstallOutcome o;
        o.name = recipe->name;
        return o;
    }
    ProcessLock plock_;
    if (Diagnostic why_; !lock_for_change(plock_, &why_)) return why_;
    ++proc_lock_depth_;
    struct Depth_ { int& d; ~Depth_() { --d; } } depth_{proc_lock_depth_};
    std::error_code ec;
    fs::create_directories(staging_dir(), ec);
    const fs::path built = staging_dir() / path_from_utf8("recipe-" + work_tag(now()));
    remove_all_quiet(built);
    if (auto b = build_recipe(rq.id, usr, built, slice(ctx, 0, 60)); !b.ok()) {
        remove_all_quiet(built);
        return b.error();
    }
    InstallRequest ir;
    ir.staged_folder = built;
    ir.name = recipe->name;
    ir.enable = rq.enable;
    ir.replace = rq.replace;
    ir.allow_incompatible = true;
    ir.adapted = true;
    auto r = install_unlocked(ir, ctx, 60, 100);
    if (!r.ok()) remove_all_quiet(built);
    return r;
}

// ------------------------------------------------------------------------------------------------------- installing

Result<InstallOutcome> Manager::install_archive(const InstallRequest& request, const OpContext& ctx) {
    std::lock_guard<std::mutex> lock(mu_);
    ProcessLock plock_;
    if (Diagnostic why_; !lock_for_change(plock_, &why_)) return why_;
    ++proc_lock_depth_;
    struct Depth_ { int& d; ~Depth_() { --d; } } depth_{proc_lock_depth_};
    return install_unlocked(request, ctx, 0, 100);
}

AfterFailure after_failure(ErrorCode code) {
    switch (code) {
        case ErrorCode::ArchiveUnreadable:
        case ErrorCode::ArchiveNotZip:
        case ErrorCode::ArchiveCorrupt:
        case ErrorCode::HashMismatch:
        case ErrorCode::HashRequired:
        case ErrorCode::SizeMismatch: return AfterFailure::Refetch;
        case ErrorCode::ArchiveTooManyEntries:
        case ErrorCode::ArchiveEntryTooLarge:
        case ErrorCode::ArchiveTooLarge:
        case ErrorCode::ArchiveCompressionBomb:
        case ErrorCode::ArchiveUnsafePath:
        case ErrorCode::ArchiveSymlink:
        case ErrorCode::ArchiveSpecialFile:
        case ErrorCode::ArchiveEncrypted:
        case ErrorCode::ArchiveUnsupportedCompression:
        case ErrorCode::ArchiveDuplicateEntry:
        case ErrorCode::ArchiveMultiVolume:
        case ErrorCode::ModIncompatible:
        case ErrorCode::ConvertDamaged:
        case ErrorCode::NotApproved:
        case ErrorCode::ModUnsafe: return AfterFailure::Useless;
        default: return AfterFailure::Keep;
    }
}

bool player_decides(ErrorCode code) {
    return code == ErrorCode::ModIncompatible || code == ErrorCode::ArchiveEncrypted || code == ErrorCode::ArchiveUnsupportedCompression || code == ErrorCode::ArchiveMultiVolume;
}

// An installation, and after a failure what is done with the copy of the download: one that can never work goes, one
// that may work next time stays and can be deleted by the player (discard_failed_download).
Result<InstallOutcome> Manager::install_unlocked(const InstallRequest& rq, const OpContext& ctx, double lo, double hi) {
    const fs::path archives = (loc_.manager_dir / "cache" / "archives").lexically_normal();
    cached_now_.clear();
    if (rq.staged_folder.empty() && rq.archive.lexically_normal().parent_path() == archives) cached_now_ = rq.archive;
    {
        std::lock_guard<std::mutex> lock(failed_mu_);
        failed_download_.clear();
    }
    auto r = install_files_unlocked(rq, ctx, lo, hi);
    if (r.ok() || r.error().code == ErrorCode::Cancelled || cached_now_.empty()) return r;
    const std::string sha = path_to_utf8(cached_now_.stem());
    if (std::any_of(state_.mods.begin(), state_.mods.end(), [&](const auto& m) { return m.second.archive_sha256 == sha; })) return r;   // an installed mod's own copy
    if (rq.archive.lexically_normal() != cached_now_.lexically_normal() || (after_failure(r.error().code) != AfterFailure::Keep && !player_decides(r.error().code))) {   // (a copy of a file that is still elsewhere goes too)
        remove_all_quiet(cached_now_);
    } else {
        std::lock_guard<std::mutex> lock(failed_mu_);
        failed_download_ = cached_now_;
    }
    return r;
}

fs::path Manager::failed_download() const {
    std::lock_guard<std::mutex> lock(failed_mu_);
    std::error_code ec;
    return !failed_download_.empty() && fs::exists(failed_download_, ec) ? failed_download_ : fs::path();
}

bool Manager::failed_download_kept() const {
    std::lock_guard<std::mutex> lock(failed_mu_);
    std::error_code ec;
    return !failed_download_.empty() && fs::exists(failed_download_, ec);
}

void Manager::discard_failed_download() {
    std::lock_guard<std::mutex> lock(failed_mu_);
    if (!failed_download_.empty()) remove_all_quiet(failed_download_);
    failed_download_.clear();
}

Result<InstallOutcome> Manager::install_files_unlocked(const InstallRequest& rq, const OpContext& ctx, double lo, double hi) {
    (void)apply_pending_unlocked();
    const OpContext whole = slice(ctx, lo, hi);
    std::error_code ec;

    // 1. read the archive's table of contents (no extraction), find its content root(s).
    //    A staged folder (built on this PC, e.g. the PT-BR translation) has nothing to read: it is one version.
    const bool staged = !rq.staged_folder.empty();
    ZipArchive zip;
    Result<ArchiveAnalysis> an = ArchiveAnalysis{};
    if (staged) {
        ArchiveAnalysis a;
        a.archive = rq.name;
        a.suggested_name = sanitize_mod_name(rq.name);
        ArchiveVariant v;
        v.label = a.suggested_name;
        a.variants.push_back(v);
        an = std::move(a);
    } else {
        whole.report_step("verify", 0, 5, 0, 1, path_to_utf8(rq.archive.filename()));
        an = analyze_unlocked(rq.archive, &zip);
    }
    if (!an.ok()) return an.error();
    if (!rq.name.empty()) an->suggested_name = rq.name;   // a kept download is called by its SHA-256: never a name to show
    InstallOutcome out;
    out.analysis = an.value();
    const bool convert = !staged && !an->conversion.kind.empty() && !rq.allow_incompatible;
    if (!staged && !convert && an->compat.blocks_install() && !rq.allow_incompatible) {
        const CompatFinding& f = an->compat.findings.front();
        return make_error(ErrorCode::ModIncompatible, rq.name.empty() ? an->suggested_name : rq.name,
                          "Soulbrandt cannot load this package as it is: " + f.reason,
                          "Open the mod's page and follow the author's own instructions.",
                          {f.message_pt});   // related[0]: the plain PT-BR sentence for the window
    }
    std::optional<int> wanted = rq.variant;
    if (!wanted && !rq.variant_name.empty())
        for (const ArchiveVariant& v : an->variants)
            if (ascii_lower(v.label) == ascii_lower(rq.variant_name)) wanted = v.index;
    if (an->needs_choice && !wanted) {
        out.status = InstallOutcome::Status::NeedsVariant;
        out.name = rq.name.empty() ? an->suggested_name : rq.name;
        out.resume = rq;
        return out;
    }
    int variant = wanted.value_or(0);
    if (variant < 0 || size_t(variant) >= an->variants.size())
        return make_error(ErrorCode::VariantInvalid, std::to_string(variant), "That version is not one of the archive's " + std::to_string(an->variants.size()) + " choices.", "Pick one from the list.");
    const ArchiveVariant& chosen = an->variants[size_t(variant)];

    // 2. the folder name, and whether this is an update
    std::string name = rq.name.empty() ? an->suggested_name : rq.name;
    std::string why;
    if (!valid_mod_name(name, &why))
        return make_error(ErrorCode::InvalidModName, name, "\"" + name + "\" cannot be used as a mod's folder name: " + why + ".", "Pick another name.");
    bool exists = false;
    for (const std::string& n : subfolder_names(loc_.mods_dir))
        if (ascii_lower(n) == ascii_lower(name)) {
            exists = true;
            name = n;   // keep the folder's own spelling, so the order file's line still matches
        }
    if (exists && !rq.replace)
        return make_error(ErrorCode::AlreadyExists, name, "A mod named \"" + name + "\" is already installed.", "Update it instead, or pick another name.", {name});
    if (exists)
        if (auto st = refuse_while_running("updating \"" + name + "\""); !st.ok()) return st.error();
    const WriteScope scope = write_scope();
    if (auto st = check_mod_write(scope, name, {}); !st.ok()) return st.error();

    // 3. keep the archive in the cache (so another version can be chosen later without downloading again)
    const fs::path cache_dir = loc_.manager_dir / "cache";
    std::string sha;
    if (!staged) {
        const fs::path archives = (cache_dir / "archives").lexically_normal();
        if (rq.archive.lexically_normal().parent_path() == archives && rq.archive.extension() == ".zip") {
            sha = path_to_utf8(rq.archive.stem());
        } else {
            auto c = cache_local_archive(rq.archive, cache_dir, slice(whole, 5, 15));
            if (!c.ok()) return c.error();
            sha = c->sha256;
            cached_now_ = archive_cache_path(cache_dir, sha);
        }
    }

    // 3b. a package built from the player's own game: everything is made (and checked) before anything of the mods folder changes
    fs::path built;
    if (convert) {
        built = staging_dir() / path_from_utf8("convert-" + work_tag(now()));
        std::error_code made;
        fs::create_directories(staging_dir(), made);
        if (auto st = build_conversion(zip, an->conversion, size_t(variant), loc_.game_usrdir, built, staging_dir() / path_from_utf8("convert-src-" + work_tag(now())), name,
                                       slice(whole, 15, 60));
            !st.ok())
            return st.error();
    }
    const bool ready = staged || convert;   // the files are in a folder already: nothing to extract

    // 4. a restore point of the folder as it is
    // the player deleted the folder, and it is being put back: the order still has its line, so its place and state are kept
    bool kept_line = false;
    if (rq.replace && !exists)
        if (auto before = order_unlocked(); before.ok()) kept_line = std::find(before->dropped.begin(), before->dropped.end(), name) != before->dropped.end();
    const std::string reason = !rq.reason.empty() ? rq.reason : (exists ? "update" : "install");
    const std::string label = reason == "variant" ? "Before changing the version of " + name
                              : reason == "reinstall" ? "Before reinstalling " + name
                              : std::string(exists ? "Before updating " : "Before installing ") + name;
    auto rp = restore_->create(reason, label, now(), slice(whole, 15, 30));
    if (!rp.ok()) {
        if (convert) remove_all_quiet(built);
        return rp.error();
    }
    RestorePoint point = rp.value();
    const fs::path staging_root = staging_dir();
    fs::path staging = convert ? built : staged ? rq.staged_folder : staging_root / path_from_utf8(name + "-" + work_tag(now()));
    auto abort_with = [&](Diagnostic d) -> Result<InstallOutcome> {
        remove_all_quiet(staging);
        if (point.displaced.empty()) restore_->remove(point.id);   // nothing was changed: the point is not needed
        return d;
    };
    if (!ready) remove_all_quiet(staging);

    // 5. extract into the staging folder (same volume as the mods folder, outside it)
    if (ready) {
        size_t files = 0;
        for (auto it = fs::recursive_directory_iterator(staging, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
            if (it->is_regular_file(ec)) ++files;
        if (files == 0) return abort_with(make_error(ErrorCode::InvalidArgument, name, "The build produced no files to install.", "Try again, or use Report a problem."));
    } else {
        auto st = zip.extract(staging, chosen.path, slice(whole, 30, 80), 0, 100);
        if (!st.ok()) return abort_with(st.error());
        if (st->files == 0) return abort_with(make_error(ErrorCode::InvalidArgument, name, "The archive has no files to install.", "Check that it is the mod's archive."));
    }

    // what was unpacked or built is checked again as it is on disk, before anything of the mods folder changes
    if (auto st = check_mod_write(scope, name, staging); !st.ok()) return abort_with(st.error());
    // 5b. and what the files are: no program under another name, nothing the antivirus of this PC reports
    bool antivirus = true;
    if (auto safe = check_mod_files(staging, virus_scan(), slice(whole, 80, 85)); !safe.ok()) {
        // the copy of the download goes too: it is not offered again as "already downloaded"
        if (safe.error().code == ErrorCode::ModUnsafe && !sha.empty()) remove_all_quiet(cache_dir / "archives" / path_from_utf8(sha + ".zip"));
        return abort_with(safe.error());
    } else {
        antivirus = safe->antivirus || !(opt_.virus_scan || opt_.ask_antivirus);
    }

    // 6. swap it in: the old folder (if any) moves into the restore point, so a failure puts it back
    whole.report_step("swap", 85, 95, 0, 1, name);
    const fs::path target = loc_.mods_dir / path_from_utf8(name);
    fs::create_directories(loc_.mods_dir, ec);
    if (exists) {
        if (auto d = restore_->displace(point, name, "replaced", target); !d.ok()) return abort_with(d.error());
    }
    Status mv = opt_.fault && opt_.fault("swap")
                    ? Status(make_error(ErrorCode::IoError, name, "The new folder could not be moved into place (simulated).", "Try again."))
                    : rename_retry(staging, target);
    if (!mv.ok()) {
        if (exists) {   // put the old copy back exactly as it was
            const fs::path held = restore_->point_dir(point.id) / "folders" / path_from_utf8(name);
            if (rename_retry(held, target).ok()) {
                point.displaced.pop_back();
                restore_->save(point);
            }
        }
        return abort_with(mv.error());
    }
    hashes_->forget(target);

    // 7. our records, and the order
    ModMeta& meta = state_.mods[name];
    if (rq.reason == "variant" || rq.reason == "reinstall") {
        // switching versions, or putting the same one back, keeps where the mod came from
    } else {
        meta.source = rq.source.kind == "unknown" && rq.source.url.empty() ? ModSource{"file", "", "", "", path_to_utf8(rq.archive.filename()), 0, 0} : rq.source;
        meta.version = rq.version;
        meta.installed_at = format_stamp(now());
        meta.adapted = rq.adapted || convert;
        meta.adapted_for = meta.adapted ? kAdaptedFor : "";
    }
    meta.archive_sha256 = sha;
    if (convert && an->needs_choice) meta.source.options = "convert=" + chosen.label;   // collections and updates keep the choice by name
    meta.variant = an->needs_choice ? variant : -1;
    meta.variants.clear();
    if (an->needs_choice)
        for (const ArchiveVariant& v : an->variants) meta.variants.push_back({v.index, v.path, v.label});
    if (auto sv = save_state_unlocked(); !sv.ok()) return sv.error();

    auto ov = order_unlocked();
    if (!ov.ok()) return ov.error();
    std::vector<OrderEntry> next = ov->effective;
    bool on = false;
    for (const OrderEntry& e : next)
        if (e.name == name) on = e.on;
    if (!exists && !kept_line) {
        auto a1 = order_set_enabled(next, name, rq.enable);
        if (!a1.ok()) return a1.error();
        auto a2 = order_move(a1.value(), name, MoveSpec{rq.new_at_top ? MoveSpec::Kind::Top : MoveSpec::Kind::Bottom, 0});
        if (!a2.ok()) return a2.error();
        next = a2.value();
        on = rq.enable;
    }
    bool queued = false;
    if (auto c = commit_order(next, &queued); !c.ok()) return c.error();
    out.order_queued = queued;

    // 8. the result
    whole.report_step("finish", 95, 100, 0, 1, name);
    ScanOptions so;
    so.game = game_index();
    out.status = InstallOutcome::Status::Installed;
    out.name = name;
    out.replaced = exists;
    // With a mod profile the game does not read load_order.txt: the mod is on only if the profile has it on.
    if (ov->profile_effective) {
        on = false;
        for (const OrderEntry& e : *ov->profile_effective)
            if (e.name == name) on = e.on;
        out.profile_active = true;
    }
    out.enabled = on;
    out.restore_id = point.id;
    if (rq.reason == "merge") {   // the combined textures are rebuilt by the manager on its own: a player action gets one point, and this is not one
        restore_->remove(point.id);
        out.restore_id.clear();
    }
    out.info = classify_mod(target, so);
    out.info.enabled = on;
    out.notes = install_notes(an.value(), out.info, meta);
    if (!antivirus)
        out.notes.push_back({"no_antivirus", "", "No antivirus answered on this PC, so the files were not examined by one.", "Nenhum antivírus respondeu neste PC, então os arquivos não foram examinados por um."});
    tidy_after_op();
    whole.report_step("finish", 100, 100, 1, 1, name);
    return out;
}

Result<InstallOutcome> Manager::install_github(const GithubInstallRequest& rq, const OpContext& ctx) {
    std::lock_guard<std::mutex> lock(mu_);
    ProcessLock plock_;
    if (Diagnostic why_; !lock_for_change(plock_, &why_)) return why_;
    ++proc_lock_depth_;
    struct Depth_ { int& d; ~Depth_() { --d; } } depth_{proc_lock_depth_};
    return install_github_unlocked(rq, ctx, 0, 100);
}

IReleaseResolver* Manager::resolver_unlocked() {
    if (opt_.releases) return opt_.releases;
    IHttpClient* client = http();
    if (!client) return nullptr;
    if (!owned_releases_) owned_releases_ = std::make_unique<GitHubResolver>(*client, opt_.url_policy);
    return owned_releases_.get();
}

DownloadOptions Manager::download_options_unlocked() {
    DownloadOptions dopt;
    dopt.cache_dir = loc_.manager_dir / "cache";
    dopt.url_policy = opt_.url_policy;
    dopt.max_attempts = opt_.download_attempts;
    dopt.retry_delay_ms = opt_.download_retry_ms;
    return dopt;
}

Result<InstallOutcome> Manager::install_github_unlocked(const GithubInstallRequest& rq, const OpContext& ctx_in, double lo, double hi) {
    const OpContext ctx = slice(ctx_in, lo, hi);
    IHttpClient* client = http();
    IReleaseResolver* resolver = resolver_unlocked();
    if (!client || !resolver)
        return make_error(ErrorCode::NetworkError, rq.repo, "This build has no way to reach the internet.", "Download the mod's .zip yourself and use Install from file.");
    ctx.report_step("resolve", 0, 5, 0, 1, rq.repo);
    auto rel = rq.tag.empty() ? resolver->latest(rq.repo) : resolver->by_tag(rq.repo, rq.tag);
    if (!rel.ok()) return rel.error();
    const std::string wanted = rq.asset;
    auto asset = pick_asset(rel.value(), wanted);
    if (!asset.ok()) return asset.error();

    const DownloadOptions dopt = download_options_unlocked();
    DownloadRequest dr;
    dr.url = asset->url;
    dr.sha256 = asset->sha256;
    dr.size = asset->size;
    dr.allow_unverified = rq.allow_unverified;
    dr.label = asset->name;
    const std::string only = !rq.sha256.empty() ? rq.sha256 : rq.same_as;   // an approved version, or the file a mod was installed from: this one or none
    auto changed = [&] {
        if (rq.sha256.empty())
            return make_error(ErrorCode::NotApproved, rq.repo, "\"" + asset->name + "\" is not the file this mod was installed from: it was changed on its page afterwards. Nothing was changed.",
                              "Install the mod again from its page if you trust the new file.", {"\"" + asset->name + "\" n\xC3\xA3o \xC3\xA9 mais o arquivo que voc\xC3\xAA instalou: ele foi trocado na p\xC3\xA1gina depois. Nada mudou."});
        return make_error(ErrorCode::NotApproved, rq.repo, "\"" + asset->name + "\" is not the file we checked: it was changed on its page afterwards. Nothing was installed.",
                          "Wait until we check the new file.", {"\"" + asset->name + "\" n\xC3\xA3o \xC3\xA9 o arquivo que conferimos: ele foi trocado na p\xC3\xA1gina depois. Nada foi instalado."});
    };
    if (!only.empty()) {
        if (!asset->sha256.empty() && ascii_lower(asset->sha256) != only) return changed();
        dr.sha256 = only;
        dr.allow_unverified = false;
    }
    const OpContext dl_ctx = slice(ctx, 5, 65);
    auto dl = download_to_cache(*client, dr, dopt, dl_ctx, 0, 100);
    if (!dl.ok()) return !only.empty() && dl.error().code == ErrorCode::HashMismatch ? changed() : dl.error();

    InstallRequest ir;
    ir.archive = dl->path;
    ir.name = rq.name.empty() ? sanitize_mod_name(stem_of(path_from_utf8(asset->name))) : rq.name;
    ir.variant = rq.variant;
    ir.enable = rq.enable;
    ir.replace = rq.replace;
    ir.source.kind = "github";
    ir.source.repo = rq.repo;
    ir.source.tag = rel->tag;
    ir.source.asset = asset->name;
    ir.source.url = asset->url;
    ir.source.catalog = rq.catalog_id;
    ir.source.variant_id = rq.variant_id;
    ir.source.extra = rq.extra_id;
    ir.source.locked = rq.sha256;
    ir.source.certified = rq.certified;
    ir.source.asset_pattern = rq.asset_pattern.empty() ? (wanted.find_first_of("*?") != std::string::npos ? wanted : std::string()) : rq.asset_pattern;
    ir.version = rel->tag;
    return install_unlocked(ir, ctx, 65, 100);
}

Result<InstallOutcome> Manager::switch_variant(const std::string& name, int variant, const OpContext& ctx) {
    std::lock_guard<std::mutex> lock(mu_);
    ProcessLock plock_;
    if (Diagnostic why_; !lock_for_change(plock_, &why_)) return why_;
    ++proc_lock_depth_;
    struct Depth_ { int& d; ~Depth_() { --d; } } depth_{proc_lock_depth_};
    auto it = state_.mods.find(name);
    if (it == state_.mods.end() || it->second.archive_sha256.empty() || it->second.variants.size() < 2)
        return make_error(ErrorCode::NotFound, name, "\"" + name + "\" was not installed from an archive with several versions, so there is nothing to switch.", "");
    const fs::path archive = archive_cache_path(loc_.manager_dir / "cache", it->second.archive_sha256);
    std::error_code ec;
    if (!fs::exists(archive, ec))
        return make_error(ErrorCode::NotFound, name, "The downloaded archive of \"" + name + "\" is no longer in the manager's cache.", "Install the mod again.");
    InstallRequest rq;
    rq.archive = archive;
    rq.name = name;
    rq.variant = variant;
    rq.replace = true;
    rq.reason = "variant";
    return install_unlocked(rq, ctx, 0, 100);
}

Result<ReinstallPlan> Manager::reinstall_plan(const std::string& name) {
    std::lock_guard<std::mutex> lock(mu_);
    ReinstallPlan p;
    auto it = state_.mods.find(name);
    if (it == state_.mods.end()) {
        p.why = "not_found";
        return p;
    }
    const ModMeta& m = it->second;
    std::error_code ec;
    if (m.source.kind == "generated" || m.source.kind == "randomizer") {   // built from the player's game
        p.why = "generated";
        return p;
    }
    if (!m.archive_sha256.empty() && fs::exists(archive_cache_path(loc_.manager_dir / "cache", m.archive_sha256), ec)) {
        p.possible = true;
        p.how = "cache";
    } else if (m.source.kind == "github" && !m.source.repo.empty() && !m.source.tag.empty()) {
        p.possible = true;
        p.how = "github";
    } else {
        p.why = "no_copy";
    }
    return p;
}

Result<InstallOutcome> Manager::reinstall(const std::string& name, const OpContext& ctx) {
    std::lock_guard<std::mutex> lock(mu_);
    ProcessLock plock_;
    if (Diagnostic why_; !lock_for_change(plock_, &why_)) return why_;
    ++proc_lock_depth_;
    struct Depth_ { int& d; ~Depth_() { --d; } } depth_{proc_lock_depth_};
    auto it = state_.mods.find(name);
    if (it == state_.mods.end()) return make_error(ErrorCode::NotFound, name, "There is no mod named \"" + name + "\" that the manager installed, so it has nothing to put back.", "Refresh the list and try again.");
    const ModMeta meta = it->second;   // a copy: the install below rewrites the record
    std::error_code ec;
    const fs::path archive = meta.archive_sha256.empty() ? fs::path() : archive_cache_path(loc_.manager_dir / "cache", meta.archive_sha256);
    if (!archive.empty() && fs::exists(archive, ec)) {
        InstallRequest rq;
        rq.archive = archive;
        rq.name = name;
        if (meta.variant >= 0) rq.variant = meta.variant;
        rq.replace = true;
        rq.reason = "reinstall";
        rq.allow_incompatible = !meta.adapted;   // it is installed already: the player's call (a converted one is converted again)
        rq.source = meta.source;
        rq.version = meta.version;
        return install_unlocked(rq, ctx, 0, 100);
    }
    if (meta.source.kind == "github" && !meta.source.repo.empty() && !meta.source.tag.empty()) {
        GithubInstallRequest gr;
        gr.repo = meta.source.repo;
        gr.tag = meta.source.tag;
        gr.asset = meta.source.asset;
        gr.name = name;
        if (meta.variant >= 0) gr.variant = meta.variant;
        gr.replace = true;
        gr.catalog_id = meta.source.catalog;
        gr.variant_id = meta.source.variant_id;
        gr.extra_id = meta.source.extra;
        gr.asset_pattern = meta.source.asset_pattern;
        gr.certified = meta.source.certified;
        gr.sha256 = meta.source.locked;   // the same approved file, not what is there now
        gr.same_as = meta.archive_sha256;
        if (gr.certified && gr.sha256.empty() && gr.same_as.empty())
            return make_error(ErrorCode::NotApproved, name, "The manager does not know which file \"" + name + "\" was installed from, so it cannot put the same one back.", "Install it again from Explore.",
                              {"O Mod Manager n\xC3\xA3o sabe de qual arquivo \"" + name + "\" foi instalado. Instale de novo pela aba Explorar."});
        return install_github_unlocked(gr, ctx, 0, 100);
    }
    return make_error(ErrorCode::NotFound, name, "The manager no longer has the files of \"" + name + "\", and there is no release to download them from again.",
                      "Install the mod again from its page or from the file.");
}

// ------------------------------------------------------------------------------------------------- uninstall, fix

Status Manager::uninstall(const std::string& name, const OpContext& ctx) {
    std::lock_guard<std::mutex> lock(mu_);
    ProcessLock plock_;
    if (Diagnostic why_; !lock_for_change(plock_, &why_)) return why_;
    ++proc_lock_depth_;
    struct Depth_ { int& d; ~Depth_() { --d; } } depth_{proc_lock_depth_};
    (void)apply_pending_unlocked();
    std::error_code ec;
    const fs::path folder = loc_.mods_dir / path_from_utf8(name);
    if (!valid_mod_name(name) || !fs::is_directory(folder, ec))
        return make_error(ErrorCode::NotFound, name, "There is no mod named \"" + name + "\" in the mods folder.", "Refresh the list and try again.");
    if (auto st = refuse_while_running("removing \"" + name + "\""); !st.ok()) return st;
    // the exact spelling on disk
    std::string exact = name;
    for (const std::string& n : subfolder_names(loc_.mods_dir))
        if (ascii_lower(n) == ascii_lower(name)) exact = n;

    ctx.report_step("snapshot", 0, 40, 0, 1, exact);
    auto rp = restore_->create("uninstall", "Before removing " + exact, now(), slice(ctx, 0, 40));
    if (!rp.ok()) return rp.error();
    RestorePoint point = rp.value();
    last_uninstall_point_ = point.id;
    auto tree = hashes_->tree(loc_.mods_dir / path_from_utf8(exact), exact, {});
    if (!tree.ok()) {
        restore_->remove(point.id);
        return tree.error();
    }
    ctx.report_step("swap", 40, 80, 0, 1, exact);
    auto trashed = trash_folder(loc_.manager_dir, loc_.mods_dir / path_from_utf8(exact), exact, now());
    if (!trashed.ok()) {
        restore_->remove(point.id);
        return trashed.error();
    }
    hashes_->forget(loc_.mods_dir / path_from_utf8(exact));
    if (auto r = restore_->record_trashed(point, exact, trashed.value(), tree->tree_hash); !r.ok()) return r;
    state_.mods.erase(exact);
    if (auto sv = save_state_unlocked(); !sv.ok()) return sv;
    auto ov = order_unlocked();
    if (!ov.ok()) return ov.error();
    std::vector<OrderEntry> next;
    for (const OrderEntry& e : ov->effective)
        if (e.name != exact) next.push_back(e);
    if (auto c = commit_order(next); !c.ok()) return c;
    tidy_after_op();
    ctx.report_step("finish", 100, 100, 1, 1, exact);
    return ok_status();
}

Status Manager::fix(const std::string& name, const OpContext& ctx) {
    std::lock_guard<std::mutex> lock(mu_);
    ProcessLock plock_;
    if (Diagnostic why_; !lock_for_change(plock_, &why_)) return why_;
    ++proc_lock_depth_;
    struct Depth_ { int& d; ~Depth_() { --d; } } depth_{proc_lock_depth_};
    (void)apply_pending_unlocked();
    std::error_code ec;
    const fs::path folder = loc_.mods_dir / path_from_utf8(name);
    if (!valid_mod_name(name) || !fs::is_directory(folder, ec))
        return make_error(ErrorCode::NotFound, name, "There is no mod named \"" + name + "\" in the mods folder.", "Refresh the list and try again.");
    if (auto st = refuse_while_running("fixing \"" + name + "\""); !st.ok()) return st;
    ScanOptions so;
    so.game = game_index();
    ModInfo info = classify_mod(folder, so);
    if (info.problem != Problem::FixIt && info.needs_compressed.empty())
        return make_error(ErrorCode::InvalidArgument, name, "\"" + name + "\" has nothing that Fix it can do.", info.reason);
    if (auto st = check_mod_write(write_scope(), name, folder); !st.ok()) return st;
    auto rp = restore_->create("fix", "Before fixing " + name, now(), slice(ctx, 0, 40));
    if (!rp.ok()) return rp.error();
    RestorePoint point = rp.value();
    // keep the original folder in the restore point (moved), and fix a copy of it in its place
    if (auto d = restore_->displace(point, name, "replaced", folder); !d.ok()) {
        restore_->remove(point.id);
        return d;
    }
    const fs::path held = restore_->point_dir(point.id) / "folders" / path_from_utf8(name);
    fs::copy(held, folder, fs::copy_options::recursive, ec);
    auto undo = [&]() {
        remove_all_quiet(folder);
        if (rename_retry(held, folder).ok()) {
            point.displaced.clear();
            restore_->save(point);
            restore_->remove(point.id);
        }
    };
    if (ec) {
        undo();
        return make_error(ErrorCode::IoError, name, "The mod's files could not be copied for fixing.", "Check free disk space.");
    }
    ModInfo copy = classify_mod(folder, so);
    if (auto st = apply_fix(copy); !st.ok()) {
        undo();
        return st;
    }
    hashes_->forget(folder);
    tidy_after_op();
    ctx.report_step("finish", 100, 100, 1, 1, name);
    return ok_status();
}

}  // namespace desmm
