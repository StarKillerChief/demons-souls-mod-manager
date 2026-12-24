// SPDX-License-Identifier: MIT
// No package reaches anything but its own folder in the mods folder. Everything here is in temporary folders that stand in for
// the manager's data, Soulbrandt, the game, the saves and the start-up folder.
#include <cstdlib>
#include <set>

#include "desmm/manager.hpp"
#include "desmm/platform.hpp"
#include "desmm/util.hpp"
#include "desmm/write_plan.hpp"
#include "helpers.hpp"
#include "testing.hpp"

using namespace desmm;
using th::Env;
using th::file;
namespace fs = std::filesystem;

namespace {

struct World {
    Env env;
    std::vector<fs::path> keep;
    World() {
        for (const char* p : {"program/Soulbrandt.exe", "program/setup/release-info.txt", "game/PS3_GAME/USRDIR/menu/menu.tpf", "savedata/BLUS30443/save.dat", "startup/nothing.lnk",
                              "mods-manager/nexus.key", "mods-manager/nexus-browser/Cookies"}) {
            th::write_file(env.root / p, std::string("sentinel ") + p);
            keep.push_back(env.root / p);
        }
    }
    ManagerOptions options() {
        ManagerOptions o = env.options();
        o.locate.game_dir = path_to_utf8(env.root / "game");
        o.locate.program_dir = path_to_utf8(env.root / "program");
        return o;
    }
    bool untouched() const {
        for (const fs::path& p : keep)
            if (th::read_file(p).rfind("sentinel ", 0) != 0) return false;
        return !fs::exists(env.root / "evil") && !fs::exists(env.root / "startup/evil") && !fs::exists(env.root / "mods-manager/evil");
    }
    fs::path zip(const std::string& name, const std::vector<th::ZEntry>& e) {
        const fs::path p = env.root / (name + ".zip");
        th::write_zip(p, e);
        return p;
    }
};

InstallRequest request(const fs::path& zip, const std::string& name = {}, bool replace = false) {
    InstallRequest rq;
    rq.archive = zip;
    rq.name = name;
    rq.replace = replace;
    return rq;
}

bool junction(const fs::path& link, const fs::path& target) {
    fs::create_directories(link.parent_path());
    fs::path l = link, t = target;
    const std::string cmd = "cmd /c mklink /J \"" + path_to_utf8(l.make_preferred()) + "\" \"" + path_to_utf8(t.make_preferred()) + "\" >nul 2>nul <nul";
    return std::system(cmd.c_str()) == 0 && is_reparse_point(link);
}

}  // namespace

TEST(safety_no_archive_path_reaches_outside_the_mods_own_folder) {
    World w;
    auto m = std::move(Manager::open(w.options()).value());
    const char* bad[] = {"../evil",          "menu/../../evil",     "../mods-manager/evil", "../startup/evil",   "/evil",       "C:/evil",        "\\\\server\\share\\evil",
                         "menu\\..\\evil",   "menu/a.tpf:stream",   "menu/NUL",             "menu/con.tpf",      "menu/COM1",   "menu/name.",     "menu/name ",
                         "MENU~1/a.tpf",     "menu/SAVEDA~1.DAT"};
    int i = 0;
    for (const char* path : bad) {
        const std::string name = "Bad" + std::to_string(i++);
        auto r = m->install_archive(request(w.zip(name, {file("menu/ok.tpf", "ok"), file(path, "evil")}), name));
        CHECK(!r.ok());
        CHECK(!fs::exists(w.env.mods() / name));
        CHECK(w.untouched());
    }
}

TEST(safety_a_folder_name_cannot_point_somewhere_else) {
    World w;
    auto m = std::move(Manager::open(w.options()).value());
    const fs::path zip = w.zip("m", {file("menu/ok.tpf", "ok")});
    for (const char* name : {"..", "../program", "a/b", "C:", "NUL", "PROGRA~1", "name.", ""}) {
        if (!*name) continue;
        CHECK(!m->install_archive(request(zip, name)).ok());
    }
    CHECK(w.untouched());
}

TEST(safety_an_update_never_writes_through_a_link_in_the_mods_folder) {
    World w;
    auto m = std::move(Manager::open(w.options()).value());
    CHECK(junction(w.env.mods() / "Linked", w.env.root / "program"));
    auto r = m->install_archive(request(w.zip("m", {file("menu/ok.tpf", "ok")}), "Linked", true));
    CHECK(!r.ok() && r.error().code == ErrorCode::ArchiveUnsafePath);
    CHECK(!fs::exists(w.env.root / "program/menu"));
    CHECK(w.untouched());
}

TEST(safety_the_check_on_what_was_unpacked_refuses_links_and_protected_places) {
    World w;
    const WriteScope scope{w.env.mods(), {w.env.manager(), w.env.root / "program"}};
    const fs::path built = w.env.root / "built";
    th::write_file(built / "menu/a.tpf", "a");
    CHECK_OK(check_mod_write(scope, "Fine", built));
    CHECK(junction(built / "param", w.env.root / "savedata"));
    CHECK(!check_mod_write(scope, "Linked inside", built).ok());
    // a mods folder shared with what must be kept: the mod may not take that folder's place
    const WriteScope odd{w.env.root.path(), {w.env.manager(), w.env.root / "program"}};
    CHECK(!check_mod_write(odd, "program", {}).ok());
    CHECK(!check_mod_write(odd, "Mods-Manager", {}).ok());
    CHECK(w.untouched());
}

TEST(safety_a_damaged_restore_point_cannot_move_anything_outside) {
    World w;
    auto m = std::move(Manager::open(w.options()).value());
    CHECK_OK(m->install_archive(request(w.zip("m", {file("menu/ok.tpf", "ok")}), "One")));
    auto point = m->create_restore_point("kept");
    CHECK_OK(point);
    CHECK_OK(m->uninstall("One"));
    const fs::path meta = w.env.manager() / "restore" / path_from_utf8(point->id) / "meta.json";
    std::string text = th::read_file(meta);
    const size_t at = text.find("\"One\"");
    CHECK(at != std::string::npos);
    text.replace(at, 5, "\"..\\\\evil\"");
    th::write_file(meta, text);
    (void)m->apply_restore_point(point->id);
    CHECK(!fs::exists(w.env.root / "evil"));
    CHECK(w.untouched());
}

// ------------------------------------------------------------------------------- what the programs talk to and load

namespace {

bool host_char(char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-'; }

// every host named in the sources: after "://", and string literals that are a host name and nothing else
std::set<std::string> hosts_in(const std::string& text) {
    std::set<std::string> out;
    const std::string low = ascii_lower(text);
    for (size_t at = low.find("://"); at != std::string::npos; at = low.find("://", at + 3)) {
        size_t end = at + 3;
        while (end < low.size() && host_char(low[end])) ++end;
        std::string h = low.substr(at + 3, end - at - 3);
        while (!h.empty() && h.back() == '.') h.pop_back();
        if (!h.empty()) out.insert(h);
    }
    for (size_t q = low.find('"'); q != std::string::npos; q = low.find('"', q + 1)) {
        size_t end = q + 1;
        while (end < low.size() && host_char(low[end])) ++end;
        if (end >= low.size() || low[end] != '"') continue;
        const std::string s = low.substr(q + 1, end - q - 1);
        for (const char* tld : {".com", ".net", ".org", ".io", ".gg", ".dev", ".app", ".br", ".me", ".xyz"}) {
            const std::string t = tld;
            if (s.size() > t.size() && s.compare(s.size() - t.size(), t.size(), t) == 0 && s.front() != '.') out.insert(s);
        }
    }
    return out;
}

}  // namespace

TEST(safety_the_sources_name_no_new_network_host) {
    // Adding a host here is a decision about where players' computers connect: say why in the commit.
    const std::set<std::string> allowed = {"api.github.com",  "github.com",          "api.nexusmods.com",           "sso.nexusmods.com", "www.nexusmods.com",
                                           "nexusmods.com",   "cf-files.nexusmods.com", "staticdelivery.nexusmods.com",
                                           // the Nexus download window (ui/nexus_window_logic): the sign-in page and Nexus's download servers (PRIVACY.md)
                                           "users.nexusmods.com", "nexus-cdn.com",
                                           // the pictures and videos of a mod's page (core/media, ui/video_player; PRIVACY.md)
                                           "raw.githubusercontent.com", "camo.githubusercontent.com", "user-images.githubusercontent.com", "private-user-images.githubusercontent.com",
                                           "i.ytimg.com", "www.youtube.com", "youtube.com", "www.youtube-nocookie.com", "youtube-nocookie.com",
                                           // named, never reached: badge pictures that are left out, and our own page's reserved name inside the video control
                                           "shields.io", "mod-manager.example",
                                           // never reached: this computer, and placeholders in examples
                                           "127.0.0.1",       "localhost",           "catalogo.exemplo.invalid",    "example.invalid",   "fake.invalid", "demonssouls",
                                           "nexusmods.app"};   // not a host: the Nexus Mods App program, recognised by its file name
    std::string unknown;
    size_t read = 0;
    for (const char* dir : {"src", "include"})
        for (const auto& f : fs::recursive_directory_iterator(fs::path(DESMM_SOURCE_DIR) / dir)) {
            if (!f.is_regular_file()) continue;
            ++read;
            for (const std::string& h : hosts_in(th::read_file(f.path())))
                if (!allowed.count(h)) unknown += h + " (" + path_to_utf8(f.path().filename()) + ") ";
        }
    CHECK(read > 50);
    CHECK_EQ(unknown, std::string());
    CHECK(hosts_in("x(\"https://collect.example.com/a\"); y(L\"tracker.net\");").size() == 2);
}

#ifdef _WIN32
TEST(safety_our_programs_load_their_dlls_from_system32_only) {
    for (const char* exe : {"desmm.exe", "desmm-ui.exe"}) {
        const std::string d = th::read_file(this_executable_dir() / exe);
        if (d.empty() && std::string(exe) == "desmm-ui.exe") continue;   // a build without the window
        auto u = [&](size_t at, size_t n) {
            uint64_t v = 0;
            for (size_t i = n; i-- > 0;) v = (v << 8) | static_cast<unsigned char>(d.at(at + i));
            return v;
        };
        const size_t pe = size_t(u(0x3c, 4)), opt = pe + 24, sections = opt + size_t(u(pe + 20, 2));
        const uint64_t rva = u(opt + 112 + 10 * 8, 4);   // the load configuration directory
        CHECK(rva != 0);
        uint64_t flags = 0;
        for (size_t i = 0; i < size_t(u(pe + 6, 2)); ++i) {
            const size_t s = sections + 40 * i;
            const uint64_t va = u(s + 12, 4), size = u(s + 8, 4), raw = u(s + 20, 4);
            if (rva >= va && rva < va + size) flags = u(size_t(raw + rva - va) + 78, 2);   // DependentLoadFlags
        }
        CHECK_EQ(flags, uint64_t(0x800));   // LOAD_LIBRARY_SEARCH_SYSTEM32
    }
}
#endif
