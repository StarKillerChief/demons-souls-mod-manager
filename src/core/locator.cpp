// SPDX-License-Identifier: MIT
// Ports the lookup rules of the earlier Python tools (soulbrandt_mods.py, ptbr_soulbrandt.py) and docs/143 section 2a
// of Soulbrandt: data = data\ beside the program when portable.txt is there; else %APPDATA%\DemonsSoulsRecomp\DemonsSouls
// when an earlier version left anything there; else the one data folder %LOCALAPPDATA%\Soulbrandt (0.2.1, docs/164).
#include "desmm/locator.hpp"

#include <algorithm>

#include "desmm/platform.hpp"
#include "desmm/util.hpp"

namespace fs = std::filesystem;

namespace desmm {
namespace {

bool is_file(const fs::path& p) {
    std::error_code ec;
    return fs::is_regular_file(p, ec);
}
bool is_dir(const fs::path& p) {
    std::error_code ec;
    return fs::is_directory(p, ec);
}

std::string trim(std::string s) {
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) s.pop_back();
    size_t a = 0;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t')) ++a;
    return s.substr(a);
}

// "key=value" lines of a small text file (BOM allowed, '#' comments).
std::string read_key(const fs::path& file, const std::string& key) {
    auto text = read_text_file(file, 1 << 20);
    if (!text.ok()) return {};
    std::string s = text.value();
    if (s.compare(0, 3, "\xEF\xBB\xBF") == 0) s.erase(0, 3);
    size_t pos = 0;
    while (pos <= s.size()) {
        size_t nl = s.find('\n', pos);
        std::string line = trim(s.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos));
        pos = nl == std::string::npos ? s.size() + 1 : nl + 1;
        if (line.empty() || line[0] == '#') continue;
        if (line.compare(0, key.size() + 1, key + "=") == 0) return trim(line.substr(key.size() + 1));
    }
    return {};
}

bool has_exe(const fs::path& dir, const std::string& exe) { return is_file(dir / exe); }

// The program file's name: setup/release-info.txt says (exe=), else Soulbrandt.exe.
std::string exe_name_in(const fs::path& dir) {
    std::string n = read_key(dir / "setup" / "release-info.txt", "exe");
    if (!n.empty() && n.find_first_of("/\\") == std::string::npos) return n;
    return "Soulbrandt.exe";
}

bool has_ready(const fs::path& setup_data) { return is_file(setup_data / "setup" / "ready.txt"); }

// The folder exists and has something in it (Soulbrandt's setup_folder.hpp holds_anything).
bool holds_anything(const fs::path& dir) {
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return false;
    fs::directory_iterator it(dir, ec);
    return !ec && it != fs::directory_iterator();
}

// Setup's work or a choice of folder is in it: a build (setup/ready.txt), part of one (setup/journal.json), or
// setup-folder.txt (Soulbrandt's setup_shared_folder).
bool holds_setup_or_choice(const fs::path& dir) {
    return has_ready(dir) || is_file(dir / "setup" / "journal.json") || is_file(dir / "setup-folder.txt");
}

// Soulbrandt's setup folder (where setup/ready.txt lives), as its setup_folder.hpp finds it (docs/164):
// the usual folder is data/setup-data in a portable install, else the earlier versions' shared folder
// (%LOCALAPPDATA%\DemonsSoulsRecomp) when setup's work or a choice is in it, else %LOCALAPPDATA%\Soulbrandt\setup-data;
// then the folder that <usual>/setup-folder.txt names, when there is one. A portable install that chose nothing and
// was built in the shared folder before keeps using it (Soulbrandt issue #364).
fs::path find_setup_dir(const fs::path& program, bool portable, const fs::path& local) {
    const fs::path old_shared = local / "DemonsSoulsRecomp";
    const fs::path shared = holds_setup_or_choice(old_shared) ? old_shared : local / "Soulbrandt" / "setup-data";
    fs::path usual = shared;
    if (portable) {
        usual = program / "data" / "setup-data";
        if (!holds_setup_or_choice(usual) && has_ready(shared)) return shared;
    }
    auto txt = read_text_file(usual / "setup-folder.txt", 1 << 16);
    if (txt.ok()) {
        std::string s = txt.value();
        if (s.compare(0, 3, "\xEF\xBB\xBF") == 0) s.erase(0, 3);
        size_t pos = 0;
        while (pos <= s.size()) {
            size_t nl = s.find('\n', pos);
            std::string line = trim(s.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos));
            pos = nl == std::string::npos ? s.size() + 1 : nl + 1;
            if (line.empty() || line[0] == '#') continue;
            fs::path named = path_from_utf8(line);
            if (named.is_relative()) named = usual / named;
            named = named.lexically_normal();
            return (has_ready(named) || !has_ready(usual)) ? named : usual;
        }
    }
    return usual;
}

}  // namespace

std::optional<std::vector<int>> parse_version_core(const std::string& version) {
    size_t i = 0;
    if (i < version.size() && (version[i] == 'v' || version[i] == 'V')) ++i;
    std::vector<int> parts;
    while (i < version.size() && version[i] >= '0' && version[i] <= '9') {
        int v = 0;
        while (i < version.size() && version[i] >= '0' && version[i] <= '9') {
            if (v < 100000000) v = v * 10 + (version[i] - '0');
            ++i;
        }
        parts.push_back(v);
        if (i < version.size() && version[i] == '.' && i + 1 < version.size() && version[i + 1] >= '0' && version[i + 1] <= '9') ++i;
        else break;
    }
    if (parts.empty()) return std::nullopt;
    while (parts.size() < 3) parts.push_back(0);
    return parts;
}

int compare_version_core(const std::string& a, const std::string& b) {
    auto pa = parse_version_core(a), pb = parse_version_core(b);
    if (!pa || !pb) return 0;
    const size_t n = std::max(pa->size(), pb->size());
    pa->resize(n, 0);
    pb->resize(n, 0);
    for (size_t i = 0; i < n; ++i)
        if ((*pa)[i] != (*pb)[i]) return (*pa)[i] < (*pb)[i] ? -1 : 1;
    return 0;
}

fs::path usrdir_of(const fs::path& folder) {
    if (folder.empty()) return {};
    const fs::path f = folder.lexically_normal();
    for (const fs::path& c : {f / "PS3_GAME" / "USRDIR", f / "USRDIR", f})
        if (is_dir(c / "font") && is_dir(c / "msg")) return c;
    return {};
}

Locations locate(const LocateOptions& o) {
    Locations L;
    auto env = [&](const char* n) { return o.use_environment ? env_get(n) : std::string(); };

    // --- the program -------------------------------------------------------------------------------------------------
    auto accept = [&](const fs::path& dir, const char* how, bool must_have_exe) {
        const std::string exe = exe_name_in(dir);
        if (must_have_exe && !has_exe(dir, exe)) return false;
        L.program_found = true;
        L.program_how = how;
        L.program_dir = dir;
        L.exe_name = exe;
        if (has_exe(dir, exe)) L.exe_path = dir / exe;
        return true;
    };
    L.program_how = "none";
    if (!o.program_dir.empty()) {
        accept(path_from_utf8(o.program_dir), "option", false);
    } else if (std::string e = env("DESMM_PROGRAM"); !e.empty()) {
        accept(path_from_utf8(e), "environment", false);
    }
    if (!L.program_found && o.probe_running_process) {
        if (auto p = running_process_path("Soulbrandt.exe")) accept(path_from_utf8(*p).parent_path(), "running", true);
    }
    if (!L.program_found && o.search_near_executable) {
        fs::path cand = this_executable_dir();
        for (int i = 0; i < 4 && !cand.empty(); ++i) {
            if (accept(cand, "near-executable", true)) break;
            if (cand == cand.parent_path()) break;
            cand = cand.parent_path();
        }
    }
    if (L.program_found) {
        L.portable = is_file(L.program_dir / "portable.txt");
        // The version, without running the program.
        std::string v = read_key(L.program_dir / "setup" / "release-info.txt", "version");
        if (!v.empty()) {
            L.version = v;
            L.version_how = "release-info";
        } else if (!L.exe_path.empty()) {
            v = exe_product_version(L.exe_path);
            if (!v.empty()) {
                L.version = v;
                L.version_how = "exe-resource";
            }
        }
        L.version_known = parse_version_core(L.version).has_value();
        L.mods_supported = L.version_known && compare_version_core(L.version, "0.2.0") >= 0;
    }

    // --- the folders ---------------------------------------------------------------------------------------------------
    std::string mods_override = !o.mods_dir.empty() ? o.mods_dir : env("DES_MODS_DIR");
    std::string data_override = !o.data_dir.empty() ? o.data_dir : env("DESMM_DATA");
    L.mods_dir_overridden = !mods_override.empty();
    if (!mods_override.empty()) L.mods_dir = path_from_utf8(mods_override);

    const fs::path roaming = path_from_utf8(!o.roaming_dir.empty() ? o.roaming_dir : appdata_dir());
    const fs::path local = path_from_utf8(!o.local_dir.empty() ? o.local_dir : local_appdata_dir());

    // The manager keeps its own files beside an overridden mods folder, so a test folder never touches the real data.
    if (!data_override.empty()) {
        L.data_dir = path_from_utf8(data_override);
        L.data_how = "option";
    } else if (L.mods_dir_overridden) {
        L.data_dir = L.mods_dir.lexically_normal();
        if (!L.data_dir.has_filename()) L.data_dir = L.data_dir.parent_path();
        L.data_dir = L.data_dir.parent_path();
        L.data_how = "beside-mods";
    } else if (L.program_found && L.portable) {
        L.data_dir = L.program_dir / "data";
        L.data_how = "portable";
    } else {
        // Soulbrandt's settings_folder (docs/164): the earlier versions' settings folder when it holds anything, else
        // the one data folder, %LOCALAPPDATA%\Soulbrandt. Nothing is moved, so the game keeps using the old one.
        const fs::path old = roaming / "DemonsSoulsRecomp" / "DemonsSouls";
        if (holds_anything(old)) {
            L.data_dir = old;
            L.data_how = "old";
        } else {
            L.data_dir = local / "Soulbrandt";
            L.data_how = "one";
        }
    }
    if (L.mods_dir.empty()) L.mods_dir = L.data_dir / "mods";
    L.profile_file = L.mods_dir / "soulbrandt.me3";
    if (std::string pf = env("DES_MODS_PROFILE"); !pf.empty() && is_file(path_from_utf8(pf))) L.profile_file = path_from_utf8(pf);
    L.plugins_allowed = L.data_dir / "plugins_allowed.txt";
    L.manager_dir = !o.manager_dir.empty() ? path_from_utf8(o.manager_dir) : L.data_dir / "mods-manager";

    // --- the game's own files (read only) --------------------------------------------------------------------------------
    if (!o.game_dir.empty()) {
        L.game_usrdir = usrdir_of(path_from_utf8(o.game_dir));
        if (!L.game_usrdir.empty()) L.game_how = "option";
    }
    if (L.game_usrdir.empty()) {
        if (std::string e = env("DESMM_GAME"); !e.empty()) {
            L.game_usrdir = usrdir_of(path_from_utf8(e));
            if (!L.game_usrdir.empty()) L.game_how = "environment";
        }
    }
    if (L.game_usrdir.empty() && L.program_found && (o.use_environment || L.portable)) {
        L.setup_dir = find_setup_dir(L.program_dir, L.portable, local);
        const std::string game = read_key(L.setup_dir / "setup" / "ready.txt", "game");
        if (!game.empty()) {
            fs::path g = path_from_utf8(game);
            if (g.is_relative()) g = L.setup_dir / g;
            L.game_usrdir = usrdir_of(g);
            if (!L.game_usrdir.empty()) L.game_how = "ready.txt";
        }
    }
    return L;
}

}  // namespace desmm
