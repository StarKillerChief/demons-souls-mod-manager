// SPDX-License-Identifier: MIT
// desmm: the command line over the C ABI. Every subcommand is one ABI call; --json prints the call's JSON as is.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "errors_pt.hpp"
#include "desmm/delta.hpp"
#include "desmm/util.hpp"
#include "desmm/platform.hpp"
#include "desmm/desmm.h"
#include "desmm/no_dialogs.hpp"
#include "desmm/json.hpp"
#include "desmm/manager.hpp"
#include "desmm/randomizer.hpp"
#include "desmm/util.hpp"
#include <fstream>
#include <random>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#endif

using desmm::Json;

namespace {

struct Args {
    std::vector<std::string> pos;
    std::map<std::string, std::string> opt;
    std::set<std::string> flags;
    bool has(const std::string& f) const { return flags.count(f) != 0; }
    std::string get(const std::string& k, const std::string& d = {}) const {
        auto it = opt.find(k);
        return it == opt.end() ? d : it->second;
    }
};

const std::set<std::string> kValueOpts = {"--out", "--mods", "--data", "--program", "--game", "--name", "--variant", "--tag", "--asset", "--note", "--color", "--group", "--version", "--author", "--link", "--credit", "--parts", "--seed"};
const std::set<std::string> kFlagOpts = {"--json", "--on", "--off", "--replace", "--files", "--all", "--allow-unverified", "--force", "--no-env", "--pt", "--plan", "--help", "-h"};

std::vector<std::string> utf8_args(int argc, char** argv) {
    std::vector<std::string> out;
#ifdef _WIN32
    (void)argc;
    (void)argv;
    int n = 0;
    LPWSTR* w = CommandLineToArgvW(GetCommandLineW(), &n);
    for (int i = 1; w && i < n; ++i) {
        const int len = WideCharToMultiByte(CP_UTF8, 0, w[i], -1, nullptr, 0, nullptr, nullptr);
        std::string s(size_t(len > 0 ? len - 1 : 0), '\0');
        WideCharToMultiByte(CP_UTF8, 0, w[i], -1, s.data(), len, nullptr, nullptr);
        out.push_back(std::move(s));
    }
    if (w) LocalFree(w);
#else
    for (int i = 1; i < argc; ++i) out.push_back(argv[i]);
#endif
    return out;
}

bool parse_args(const std::vector<std::string>& in, Args& a, std::string& err) {
    for (size_t i = 0; i < in.size(); ++i) {
        const std::string& s = in[i];
        if (s.size() > 1 && s[0] == '-' && !(s.size() > 1 && s[1] >= '0' && s[1] <= '9')) {
            if (kValueOpts.count(s)) {
                if (i + 1 >= in.size()) {
                    err = "The option " + s + " needs a value.";
                    return false;
                }
                a.opt[s] = in[++i];
            } else if (kFlagOpts.count(s)) {
                a.flags.insert(s);
            } else {
                err = "Unknown option " + s + ".";
                return false;
            }
        } else {
            a.pos.push_back(s);
        }
    }
    return true;
}

struct Progress {
    std::string last_step;
    int last_bucket = -1;
};

void on_progress(const char* step, double percent, uint64_t, uint64_t, const char* item, void* user) {
    auto* p = static_cast<Progress*>(user);
    const int bucket = int(percent / 10);
    if (p->last_step == step && p->last_bucket == bucket) return;
    p->last_step = step;
    p->last_bucket = bucket;
    std::fprintf(stderr, "  [%3.0f%%] %-9s %s\n", percent, step, item && *item ? item : "");
}

std::string take(char* s) {
    std::string r = s ? s : "";
    desmm_free(s);
    return r;
}

Json parse(const std::string& s) {
    auto j = Json::parse(s);
    return j.ok() ? std::move(j.value()) : Json::object_();
}

std::string bytes_human(int64_t b) {
    char buf[40];
    if (b >= (1ll << 30)) std::snprintf(buf, sizeof buf, "%.1f GB", double(b) / double(1ll << 30));
    else if (b >= (1ll << 20)) std::snprintf(buf, sizeof buf, "%.1f MB", double(b) / double(1ll << 20));
    else if (b >= (1ll << 10)) std::snprintf(buf, sizeof buf, "%.1f KB", double(b) / 1024.0);
    else std::snprintf(buf, sizeof buf, "%lld B", (long long)b);
    return buf;
}

int get_int(const Json& j, const char* k) { return int(j.int_or(k)); }

// ------------------------------------------------------------------------------------------------------ printing

bool errors_in_pt = false;   // --pt

void print_error(const Json& j) {
    const Json* e = j.get("error");
    if (!e) return;
    const Json* rel = e->get("related");
    const bool plain_pt = e->str("code") == "mod.incompatible";   // related[0] is the PT-BR sentence for the window
    if (errors_in_pt) {   // --pt: one language; the core's English hint and sentence stay out when there is a PT one
        std::string s = plain_pt && rel && rel->is_array() && !rel->array.empty() ? rel->array.front().string + " Nada foi instalado." : desmm_cli::error_pt(e->str("code"), e->str("subject"));
        if (!s.empty()) {
            std::fprintf(stderr, "Erro: %s\n", s.c_str());
            if (plain_pt || !rel || !rel->is_array() || rel->array.empty()) return;
            std::fprintf(stderr, "  Envolvidos:");
            for (const Json& r : rel->array) std::fprintf(stderr, " %s", r.string.c_str());
            std::fprintf(stderr, "\n");
            return;
        }
    }
    std::fprintf(stderr, "Error: %s\n", e->str("message").c_str());
    if (!e->str("hint").empty()) std::fprintf(stderr, "  What to do: %s\n", e->str("hint").c_str());
    if (!plain_pt && rel && rel->is_array() && !rel->array.empty()) {
        std::fprintf(stderr, "  Related:");
        for (const Json& r : rel->array) std::fprintf(stderr, " %s", r.string.c_str());
        std::fprintf(stderr, "\n");
    }
}

void print_where(const Json& j) {
    const Json* sb = j.get("soulbrandt");
    std::printf("Soulbrandt program : %s\n", sb && sb->bool_or("found") ? sb->str("dir").c_str() : "(not found)");
    if (sb && sb->bool_or("found")) {
        std::printf("  found by          : %s\n", sb->str("how").c_str());
        std::printf("  version           : %s%s\n", sb->str("version").empty() ? "(unknown)" : sb->str("version").c_str(),
                    sb->bool_or("version_known") ? (sb->bool_or("mods_supported") ? "  (mods supported)" : "  (too old: mods need 0.2.0 or newer)") : "");
        std::printf("  portable          : %s\n", sb->bool_or("portable") ? "yes" : "no");
        std::printf("  running           : %s\n", sb->bool_or("running") ? "yes (order changes are queued)" : "no");
    }
    std::printf("Data folder        : %s\n", j.str("data_dir").c_str());
    std::printf("Mods folder        : %s%s\n", j.str("mods_dir").c_str(), j.bool_or("mods_dir_overridden") ? "  (overridden)" : "");
    std::printf("Manager folder     : %s\n", j.str("manager_dir").c_str());
    std::printf("Game files (USRDIR): %s\n", j.str("game_usrdir").empty() ? "(not known)" : j.str("game_usrdir").c_str());
    if (j.bool_or("pending_order")) std::printf("A change to the order is queued until the game closes.\n");
}

void print_mod_line(const Json& m, bool numbered, int idx) {
    const Json* p = m.get("problem");
    const std::string code = p ? p->str("code") : "none";
    std::string state = m.bool_or("enabled") ? "on " : "off";
    std::string kind = m.bool_or("usable") ? (m.bool_or("online") ? "online ok" : "OFFLINE (gameplay)") : (std::string("needs attention: ") + (p ? p->str("label") : ""));
    if (numbered) std::printf("%3d. ", idx);
    std::printf("[%s] %-30s %-28s files %-5d", state.c_str(), m.str("name").c_str(), kind.c_str(), get_int(m, "files"));
    if (m.bool_or("queued")) std::printf("  (queued)");
    if (const Json* meta = m.get("meta")) {
        const Json* src = meta->get("source");
        if (src && src->str("kind") != "unknown") std::printf("  src:%s", src->str("kind").c_str());
        if (!meta->str("version").empty()) std::printf(" v%s", meta->str("version").c_str());
    }
    std::printf("\n");
    if (code != "none") std::printf("       %s\n", p->str("reason").c_str());
}

void print_list(const Json& j) {
    if (!j.is_array() || j.array.empty()) {
        std::printf("No mods in the mods folder.\n");
        return;
    }
    int i = 1;
    for (const Json& m : j.array) print_mod_line(m, true, i++);
}

void print_order(const Json& j) {
    auto show = [](const char* title, const Json* a) {
        std::printf("%s\n", title);
        if (!a || !a->is_array() || a->array.empty()) {
            std::printf("  (empty)\n");
            return;
        }
        int i = 1;
        for (const Json& e : a->array) std::printf("  %3d. %s %s\n", i++, e.bool_or("on") ? "on " : "off", e.str("name").c_str());
    };
    show("load_order.txt (what the game reads at start):", j.get("file"));
    if (const Json* p = j.get("pending"); p && p->is_array()) show("Queued, applied when the game closes:", p);
    if (const Json* d = j.get("dropped"); d && d->is_array() && !d->array.empty()) {
        std::printf("Lines with no folder (the game drops them):");
        for (const Json& x : d->array) std::printf(" %s", x.string.c_str());
        std::printf("\n");
    }
}

void print_conflicts(const Json& j) {
    const Json* files = j.get("files");
    if (!files || files->array.empty()) std::printf("No two mods change the same file.\n");
    else std::printf("%zu file(s) are changed by more than one mod.\n", files->array.size());
    if (const Json* mods = j.get("mods"))
        for (const Json& m : mods->array) {
            const Json* wins = m.get("wins");
            const Json* loses = m.get("loses");
            const size_t w = wins ? wins->array.size() : 0, l = loses ? loses->array.size() : 0;
            std::printf("  %-30s provides %-5d wins %-5zu loses %-5zu\n", m.str("name").c_str(), get_int(m, "provided"), w, l);
            size_t shown = 0;
            if (loses)
                for (const Json& x : loses->array) {
                    if (shown++ >= 3) {
                        std::printf("      ...\n");
                        break;
                    }
                    std::printf("      loses %s to %s\n", x.str("path").c_str(), x.str("winner").c_str());
                }
        }
}

void print_analysis(const Json& a) {
    std::printf("Archive: %s  (suggested name: %s)\n", a.str("archive").c_str(), a.str("suggested_name").c_str());
    if (a.bool_or("loose")) std::printf("  No game folders inside: its files are loose and will land under Needs attention.\n");
    const Json* vs = a.get("variants");
    if (vs && vs->array.size() > 1) std::printf("  It holds %zu versions; pick one with --variant N:\n", vs->array.size());
    if (vs)
        for (const Json& v : vs->array)
            std::printf("  %s%d: %-30s %6d files  %-10s  %s\n", vs->array.size() > 1 ? "variant " : "content ", get_int(v, "index"), v.str("label").c_str(), get_int(v, "files"),
                        bytes_human(v.int_or("bytes")).c_str(), v.bool_or("online") ? "online ok" : "OFFLINE (gameplay)");
    if (const Json* lo = a.get("left_out"))
        for (const Json& l : lo->array)
            std::printf("  not installed: %s (%d files, %s)\n", l.str("folder").c_str(), get_int(l, "files"),
                        l.str("reason") == "backup" ? "a backup of the game's own files" : "not part of any version on offer");
}

void print_compat(const Json& c) {
    const Json* fs = c.get("findings");
    if (!fs || fs->array.empty()) {
        std::printf("Compatible: nothing in it needs another program or another game version.\n");
    } else {
        if (errors_in_pt) std::printf("%s\n", c.str("headline_pt").c_str());
        for (const Json& f : fs->array) {
            std::printf("  [%-7s %-6s] %s: %s\n", f.str("action").c_str(), f.str("confidence").c_str(), f.str("kind").c_str(), f.str(errors_in_pt ? "message_pt" : "reason").c_str());
            if (const Json* ev = f.get("evidence"))
                for (const Json& e : ev->array) std::printf("      evidence: %s\n", e.string.c_str());
            if (errors_in_pt && !f.str("button_pt").empty()) std::printf("      button: %s\n", f.str("button_pt").c_str());
        }
    }
    std::printf("needs external program: %s   ps5: %s   convertible: %s   blocks a plain install: %s\n", c.bool_or("needs_external_program") ? "yes" : "no",
                c.bool_or("ps5") ? "yes" : "no", c.bool_or("convertible") ? "yes" : "no", c.bool_or("blocks_install") ? "yes" : "no");
}

void print_convert(const Json& j) {
    const Json* b = j.get("built");
    if (b)
        for (const Json& v : b->array) {
            std::printf("Built version %s in %s%s\n", v.str("variant").c_str(), v.str("folder").c_str(), v.str("name").empty() ? "" : ("  [installed as \"" + v.str("name") + "\"]").c_str());
            if (const Json* fl = v.get("files"))
                for (const Json& f : fl->array)
                    std::printf("   %s  %s bytes  sha256 %s%s\n", f.str("path").c_str(), std::to_string(f.int_or("bytes")).c_str(), f.str("sha256").c_str(),
                                f.bool_or("checked_against_author") ? "  (matches the author's checksum)" : "");
        }
}

void print_restore_list(const Json& j) {
    if (!j.is_array() || j.array.empty()) {
        std::printf("No restore points yet.\n");
        return;
    }
    for (const Json& p : j.array)
        std::printf("%s  %-9s %2zu folders  %s\n", p.str("id").c_str(), p.str("reason").c_str(), p.get("folders") ? p.get("folders")->array.size() : size_t(0), p.str("label").c_str());
}

const char* kQueuedMessage(bool pt) {
    return pt ? "Salvo. O Soulbrandt est\xC3\xA1 aberto: a mudan\xC3\xA7" "a vale depois que voc\xC3\xAA fechar o jogo."
              : "Saved. Soulbrandt is running: it applies after you close the game.";
}

bool g_pt = false;   // --pt: the plain PT-BR sentence where the core has one

void print_check(const Json& j) {
    const Json* issues = j.get("issues");
    if (!issues || issues->array.empty()) std::printf("Everything looks fine.\n");
    else
        for (const Json& i : issues->array) std::printf("[%-7s] %s%s%s\n", i.str("severity").c_str(), i.str("subject").empty() ? "" : (i.str("subject") + ": ").c_str(),
                                (g_pt && !i.str("message_pt").empty() ? i.str("message_pt") : i.str("message")).c_str(), "");
    std::printf("%d error(s), %d warning(s).\n", get_int(j, "errors"), get_int(j, "warnings"));
}

void print_merge(const Json& j) {
    const Json* o = j.get("report") ? j.get("report") : &j;
    if (j.get("action")) {
        const std::string act = j.str("action");
        if (act == "built") {
            bool clash = false;
            if (const Json* h = o->get("hidden"))
                for (const Json& x : h->array) clash = clash || !x.bool_or("combinable");
            std::printf("Built \"%s\" with %zu combined file(s)%s\n", j.str("mod").c_str(), j.get("files") ? j.get("files")->array.size() : size_t(0),
                        clash ? ". Not everything of every mod is in it: see [hidden] below." : ": each mod's changes are in it.");
        }
        else if (act == "removed") std::printf("Removed \"%s\": nothing needs combining any more.\n", j.str("mod").c_str());
        else std::printf("Nothing to do: %s\n", o->bool_or("up_to_date") ? "the combined files are up to date, or none are needed." : "see the plan below.");
    }
    if (const Json* items = o->get("items"))
        for (const Json& i : items->array) {
            std::string mods;
            if (const Json* m = i.get("mods"))
                for (const Json& x : m->array) mods += (mods.empty() ? "" : ", ") + x.string;
            std::printf("  %s: changed by %s%s%s\n", i.str("path").c_str(), mods.c_str(), !i.bool_or("needed") ? "" : i.get("clashes") && !i.get("clashes")->array.empty() ? " (combining it keeps everything except what they both change)" : " (combining it keeps all of them)", i.bool_or("combinable") || i.str("why_not").empty() ? "" : (" - " + i.str("why_not")).c_str());
        }
    if (const Json* p = o->get("pair")) {
        std::string files;
        if (const Json* f = p->get("files"))
            for (const Json& x : f->array) files += "\n      " + x.string;
        if (p->str("state") == "combined")
            std::printf("  script files made from %s and %s:%s\n", p->str("archstones").c_str(), p->str("ruler").c_str(), files.c_str());
        else
            std::printf("  %s and %s cannot be combined (%s).\n", p->str("archstones").c_str(), p->str("ruler").c_str(), p->str("why").c_str());
    }
    const bool built = j.str("action") == "built";
    if (const Json* hidden = o->get("hidden"))
        for (const Json& h : hidden->array)
            if (!built || !h.bool_or("combinable")) std::printf("  [hidden] %s\n", (g_pt && !h.str("message_pt").empty() ? h.str("message_pt") : h.str("message")).c_str());
    if (const Json* notes = o->get("notes"))
        for (const Json& n : notes->array) std::printf("  note: %s\n", n.string.c_str());
}

void print_recipes(const Json& j) {
    for (const Json& r : j.array) {
        std::printf("%-24s %s\n    %s\n", r.str("id").c_str(), r.str("name").c_str(), r.str("summary").c_str());
        if (!r.str("credit").empty()) std::printf("    idea: %s, Nexus mod %lld\n", r.str("credit").c_str(), static_cast<long long>(r.int_or("credit_mod")));
    }
}

void print_install(const Json& j) {
    if (j.str("status") == "needs_variant") {
        std::printf("This archive holds several versions of the mod; nothing was installed.\n");
        if (const Json* a = j.get("analysis")) print_analysis(*a);
        std::printf("Run the command again with --variant N.\n");
        return;
    }
    std::printf("%s \"%s\" (%s%s).\n", j.bool_or("replaced") ? "Updated" : "Installed", j.str("name").c_str(), j.bool_or("enabled") ? "on" : "off",
                j.bool_or("order_queued") ? ", order change queued until the game closes" : "");
    if (const Json* m = j.get("mod")) print_mod_line(*m, false, 0);
    if (const Json* ns = j.get("notes"))
        for (const Json& n : ns->array) std::printf("  note: %s\n", n.str(g_pt ? "message_pt" : "message").c_str());
    std::printf("Restore point: %s\n", j.str("restore_id").c_str());
}

int make_difference(const Args& a) {
    namespace fs = std::filesystem;
    if (a.pos.size() < 3 || a.get("--game").empty() || a.get("--name").empty()) {
        std::fprintf(stderr, "make-difference needs a mod folder, the package to write, --game and --name.\n");
        return 2;
    }
    fs::path usr = desmm::path_from_utf8(a.get("--game"));
    std::error_code ec;
    if (fs::is_directory(usr / "PS3_GAME" / "USRDIR", ec)) usr = usr / "PS3_GAME" / "USRDIR";
    desmm::DeltaManifest info;
    info.name = a.get("--name");
    info.author = a.get("--author");
    info.version = a.get("--version");
    info.link = a.get("--link");
    info.credit = a.get("--credit");
    auto r = desmm::write_delta_package(desmm::path_from_utf8(a.pos[1]), usr, desmm::path_from_utf8(a.pos[2]), info);
    if (!r.ok()) {
        std::fprintf(stderr, "%s %s\n", r.error().message.c_str(), r.error().hint.c_str());
        return 1;
    }
    uint64_t result = 0, literal = 0, shared = 0;
    for (const auto& f : r->files) {
        std::printf("%s: result %llu bytes, carried %llu, of which also in your game's file %llu\n", f.path.c_str(), static_cast<unsigned long long>(f.result),
                    static_cast<unsigned long long>(f.literal), static_cast<unsigned long long>(f.shared));
        result += f.result;
        literal += f.literal;
        shared += f.shared;
    }
    for (const std::string& s : r->skipped) std::printf("left out: %s\n", s.c_str());
    std::printf("total: %zu files, %llu bytes built, %llu carried, %llu (%.2f%% of carried) also in the game's files (runs of 16 bytes)\n", r->files.size(),
                static_cast<unsigned long long>(result), static_cast<unsigned long long>(literal), static_cast<unsigned long long>(shared),
                literal ? 100.0 * double(shared) / double(literal) : 0.0);
    return 0;
}

void print_requirements(const Json& j) {
    if (const Json* mods = j.get("mods")) {
        if (mods->array.empty()) std::printf("No installed mod is missing a requirement (from what is stored on this PC).\n");
        for (const Json& m : mods->array) {
            std::printf("%s\n", m.str("folder").c_str());
            for (const Json& r : m.get("missing")->array)
                std::printf("  %s %s (mod %lld, %s)%s\n", r.bool_or("installed_but_off") ? "turned off:" : "missing:   ", r.str("name").c_str(), (long long)r.int_or("mod_id"),
                            r.str("source").c_str(), r.bool_or("likely_covered") ? " - Soulbrandt may already do this" : "");
        }
        return;
    }
    auto line = [](const Json& e, int n) {
        const std::string name = e.str("name").empty() ? "(name unknown)" : e.str("name");
        if (n > 0) std::printf("  %d. ", n);
        else std::printf("  -  ");
        std::printf("%s (mod %lld) [%s, %s]%s\n", name.c_str(), (long long)e.int_or("mod_id"), e.str("action").c_str(), e.str("source").c_str(), e.bool_or("main") ? " - the chosen mod" : "");
        const std::string why = g_pt ? e.str("covered_pt") : e.str("covered_en");
        if (!why.empty()) std::printf("       %s%s\n", e.bool_or("likely_covered") ? "Likely: " : "", why.c_str());
    };
    std::printf("Install order (one at a time):\n");
    int n = 0;
    for (const Json& e : j.get("steps")->array) line(e, ++n);
    if (n == 0) std::printf("  nothing to install\n");
    if (!j.get("others")->array.empty()) std::printf("Also:\n");
    for (const Json& e : j.get("others")->array) line(e, 0);
    if (j.bool_or("cycle")) std::printf("Two of these mods require each other; each appears once.\n");
    if (!j.bool_or("complete")) std::printf("Nexus could not be asked about everything (offline?): the list may be incomplete.\n");
}

void usage() {
    std::fputs(
        "desmm - Demon's Souls mod manager (core CLI)\n"
        "\n"
        "Usage: desmm [options] <command> [arguments]\n"
        "\n"
        "Commands\n"
        "  where                        where Soulbrandt, its data and the mods folder are; its version\n"
        "  list [--files]               the mods in load order, online or offline, and what needs attention\n"
        "  order                        load_order.txt as the game reads it (and any queued change)\n"
        "  enable <name>...             turn mods on        disable <name>...   turn mods off\n"
        "  move <name> up|down|top|bottom|<index> [n]\n"
        "  analyze <archive>            what a .zip, .7z or .rar holds, and its versions\n"
        "  compat <path>                why Soulbrandt cannot load a package (archive or folder), and what the manager does about it\n"
        "  convert <package> [--variant V] [--name N] [--on] [--replace] [--out DIR]\n"
        "                               build a DeSPatcher mod from your own game files (--out: only build there, install nothing)\n"
        "  install <archive> [--name N] [--variant N] [--on] [--replace]\n"
        "  make-difference <mod folder> <out.zip> --game DIR --name N [--author A] [--version V] [--link URL] [--credit T]\n"
        "                               a package with only the mod's changes, and how much of its data is also the game's\n"
        "  recipes                      the manager's own small mods\n"
        "  make <id> [--on] [--replace] [--out DIR]\n"
        "                               make one of them from your own game files\n"
        "  install-github <owner/repo> [--tag T] [--asset A] [--name N] [--variant N] [--off] [--replace]\n"
        "                               [--allow-unverified]   (HTTPS, SHA-256 verified)\n"
        "  switch <name> <variant>      change the version of an installed mod\n"
        "  reinstall <name>             put the same version back (from the kept archive, else the same release)\n"
        "  uninstall <name>             move the mod to the trash (kept 7 days)\n"
        "  fix <name>                   move a loose mod's files into the right folders\n"
        "  conflicts [--all]            files changed by several mods, and who wins\n"
        "  merge [--plan]               where a mod hides another's changes in the same file (menu textures...); without --plan,\n"
        "                               builds the \"Combined mods\" mod from what two mods change apart. --pt: plain Portuguese\n"
        "  restore list | create [label] | apply <id>\n"
        "  check                        look for problems; exit code 1 if there is an error\n"
        "  requirements [mod]           what a Nexus mod needs, in install order (number, page or installed folder);\n"
        "                               without a mod: installed mods that lack a requirement (no network). --pt, --json\n"
        "  apply-pending                apply an order change queued while the game ran\n"
        "  meta <name> [--note T] [--color C] [--group G]\n"
        "  housekeeping                 purge old trash and restore points\n"
        "  randomizer options | code | install | spoiler <file> | status   the Item Randomizer (--parts, --seed, --off)\n"
        "\n"
        "Options\n"
        "  --mods DIR      the mods folder (or set DES_MODS_DIR); the manager's own folder is then DIR\\..\\mods-manager\n"
        "  --data DIR      Soulbrandt's data folder; --program DIR  the folder with Soulbrandt.exe;  --game DIR  the disc folder\n"
        "  --json          print the raw JSON of the ABI call\n"
        "  --no-env        ignore DES_MODS_DIR and the other environment variables\n",
        stdout);
}

// ------------------------------------------------------------------------------------------------------ randomizer
// The Item Randomizer, for in-game tests. It calls the core directly: the C ABI has no entry for it.

const std::pair<const char*, unsigned> kParts[] = {{"map", desmm::kRandoMap},     {"enemies", desmm::kRandoEnemies}, {"bosses", desmm::kRandoBosses},
                                                   {"shops", desmm::kRandoShops}, {"keys", desmm::kRandoKeys},       {"start", desmm::kRandoStart}};

int randomizer_fail(const desmm::Diagnostic& d) {
    if (const std::string s = errors_in_pt ? desmm_cli::error_pt(desmm::code_name(d.code), d.subject) : std::string(); !s.empty()) {
        std::fprintf(stderr, "Erro: %s\n", s.c_str());
    } else {
        std::fprintf(stderr, "Error: %s\n", d.message.c_str());
        if (!d.hint.empty()) std::fprintf(stderr, "  What to do: %s\n", d.hint.c_str());
    }
    return int(d.code) > 255 ? 255 : int(d.code);
}

int randomizer_usage() {
    std::fputs("Usage: desmm randomizer options\n"
               "       desmm randomizer code [CODE] | [--parts LIST] [--seed N]\n"
               "       desmm randomizer install [CODE] | [--parts LIST] [--seed N]  [--off]\n"
               "       desmm randomizer spoiler <file> [CODE]     (no CODE: the installed one)\n"
               "       desmm randomizer status\n",
               stderr);
    return 2;
}

// The code given as `text`, else one made of --parts (default: light) and --seed (default: a random one).
bool randomizer_code(const Args& a, const std::string& text, desmm::RandoCode& out) {
    if (!text.empty()) {
        if (a.opt.count("--parts") || a.opt.count("--seed")) {
            std::fprintf(stderr, "Give either a CODE or --parts and --seed, not both.\n");
            return false;
        }
        auto c = desmm::rando_code_parse(text);
        if (!c.ok()) return randomizer_fail(c.error()), false;
        out = c.value();
        return true;
    }
    const std::string list = a.get("--parts", "light");
    out.options = 0;
    for (size_t at = 0; at <= list.size();) {
        const size_t comma = list.find(',', at);
        const std::string word = list.substr(at, comma == std::string::npos ? std::string::npos : comma - at);
        unsigned bits = word == "light" ? desmm::kRandoLight : word == "full" ? desmm::kRandoAll : 0;
        for (const auto& p : kParts)
            if (word == p.first) bits = p.second;
        if (!bits) {
            std::fprintf(stderr, "Unknown part \"%s\". See: desmm randomizer options\n", word.c_str());
            return false;
        }
        out.options |= bits;
        if (comma == std::string::npos) break;
        at = comma + 1;
    }
    if (a.opt.count("--seed")) {
        const std::string n = a.get("--seed");
        const unsigned long long v = std::strtoull(n.c_str(), nullptr, 10);
        if (n.empty() || n.size() > 7 || n.find_first_not_of("0123456789") != std::string::npos || v > desmm::kRandoSeedMask) {
            std::fprintf(stderr, "The seed is a number from 0 to %u.\n", unsigned(desmm::kRandoSeedMask));
            return false;
        }
        out.seed = uint32_t(v);
    } else {
        out.seed = std::random_device{}() & desmm::kRandoSeedMask;
    }
    return true;
}

void randomizer_describe(const desmm::RandoCode& c) {
    std::string parts;
    for (const auto& p : kParts)
        if (c.options & p.second) parts += (parts.empty() ? "" : ",") + std::string(p.first);
    std::printf("Code : %s\nParts: %s\nSeed : %u\n", desmm::rando_code_text(c).c_str(), parts.c_str(), unsigned(c.seed));
}

int randomizer_command(const Args& a) {
    const std::string sub = a.pos.size() > 1 ? a.pos[1] : std::string();
    const std::string a2 = a.pos.size() > 2 ? a.pos[2] : std::string();
    if (sub == "options") {
        std::printf("Parts (--parts, comma separated): map, enemies, bosses, shops, keys, start\n"
                    "  light = map,enemies,bosses,shops (the default)\n  full  = light plus keys,start\n"
                    "Seed (--seed): 0 to %u; a random one when left out\n",
                    unsigned(desmm::kRandoSeedMask));
        return 0;
    }
    if (sub == "code") {
        desmm::RandoCode c;
        if (!randomizer_code(a, a2, c)) return 2;
        randomizer_describe(c);
        return 0;
    }
    if (sub != "install" && sub != "spoiler" && sub != "status") return randomizer_usage();
    if (sub == "spoiler" && a2.empty()) return randomizer_usage();

    desmm::ManagerOptions opt;
    opt.locate.mods_dir = a.get("--mods");
    opt.locate.data_dir = a.get("--data");
    opt.locate.program_dir = a.get("--program");
    opt.locate.game_dir = a.get("--game");
    opt.locate.use_environment = !a.has("--no-env");
    auto opened = desmm::Manager::open(std::move(opt));
    if (!opened.ok()) return randomizer_fail(opened.error());
    desmm::Manager& m = *opened.value();

    if (sub == "status") {
        auto s = m.randomizer_state();
        if (!s.ok()) return randomizer_fail(s.error());
        if (s->foreign) std::printf("A mod named \"Item Randomizer\" is there, but the manager did not make it.\n");
        else if (!s->installed) std::printf("The Item Randomizer is not installed.\n");
        else {
            randomizer_describe(s->code);
            std::printf("State: %s\n", s->enabled ? "on" : "off");
            for (const std::string& n : s->above) std::printf("Above it in the order, changing the same tables: %s\n", n.c_str());
        }
        return 0;
    }
    if (sub == "install") {
        desmm::RandoCode c;
        if (!randomizer_code(a, a2, c)) return 2;
        Progress prog;
        desmm::OpContext ctx;
        ctx.on_progress = [&prog](const desmm::Progress& p) { on_progress(p.step.c_str(), p.percent, p.done, p.total, p.item.c_str(), &prog); };
        auto r = m.randomizer_apply(c, !a.has("--off"), ctx);
        if (!r.ok()) return randomizer_fail(r.error());
        randomizer_describe(c);
        std::printf("Installed as \"%s\" (%s%s).\n", r->install.name.c_str(), r->install.enabled ? "on" : "off",
                    r->install.order_queued ? ", order change queued until the game closes" : "");
        if (r->install.profile_active) std::printf("A mod profile decides what is on: turn it on in the profile.\n");
        for (const desmm::RandoOtherMod& o : r->others) std::printf("Also changes the item tables: %s (%zu clashing rows)\n", o.name.c_str(), o.clashing_rows);
        if (auto s = m.randomizer_state(); s.ok())
            for (const std::string& n : s->above) std::printf("Above it in the order, so it wins: %s\n", n.c_str());
        std::printf("Restore point: %s\n", r->install.restore_id.c_str());
        return 0;
    }
    // spoiler: from the given code (nothing needs to be installed), else from the installed one
    std::vector<desmm::RandoSpoiler> rows;
    if (a.pos.size() > 3) {
        desmm::RandoCode c;
        if (!randomizer_code(a, a.pos[3], c)) return 2;
        auto game = desmm::load_rando_game(m.where().game_usrdir);
        if (!game.ok()) return randomizer_fail(game.error());
        auto layout = desmm::rando_generate(game.value(), c);
        if (!layout.ok()) return randomizer_fail(layout.error());
        rows = desmm::rando_spoiler(game.value(), layout.value());
    } else {
        auto r = m.randomizer_spoiler();
        if (!r.ok()) return randomizer_fail(r.error());
        rows = std::move(r.value());
    }
    std::ofstream f(desmm::path_from_utf8(a2), std::ios::binary | std::ios::trunc);
    f << "kind\twhere\titem\tinstead of\tmerchant\n";
    for (const desmm::RandoSpoiler& s : rows) f << s.kind << '\t' << s.where << '\t' << s.item << '\t' << s.before << '\t' << s.group << '\n';
    f.flush();
    if (!f) {
        std::fprintf(stderr, errors_in_pt ? "Erro: n\xC3\xA3o consegui gravar o arquivo \"%s\".\n" : "Error: the file \"%s\" could not be written.\n", a2.c_str());
        return 1;
    }
    std::printf("%zu lines written to %s\n", rows.size(), a2.c_str());
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    desmm::restrict_dll_search();
    desmm::never_open_dialogs();
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif
    Args a;
    std::string err;
    if (!parse_args(utf8_args(argc, argv), a, err)) {
        std::fprintf(stderr, "%s\n", err.c_str());
        return 2;
    }
    if (a.pos.empty() || a.has("--help") || a.has("-h")) {
        usage();
        return a.pos.empty() && !a.has("--help") && !a.has("-h") ? 2 : 0;
    }
    const std::string cmd = a.pos[0];
    const bool json = a.has("--json");
    g_pt = errors_in_pt = a.has("--pt");
    if (cmd == "randomizer") return randomizer_command(a);

    Json opts = Json::object_();
    if (a.opt.count("--mods")) opts.set("mods_dir", a.get("--mods"));
    if (a.opt.count("--data")) opts.set("data_dir", a.get("--data"));
    if (a.opt.count("--program")) opts.set("program_dir", a.get("--program"));
    if (a.opt.count("--game")) opts.set("game_dir", a.get("--game"));
    if (a.has("--no-env")) opts.set("use_environment", false);
    if (cmd == "make-difference") return make_difference(a);   // reads two folders, needs no manager
    desmm_manager* m = nullptr;
    char* out = nullptr;
    int rc = desmm_open(opts.dump(0).c_str(), &m, &out);
    if (rc != 0) {
        Json j = parse(take(out));
        if (json) std::printf("%s\n", j.dump(2).c_str());
        else print_error(j);
        return rc;
    }
    desmm_free(out);
    out = nullptr;

    Progress prog;
    desmm_cancel* cancel = desmm_cancel_create();
    auto finish = [&](int code, const std::function<void(const Json&)>& printer) {
        Json j = parse(take(out));
        out = nullptr;
        if (json) std::printf("%s\n", j.dump(2).c_str());
        else if (code != 0 && code != int(DESMM_NEEDS_VARIANT)) print_error(j);
        else printer(j);
        desmm_cancel_destroy(cancel);
        desmm_close(m);
        return code > 255 ? 255 : code;
    };
    auto ok_msg = [](const char* msg) { return [msg](const Json&) { std::printf("%s\n", msg); }; };
    auto change_is_queued = [&] {   // the game we manage is open: the change is saved, not yet in load_order.txt
        char* o = nullptr;
        if (desmm_order(m, &o) != 0) {
            desmm_free(o);
            return false;
        }
        const Json j = parse(take(o));
        const Json* p = j.get("pending");
        return p && p->is_array();
    };
    auto name_at = [&](size_t i) { return i < a.pos.size() ? a.pos[i] : std::string(); };

    if (cmd == "where") {
        rc = desmm_where(m, &out);
        return finish(rc, print_where);
    }
    if (cmd == "list") {
        rc = desmm_list(m, a.has("--files") ? 1 : 0, &out);
        return finish(rc, print_list);
    }
    if (cmd == "order") {
        rc = desmm_order(m, &out);
        return finish(rc, print_order);
    }
    if (cmd == "enable" || cmd == "disable") {
        if (a.pos.size() < 2) {
            std::fprintf(stderr, "Usage: desmm %s <name>...\n", cmd.c_str());
            return 2;
        }
        rc = 0;
        for (size_t i = 1; i < a.pos.size() && rc == 0; ++i) {
            desmm_free(out);
            out = nullptr;
            rc = desmm_set_enabled(m, a.pos[i].c_str(), cmd == "enable" ? 1 : 0, &out);
        }
        if (rc == 0 && change_is_queued()) return finish(rc, ok_msg(kQueuedMessage(g_pt)));
        return finish(rc, ok_msg(cmd == "enable" ? "Turned on (takes effect the next time the game starts)." : "Turned off (takes effect the next time the game starts)."));
    }
    if (cmd == "move") {
        const std::string name = name_at(1), how = name_at(2);
        if (name.empty() || how.empty()) {
            std::fprintf(stderr, "Usage: desmm move <name> up|down|top|bottom|<index> [n]\n");
            return 2;
        }
        int w = -1;
        unsigned amount = a.pos.size() > 3 ? unsigned(std::strtoul(a.pos[3].c_str(), nullptr, 10)) : 1u;
        if (how == "up") w = 0;
        else if (how == "down") w = 1;
        else if (how == "top") w = 2;
        else if (how == "bottom") w = 3;
        else {
            w = 4;
            amount = unsigned(std::strtoul(how.c_str(), nullptr, 10));
            if (amount > 0) --amount;   // the list shows 1-based positions
        }
        rc = desmm_move(m, name.c_str(), w, amount, &out);
        if (rc == 0 && change_is_queued()) return finish(rc, ok_msg(kQueuedMessage(g_pt)));
        return finish(rc, ok_msg("Moved."));
    }
    if (cmd == "analyze") {
        rc = desmm_analyze(m, name_at(1).c_str(), &out);
        return finish(rc, print_analysis);
    }
    if (cmd == "compat" || (cmd == "check" && a.pos.size() > 1)) {
        rc = desmm_compat(m, name_at(1).c_str(), &out);
        Json j = parse(out ? std::string(out) : std::string());
        const int code = finish(rc, print_compat);
        return code != 0 ? code : (j.bool_or("blocks_install") ? 1 : 0);
    }
    if (cmd == "convert") {
        Json rq = Json::object_();
        rq.set("package", name_at(1));
        rq.set("variant", a.get("--variant"));
        rq.set("name", a.get("--name"));
        rq.set("enable", a.has("--on"));
        rq.set("replace", a.has("--replace"));
        rq.set("out_dir", a.get("--out"));
        rc = desmm_convert(m, rq.dump(0).c_str(), on_progress, &prog, cancel, &out);
        return finish(rc, print_convert);
    }
    if (cmd == "recipes") {
        rc = desmm_recipes(m, &out);
        return finish(rc, print_recipes);
    }
    if (cmd == "make") {
        Json rq = Json::object_();
        rq.set("id", name_at(1));
        rq.set("enable", a.has("--on"));
        rq.set("replace", a.has("--replace"));
        rq.set("out_dir", a.get("--out"));
        rc = desmm_make_recipe(m, rq.dump(0).c_str(), on_progress, &prog, cancel, &out);
        const std::string dir = a.get("--out");
        if (!dir.empty()) return finish(rc, [&](const Json& j) { std::printf("Built \"%s\" in %s (nothing installed).\n", j.str("name").c_str(), dir.c_str()); });
        return finish(rc, print_install);
    }
    if (cmd == "install") {
        {
            std::error_code fec;
            if (std::filesystem::is_directory(desmm::path_from_utf8(name_at(1)), fec)) {
                if (errors_in_pt)
                    std::fprintf(stderr, "Erro: \"%s\" \xC3\xA9 uma pasta, e install recebe um arquivo (.zip, .7z, .rar). Compacte a pasta em um .zip ou copie para a pasta mods. Para um pacote do DeSPatcher use: desmm convert <pasta>.\n", name_at(1).c_str());
                else
                std::fprintf(stderr, "Error: \"%s\" is a folder, and install takes an archive (.zip, .7z, .rar).\n  What to do: compress the folder into a .zip, or copy it into the mods folder yourself. "
                                     "For a DeSPatcher package use: desmm convert <folder>.\n", name_at(1).c_str());
                return 2;
            }
        }
        Json rq = Json::object_();
        rq.set("archive", name_at(1));
        if (a.opt.count("--name")) rq.set("name", a.get("--name"));
        if (a.opt.count("--variant")) rq.set("variant", int(std::strtol(a.get("--variant").c_str(), nullptr, 10)));
        rq.set("enable", a.has("--on"));
        rq.set("replace", a.has("--replace"));
        rq.set("allow_incompatible", a.has("--force"));
        if (a.opt.count("--version")) rq.set("version", a.get("--version"));
        rc = desmm_install(m, rq.dump(0).c_str(), on_progress, &prog, cancel, &out);
        return finish(rc, print_install);
    }
    if (cmd == "install-github") {
        Json rq = Json::object_();
        rq.set("repo", name_at(1));
        rq.set("tag", a.get("--tag"));
        rq.set("asset", a.get("--asset"));
        rq.set("name", a.get("--name"));
        if (a.opt.count("--variant")) rq.set("variant", int(std::strtol(a.get("--variant").c_str(), nullptr, 10)));
        rq.set("enable", !a.has("--off"));
        rq.set("replace", a.has("--replace"));
        rq.set("allow_unverified", a.has("--allow-unverified"));
        rc = desmm_install_github(m, rq.dump(0).c_str(), on_progress, &prog, cancel, &out);
        return finish(rc, print_install);
    }
    if (cmd == "switch") {
        rc = desmm_switch_variant(m, name_at(1).c_str(), int(std::strtol(name_at(2).c_str(), nullptr, 10)), on_progress, &prog, cancel, &out);
        return finish(rc, print_install);
    }
    if (cmd == "reinstall") {
        rc = desmm_reinstall(m, name_at(1).c_str(), on_progress, &prog, cancel, &out);
        return finish(rc, print_install);
    }
    if (cmd == "uninstall") {
        rc = desmm_uninstall(m, name_at(1).c_str(), on_progress, &prog, cancel, &out);
        // A combined texture pack must not outlive the mods it joins: the window keeps it in step by itself, so the command does too.
        if (rc == DESMM_OK) {
            char* plan = nullptr;
            if (desmm_merge_plan(m, &plan) == DESMM_OK && plan)
                if (auto j = Json::parse(plan); j.ok())
                    if (const Json* there = j->get("merged_mod_present"); there && there->boolean) {
                        char* done = nullptr;
                        (void)desmm_merge_apply(m, on_progress, &prog, cancel, &done);
                        desmm_free(done);
                    }
            desmm_free(plan);
        }
        return finish(rc, ok_msg("Removed. The folder is kept in the manager's trash for 7 days; a restore point can bring it back."));
    }
    if (cmd == "fix") {
        rc = desmm_fix(m, name_at(1).c_str(), on_progress, &prog, cancel, &out);
        return finish(rc, ok_msg("Fixed: the game can read the files now."));
    }
    if (cmd == "merge") {
        rc = a.has("--plan") ? desmm_merge_plan(m, &out) : desmm_merge_apply(m, on_progress, &prog, cancel, &out);
        return finish(rc, print_merge);
    }
    if (cmd == "conflicts") {
        rc = desmm_conflicts(m, a.has("--all") ? 0 : 1, &out);
        return finish(rc, print_conflicts);
    }
    if (cmd == "restore") {
        const std::string sub = name_at(1);
        if (sub == "list") {
            rc = desmm_restore_list(m, &out);
            return finish(rc, print_restore_list);
        }
        if (sub == "create") {
            rc = desmm_restore_create(m, name_at(2).c_str(), on_progress, &prog, cancel, &out);
            return finish(rc, [](const Json& j) { std::printf("Created restore point %s.\n", j.str("id").c_str()); });
        }
        if (sub == "apply") {
            rc = desmm_restore_apply(m, name_at(2).c_str(), on_progress, &prog, cancel, &out);
            return finish(rc, [](const Json& j) {
                std::printf("Restored %s. Undo with: desmm restore apply %s\n", j.str("restored_id").c_str(), j.str("undo_id").c_str());
            });
        }
        std::fprintf(stderr, "Usage: desmm restore list | create [label] | apply <id>\n");
        return 2;
    }
    if (cmd == "check") {
        rc = desmm_check(m, &out);
        Json j = parse(out ? std::string(out) : std::string());
        const int errors = get_int(j, "errors");
        const int code = finish(rc, print_check);
        return code != 0 ? code : (errors > 0 ? 1 : 0);
    }
    if (cmd == "requirements") {
        rc = desmm_requirements(m, name_at(1).c_str(), &out);
        return finish(rc, print_requirements);
    }
    if (cmd == "apply-pending") {
        rc = desmm_apply_pending(m, &out);
        return finish(rc, [](const Json& j) {
            std::printf(j.bool_or("applied") ? "Applied the queued order (%d lines).\n" : (j.bool_or("had_pending") ? "Still waiting: the game is running.\n" : "Nothing was queued.\n"), get_int(j, "entries"));
        });
    }
    if (cmd == "meta") {
        Json p = Json::object_();
        if (a.opt.count("--note")) p.set("note", a.get("--note"));
        if (a.opt.count("--color")) p.set("color", a.get("--color"));
        if (a.opt.count("--group")) p.set("group", a.get("--group"));
        rc = desmm_set_meta(m, name_at(1).c_str(), p.dump(0).c_str(), &out);
        return finish(rc, ok_msg("Saved."));
    }
    if (cmd == "housekeeping") {
        rc = desmm_housekeeping(m, &out);
        return finish(rc, ok_msg("Done."));
    }
    desmm_cancel_destroy(cancel);
    desmm_close(m);
    std::fprintf(stderr, "Unknown command \"%s\". Run desmm --help.\n", cmd.c_str());
    return 2;
}
