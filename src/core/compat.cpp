// SPDX-License-Identifier: MIT
#include "desmm/rpcs3_patch.hpp"
#include "desmm/compat.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <regex>
#include <set>

#include "desmm/classify.hpp"
#include "desmm/convert.hpp"
#include "desmm/delta.hpp"
#include "desmm/json.hpp"
#include "desmm/roots.hpp"
#include "desmm/util.hpp"

namespace fs = std::filesystem;

namespace desmm {

// --------------------------------------------------------------------------------------------------- vocabulary

const char* compat_kind_code(CompatKind k) {
    switch (k) {
        case CompatKind::DesPatcher: return "despatcher";
        case CompatKind::CopyList: return "copy_list";
        case CompatKind::MenuTextures: return "menu_textures";
        case CompatKind::Difference: return "difference";
        case CompatKind::ExternalProgram: return "external_program";
        case CompatKind::ReshadePreset: return "reshade_preset";
        case CompatKind::DllInjector: return "dll_injector";
        case CompatKind::CheatTable: return "cheat_table";
        case CompatKind::UnpackedSource: return "unpacked_source";
        case CompatKind::SaveData: return "save_data";
        case CompatKind::Ps3Package: return "ps3_package";
        case CompatKind::Rpcs3Config: return "rpcs3_config";
        case CompatKind::Rpcs3Patch: return "rpcs3_patch";
        case CompatKind::OtherRegion: return "other_region";
        case CompatKind::Ps5Remake: return "ps5_remake";
        case CompatKind::DataPatch: return "data_patch";
        case CompatKind::LockedFiles: return "locked_files";
    }
    return "";
}

const char* compat_action_code(CompatAction a) {
    switch (a) {
        case CompatAction::Info: return "info";
        case CompatAction::Warn: return "warn";
        case CompatAction::Convert: return "convert";
        case CompatAction::Block: return "block";
    }
    return "";
}

const char* confidence_code(Confidence c) {
    switch (c) {
        case Confidence::Low: return "low";
        case Confidence::Medium: return "medium";
        case Confidence::High: return "high";
    }
    return "";
}

const CompatFinding* CompatReport::find(CompatKind k) const {
    for (const CompatFinding& f : findings)
        if (f.kind == k) return &f;
    return nullptr;
}

std::string CompatReport::headline_pt() const { return findings.empty() ? std::string() : findings.front().message_pt; }

// --------------------------------------------------------------------------------------------------- helpers

namespace {

bool ends_with(const std::string& s, const char* tail) {
    const size_t n = std::strlen(tail);
    return s.size() >= n && s.compare(s.size() - n, n, tail) == 0;
}
bool contains(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

std::string base_of(const std::string& low_rel) {
    const size_t i = low_rel.rfind('/');
    return i == std::string::npos ? low_rel : low_rel.substr(i + 1);
}
std::string ext_of(const std::string& low_name) {
    const size_t i = low_name.rfind('.');
    return i == std::string::npos ? std::string() : low_name.substr(i);
}
std::vector<std::string> segments(const std::string& low_rel) {
    std::vector<std::string> out;
    size_t pos = 0;
    while (pos < low_rel.size()) {
        size_t i = low_rel.find('/', pos);
        if (i == std::string::npos) i = low_rel.size();
        if (i > pos) out.push_back(low_rel.substr(pos, i - pos));
        pos = i + 1;
    }
    return out;
}

bool is_junk_path(const std::string& low) {
    return low.rfind("__macosx/", 0) == 0 || contains(low, "/__macosx/") || base_of(low) == ".ds_store" || base_of(low) == "thumbs.db" || base_of(low) == "desktop.ini";
}

// PS3 title ids look like BLUS30443, BLES00932, BCJS30022, BCAS20071.
std::set<std::string> title_ids_in(const std::string& text) {
    static const std::regex re(R"((?:^|[^A-Za-z0-9])(B[LC][A-Z]{2}[0-9]{5})(?![A-Za-z0-9]))", std::regex::icase);
    std::set<std::string> out;
    for (auto it = std::sregex_iterator(text.begin(), text.end(), re); it != std::sregex_iterator(); ++it) {
        std::string id = (*it)[1].str();
        std::transform(id.begin(), id.end(), id.begin(), [](unsigned char c) { return char(std::toupper(c)); });
        out.insert(id);
    }
    return out;
}

// PARAM.SFO: header "\0PSF", version, key table start, data table start, entry count; 16-byte entries.
struct Sfo {
    bool ok = false;
    std::map<std::string, std::string> text;
};
Sfo parse_sfo(const std::string& d) {
    Sfo s;
    auto u16 = [&](size_t o) { return o + 2 <= d.size() ? uint32_t(uint8_t(d[o])) | (uint32_t(uint8_t(d[o + 1])) << 8) : 0u; };
    auto u32 = [&](size_t o) { return o + 4 <= d.size() ? u16(o) | (u16(o + 2) << 16) : 0u; };
    if (d.size() < 20 || std::memcmp(d.data(), "\0PSF", 4) != 0) return s;
    const uint32_t keys = u32(8), data = u32(12), n = u32(16);
    if (n > 512 || keys >= d.size() || data >= d.size()) return s;
    for (uint32_t i = 0; i < n; ++i) {
        const size_t e = 20 + size_t(i) * 16;
        if (e + 16 > d.size()) break;
        const uint32_t koff = u16(e), fmt = u16(e + 2), len = u32(e + 4), doff = u32(e + 12);
        if (keys + koff >= d.size()) continue;
        const std::string key(d.c_str() + keys + koff, strnlen(d.c_str() + keys + koff, d.size() - keys - koff));
        if ((fmt == 0x0204 || fmt == 0x0004) && data + doff < d.size()) {
            const size_t room = std::min<size_t>(len, d.size() - data - doff);
            s.text[key] = std::string(d.c_str() + data + doff, strnlen(d.c_str() + data + doff, room));
        }
    }
    s.ok = true;
    return s;
}

bool looks_like_reshade_ini(const std::string& t, bool* strong) {
    // a preset: "Techniques=..." plus sections named after effect files ("[Name.fx]"); the program's own config has [GENERAL] and EffectSearchPaths
    const bool tech = contains(t, "Techniques=") || contains(t, "TechniqueSorting=");
    // a "[Name.fx]" section; found by hand: the text is the package's, and a long line makes a regular expression throw
    bool fxsec = false;
    const std::string low = ascii_lower(t);
    for (size_t at = low.find(".fx]"); at != std::string::npos && !fxsec; at = low.find(".fx]", at + 1)) {
        size_t i = at;
        while (i > 0 && at - i < 200 && low[i - 1] != '[' && low[i - 1] != ']' && low[i - 1] != '\n' && low[i - 1] != '\r') --i;
        fxsec = i > 0 && i < at && low[i - 1] == '[';
    }
    *strong = tech && fxsec;
    return tech || fxsec || contains(t, "EffectSearchPaths=") || contains(t, "PreprocessorDefinitions=");
}

void add_evidence(CompatFinding& f, const std::string& e) {
    if (f.evidence.size() < 6 && std::find(f.evidence.begin(), f.evidence.end(), e) == f.evidence.end()) f.evidence.push_back(e);
}

CompatFinding make(CompatKind k, CompatAction a, Confidence c, std::string reason, std::string pt, std::string button, bool ext) {
    CompatFinding f;
    f.kind = k;
    f.action = a;
    f.confidence = c;
    f.code = compat_kind_code(k);
    f.reason = std::move(reason);
    f.message_pt = std::move(pt);
    f.button_pt = std::move(button);
    f.needs_external_program = ext;
    return f;
}

void finish(CompatReport& r) {
    // one finding per kind: the stronger action, then the higher confidence
    std::vector<CompatFinding> uniq;
    for (CompatFinding& f : r.findings) {
        auto it = std::find_if(uniq.begin(), uniq.end(), [&](const CompatFinding& u) { return u.kind == f.kind; });
        if (it == uniq.end()) uniq.push_back(f);
        else if (f.action > it->action || (f.action == it->action && f.confidence > it->confidence)) {
            for (const std::string& e : it->evidence) add_evidence(f, e);
            *it = f;
        } else {
            for (const std::string& e : f.evidence) add_evidence(*it, e);
        }
    }
    std::stable_sort(uniq.begin(), uniq.end(), [](const CompatFinding& a, const CompatFinding& b) {
        if (a.action != b.action) return a.action > b.action;
        return a.confidence > b.confidence;
    });
    r.findings = std::move(uniq);
    r.needs_external_program = r.convertible = r.ps5 = r.ps5_maybe = false;
    r.worst = CompatAction::Info;
    for (const CompatFinding& f : r.findings) {
        if (f.action > r.worst) r.worst = f.action;
        if (f.needs_external_program && f.action != CompatAction::Info) r.needs_external_program = true;
        if (f.action == CompatAction::Convert) r.convertible = true;
        if (f.kind == CompatKind::Ps5Remake) (f.confidence >= Confidence::Medium ? r.ps5 : r.ps5_maybe) = true;
    }
}

}  // namespace

// --------------------------------------------------------------------------------------------------- probes

std::vector<std::string> compat_probe_paths(const std::vector<CompatFile>& files) {
    std::vector<std::string> out;
    for (const CompatFile& f : files) {
        const std::string low = ascii_lower(f.rel);
        const std::string b = base_of(low);
        if (f.size > compat_probe_limit() || is_junk_path(low)) continue;
        const bool want = low == kDeltaManifest || b == "data.json" || b == "param.sfo" || b == "patch.yml" || ends_with(b, "_patch.yml") || (ends_with(b, ".yml") && low.find("patches/") != std::string::npos) || ends_with(b, ".ini") || b == "readme.txt" || (b.compare(0, 8, "filelist") == 0 && ends_with(b, ".txt"));
        if (want && out.size() < 40) out.push_back(f.rel);
    }
    return out;
}

// --------------------------------------------------------------------------------------------------- the file analysis

namespace {

struct Listing {
    std::vector<std::string> rel, low;   // parallel
};

bool valid_dmp_json(const std::string& text) {
    auto js = Json::parse(text);
    if (!js.ok() || !js->is_object()) return false;
    const Json* h = js->get("hashes");
    if (!h || !h->is_object() || h->object.empty()) return false;
    for (const auto& [k, v] : h->object) {
        if (k.empty() || k.size() > 2 || !v.is_string() || v.string.size() != 64) return false;
        if (!std::all_of(k.begin(), k.end(), [](unsigned char c) { return std::isdigit(c) != 0; })) return false;
    }
    return true;
}

// DeSPatcher's second layout: data.json has "files": { "<dir>": { "<file>": [sha256 before, sha256 after] } } and the patches are "<dir>---<file>.patch".
bool valid_dmp_json_v2(const std::string& text) {
    auto js = Json::parse(text);
    if (!js.ok() || !js->is_object()) return false;
    const Json* f = js->get("files");
    if (!f || !f->is_object() || f->object.empty()) return false;
    auto hex64 = [](const Json& v) {
        return v.is_string() && v.string.size() == 64 && std::all_of(v.string.begin(), v.string.end(), [](unsigned char c) { return std::isxdigit(c) != 0; });
    };
    for (const auto& [dir, files] : f->object) {
        if (dir.empty() || !files.is_object() || files.object.empty()) return false;
        for (const auto& [name, pair] : files.object)
            if (name.empty() || !pair.is_array() || pair.array.size() != 2 || !hex64(pair.array[0]) || !hex64(pair.array[1])) return false;
    }
    return true;
}

}  // namespace

CompatReport analyze_compat(const CompatInput& in) {
    CompatReport rep;
    Listing L;
    for (const CompatFile& f : in.files) {
        std::string low = ascii_lower(f.rel);
        if (is_junk_path(low)) continue;
        L.rel.push_back(f.rel);
        L.low.push_back(std::move(low));
    }
    auto probe = [&](const std::string& rel) -> const std::string* {
        auto it = in.probes.find(rel);
        return it == in.probes.end() ? nullptr : &it->second;
    };

    // does the package have game-shaped content? (a USRDIR, or any of the game's folders within five levels)
    {
        std::vector<std::string> not_programs;
        for (const std::string& r : L.rel) {
            const std::string e = ext_of(base_of(ascii_lower(r)));
            // a ".mod" file is a renamed original that a script swaps in: the game opens none of them
            if (e != ".exe" && e != ".dll" && e != ".bat" && e != ".cmd" && e != ".msi" && e != ".mod") not_programs.push_back(r);
        }
        RootSearch rs = find_content_roots(subdirs_from_paths(not_programs));
        rep.has_game_files = !rs.loose && !rs.candidates.empty();
        // a package that carries param/text definitions (.paramdef, .tdf) is an editing tool: the game-shaped files in it are the tool's own data
        bool tool_defs = false, has_program = false;
        for (const std::string& l : L.low) {
            const std::string e = ext_of(base_of(l));
            if (e == ".paramdef" || e == ".tdf") tool_defs = true;
            if (e == ".exe" || e == ".bat" || e == ".cmd") has_program = true;
        }
        if (tool_defs && has_program) rep.has_game_files = false;
    }

    // --- a package of the PS5 game: its own folders and ids, and nothing laid out like the PS3 game's files ---
    if (!rep.has_game_files) {
        static const std::regex ps5_file(R"((^|/)sce_sys/|ppsa\d{5}|\.ffpkg$|kytyps5|(^|[^a-z0-9])ps5([^a-z0-9]|$))");
        for (size_t i = 0; i < L.low.size(); ++i) {
            if (!std::regex_search(L.low[i], ps5_file)) continue;
            CompatFinding f = make(CompatKind::Ps5Remake, CompatAction::Block, Confidence::High, "The files are the PS5 game's (" + L.rel[i] + "), and none of them is laid out like the PS3 game's.",
                                   "Os arquivos deste mod são do jogo de PS5: nenhum deles serve no jogo de PS3, que é o que o Soulbrandt roda.", "Abrir página do mod", false);
            add_evidence(f, L.rel[i]);
            rep.findings.push_back(std::move(f));
            break;
        }
    }

    // --- DeSPatcher: data.json with "hashes" + mNN.patch beside it (+ DeSPatcher.exe) ---
    bool despatcher = false;
    {
        std::set<std::string> dirs_with_patches;
        static const std::regex patch_name(R"(^m[0-9]{2}\.patch$)");
        static const std::regex patch_name_v2(R"(^[^/]+---[^/]+\.patch$)");
        for (size_t i = 0; i < L.low.size(); ++i) {
            const std::string b = base_of(L.low[i]);
            if (std::regex_match(b, patch_name) || std::regex_match(b, patch_name_v2)) {
                const size_t s = L.low[i].rfind('/');
                dirs_with_patches.insert(s == std::string::npos ? std::string() : L.low[i].substr(0, s));
            }
        }
        std::vector<std::string> variants;
        bool exe_present = false;
        std::string exe_name;
        for (size_t i = 0; i < L.low.size(); ++i) {
            const std::string b = base_of(L.low[i]);
            if (b == "despatcher.exe" || b == "despatcher.py") {
                exe_present = true;
                exe_name = L.rel[i];
            }
            if (b != "data.json") continue;
            const size_t s = L.low[i].rfind('/');
            const std::string dir = s == std::string::npos ? std::string() : L.low[i].substr(0, s);
            if (!dirs_with_patches.count(dir)) continue;
            const std::string* txt = probe(L.rel[i]);
            if (txt && !valid_dmp_json(*txt) && !valid_dmp_json_v2(*txt)) continue;   // unreadable or not a DeSPatcher layout
            variants.push_back(dir.empty() ? std::string(".") : dir);
        }
        if (!variants.empty() || (exe_present && !dirs_with_patches.empty())) {
            despatcher = true;
            const bool strong = !variants.empty();
            CompatFinding f = make(CompatKind::DesPatcher, strong ? CompatAction::Convert : CompatAction::Block, exe_present && strong ? Confidence::High : Confidence::Medium,
                                   "A DeSPatcher package: data.json with SHA-256 'hashes', mNN.patch diff-match-patch patches" + std::string(exe_present ? ", and the DeSPatcher program" : "") +
                                       ". It changes the player's script/mNN.luabnd.dcx.sdat files; nothing in it is laid out like the game's files.",
                                   strong ? "Este mod foi feito para o programa DeSPatcher, que o Soulbrandt não usa. O Mod Manager faz a adaptação na instalação, sem rodar o programa."
                                          : "Este mod foi feito para o programa DeSPatcher, que o Soulbrandt não usa, e não dá para montá-lo aqui.",
                                   strong ? "" : "Abrir página do mod", true);
            if (exe_present) add_evidence(f, exe_name);
            for (const std::string& v : variants) add_evidence(f, v == "." ? "data.json" : v + "/data.json");
            rep.findings.push_back(std::move(f));
        }
    }

    // --- a list of copies (filelist-*.txt + *.mod, with a .bat that would run it): built by the manager, the script is never run ---
    bool copy_list_part = false;
    {
        bool has_bat = false, has_mod = false, has_list = false;
        std::vector<std::string> names;
        for (size_t i = 0; i < L.low.size(); ++i) {
            const std::string b = base_of(L.low[i]);
            names.push_back(L.rel[i]);
            has_bat |= ext_of(b) == ".bat";
            has_mod |= ext_of(b) == ".mod";
            has_list |= b.compare(0, 8, "filelist") == 0 && ext_of(b) == ".txt";
        }
        if (has_bat && has_mod && has_list) {
            const std::string list = find_copy_list(names, in.probes);
            if (!list.empty() && !rep.has_game_files) {
                copy_list_part = true;
                CompatFinding f;
                f.kind = CompatKind::CopyList;
                f.action = CompatAction::Convert;
                f.confidence = Confidence::High;
                f.needs_external_program = true;
                f.reason = "A package that a script installs by copying the player's own files under new names (a filelist-*.txt and *.mod files). The manager does the copies itself.";
                f.message_pt = "Este mod vem como um script que copia arquivos do seu jogo. O Mod Manager faz essas c\xC3\xB3pias na instala\xC3\xA7\xC3\xA3o, sem rodar o script.";
                add_evidence(f, list);
                rep.findings.push_back(std::move(f));
            }
        }
    }

    // --- a difference package: the manager's own format, built from the player's files ---
    if (auto it = in.probes.find(kDeltaManifest); it != in.probes.end() && (parse_delta_manifest(it->second).ok() || it->second.find("desmm-difference") != std::string::npos)) {   // a broken one is refused by the build
        CompatFinding f;
        f.kind = CompatKind::Difference;
        f.code = compat_kind_code(f.kind);
        f.action = CompatAction::Convert;
        f.confidence = Confidence::High;
        f.reason = "A difference package: only the author's changes. The manager builds the mod from your own game files.";
        f.message_pt = "Este pacote traz s\xC3\xB3 as mudan\xC3\xA7" "as do autor. O Mod Manager monta o mod com os arquivos do seu jogo.";
        add_evidence(f, kDeltaManifest);
        rep.findings.push_back(std::move(f));
    }

    // --- menu texture templates applied by a .bat (keyboard and mouse icons): built by the manager, the script is never run ---
    bool menu_part = false;
    if (const std::string templates = find_menu_templates(L.rel); !templates.empty() && !rep.has_game_files) {
        menu_part = true;
        CompatFinding f;
        f.kind = CompatKind::MenuTextures;
        f.code = compat_kind_code(f.kind);
        f.action = CompatAction::Convert;
        f.confidence = Confidence::High;
        f.needs_external_program = true;
        f.reason = "A script that puts menu textures into the game's pack. The manager does that itself, without the script and without the keyboard key icons.";
        f.message_pt = "Este mod vem como um script que altera as texturas dos menus. O Mod Manager faz a adapta\xC3\xA7\xC3\xA3o na instala\xC3\xA7\xC3\xA3o, sem rodar o script.";
        add_evidence(f, templates);
        rep.findings.push_back(std::move(f));
    }

    // --- per file rules ---
    bool patch_odd = false;
    CompatFinding exe_f, reshade_f, dll_f, cheat_f, unpacked_f, pkg_f, cfg_f, save_f, patch_f, region_f;
    bool exe_has = false, reshade_has = false, dll_has = false, cheat_has = false, unpacked_has = false, pkg_has = false, cfg_has = false, save_has = false, patch_has = false;
    bool exe_installer_name = false, reshade_strong = false;
    std::set<std::string> other_ids;
    Confidence region_conf = Confidence::Low;
    std::string region_why;
    bool own_id_seen = false;

    static const std::set<std::string> proxy_dlls = {"dxgi.dll", "d3d9.dll", "d3d10.dll", "d3d11.dll", "d3d12.dll", "opengl32.dll", "dinput8.dll", "dinput.dll", "version.dll",
                                                     "winmm.dll", "xinput1_3.dll", "xinput1_4.dll", "xinput9_1_0.dll", "dsound.dll", "wininet.dll", "d3dcompiler_47.dll"};
    static const std::set<std::string> program_exts = {".exe", ".bat", ".cmd", ".msi", ".ps1", ".vbs", ".jar", ".py", ".com", ".scr"};

    for (size_t i = 0; i < L.low.size(); ++i) {
        const std::string& low = L.low[i];
        const std::string& rel = L.rel[i];
        const std::string b = base_of(low);
        const std::string e = ext_of(b);
        const std::vector<std::string> segs = segments(low);

        if (despatcher && (b == "despatcher.exe" || b == "despatcher.py")) continue;

        if (program_exts.count(e)) {
            if (b == "reshade64.dll") continue;
            if (contains(b, "reshade")) {
                dll_has = true;
                add_evidence(dll_f, rel);
                continue;
            }
            if (!despatcher) {
                exe_has = true;
                add_evidence(exe_f, rel);
                for (const char* w : {"setup", "install", "patch", "loader", "inject", "launcher", "unpack", "tool"})
                    if (contains(b, w)) exe_installer_name = true;
            }
            continue;
        }
        if (e == ".dll") {
            if (b == "reshade64.dll" || b == "reshade32.dll" || contains(b, "reshade")) {
                dll_has = true;
                add_evidence(dll_f, rel);
            } else if (proxy_dlls.count(b)) {
                // a game folder's own file is never one of these; a mod's dxgi.dll is a proxy library
                dll_has = true;
                add_evidence(dll_f, rel);
            }
            continue;
        }
        if (e == ".fx" || e == ".fxh") {
            reshade_has = true;
            add_evidence(reshade_f, rel);
            continue;
        }
        if (std::find(segs.begin(), segs.end(), "reshade-shaders") != segs.end() || std::find(segs.begin(), segs.end(), "reshade-presets") != segs.end()) {
            reshade_has = true;
            add_evidence(reshade_f, rel);
        }
        if (e == ".ini") {
            if (const std::string* t = probe(rel)) {
                bool strong = false;
                if (looks_like_reshade_ini(*t, &strong)) {
                    reshade_has = true;
                    reshade_strong = reshade_strong || strong;
                    add_evidence(reshade_f, rel);
                }
            }
        }
        if (e == ".ct" || e == ".cetrainer") {
            cheat_has = true;
            add_evidence(cheat_f, rel);
        }
        if (e == ".pkg" || e == ".rap" || e == ".rif") {
            pkg_has = true;
            add_evidence(pkg_f, rel);
        }
        if (b == "param.pfd") {
            save_has = true;
            add_evidence(save_f, rel);
        }
        if (b == "param.sfo") {
            if (const std::string* t = probe(rel)) {
                const Sfo s = parse_sfo(*t);
                if (s.ok) {
                    auto cat = s.text.find("CATEGORY");
                    if (cat != s.text.end() && cat->second == "SD") {
                        save_has = true;
                        add_evidence(save_f, rel + " (CATEGORY SD)");
                    }
                    auto id = s.text.find("TITLE_ID");
                    if (id != s.text.end() && !id->second.empty()) {
                        if (id->second == in.game_title_id) own_id_seen = true;
                        else {
                            other_ids.insert(id->second);
                            region_conf = Confidence::High;
                            region_why = rel + " names " + id->second;
                        }
                    }
                }
            }
        }
        if (b == "config.yml" || (ends_with(b, ".yml") && b.rfind("config_", 0) == 0) || b == "games.yml" || b == "gui_settings.ini" || b == "rpcs3.exe" ||
            std::find(segs.begin(), segs.end(), "custom_configs") != segs.end() || std::find(segs.begin(), segs.end(), "input_configs") != segs.end() ||
            std::find(segs.begin(), segs.end(), "dev_hdd1") != segs.end()) {
            cfg_has = true;
            add_evidence(cfg_f, rel);
        }
        bool odd_patch_name = false;   // an RPCS3 patch whose file name does not end in patch.yml (patches/<name>_<TITLEID>.yml)
        if (ends_with(b, ".yml") && b != "patch.yml" && !ends_with(b, "_patch.yml") && segs.size() >= 2 && segs[segs.size() - 2] == "patches") {
            const std::string* t = probe(rel);
            odd_patch_name = t ? (contains(*t, "PPU-") || contains(*t, "Patch Version")) : !title_ids_in(b).empty();
        }
        if (b == "patch.yml" || ends_with(b, "_patch.yml") || odd_patch_name) {
            if (odd_patch_name) patch_odd = true;
            patch_has = true;
            add_evidence(patch_f, rel);
            if (const std::string* t = probe(rel)) {
                for (const std::string& id : title_ids_in(*t)) {
                    if (id == in.game_title_id) own_id_seen = true;
                    else other_ids.insert(id);
                }
                if (!other_ids.empty() && region_conf < Confidence::Medium) {
                    region_conf = Confidence::Medium;
                    region_why = rel + " lists only other versions";
                }
            }
        }
        // unpacked editing-tool output: Yabber writes "<name>-yabber-<kind>.xml" or "_yabber-<kind>.xml" inside each unpacked folder
        if (contains(b, "-yabber-") || contains(b, "_yabber-")) {
            if (ends_with(b, ".xml")) {
                unpacked_has = true;
                add_evidence(unpacked_f, rel);
            }
        }
        // title ids in folder names: a copy of a save folder or of another region's tree
        for (const std::string& s : segs)
            for (const std::string& id : title_ids_in(s)) {
                if (id == in.game_title_id) own_id_seen = true;
                else {
                    other_ids.insert(id);
                    if (region_conf < Confidence::Low) region_conf = Confidence::Low;
                    if (region_why.empty()) region_why = rel + " is inside a folder named " + id;
                }
            }
        // language folders of another region ("msg/eu_english"): the US disc has msg/na_english (read from the game's own files)
        if (segs.size() >= 3 && segs[segs.size() - 3] == "msg" && segs[segs.size() - 2].size() > 3 && segs[segs.size() - 2][2] == '_' && segs[segs.size() - 2].rfind("na_", 0) != 0) {
            other_ids.insert("(other region's msg folder)");
            if (region_conf < Confidence::Medium) {
                region_conf = Confidence::Medium;
                region_why = rel + " is in a language folder the US disc does not have";
            }
        }
    }

    if (exe_has && patch_has) {   // an RPCS3 patch with its author's build scripts (tools/*.py): the patch is the mod
        bool only_scripts = true;
        for (const std::string& ev : exe_f.evidence)
            if (ext_of(base_of(ascii_lower(ev))) != ".py") only_scripts = false;
        if (only_scripts) exe_has = false;
    }
    if (copy_list_part) exe_has = false;   // its .bat is what the manager does in its place
    if (menu_part) exe_has = false;
    if (exe_has) {
        const bool block = !rep.has_game_files;
        CompatFinding f = exe_f;
        f.kind = CompatKind::ExternalProgram;
        f.action = block ? CompatAction::Block : CompatAction::Warn;
        f.confidence = (block || exe_installer_name) ? Confidence::High : Confidence::Medium;
        f.code = compat_kind_code(f.kind);
        f.needs_external_program = true;
        f.reason = block ? "The package is a program or installer and has no files laid out like the game's. The manager never runs a mod's programs."
                         : "The package has game files and also a program; the manager installs the files and never runs the program.";
        f.message_pt = block ? "O arquivo é um programa para rodar no PC, fora do jogo, e não arquivos prontos do jogo. Por segurança, o Mod Manager não executa programas que vêm em mods."
                             : "Este mod traz um programa junto dos arquivos. O Mod Manager instala só os arquivos e nunca executa o programa.";
        f.button_pt = block ? "Abrir página do mod" : "";
        rep.findings.push_back(std::move(f));
    }
    if (dll_has) {
        CompatFinding f = dll_f;
        f.kind = CompatKind::DllInjector;
        f.code = compat_kind_code(f.kind);
        f.action = CompatAction::Block;
        f.confidence = Confidence::Medium;
        f.needs_external_program = true;
        f.reason = "A DLL that is ReShade itself or is named like a Windows library (a proxy that the game would load instead of the system's). Soulbrandt loads plugins only from its own profile and with the player's permission.";
        f.message_pt = "Este mod traz o ReShade ou outra DLL que se injeta no jogo. O Soulbrandt não carrega isso como mod, e o Mod Manager não instala programas de terceiros.";
        f.button_pt = "Abrir página do mod";
        rep.findings.push_back(std::move(f));
    }
    if (reshade_has) {
        CompatFinding f = reshade_f;
        f.kind = CompatKind::ReshadePreset;
        f.code = compat_kind_code(f.kind);
        f.action = rep.has_game_files ? CompatAction::Warn : CompatAction::Block;
        f.confidence = reshade_strong ? Confidence::High : Confidence::Medium;
        f.needs_external_program = true;
        f.reason = "A ReShade preset or effect files. ReShade is a separate program injected into the game; Soulbrandt reads neither a preset nor shaders from a mod folder.";
        f.message_pt = "Isto é um preset do ReShade. O ReShade é um programa separado que você instala por conta própria; o Soulbrandt não lê esse arquivo.";
        f.button_pt = "Como usar o ReShade";
        rep.findings.push_back(std::move(f));
    }
    if (cheat_has) {
        CompatFinding f = cheat_f;
        f.kind = CompatKind::CheatTable;
        f.code = compat_kind_code(f.kind);
        f.action = CompatAction::Block;
        f.confidence = Confidence::Medium;
        f.needs_external_program = true;
        f.reason = "A Cheat Engine table or trainer: it edits the memory of a running program from outside.";
        f.message_pt = "Isto é uma tabela do Cheat Engine, que mexe no jogo por fora. Não é um mod do Soulbrandt.";
        f.button_pt = "Abrir página do mod";
        rep.findings.push_back(std::move(f));
    }
    if (unpacked_has) {
        CompatFinding f = unpacked_f;
        f.kind = CompatKind::UnpackedSource;
        f.code = compat_kind_code(f.kind);
        f.action = CompatAction::Block;
        f.confidence = Confidence::Medium;
        f.needs_external_program = true;
        f.reason = "Folders unpacked by an editing tool (Yabber's -yabber-*.xml files): the mod was not packed back into the game's archive format.";
        f.message_pt = "Os arquivos deste mod estão desempacotados (saída de uma ferramenta de edição). O Soulbrandt precisa deles empacotados como no jogo.";
        f.button_pt = "Abrir página do mod";
        rep.findings.push_back(std::move(f));
    }
    if (save_has) {
        CompatFinding f = save_f;
        f.kind = CompatKind::SaveData;
        f.code = compat_kind_code(f.kind);
        f.action = CompatAction::Block;
        f.confidence = save_f.evidence.size() && contains(save_f.evidence.front(), "CATEGORY SD") ? Confidence::High : Confidence::Medium;
        f.reason = "A PS3 save (PARAM.SFO of category SD / PARAM.PFD). A save is not a mod and is not read from the mods folder.";
        f.message_pt = "Isto é um save de PS3, não um mod. O Mod Manager não instala saves.";
        f.button_pt = "Abrir página do mod";
        rep.findings.push_back(std::move(f));
    }
    if (pkg_has) {
        CompatFinding f = pkg_f;
        f.kind = CompatKind::Ps3Package;
        f.code = compat_kind_code(f.kind);
        f.action = CompatAction::Block;
        f.confidence = Confidence::Medium;
        f.needs_external_program = true;
        f.reason = "A PS3 package or licence (.pkg, .rap, .rif): installed by a console or an emulator, not by Soulbrandt.";
        f.message_pt = "Este arquivo é um pacote de PS3 (.pkg/.rap), instalado pelo console ou pelo emulador. Não serve para o Soulbrandt.";
        f.button_pt = "Abrir página do mod";
        rep.findings.push_back(std::move(f));
    }
    if (cfg_has) {
        CompatFinding f = cfg_f;
        f.kind = CompatKind::Rpcs3Config;
        f.code = compat_kind_code(f.kind);
        f.action = CompatAction::Warn;
        f.confidence = Confidence::Medium;
        f.reason = "RPCS3 settings files (config.yml, custom_configs/...). They configure the emulator and do nothing in Soulbrandt.";
        f.message_pt = "Há arquivos de configuração do emulador RPCS3. Eles não fazem nada no Soulbrandt.";
        rep.findings.push_back(std::move(f));
    }
    if (patch_has) {
        CompatFinding f = patch_f;
        f.kind = CompatKind::Rpcs3Patch;
        f.code = compat_kind_code(f.kind);
        f.action = CompatAction::Info;
        f.confidence = Confidence::High;
        f.reason = "An RPCS3 patch file. Soulbrandt 0.2.2 reads it at start and applies the patches made for the disc: data at once, code by building the game again (docs/143 4c).";
        f.message_pt = patch_odd ? "Traz um patch do RPCS3 (arquivo .yml). O Soulbrandt s\xC3\xB3 l\xC3\xAA os nomes patch.yml ou terminados em _patch.yml, e aplica ao abrir o jogo (um que precisa de c\xC3\xB3" "digo novo, code cave, fica de fora); o mod fica s\xC3\xB3 para jogo offline."
                                 : "Traz um patch de programa (patch.yml). O Soulbrandt aplica sozinho ao abrir o jogo; o mod fica s\xC3\xB3 para jogo offline.";
        // what the file itself shows: a patch that needs new code of its own is left out, whole
        size_t ours = 0, caves = 0;
        std::string left;
        bool roll = false;
        for (const std::string& rel : L.rel) {
            const std::string* t = probe(rel);
            if (!t || !ends_with(ascii_lower(rel), ".yml")) continue;
            for (const PatchSummary& p : summarize_rpcs3_patch(*t, in.game_title_id)) {
                if (!p.for_this_disc) continue;
                ++ours;
                if (p.cave) {
                    ++caves;
                    left += (left.empty() ? "" : ", ") + p.name;
                    if (ascii_lower(p.name).find("omnidirectional roll") != std::string::npos) roll = true;
                }
            }
        }
        if (caves) {
            // nothing else in the download and every patch for this disc needs a code cave: installing it would change nothing
            const bool nothing = caves == ours && !rep.has_game_files && !dll_has;
            f.action = nothing ? CompatAction::Block : CompatAction::Warn;
            if (nothing) f.button_pt = "Abrir p\xC3\xA1gina do mod";
            f.reason += " Needs new code (a code cave), which Soulbrandt leaves out: " + left + ".";
            f.message_pt = caves < ours ? "S\xC3\xB3 parte deste patch se aplica: o Soulbrandt deixa de fora o que precisa de c\xC3\xB3" "digo novo (" + left + ")."
                                        : "O Soulbrandt n\xC3\xA3o aplica este patch: ele precisa de c\xC3\xB3" "digo novo (code cave).";
            if (nothing) {
                f.reason += " There is nothing else in the download, so it would change nothing.";
                f.message_pt += " Como n\xC3\xA3o h\xC3\xA1 mais nada no pacote, ele n\xC3\xA3o mudaria nada no jogo.";
            }
            if (roll)
                f.message_pt += " Voc\xC3\xAA j\xC3\xA1 tem isso no pr\xC3\xB3prio Soulbrandt: Settings > Controls > Roll toward the stick (ligado por padr\xC3\xA3o).";
        }
        rep.findings.push_back(std::move(f));
    }
    if (!other_ids.empty() && !own_id_seen) {
        CompatFinding f;
        std::string ids;
        for (const std::string& s : other_ids) ids += (ids.empty() ? "" : ", ") + s;
        f = make(CompatKind::OtherRegion, CompatAction::Warn, region_conf,
                 "The package names another version of the game (" + ids + ") and not " + in.game_title_id + ": " + region_why + ".",
                 "Este mod parece ser para outra versão do jogo (" + ids + "). Pode não funcionar na sua (" + in.game_title_id + ").", "", false);
        add_evidence(f, region_why);
        rep.findings.push_back(std::move(f));
    }

    // what Nexus says, if the caller passed it: adds hints, never overrides file evidence
    if (!in.meta.empty()) {
        CompatReport m = analyze_compat_meta(in.meta);
        for (CompatFinding& f : m.findings)
            if (!std::any_of(rep.findings.begin(), rep.findings.end(), [&](const CompatFinding& x) { return x.kind == f.kind; })) rep.findings.push_back(f);
    }
    finish(rep);
    return rep;
}

// --------------------------------------------------------------------------------------------------- folders

CompatReport analyze_compat_folder(const fs::path& folder, const CompatMeta* meta, const std::string& title_id) {
    CompatInput in;
    in.game_title_id = title_id;
    if (meta) in.meta = *meta;
    std::error_code ec;
    size_t count = 0;
    for (auto it = fs::recursive_directory_iterator(folder, fs::directory_options::skip_permission_denied, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (!it->is_regular_file(ec) || it.depth() > 12) continue;
        if (++count > 50000) break;
        CompatFile f;
        f.rel = generic_relative(it->path(), folder);
        f.size = it->file_size(ec);
        in.files.push_back(std::move(f));
    }
    for (const std::string& rel : compat_probe_paths(in.files)) {
        std::ifstream s(folder / path_from_utf8(rel), std::ios::binary);
        std::string buf(compat_probe_limit(), '\0');
        s.read(buf.data(), std::streamsize(buf.size()));
        buf.resize(size_t(s.gcount()));
        in.probes[rel] = std::move(buf);
    }
    return analyze_compat(in);
}

// --------------------------------------------------------------------------------------------------- before the download

CompatReport analyze_compat_meta(const CompatMeta& m) {
    CompatReport rep;
    const std::string name = ascii_lower(m.name), summary = ascii_lower(m.summary), desc = ascii_lower(m.description), cat = ascii_lower(m.category);
    std::string files;
    for (const std::string& f : m.file_names) files += ascii_lower(f) + "\n";
    const std::string head = name + "\n" + files + "\n" + cat;   // strong places: the title, the archive names, the category
    const std::string text = summary + "\n" + desc;

    // DeSPatcher
    {
        const bool strong = contains(head, "despatcher");
        const bool weak = contains(text, "despatcher");
        if (strong || weak) {
            CompatFinding f = make(CompatKind::DesPatcher, CompatAction::Warn, strong ? Confidence::High : Confidence::Medium,
                                   "This mod seems to be made for the DeSPatcher program, which Soulbrandt does not use. The Mod Manager tries to adapt it when you install it.",
                                   "Este mod parece ser feito para o programa DeSPatcher, que o Soulbrandt não usa. O Mod Manager tenta fazer a adaptação na instalação.",
                                   "", true);
            add_evidence(f, strong ? "name, file names or category mention DeSPatcher" : "the description mentions DeSPatcher");
            rep.findings.push_back(std::move(f));
        }
    }
    // installers: the file itself is an .exe or .msi
    for (const std::string& f0 : m.file_names) {
        const std::string f = ascii_lower(f0);
        if (ends_with(f, ".exe") || ends_with(f, ".msi")) {
            CompatFinding f2 = make(CompatKind::ExternalProgram, CompatAction::Block, Confidence::High, "The download is itself a program or installer (" + f0 + ").",
                                    "Este download é um programa (instalador). O Mod Manager não executa programas de mods.", "Abrir página do mod", true);
            add_evidence(f2, f0);
            rep.findings.push_back(std::move(f2));
            break;
        }
    }
    if (!contains(head, "despatcher") && (contains(text, "run the exe") || contains(text, "run the installer") || contains(text, "run the .exe") || contains(text, "run setup") || contains(text, "installer.exe") ||
                                          contains(text, "execute o instalador") || contains(text, "run the patcher"))) {
        CompatFinding f = make(CompatKind::ExternalProgram, CompatAction::Warn, Confidence::Low, "The description tells the reader to run a program.",
                               "A página manda rodar um programa. Pode não funcionar pelo Mod Manager.", "Ver detalhes", true);
        add_evidence(f, "description: run a program");
        rep.findings.push_back(std::move(f));
    }
    // ReShade
    if (contains(head, "reshade") || contains(head, "preset")) {
        CompatFinding f = make(CompatKind::ReshadePreset, CompatAction::Warn, contains(head, "reshade") ? Confidence::Medium : Confidence::Low,
                               "The page names ReShade or a preset.", "Parece ser um preset do ReShade, que precisa do programa ReShade instalado por você.", "Como usar o ReShade", true);
        add_evidence(f, "name or file names mention ReShade/preset");
        rep.findings.push_back(std::move(f));
    } else if (contains(text, "reshade")) {
        CompatFinding f = make(CompatKind::ReshadePreset, CompatAction::Info, Confidence::Low, "The description mentions ReShade.", "A página fala do ReShade; pode precisar do programa.", "", true);
        add_evidence(f, "description mentions ReShade");
        rep.findings.push_back(std::move(f));
    }
    // PS5 remake
    {
        // one space for any run of them: the patterns below repeat over spaces, and a very long run makes them throw
        auto squeezed = [](const std::string& in) {
            std::string out;
            for (char c : in) {
                const bool gap = c == ' ' || (c >= '\t' && c <= '\r');
                if (!gap) out.push_back(c);
                else if (!out.empty() && out.back() != ' ') out.push_back(' ');
            }
            return out;
        };
        // This Nexus section is the PS3 game's, and most mods that name the remake bring something FROM it (icons, music, screens): the word
        // alone says nothing. A page that names the PS3, RPCS3 or Soulbrandt is for this game, whatever else it says.
        const std::string all = squeezed(name + "\n" + cat + "\n" + text);
        static const std::regex ps3_word(R"(\bps ?3\b|\bplaystation ?3\b|rpcs3|soulbrandt|soul brand|\bbl[ue]s ?\d{5}\b)");
        // tools for the remake itself (a PS5 emulator, a trainer, cheats for it), or a page that says "only"
        static const std::regex for_ps5(R"(kytyps5|shadps5|regaliant|\bppsa\d{5}|\b(cheats?|cheat table|trainer|save ?games?)\b[^.\n]{0,40}\bfor\b[^.\n]{0,40}\b(remake|ps ?5)\b|\b(only|exclusively) (for|on|works on|works with) (the )?(demon'?s? souls )?(remake|ps ?5)\b|\b(ps ?5|remake) (version )?only\b|(\bs\xC3\xB3|\bsomente|\bapenas) para o (remake|ps ?5)\b)");
        // "the drop rates from the PS5 remake": where a thing comes from, not what the mod is for
        static const std::regex comes_from(R"(\b(from|like|in|of|as|by|than) (the |a bit like the )?(bluepoint'?s |demon'?s? souls )?(ps ?5|playstation 5)( remake| version)?\b)");
        static const std::regex says_for(R"(\b(for|on|requires|needs) (the )?(demon'?s? souls )?(ps ?5|playstation 5)\b|\b(made|only|works?|working|compatible) (for|on|with) (the )?(demon'?s? souls )?remake\b)");
        static const std::regex in_title(R"(\bps ?5\b|\bplaystation 5\b)");
        const auto names_remake = [](const std::string& f) { return contains(f, "remake") || contains(f, "ps5"); };
        const bool ps3 = std::regex_search(all, ps3_word);
        const bool only_ps5 = !ps3 && std::regex_search(all, for_ps5);
        // "soul-values.7z" and, beside it, "soul-values-remake.7z": this one may be the remake's
        const bool odd_file = m.file_names.size() == 1 && names_remake(ascii_lower(m.file_names[0])) && !names_remake(name) &&
                              std::any_of(m.other_files.begin(), m.other_files.end(), [&](const std::string& f) { return !names_remake(ascii_lower(f)); });
        if (only_ps5 || odd_file || (!ps3 && (std::regex_search(all, says_for) || std::regex_search(std::regex_replace(squeezed(name), comes_from, " "), in_title)))) {
            CompatFinding f = make(CompatKind::Ps5Remake, CompatAction::Warn, only_ps5 ? Confidence::High : Confidence::Low,
                                   only_ps5   ? "The page says this mod is for the PS5 remake and never names the PS3. Soulbrandt runs the PS3 game."
                                   : odd_file ? "By its name, this file may be for the PS5 remake. Check the page before installing."
                                              : "The page mentions the PS5 remake. Check that the mod is for the PS3 game.",
                                   only_ps5   ? "A página diz que este mod é para o remake de PS5 e não cita o PS3. O Soulbrandt roda o jogo de PS3."
                                   : odd_file ? "Pelo nome, este arquivo pode ser para o remake de PS5. Confira na página antes de instalar."
                                              : "A página fala do remake de PS5. Confira se o mod é para o jogo de PS3.",
                                   "Abrir página do mod", false);
            add_evidence(f, only_ps5 ? "the page is about the PS5 game" : odd_file ? "file name" : "names the PS5");
            rep.findings.push_back(std::move(f));
        }
    }
    // RPCS3 only
    if (contains(text, "rpcs3") && !contains(text, "soulbrandt") && !contains(text, "soul brand")) {
        CompatFinding f = make(CompatKind::Rpcs3Config, CompatAction::Info, Confidence::Low, "The description is about RPCS3 and never names Soulbrandt.",
                               "A página só fala do emulador RPCS3. O mod pode não ter sido testado no Soulbrandt.", "", false);
        add_evidence(f, "description names RPCS3 only");
        rep.findings.push_back(std::move(f));
    }
    // other region
    {
        std::set<std::string> ids = title_ids_in(m.name + "\n" + m.summary + "\n" + m.description + "\n" + files);
        ids.erase("BLUS30443");
        if (!ids.empty()) {
            std::string s;
            for (const std::string& i : ids) s += (s.empty() ? "" : ", ") + i;
            CompatFinding f = make(CompatKind::OtherRegion, CompatAction::Warn, Confidence::Low, "The page names another version of the game (" + s + ").",
                                   "A página fala de outra versão do jogo (" + s + "). Confira se serve para a sua.", "", false);
            add_evidence(f, s);
            rep.findings.push_back(std::move(f));
        }
    }
    finish(rep);
    return rep;
}

void merge_compat(CompatReport& into, const CompatReport& other) {
    for (const CompatFinding& f : other.findings) into.findings.push_back(f);
    const bool gf = into.has_game_files || other.has_game_files;
    finish(into);
    into.has_game_files = gf;
}

}  // namespace desmm
