// SPDX-License-Identifier: MIT
#include "desmm/classify.hpp"
#include "desmm/texmerge.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <set>

#include "desmm/roots.hpp"
#include "desmm/util.hpp"

namespace fs = std::filesystem;

namespace desmm {
namespace {

constexpr const char* kGameFolders[] = {"chr", "facegen", "font", "item", "map", "menu", "movie", "msg", "mtd", "obj", "other",
                                        "param", "paramdef", "parts", "remo", "script", "sfx", "shader", "sound", "testdata", "tropdir"};
// Folders whose files only change how the game looks or sounds.
constexpr const char* kLookFolders[] = {"facegen", "font", "item", "menu", "movie", "msg", "mtd", "parts", "remo", "sfx", "shader", "sound"};
constexpr const char* kNoteExtensions[] = {".txt", ".md", ".pdf", ".rtf", ".nfo", ".html", ".htm", ".url", ".jpg", ".jpeg", ".gif", ".webp", ".bmp", ".doc", ".docx"};
constexpr const char* kJunkNames[] = {".ds_store", "desktop.ini", "thumbs.db"};
constexpr size_t kSamples = 5;

template <size_t N>
bool one_of(const std::string& s, const char* const (&list)[N]) {
    for (const char* x : list)
        if (s == x) return true;
    return false;
}
bool ends_with(const std::string& s, const char* tail) {
    const size_t n = std::strlen(tail);
    return s.size() >= n && s.compare(s.size() - n, n, tail) == 0;
}
bool starts_with(const std::string& s, const char* head) { return s.rfind(head, 0) == 0; }

std::vector<std::string> split_slash(const std::string& s) {
    std::vector<std::string> out;
    size_t pos = 0;
    while (pos <= s.size()) {
        const size_t i = s.find('/', pos);
        std::string part = s.substr(pos, i == std::string::npos ? std::string::npos : i - pos);
        if (!part.empty()) out.push_back(std::move(part));
        if (i == std::string::npos) break;
        pos = i + 1;
    }
    return out;
}

std::string last_ending(const std::string& low_name) {
    const size_t dot = low_name.rfind('.');
    return dot == std::string::npos ? std::string() : low_name.substr(dot + 1);
}

std::string join(const std::vector<std::string>& v, const char* sep) {
    std::string o;
    for (const std::string& s : v) {
        if (!o.empty()) o += sep;
        o += s;
    }
    return o;
}

bool locked_file(const fs::path& p, const std::string& low) {
    if (!ends_with(low, ".sdat") && !ends_with(low, ".edat")) return false;
    std::ifstream f(p, std::ios::binary);
    char magic[4] = {};
    return f.read(magic, 4) && std::memcmp(magic, "NPD", 4) == 0;
}

constexpr const char* kDiffEndings[] = {".xdelta", ".xdelta3", ".vcdiff", ".bsdiff", ".bsdiff4", ".bsdiff40", ".bsdiff43"};
constexpr const char* kProgramNames[] = {"eboot.bin", "eboot.elf", "eboot.self"};

void add_feature(ModInfo& m, const char* f) {
    if (std::find(m.features.begin(), m.features.end(), f) == m.features.end()) m.features.push_back(f);
}

// "m09_00_00_00" anywhere in a map path: the world number 9 to 97 is a world the disc does not have (docs/143 4f).
bool names_new_world(const std::string& low) {
    for (size_t i = 0; i + 12 <= low.size(); ++i) {
        if (low[i] != 'm' || (i > 0 && low[i - 1] != '/')) continue;
        auto dig = [&](size_t k) { return std::isdigit((unsigned char)low[k]) != 0; };
        if (!dig(i + 1) || !dig(i + 2) || low[i + 3] != '_') continue;
        const int w = (low[i + 1] - '0') * 10 + (low[i + 2] - '0');
        if (w >= 9 && w <= 97) return true;
    }
    return false;
}

bool is_audio_ending(const std::string& low) {
    for (const char* e : {".wav", ".flac", ".ogg", ".opus", ".loop"})
        if (ends_with(low, e)) return true;
    return false;
}

constexpr const char* kNoGameFolders = "Nothing in it is laid out like the game's own files (folders such as menu or param), so the game would not find it.";

}  // namespace

// --------------------------------------------------------------------------------------------------- vocabulary

const char* kind_label(Kind k) { return k == Kind::Gameplay ? "Gameplay" : "Look only"; }
const char* kind_word(Kind k) { return k == Kind::Gameplay ? "gameplay" : "look"; }

const char* problem_label(Problem p) {
    switch (p) {
        case Problem::None: return "";
        case Problem::Name: return "Rename its folder";
        case Problem::TwoVersions: return "Two versions";
        case Problem::NoGameFiles: return "No game files";
        case Problem::FixIt: return "Fix it";
        case Problem::Program: return "Fix it (changes the program)";
        case Problem::ProgramFailed: return "Changed program file";
        case Problem::TooManyFiles: return "Too many files";
        case Problem::Empty: return "Empty";
        case Problem::Locked: return "Locked files";
    }
    return "";
}

const char* problem_code(Problem p) {
    switch (p) {
        case Problem::None: return "none";
        case Problem::Name: return "name";
        case Problem::TwoVersions: return "two_versions";
        case Problem::NoGameFiles: return "no_game_files";
        case Problem::FixIt: return "fix_it";
        case Problem::Program: return "program";
        case Problem::ProgramFailed: return "program_failed";
        case Problem::TooManyFiles: return "too_many_files";
        case Problem::Empty: return "empty";
        case Problem::Locked: return "locked";
    }
    return "none";
}

const char* problem_advice(Problem p) {
    switch (p) {
        case Problem::None: return "";
        case Problem::Name: return "Rename the folder without the '|', then refresh the list.";
        case Problem::TwoVersions:
            return "Keep the version you want. Move the other one into a folder of its own next to this one and it becomes a separate mod.";
        case Problem::NoGameFiles: return "The mod's notes should say where its files go. Lay them out that way, as below PS3_GAME\\USRDIR on the disc.";
        case Problem::FixIt: return "Use Fix it to move its files into the right folders (inside this mod's folder).";
        case Problem::Program:
            return "Open Soulbrandt's Mods window and press Fix it on this mod: the game keeps what the program changes as a patch file inside the mod's folder, in a few seconds. Then refresh the list here.";
        case Problem::ProgramFailed: return "A version of the mod without the changed program may work. Soulbrandt wrote the reason in soulbrandt_eboot_problem.txt, inside the mod's folder.";
        case Problem::TooManyFiles: return "Check that this folder holds one mod, not several or a copy of the game.";
        case Problem::Empty: return "Put the mod's files in it, or remove the folder.";
        case Problem::Locked: return "Use a version of the mod whose files are not locked, if its download page has one.";
    }
    return "";
}

bool is_game_folder(const std::string& lower_name) { return one_of(lower_name, kGameFolders); }

bool is_program_file_name(const std::string& low) {
    if (one_of(low, kProgramNames)) return true;
    for (const char* e : kDiffEndings)
        if (ends_with(low, e)) return true;
    return false;
}

bool is_patch_file_name(const std::string& low) { return low == "patch.yml" || ends_with(low, "_patch.yml"); }

bool ModInfo::has_feature(const std::string& f) const { return std::find(features.begin(), features.end(), f) != features.end(); }

bool is_note_file(const std::string& low) {
    for (const char* ext : kNoteExtensions)
        if (ends_with(low, ext)) return true;
    return false;
}

// A mod's own description beside the game's folders (a .json such as the PT-BR pack's ptbr.json, a preview .png): Soulbrandt
// does not take it for one of the game's files, so it must not make the mod a gameplay mod. Inside the game's folders a
// .json or .png stays what it is (a .png is a texture there).
bool is_root_metadata(const std::string& low_rel) {
    return low_rel.find('/') == std::string::npos && (ends_with(low_rel, ".json") || ends_with(low_rel, ".png"));
}

bool is_junk_file(const std::string& low_rel, const std::string& low_name) {
    return one_of(low_name, kJunkNames) || low_rel.find("__macosx/") != std::string::npos || starts_with(low_rel, "__macosx/");
}

// The kinds of file the game was seen to open in their .dcx form (docs/compatibility.md section 19).
bool opens_only_compressed(const std::string& low) {
    static const char* kKinds[] = {".anibnd", ".ccm", ".chrbnd", ".ffxbnd", ".flver", ".hkxfilebnd", ".msgbnd", ".mtdbnd", ".objbnd", ".parambnd",
                                   ".paramdefbnd", ".partsbnd", ".shaderbnd", ".tpf"};
    for (const char* k : kKinds)
        if (ends_with(low, k)) return true;
    return false;
}

bool is_gameplay_file(const std::string& relIn) {
    const std::string rel = ascii_lower(relIn);
    // Textures and pictures, wherever they are.
    if (ends_with(rel, ".tpf") || ends_with(rel, ".tpf.dcx") || ends_with(rel, ".dds") || ends_with(rel, ".png")) return false;
    const size_t slash = rel.find('/');
    if (slash == std::string::npos) return true;   // beside the game's folders: not known, so gameplay
    const std::string top = rel.substr(0, slash);
    if (one_of(top, kLookFolders)) return false;
    if (starts_with(rel, "param/drawparam/")) return false;   // lighting, fog, depth of field
    if (top == "map") {
        if (starts_with(rel, "map/mapstudio/")) return true;   // the maps' layouts
        return rel.find(".flver") == std::string::npos;        // models are looks; collision, navigation and the rest are not
    }
    return true;
}

// ------------------------------------------------------------------------------------------------------ GameIndex

void GameIndex::add(const std::string& rel) {
    const std::string low = ascii_lower(rel);
    const size_t slash_name = low.rfind('/');
    const std::string name = slash_name == std::string::npos ? low : low.substr(slash_name + 1);
    by_name_[name].push_back(rel);
    paths_.insert(low);
    if (const size_t slash = low.find('/'); slash != std::string::npos) tops_.insert(low.substr(0, slash));
    endings_.insert(last_ending(name));
    // every part after a dot counts as an ending ("parambnd" and "dcx" for "x.parambnd.dcx")
    size_t first_dot = name.find('.');
    while (first_dot != std::string::npos) {
        const size_t start = first_dot + 1;
        const size_t d = name.find('.', start);
        endings_.insert(name.substr(start, d == std::string::npos ? std::string::npos : d - start));
        first_dot = d;
    }
}

GameIndex GameIndex::from_paths(const std::vector<std::string>& rel_paths) {
    GameIndex g;
    for (const std::string& p : rel_paths) g.add(p);
    return g;
}

GameIndex GameIndex::scan(const fs::path& usrdir) {
    GameIndex g;
    g.root_ = usrdir;
    std::error_code ec;
    // Follows directory links: a game folder may be built from directory junctions to the disc copy (the PT-BR
    // pack's ptbr-game folder links every folder it does not change), and those folders are the game's too.
    // Read only; the game's folders hold no links back up, so this cannot loop.
    const auto opts = fs::directory_options::skip_permission_denied | fs::directory_options::follow_directory_symlink;
    for (fs::recursive_directory_iterator it(usrdir, opts, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (!it->is_regular_file(e2)) continue;
        g.add(generic_relative(it->path(), usrdir));
    }
    return g;
}

bool GameIndex::game_opens(const std::string& relIn) const {
    const std::string rel = ascii_lower(relIn);
    const size_t slash = rel.find('/');
    if (slash == std::string::npos) return true;
    const std::string top = rel.substr(0, slash);
    // (a folder the disc may lack can still be one the game looks in: the fixed list counts too)
    if (!one_of(top, kGameFolders) && !tops_.count(top)) return false;
    if (paths_.empty() || paths_.count(rel)) return true;
    return endings_.count(last_ending(rel.substr(rel.rfind('/') + 1))) != 0;
}

// -------------------------------------------------------------------------------------------------------- classify

namespace {

// A file the game could open by name but would not use, and why (mostly only with the game's file list).
const char* unread_code(const std::string& low, const GameIndex* game) {
    // With the game folder unknown, one case is still certain: the menu textures are only ever opened as menu.tpf.dcx.
    if (!game || game->empty()) return low == "menu/menu.tpf" ? "uncompressed_copy" : nullptr;
    const std::string name = low.substr(low.rfind('/') + 1);
    // Evidence: a run of the game with the PC Remaster mod opened param/drawparam/*.parambnd.dcx and never the uncompressed
    // .parambnd or the loose *bank.param beside them, although the disc has both (docs/compatibility.md, "Files the game does not use").
    // The same holds for every file the disc has both plain and as .dcx: of 1,200 files seen opened, not one was the plain form
    // (docs/compatibility.md section 19). Whether the mod brings the .dcx itself is the caller's question.
    if (!ends_with(low, ".dcx") && opens_only_compressed(low) && game->has_path(low + ".dcx") && game->has_path(low)) return "uncompressed_copy";
    if (ends_with(low, ".parambnd") && game->has_path(low + ".dcx")) return "uncompressed_copy";
    if (ends_with(low, ".param") && starts_with(low, "param/drawparam/")) return "loose_param";
    if (game->has_path(low)) return nullptr;
    // A language folder of the European disc, on a disc that has no such language: the program never opens it
    // (Soulbrandt docs/132: the European disc differs by the program and these language files).
    for (const char* top : {"msg/", "menu/", "font/"}) {
        if (!starts_with(low, top)) continue;
        const std::string rest = low.substr(std::string(top).size());
        for (const char* lang : {"french", "german", "italian", "spanish", "uk_english", "korean", "tchinese"}) {
            if (!starts_with(rest, (std::string(lang) + "/").c_str())) continue;
            const std::string msg = std::string("msg/") + lang + "/";
            if (!game->has_path(msg + "item.msgbnd.dcx") && !game->has_path(msg + "menu.msgbnd.dcx")) return "other_language";
        }
    }
    for (const char* e : {".prev", ".bak", ".old", ".orig", ".backup", ".bkp", "~"})
        if (ends_with(name, e)) return "backup_copy";
    return nullptr;
}

// A file of the mod and the disc's file of the same name, byte for byte.
bool same_as_disc(const fs::path& mine, const GameIndex& game, const std::string& rel) {
    if (game.root().empty()) return false;
    std::error_code ec;
    const fs::path disc = game.root() / path_from_utf8(rel);
    const auto size = fs::file_size(disc, ec);
    if (ec || fs::file_size(mine, ec) != size || ec) return false;
    const auto a = read_text_file(mine, 256ull << 20), b = read_text_file(disc, 256ull << 20);
    return a.ok() && b.ok() && a.value() == b.value();
}

void note_unread(ModInfo& m, const char* code, const std::string& rel) {
    static const struct { const char* code; const char* en; const char* pt; } kReasons[] = {
        {"other_language", "a language folder your disc does not have (it is the European disc's); the game never opens it", "pasta de um idioma que o seu disco n\xC3\xA3" "o tem (\xC3\xA9 do disco europeu); o jogo nunca abre"},
        {"backup_copy", "an editor's backup copy", "c\xC3\xB3pia de seguran\xC3\xA7" "a do editor"},
        {"uncompressed_copy", "the game opens the compressed .dcx of this file, not this uncompressed copy", "o jogo abre o .dcx (compactado) deste arquivo, n\xC3\xA3" "o esta c\xC3\xB3pia sem compactar"},
        {"uncompressed_only", "the game opens only the compressed .dcx of this file, which the mod does not have", "o jogo abre s\xC3\xB3 o .dcx (compactado) deste arquivo, e o mod n\xC3\xA3" "o traz"},
        {"loose_param", "the game reads the draw parameters from the .parambnd.dcx files, not these loose files", "o jogo l\xC3\xAA" " os par\xC3\xA2" "metros de luz e n\xC3\xA9" "voa dos arquivos .parambnd.dcx, n\xC3\xA3" "o destes arquivos soltos"},
    };
    ++m.unread_files;
    for (UnreadGroup& g : m.unread)
        if (g.code == code) {
            ++g.count;
            if (g.samples.size() < kSamples) g.samples.push_back(rel);
            return;
        }
    for (const auto& r : kReasons)
        if (std::string(r.code) == code) {
            UnreadGroup g;
            g.code = code;
            g.reason = r.en;
            g.reason_pt = r.pt;
            g.count = 1;
            g.samples.push_back(rel);
            m.unread.push_back(std::move(g));
        }
}

// A file the game never opens: it is in a folder the game does not have, or ends in a way none of its files do.
bool unused_file(const std::string& low, const GameIndex* game) {
    const size_t slash = low.find('/');
    if (slash == std::string::npos) return false;   // beside the game's folders: counted (as gameplay)
    if (low == "soulbrandt/areas.toml") return false;   // docs/143 4f: the game reads it, in the folder beside chr, map and sfx
    const GameIndex none;
    const GameIndex& g = game ? *game : none;
    if (one_of(low.substr(0, slash), kGameFolders) && !is_gameplay_file(low)) return false;   // look-only files are never "unused"
    return !g.game_opens(low);
}

void set_problem(ModInfo& m, Problem p, std::string reason) {
    m.problem = p;
    m.reason = std::move(reason);
}

// Lower-case paths below the mod's folder of the program and patch files (they are not the game's files).
using Skip = std::set<std::string>;

std::string first_lines(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::string text(600, '\0');
    f.read(text.data(), std::streamsize(text.size()));
    text.resize(size_t(f.gcount()));
    std::string out;
    for (char c : text) out += (c == '\r' || c == '\n' || c == '\t') ? ' ' : c;
    while (!out.empty() && out.back() == ' ') out.pop_back();
    if (out.size() > 400) out.resize(400);
    while (!out.empty() && !is_valid_utf8(out)) out.pop_back();   // never cut a character in half
    return out;
}

// The changed program, program patch files and the game's own derived files (docs/143 4c and 4g):
//   - a program (EBOOT.BIN, xdelta, bsdiff) at the top of the mod's folder or one folder down (not in a game folder);
//   - a patch file (patch.yml, *_patch.yml, soulbrandt_eboot_patch.yml) and soulbrandt_eboot_problem.txt at the top of
//     the mod's folder or beside the game's folders (the top of the content root).
void scan_extras(ModInfo& m, const std::string& root_rel, Skip& skip) {
    std::vector<std::string> programs;
    std::string problem_rel;
    auto note = [&](const fs::path& full, const std::string& rel_mod, bool program_ok, bool patch_ok) {
        const std::string name = ascii_lower(path_to_utf8(full.filename()));
        const std::string low = ascii_lower(rel_mod);
        if (skip.count(low)) return;
        if (program_ok && is_program_file_name(name)) {
            skip.insert(low);
            programs.push_back(rel_mod);
        } else if (patch_ok && is_patch_file_name(name)) {
            skip.insert(low);
            m.patch_files.push_back(rel_mod);
            if (name == kProgramPatchFile) m.program_patched = true;
        } else if (patch_ok && name == kProgramProblemFile) {
            skip.insert(low);
            problem_rel = rel_mod;
            m.program_problem = first_lines(full);
            if (m.program_problem.empty()) m.program_problem = "(no reason given)";
        }
    };
    auto files_in = [&](const fs::path& dir, const std::string& prefix, bool program_ok, bool patch_ok) {
        std::error_code ec;
        for (fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code e2;
            if (!it->is_regular_file(e2)) continue;
            note(it->path(), prefix + path_to_utf8(it->path().filename()), program_ok, patch_ok);
        }
    };
    files_in(m.folder, "", true, true);
    for (const std::string& d : subfolder_names(m.folder)) {
        if (is_backup_folder_name(d) || is_game_folder(ascii_lower(d))) continue;
        files_in(m.folder / path_from_utf8(d), d + "/", true, d == root_rel);
    }
    if (!root_rel.empty() && root_rel.find('/') != std::string::npos) files_in(m.folder / path_from_utf8(root_rel), root_rel + "/", false, true);
    if (!programs.empty()) {
        std::sort(programs.begin(), programs.end(), [](const std::string& a, const std::string& b) {
            const auto da = std::count(a.begin(), a.end(), '/'), db = std::count(b.begin(), b.end(), '/');
            return da != db ? da < db : a < b;
        });
        m.program_file = programs.front();
        add_feature(m, "program");
    }
    if (!m.patch_files.empty()) {
        std::sort(m.patch_files.begin(), m.patch_files.end());
        add_feature(m, "patches");
    }
    // These change the game's program or run native code: gameplay (docs/143 4c, 4g, 8). Say which files.
    for (const std::string& f : programs)
        if (m.gameplay_samples.size() < kSamples) m.gameplay_samples.push_back(f);
    for (const std::string& f : m.patch_files)
        if (m.gameplay_samples.size() < kSamples) m.gameplay_samples.push_back(f);
    if (!programs.empty() || !m.patch_files.empty()) m.kind = Kind::Gameplay;
}

bool is_plugin_name(const std::string& low) { return ends_with(low, ".dll") || ends_with(low, ".so"); }

// The mod's whole folder holds nothing but notes, program / patch files and plugins (a "program only" or "plugin only" mod).
bool only_extras(const ModInfo& m, const Skip& skip) {
    bool any = !skip.empty();
    std::error_code ec;
    for (fs::recursive_directory_iterator it(m.folder, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (!it->is_regular_file(e2)) continue;
        const std::string rel = generic_relative(it->path(), m.folder);
        const std::string low = ascii_lower(rel);
        const std::string name = ascii_lower(path_to_utf8(it->path().filename()));
        if (is_junk_file(low, name) || is_note_file(low) || is_root_metadata(low) || skip.count(low)) continue;
        if (is_plugin_name(name)) {
            any = true;
            continue;
        }
        return false;
    }
    return any;
}

void walk(ModInfo& m, const ScanOptions& opt, const Skip& skip) {
    const std::string prefix = m.root_rel.empty() ? std::string() : ascii_lower(m.root_rel) + "/";
    std::error_code ec;
    for (fs::recursive_directory_iterator it(m.root, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (!it->is_regular_file(e2)) continue;
        const std::string rel = generic_relative(it->path(), m.root);
        const std::string low = ascii_lower(rel);
        const std::string name = ascii_lower(path_to_utf8(it->path().filename()));
        if (low == "desmm-merged.json") add_feature(m, "desmm_merge");   // the manager's own combined mod
        if (is_junk_file(low, name) || is_note_file(low) || is_root_metadata(low)) continue;   // the mod's notes and pictures: not the game's files
        if (skip.count(prefix + low)) continue;                      // program and patch files: counted as such, not as the game's files
        const bool top = low.find('/') == std::string::npos;
        // A native plugin: found outside the game's folders (a .dll in `movie/` is the mod's own business).
        if (is_plugin_name(name) && (top || !is_game_folder(low.substr(0, low.find('/'))))) {
            m.plugins.push_back((m.root_rel.empty() ? std::string() : m.root_rel + "/") + rel);
            add_feature(m, "plugin");
            m.kind = Kind::Gameplay;   // a plugin that loads keeps the session offline (docs/143 section 8)
            if (m.gameplay_samples.size() < kSamples) m.gameplay_samples.push_back(rel);
            continue;
        }
        if (top && is_program_file_name(name)) add_feature(m, "program_unread");   // setup reads programs at the top of the mod's folder or one folder down only
        if (m.files + m.unused_files >= opt.max_files) {
            set_problem(m, Problem::TooManyFiles, "It has more than 200,000 files, far more than the game itself has.");
            return;
        }
        if (unused_file(low, opt.game)) {
            if (m.unused_samples.size() < kSamples) m.unused_samples.push_back(rel);
            ++m.unused_files;
            continue;
        }
        ++m.files;
        if (const char* why = unread_code(low, opt.game)) {
            std::error_code e3;
            const bool alone = std::string_view(why) == "uncompressed_copy" && !fs::exists(path_from_utf8(path_to_utf8(it->path()) + ".dcx"), e3) &&
                               !(opt.game && same_as_disc(it->path(), *opt.game, rel));
            if (alone) m.needs_compressed.push_back(rel);
            note_unread(m, alone ? "uncompressed_only" : why, rel);
        }
        if (opt.collect_files) m.file_list.push_back({rel});
        const std::string area = top ? std::string("(top)") : low.substr(0, low.find('/'));
        if (std::find(m.areas.begin(), m.areas.end(), area) == m.areas.end()) m.areas.push_back(area);
        if (starts_with(low, "sound/") && is_audio_ending(low)) add_feature(m, "open_audio");
        if (starts_with(low, "movie/") && ends_with(low, ".webm")) add_feature(m, "open_movie");
        if (low == "soulbrandt/areas.toml" || (starts_with(low, "map/") && names_new_world(low))) add_feature(m, "new_world");
        if (is_gameplay_file(low)) {
            m.kind = Kind::Gameplay;
            if (m.gameplay_samples.size() < kSamples) m.gameplay_samples.push_back(rel);
        }
        if (m.locked_samples.size() < kSamples && locked_file(it->path(), low)) m.locked_samples.push_back(rel);
    }
    std::sort(m.areas.begin(), m.areas.end());
    if (!m.usable()) return;
    const bool extras = !m.program_file.empty() || !m.patch_files.empty() || !m.plugins.empty();
    if (m.files == 0 && m.unused_files > 0 && !extras) {
        set_problem(m, Problem::NoGameFiles,
                    "The game never opens any of its files (" + join(m.unused_samples, ", ") + (m.unused_files > m.unused_samples.size() ? ", ..." : "") +
                        "): they are not where the game's own files are.");
    } else if (m.files == 0 && !extras) {
        set_problem(m, Problem::Empty, "There are no files in it.");
    } else if (!m.needs_compressed.empty() && m.needs_compressed.size() == m.files && !extras) {
        set_problem(m, Problem::FixIt, "The game never opens its files as they are (" + join(m.needs_compressed, ", ") +
                                           "): it opens only their compressed .dcx form. Fix it makes that from the mod's own files.");
    } else if (!m.locked_samples.empty()) {
        set_problem(m, Problem::Locked, "Some of its files are locked, like the files on the game disc. Setup unlocks the game's own files, but not a mod's, so the game cannot read these.");
    }
    // A changed program is usable once the game's Fix it has turned it into a patch file (docs/143 4g).
    if (m.usable() && !m.program_file.empty() && !m.program_patched) {
        if (!m.program_problem.empty())
            set_problem(m, Problem::ProgramFailed, "Soulbrandt read the mod's changed program (" + m.program_file + ") and could not use it: " + m.program_problem);
        else
            set_problem(m, Problem::Program,
                        "It carries a changed program (" + m.program_file + "). Soulbrandt keeps what it changes as a patch file once its Mods window's Fix it has read it.");
    }
}

// Where each loose file goes, from the game's own files; or why that cannot be decided.
void plan_loose(ModInfo& m, const GameIndex& game, const Skip& skip) {
    m.moves.clear();
    const auto& by_name = game.by_name();
    if (by_name.empty()) return;
    std::vector<Move> moves;
    std::map<std::string, std::string> targets;   // lower target -> source
    std::string why;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(m.folder, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end && why.empty(); it.increment(ec)) {
        std::error_code e2;
        if (!it->is_regular_file(e2)) continue;
        const std::string rel = generic_relative(it->path(), m.folder);
        const std::string low = ascii_lower(rel);
        const std::string name = ascii_lower(path_to_utf8(it->path().filename()));
        if (is_junk_file(low, name) || is_note_file(low) || skip.count(low) || is_plugin_name(name)) continue;
        if (moves.size() >= 1000) {
            why = "it has more than 1,000 files";
            break;
        }
        auto f = by_name.find(name);
        if (f == by_name.end()) {
            why = rel + " is not one of the game's files";
            break;
        }
        // The game's path whose folders match most of the folders the mod's file is in, from the name up.
        const std::vector<std::string> mine = split_slash(low);
        std::string best;
        size_t best_score = 0;
        bool tie = false;
        for (const std::string& p : f->second) {
            const std::vector<std::string> theirs = split_slash(ascii_lower(p));
            size_t score = 0;
            while (score < mine.size() && score < theirs.size() && mine[mine.size() - 1 - score] == theirs[theirs.size() - 1 - score]) ++score;
            if (score > best_score) { best = p; best_score = score; tie = false; }
            else if (score == best_score) tie = true;
        }
        if (tie || best.empty()) {
            why = rel + " could go in more than one place";
            break;
        }
        auto [at, added] = targets.emplace(ascii_lower(best), rel);
        if (!added) {
            why = "two of its files go to " + best + " (" + at->second + " and " + rel + "). Most likely one of them is a copy of the game's own file, kept to undo the mod: move that one out of the mod's folder";
            break;
        }
        moves.push_back({rel, best});
    }
    if (!why.empty()) {
        m.reason = std::string(kNoGameFolders) + " Its files cannot be put in place: " + why + ".";
        return;
    }
    if (moves.empty()) return;
    m.moves = std::move(moves);
    set_problem(m, Problem::FixIt, "Its files are not in the right folders yet, but the game's own files show where each one goes.");
}

}  // namespace

ModInfo classify_mod(const fs::path& folder, const ScanOptions& opt) {
    ModInfo m;
    m.name = path_to_utf8(folder.filename());
    m.folder = folder;
    if (m.name.find('|') != std::string::npos) {
        set_problem(m, Problem::Name, "Its folder's name has a '|' in it. The list of mods that are on uses '|' between names.");
        return m;
    }
    const RootSearch rs = find_content_roots(subdirs_on_disk(folder));
    if (rs.candidates.size() > 1) {
        m.variants = rs.candidates;
        set_problem(m, Problem::TwoVersions,
                    "It holds two versions or options of the mod (" + rs.candidates[0] + " and " + rs.candidates[1] + "), and the game can only use one.");
        return m;
    }
    Skip skip;
    if (rs.loose || rs.candidates.empty()) {
        scan_extras(m, "", skip);
        if (only_extras(m, skip)) {   // a mod that is only a patch file, a changed program or a plugin
            m.root = folder;
            walk(m, opt, skip);
            return m;
        }
        m.kind = Kind::Gameplay;   // unknown files count as gameplay until they are put in place and read again
        set_problem(m, Problem::NoGameFiles, kNoGameFolders);
        if (opt.game && !opt.game->empty()) plan_loose(m, *opt.game, skip);
        return m;
    }
    m.root_rel = rs.candidates.front();
    m.root = m.root_rel.empty() ? folder : folder / path_from_utf8(m.root_rel);
    scan_extras(m, m.root_rel, skip);
    walk(m, opt, skip);
    return m;
}

Status apply_fix(const ModInfo& mod) {
    const bool moves = mod.problem == Problem::FixIt && !mod.moves.empty();
    if (!moves && mod.needs_compressed.empty())
        return make_error(ErrorCode::InvalidArgument, mod.name, "\"" + mod.name + "\" has nothing to fix.", "");
    std::error_code ec;
    for (const std::string& rel : mod.needs_compressed) {
        const fs::path plain = mod.root / path_from_utf8(rel), dcx = mod.root / path_from_utf8(rel + ".dcx");
        if (!path_inside(mod.folder, plain) || !path_inside(mod.folder, dcx))
            return make_error(ErrorCode::InvalidArgument, rel, "A file would be written outside the mod's folder.", "");
        auto bytes = read_text_file(plain, 256ull << 20);
        if (!bytes.ok()) return bytes.error();
        if (bytes->compare(0, 4, std::string("DCX\0", 4)) == 0)
            return make_error(ErrorCode::InvalidArgument, rel, rel + " is already compressed under the uncompressed name.", "Rename it to end in .dcx.");
        if (auto st = write_file_atomic(dcx, dcx_encode_edge(bytes.value())); !st.ok()) return st;
    }
    if (!moves) return ok_status();
    // Check everything first so a refusal changes nothing.
    for (const Move& mv : mod.moves) {
        const fs::path to = mod.folder / path_from_utf8(mv.to);
        if (!path_inside(mod.folder, to) || !path_inside(mod.folder, mod.folder / path_from_utf8(mv.from)))
            return make_error(ErrorCode::InvalidArgument, mv.to, "A file would move outside the mod's folder.", "");
        if (fs::exists(to, ec)) return make_error(ErrorCode::AlreadyExists, mv.to, mv.to + " is there already.", "Remove the copy and try again.");
    }
    for (const Move& mv : mod.moves) {
        const fs::path from = mod.folder / path_from_utf8(mv.from), to = mod.folder / path_from_utf8(mv.to);
        fs::create_directories(to.parent_path(), ec);
        if (auto st = rename_retry(from, to); !st.ok()) return st;
        // The folders it leaves empty, up to the mod's folder.
        for (fs::path d = from.parent_path(); d != mod.folder && path_inside(mod.folder, d); d = d.parent_path()) {
            std::error_code e2;
            if (!fs::is_empty(d, e2) || e2) break;
            fs::remove(d, e2);
        }
    }
    return ok_status();
}

}  // namespace desmm
