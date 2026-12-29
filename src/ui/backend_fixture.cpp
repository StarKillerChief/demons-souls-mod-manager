// SPDX-License-Identifier: MIT
#include "ui/backend_fixture.hpp"

#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

#include "desmm/collection.hpp"
#include "desmm/util.hpp"
#include "desmm/version.hpp"
#include "ui/catalog_rows.hpp"

namespace desmm::ui {

namespace {

ModRow mod(const char* name, bool on, const char* src, const char* ver, bool online, std::vector<std::string> files) {
    ModRow m;
    m.name = name;
    m.on = on;
    m.source = src;
    m.arrived = m.source == "Arquivo" ? "file" : m.source == "Pasta" ? "folder" : "app";
    if (m.arrived == "file") m.file_kind = ".zip";
    m.version = ver;
    m.online = online;
    if (!online) m.why_offline = {"params"};
    m.files = files.size();
    if (std::string(src) == "Pasta") m.reinstall_why = "no_copy";   // a folder somebody placed by hand: the manager kept no copy
    else m.reinstall_how = "cache";
    for (auto& f : files) m.file_rows.push_back({f, false, ""});
    return m;
}

const char* kMergedName = "Combined mods (made by the manager)";
const char* kPtbr = "Tradução PT-BR";
const char* kFlare = "Correção de reflexo de lente (exemplo)";
const char* kFog = "Névoa e luz mais limpas (exemplo)";
const char* kHdui = "Ícones de interface em HD (exemplo)";
const char* kRebal = "Armas rebalanceadas (exemplo)";

}  // namespace

FixtureBackend::FixtureBackend(Fixture f) {
    setup_.program_found = true;
    setup_.program_dir = "E:\\Jogos\\Soulbrandt";
    setup_.version = "0.2.0";
    setup_.version_known = setup_.mods_supported = true;
    setup_.portable = true;
    setup_.mods_dir = "E:\\Jogos\\Soulbrandt\\data\\mods";
    setup_.other_old_version = "0.1.2";
    setup_.copies = {{"E:\\Jogos\\Soulbrandt", "0.2.0", true, true}, {"C:\\Soulbrandt\\Soulbrandt 0.1.2", "0.1.2", false, false}};
    setup_.ptbr_standalone = true;
    setup_.game_exe = "E:\\Jogos\\Soulbrandt\\Soulbrandt.exe";

    if (f == Fixture::Empty) {
        setup_.mods_present = 0;
        return;
    }
    if (f == Fixture::Found) {
        ModRow a = mod(kHdui, true, "Pasta", "", true, {"menu/menu.tpf.dcx", "menu/icon.tpf.dcx"});
        ModRow b = mod(kFlare, true, "Pasta", "", true, {"sfx/frpg_sfxbnd_commoneffects.ffxbnd.dcx"});
        ModRow c = mod(kRebal, false, "Pasta", "", false, {"param/gameparam/gameparamna.parambnd.dcx"});
        ModRow d = mod("Pacote de texturas v2", false, "Pasta", "", true, {});
        d.problem = "two_versions";
        d.reason = "Two copies of the game's folders are inside it (Option A and Option B), and the game uses only one.";
        d.files = 0;
        lib_.mods = {a, b, c, d};
        setup_.mods_present = 4;
        return;
    }
    if (f == Fixture::Program || f == Fixture::Profile) {
        setup_.version = "0.2.2";
        ModRow prog = mod("Reequilíbrio com programa alterado (exemplo)", false, "Arquivo", "2.1", false, {"param/gameparam/gameparamna.parambnd.dcx"});
        prog.problem = "program";
        prog.reason = "It carries a changed program (EBOOT.BIN).";
        prog.features = {"program"};
        ModRow failed = mod("Programa que não deu certo (exemplo)", false, "Arquivo", "1.0", false, {});
        failed.problem = "program_failed";
        failed.program_problem = "the difference was made from another version of the game.";
        failed.features = {"program"};
        ModRow patched = mod("Ajustes da câmera (exemplo)", true, "Nexus", "1.4", false, {});
        patched.features = {"patches"};
        ModRow music = mod("Trilha alternativa (exemplo)", true, "Pasta", "", true, {"sound/ds_bgm_m01/1.wav", "sound/ds_bgm_m01/1.loop", "movie/ds_title.webm"});
        music.features = {"open_audio", "open_movie"};
        ModRow world = mod("Mundo novo (exemplo)", true, "GitHub", "0.3", false, {"soulbrandt/areas.toml", "map/m09_00_00_00/m09_00_00_00.flver", "map/mapstudio/m09_00_00_00.msb"});
        world.features = {"new_world"};
        ModRow plug = mod("Contador de quadros (exemplo)", true, "Pasta", "", false, {});
        plug.features = {"plugin"};
        ModRow params = mod(kRebal, true, "Arquivo", "0.4", false, {"param/gameparam/gameparamna.parambnd.dcx"});
        params.merged = 1;
        ModRow params2 = mod("Armas extras (exemplo)", true, "Arquivo", "1.0", false, {"param/gameparam/gameparamna.parambnd.dcx"});
        params2.merged = 1;
        ModRow desp = mod("Archstones melhores (exemplo)", false, "Arquivo", "1.2", false, {});
        desp.problem = "no_game_files";
        desp.reason = "There are no files laid out like the game's folders.";
        desp.compat.analysed = desp.compat.needs_program = desp.compat.convertible = desp.compat.blocks = true;
        {
            CompatNote n;
            n.kind = "despatcher";
            n.action = "convert";
            n.confidence = "high";
            n.message_pt = "Este mod foi feito para o programa DeSPatcher, que o Soulbrandt não usa. O Mod Manager pode montar o mod a partir do seu jogo, sem rodar o programa.";
            n.message_en = "This mod was made for the DeSPatcher program, which Soulbrandt does not use.";
            n.button_pt = "Montar a partir do seu jogo";
            n.needs_program = true;
            desp.compat.notes.push_back(std::move(n));
        }
        lib_.mods = {music, world, patched, plug, params, params2, prog, failed, desp};
        for (auto& m : lib_.mods) {
            m.areas.clear();
            for (const auto& r : m.file_rows) {
                const std::string top = r.path.substr(0, r.path.find('/'));
                if (std::find(m.areas.begin(), m.areas.end(), top) == m.areas.end()) m.areas.push_back(top);
            }
        }
        setup_.mods_present = lib_.mods.size();
        if (f == Fixture::Profile) {
            lib_.profile.present = lib_.profile.usable = true;
            lib_.profile.file_name = "soulbrandt.me3";
            lib_.profile.missing = {"Pasta Antiga"};
            lib_.profile.plugins = {{"plugins\\framecounter.dll", "framecounter.dll", "not_allowed"}, {"plugins\\camera.dll", "camera.dll", "allowed"}};
        }
        return;
    }
    if (f == Fixture::Merged) {
        // two texture mods that change different pictures of menu/menu.tpf.dcx, and the pack the manager made from them
        ModRow mg = mod(kMergedName, true, "Pasta", "", true, {"menu/menu.tpf.dcx"});
        mg.made_by_manager = true;
        mg.reinstall_how.clear();
        mg.reinstall_why.clear();
        ModRow hd = mod(kHdui, true, "Nexus", "1.3", true, {"menu/menu.tpf.dcx", "menu/icon.tpf.dcx"});
        hd.group = "Visual";
        hd.hints.push_back({"warning", "conflict.hidden_textures",
                            "Parte do que este mod muda no arquivo menu/menu.tpf.dcx fica escondida por outro mod: 12 textura(s). O Mod Manager junta as duas em um mod pr\xC3\xB3prio.",
                            "Some of this mod's changes in menu/menu.tpf.dcx are hidden by another mod."});
        ModRow ic = mod("Iconos de itens em alta (exemplo)", true, "Arquivo", "2.0", true, {"menu/menu.tpf.dcx", "menu/readme.txt"});
        ic.group = "Visual";
        ic.hints.push_back({"info", "mod.unread_files", "1 arquivo(s) deste mod n\xC3\xA3o s\xC3\xA3o usados pelo jogo: 1 (n\xC3\xA3o \xC3\xA9 do jogo). Eles n\xC3\xA3o mudam nada.", "1 of its files are not used by the game: 1 (not a game file). They change nothing."});
        ModRow old = mod(kFog, true, "Nexus", "1.0", true, {"menu/menu.tpf.dcx"});
        old.group = "Visual";
        old.hints.push_back({"warning", "conflict.hidden_files", "Este mod muda o arquivo menu/menu.tpf.dcx, mas outro mod acima dele tamb\xC3\xA9m muda e o jogo usa s\xC3\xB3 o de cima. Nada a combinar aqui.", "This mod changes menu/menu.tpf.dcx, but another mod above it changes it too and the game uses only the higher one. Nothing to combine here."});
        lib_.mods = {mg, hd, ic, old};
        setup_.mods_present = lib_.mods.size();
        return;
    }
    if (f == Fixture::His) {
        // A library like the owner's: long names, two gameplay mods, one file two mods both change, the merged pack, and restore points
        // that the automatic merge used to make several at a time (English labels, reason "merge").
        ModRow mg = mod(kMergedName, true, "Pasta", "", true, {"menu/menu.tpf.dcx"});
        mg.made_by_manager = true;
        mg.reinstall_how.clear();
        mg.reinstall_why.clear();
        ModRow pt = mod(kPtbr, true, "GitHub", "0.1.7", true, {"font/na_english/dsfont24.tpf.dcx", "msg/na_english/menu.msgbnd.dcx", "menu/menu.tpf.dcx"});
        pt.catalog = "ptbr";
        pt.group = "Idioma";
        ModRow dub = mod("Dublagem Demon's Souls Oficial Para Playstation 3", true, "Nexus", "1.1", true, {"sound/ds_bgm_m01.mowb", "sound/ds_vo_boss.mowb", "sfx/voice.fev"});
        dub.group = "Som";
        ModRow nex = mod("The Nexus Reimagined", true, "Nexus", "0.2.4", false, {"map/mapstudio/m00_00_00_00.msb", "obj/o0100.objbnd.dcx", "param/gameparam/gameparamna.parambnd.dcx", "sound/ds_bgm_m01.mowb", "sound/ds_sfx_m00.fsb", "menu/menu.tpf.dcx"});
        nex.why_offline = {"maps", "objects", "params"};
        nex.areas = {"map", "obj", "param", "sound", "sfx", "menu"};
        nex.hints.push_back({"warning", "conflict.hidden_files", "\"Dublagem Demon's Souls Oficial Para Playstation 3\" esconde 1 arquivo de \"The Nexus Reimagined\" (sound/ds_bgm_m01.mowb): o jogo usa s\xC3\xB3 a c\xC3\xB3pia do mod de cima. Suba \"The Nexus Reimagined\" na ordem se preferir os arquivos dele.", "\"Dublagem Demon's Souls Oficial Para Playstation 3\" hides 1 file of \"The Nexus Reimagined\" (sound/ds_bgm_m01.mowb): the game uses only the higher mod's copy. Move \"The Nexus Reimagined\" up if you prefer its files."});
        ModRow rem = mod("Demon's Souls PC Remaster", true, "Nexus", "1.0", false, {"map/mapstudio/m01_00_00_00.msb", "map/mapstudio/m02_00_00_00.msb", "menu/menu.tpf.dcx", "param/drawparam/m01.drawparam.dcx"});
        rem.why_offline = {"maps"};
        rem.areas = {"map", "menu", "param"};
        ModRow arch = mod("Better Archstones", false, "Arquivo", "0.3", false, {"script/m01.luabnd.dcx"});
        arch.why_offline = {"scripts"};
        ModRow lens = mod("Lens Flare Fix for RPCS3 and Depth of Field disabled", true, "Nexus", "1.0", true, {"sfx/frpg_sfxbnd_commoneffects.ffxbnd.dcx", "param/drawparam/m01.drawparam.dcx"});
        lens.group = "Visual";
        lib_.mods = {mg, pt, dub, nex, rem, arch, lens};
        for (auto& m : lib_.mods)
            if (m.areas.empty())
                for (const auto& r : m.file_rows) {
                    const std::string top = r.path.substr(0, r.path.find('/'));
                    if (std::find(m.areas.begin(), m.areas.end(), top) == m.areas.end()) m.areas.push_back(top);
                }
        setup_.mods_present = lib_.mods.size();
        setup_.version = "0.2.2";
        const int64_t t0 = int64_t(std::time(nullptr)) - 3600;
        restore_ = {
            {"h12", "Before installing Combined mods (made by the manager)", "merge", t0 + 600, true, 7, 6},
            {"h11", "Before removing Combined mods (made by the manager)", "uninstall", t0 + 100, true, 7, 6},
            {"h10", "Before updating Combined mods (made by the manager)", "merge", t0 + 99, true, 7, 6},
            {"h9", "Before installing Combined mods (made by the manager)", "merge", t0 + 98, true, 7, 6},
            {"h8", "Before removing Combined mods (made by the manager)", "uninstall", t0 + 97, true, 7, 6},
            {"h7", "Before installing Combined mods (made by the manager)", "merge", t0 + 96, true, 7, 6},
            {"h6", "Before installing Dublagem Demon's Souls Oficial Para Playstation 3", "install", t0 - 4000, true, 6, 5},
            {"h5", "Before updating The Nexus Reimagined", "update", t0 - 9000, true, 5, 5},
            {"h4", "Depois de arrumar a ordem (tudo ok)", "manual", t0 - 20000, false, 5, 5},
            {"h3", "Before installing Demon's Souls PC Remaster", "install", t0 - 90000, true, 4, 4},
            {"h2", "Before changing the version of Tradu\xC3\xA7\xC3\xA3o PT-BR", "variant", t0 - 170000, true, 4, 4},
            {"h1", "Before installing Lens Flare Fix for RPCS3 and Depth of Field disabled", "install", t0 - 260000, true, 3, 3},
        };
        recompute_conflicts();
        return;
    }
    // the library of the mockup
    ModRow ptbr = mod(kPtbr, true, "GitHub", "0.1.2", true, {"font/na_english/dsfont24.tpf.dcx", "msg/na_english/menu.msgbnd.dcx", "menu/menu.tpf.dcx", "menu/menu.drb"});
    ptbr.page_url = "https://github.com/StarKillerChief/demons-souls-pt-br";
    ptbr.color = "#5e7d3b";
    ptbr.group = "Idioma";
    ModRow flare = mod(kFlare, true, "Nexus", "1.9", true, {"sfx/frpg_sfxbnd_commoneffects.ffxbnd.dcx"});
    flare.nexus_mod_id = 2210;
    flare.update = "2.0";
    flare.group = "Visual";
    ModRow fog = mod(kFog, true, "Nexus", "1.0", true, {"param/drawparam/m01_00_00_00.drawparam.dcx"});
    fog.group = "Visual";
    fog.variants = {"Suave", "Forte", "Noite escura"};
    fog.variant = 0;
    ModRow hdui = mod(kHdui, true, "Nexus", "1.3", true, {"menu/menu.tpf.dcx", "menu/icon.tpf.dcx", "menu/item.tpf.dcx"});
    hdui.group = "Visual";
    hdui.note = "Testar com a tradução: menu de itens.";
    ModRow rebal = mod(kRebal, false, "Arquivo", "0.4", false, {"param/gameparam/gameparamna.parambnd.dcx"});
    rebal.color = "#8a3227";
    rebal.group = "Testes";
    ptbr.catalog = "ptbr";
    ptbr.generated = true;
    ptbr.reinstall_how.clear();
    ptbr.reinstall_why = "generated";
    ptbr.options = "fonts=novas";
    flare.catalog = "flare";
    fog.catalog = "fog";
    fog.variants = {"Suave", "Forte", "Noite escura"};
    hdui.catalog = "hdui";
    lib_.mods = {ptbr, flare, fog, hdui, rebal};
    for (auto& m : lib_.mods) {
        m.areas.clear();
        for (const auto& r : m.file_rows) {
            const std::string top = r.path.substr(0, r.path.find('/'));
            if (std::find(m.areas.begin(), m.areas.end(), top) == m.areas.end()) m.areas.push_back(top);
        }
    }
    setup_.mods_present = 5;
    if (f == Fixture::Clash) {   // the last one is off, clashes with the one above it and has to be higher than it when both are on
        const char *pt = "O segundo j\xC3\xA1 traz o primeiro dentro dele.", *en = "The second already has the first one inside.";
        lib_.mods[4].clash.push_back({kHdui, pt, en, kRebal});
        lib_.mods[3].clash.push_back({kRebal, pt, en, kRebal});
    }
    if (f == Fixture::Open) running_ = true;
    if (f == Fixture::FirstDone) {
        ModRow only = lib_.mods.front();
        only.group.clear();
        only.color.clear();
        lib_.mods = {only};
    }

    const int64_t now = int64_t(std::time(nullptr));
    restore_ = {
        {"p4", "Before testing the rebalance", "manual", now - 600, false, 5, 4},
        {"p3", "Before updating Correção de reflexo de lente (exemplo)", "update", now - 3 * 3600, true, 5, 4},
        {"p2", "Tudo funcionando (sombras ok)", "manual", now - 6 * 86400, false, 3, 3},
        {"p1", "Before installing Ícones de interface em HD (exemplo)", "install", now - 7 * 86400, true, 2, 2},
    };
    restore_[0].label = "Antes de testar o rebalanceamento";
    recompute_conflicts();
}

void FixtureBackend::recompute_conflicts() {
    // same rule as the core: the higher mod wins a file; only mods that are on take part
    std::map<std::string, std::vector<std::string>> providers;
    for (auto& m : lib_.mods) {
        m.lose = m.win = m.win_mods = 0;
        m.lose_to.clear();
        if (!m.on) continue;
        for (const auto& r : m.file_rows) providers[r.path].push_back(m.name);
    }
    std::map<std::string, std::set<std::string>> beaten;
    for (auto& m : lib_.mods) {
        for (auto& r : m.file_rows) {
            r.lost = false;
            r.other.clear();
            if (!m.on) continue;
            const auto& p = providers[r.path];
            if (p.size() < 2) continue;
            if (p.front() == m.name) {
                r.other = p[1];
                ++m.win;
                for (size_t k = 1; k < p.size(); ++k) beaten[m.name].insert(p[k]);
            } else {
                r.lost = true;
                r.other = p.front();
                ++m.lose;
                if (m.lose_to.empty()) m.lose_to = p.front();
            }
        }
        m.win_mods = int(beaten[m.name].size());
        std::stable_sort(m.file_rows.begin(), m.file_rows.end(), [](const FileRow& a, const FileRow& b) { return a.lost > b.lost; });
    }
}

bool FixtureBackend::load_library(LibraryView& out, ErrorInfo&) {
    out = lib_;
    out.game_running = running_;
    std::vector<std::string> higher;
    for (ModRow& m : out.mods) {
        if (!m.rando_code.empty() && m.on) m.rando_above = higher;
        for (const FileRow& f : m.file_rows)
            if (m.on && f.path.rfind("param/gameparam/", 0) == 0) {
                higher.push_back(m.name);
                break;
            }
    }
    return true;
}

RandoInfo FixtureBackend::randomizer_info() {
    for (const auto& m : lib_.mods)
        if (!m.rando_code.empty()) return {true, false, m.rando_code};
    return {};
}

OpResult FixtureBackend::randomizer_apply(const std::string& code, const ProgressFn& progress, const std::atomic<bool>*) {
    if (progress) progress({"extract", 100, 1, 1, "Item Randomizer"});
    size_t at = 0;   // a new one goes to the top; a re-roll keeps the player's position
    for (size_t i = 0; i < lib_.mods.size(); ++i)
        if (lib_.mods[i].name == "Item Randomizer") at = i;
    remove_mod("Item Randomizer");
    ModRow m = mod("Item Randomizer", true, "Randomizer", "", false, {"param/gameparam/gameparamna.parambnd.dcx"});
    m.rando_code = code;
    m.reinstall_how.clear();
    lib_.mods.insert(lib_.mods.begin() + long(std::min(at, lib_.mods.size())), m);
    recompute_conflicts();
    OpResult r;
    r.name = m.name;
    r.enabled = true;
    for (const ModRow& o : lib_.mods)
        if (o.on && o.name != m.name)
            for (const FileRow& f : o.file_rows)
                if (f.path.rfind("param/gameparam/", 0) == 0) {
                    r.notes.push_back(o.name);
                    break;
                }
    return r;
}

bool FixtureBackend::randomizer_spoiler(std::vector<RandoRow>& out, ErrorInfo&) {
    out = {{"key", "Chave de exemplo", "Poção de exemplo", "2-1"}, {"map", "Anel de exemplo", "Espada de exemplo", "1-1"}, {"map", "Escudo de exemplo", "Erva de exemplo x3", "5-1"},
           {"enemy", "Pedra de exemplo", "Erva de exemplo", "1-1, 1-2"}, {"boss", "Alma de exemplo", "Outra alma de exemplo", ""}, {"shop", "Arco de exemplo", "Adaga de exemplo", ""},
           {"start", "Lança de exemplo", "Espada de exemplo", "1000"}};
    return true;
}

OpResult FixtureBackend::set_enabled(const std::string& name, bool on) {
    if (lib_.profile.usable) {   // the core refuses the same way (ErrorCode::ProfileActive)
        OpResult r;
        r.ok = false;
        r.error = {14, "soulbrandt.me3", "Soulbrandt is reading a mod profile, so this change would do nothing.", "Change the profile, or remove it."};
        return r;
    }
    for (auto& m : lib_.mods)
        if (m.name == name) m.on = on;
    recompute_conflicts();
    return {};
}

OpResult FixtureBackend::move(const std::string& name, int how, unsigned amount) {
    auto& v = lib_.mods;
    auto it = std::find_if(v.begin(), v.end(), [&](const ModRow& m) { return m.name == name; });
    if (it == v.end()) return {};
    const size_t i = size_t(it - v.begin());
    size_t to = i;
    if (how == 0 && i > 0) to = i - 1;
    else if (how == 1 && i + 1 < v.size()) to = i + 1;
    else if (how == 2) to = 0;
    else if (how == 3) to = v.size() - 1;
    else if (how == 4) to = std::min<size_t>(amount, v.size() - 1);
    ModRow row = std::move(*it);
    v.erase(it);
    v.insert(v.begin() + long(to), std::move(row));
    recompute_conflicts();
    return {};
}

OpResult FixtureBackend::set_meta(const std::string& name, const MetaChange& c) {
    for (auto& m : lib_.mods)
        if (m.name == name) {
            if (c.has_note) m.note = c.note;
            if (c.has_color) m.color = c.color;
            if (c.has_group) m.group = c.group;
        }
    return {};
}

AnalysisResult FixtureBackend::analyze(const std::string& path) {
    AnalysisResult a;
    a.suggested_name = "Pacote de exemplo";
    const std::string low = [&] {
        std::string s = path;
        for (char& c : s) c = char(std::tolower((unsigned char)c));
        return s;
    }();
    if (low.find("variants") != std::string::npos) {
        a.suggested_name = kFog;
        a.needs_choice = true;
        a.variants = {{0, "Suave", 4, 3u << 20, true}, {1, "Forte", 4, 3u << 20, true}, {2, "Noite escura", 5, 4u << 20, true}};
    }
    return a;
}

OpResult FixtureBackend::install(const std::string&, const std::string& name, int variant, bool, const ProgressFn& progress, const std::atomic<bool>*) {
    for (const char* step : {"snapshot", "extract", "swap", "finish"})
        if (progress) progress({step, 50, 1, 2, ""});
    OpResult r;
    r.name = name.empty() ? "Pacote de exemplo" : name;
    ModRow m = mod(r.name.c_str(), false, "Arquivo", "", true, {"menu/example.tpf.dcx"});
    m.areas = {"menu"};
    if (variant >= 0) {
        m.variants = {"Suave", "Forte", "Noite escura"};
        m.variant = variant;
    }
    lib_.mods.push_back(m);
    recompute_conflicts();
    return r;
}

OpResult FixtureBackend::switch_variant(const std::string& name, int variant, const ProgressFn& progress, const std::atomic<bool>*) {
    if (progress) progress({"extract", 60, 1, 2, ""});
    for (auto& m : lib_.mods)
        if (m.name == name) m.variant = variant;
    OpResult r;
    r.name = name;
    return r;
}

OpResult FixtureBackend::uninstall(const std::string& name, const ProgressFn&, const std::atomic<bool>*) {
    lib_.mods.erase(std::remove_if(lib_.mods.begin(), lib_.mods.end(), [&](const ModRow& m) { return m.name == name; }), lib_.mods.end());
    recompute_conflicts();
    return {};
}

OpResult FixtureBackend::fix(const std::string& name, const ProgressFn&, const std::atomic<bool>*) {
    for (auto& m : lib_.mods)
        if (m.name == name) {
            m.problem.clear();
            m.reason.clear();
            m.can_fix = false;
        }
    OpResult r;
    r.name = name;
    return r;
}

OpResult FixtureBackend::reinstall(const std::string& name, const ProgressFn& progress, const std::atomic<bool>*) {
    for (const char* step : {"snapshot", "extract", "swap", "finish"})
        if (progress) progress({step, 50, 1, 2, ""});
    for (size_t i = 0; i < deleted_.size(); ++i)
        if (deleted_[i].name == name) {
            lib_.mods.push_back(deleted_[i]);
            deleted_.erase(deleted_.begin() + long(i));
            lib_.gone.erase(std::remove_if(lib_.gone.begin(), lib_.gone.end(), [&](const GoneMod& g) { return g.name == name; }), lib_.gone.end());
            break;
        }
    OpResult r;
    r.name = name;
    return r;
}

OpResult FixtureBackend::update(const std::string& name, bool, const ProgressFn& progress, const std::atomic<bool>*) {
    if (progress) progress({"download", 50, 1, 2, ""});
    for (auto& m : lib_.mods)
        if (m.name == name && !m.update.empty()) {
            m.version = m.update;
            m.update.clear();
            m.just_updated = true;
        }
    OpResult r;
    r.name = name;
    return r;
}

bool FixtureBackend::restore_list(std::vector<RestoreRow>& out, ErrorInfo&) {
    out = restore_;
    return true;
}

bool FixtureBackend::restore_diff(const std::string&, std::vector<DiffRow>& out, ErrorInfo&) {
    out = {{'~', kFlare, "diff.other_version"}, {'~', kRebal, "diff.turns_off"}, {'=', kPtbr, "diff.same"}};
    return true;
}

OpResult FixtureBackend::restore_create(const std::string& label, const ProgressFn&) {
    RestoreRow r{"pn", label, "manual", int64_t(std::time(nullptr)), false, int(lib_.mods.size()), 0};
    for (const auto& m : lib_.mods) r.on += m.on ? 1 : 0;
    restore_.insert(restore_.begin(), r);
    return {};
}

OpResult FixtureBackend::restore_delete(const std::vector<std::string>& ids) {
    restore_.erase(std::remove_if(restore_.begin(), restore_.end(), [&](const RestoreRow& r) { return std::find(ids.begin(), ids.end(), r.id) != ids.end(); }), restore_.end());
    return {};
}

OpResult FixtureBackend::restore_apply(const std::string&, const ProgressFn& progress, const std::atomic<bool>*) {
    if (progress) progress({"restore", 70, 1, 2, ""});
    return {};
}

// --- the catalog, updates, collections (all made up) -------------------------------------------------------------------------

namespace {
std::string find_fixture_index(const std::string& given) {
    if (!given.empty()) return given;
    if (const char* e = std::getenv("DESMM_FIXTURE_INDEX"); e && *e) return e;
    return {};
}
}  // namespace

const CatalogData& FixtureBackend::catalog_data() {
    if (catalog_loaded_) return catalog_;
    catalog_loaded_ = true;
    const std::string path = find_fixture_index(index_path_);
    if (path.empty()) return catalog_;
    auto text = desmm::read_text_file(path_from_utf8(path));
    if (!text.ok()) return catalog_;
    auto d = parse_catalog_index(text.value(), "fixture");
    if (d.ok()) {
        catalog_ = std::move(d.value());
        catalog_.sources.push_back({"(fixture)", true, false, catalog_.entries.size(), ""});
    }
    return catalog_;
}

bool FixtureBackend::catalog_load(bool, CatalogView& out, ErrorInfo& err) {
    const CatalogData& d = catalog_data();
    if (d.entries.empty()) {
        err.code = 41;
        err.message = "The fixture catalog file was not found.";
        return false;
    }
    out = catalog_view_of(d);
    return true;
}

void FixtureBackend::remove_mod(const std::string& name) {
    lib_.mods.erase(std::remove_if(lib_.mods.begin(), lib_.mods.end(), [&](const ModRow& m) { return m.name == name; }), lib_.mods.end());
    recompute_conflicts();
}

OpResult FixtureBackend::install_catalog(const CatalogRequest& rq, const ProgressFn& progress, const std::atomic<bool>*) {
    catalog_installs.push_back(rq.id);
    const CatalogData& d = catalog_data();
    const CatalogEntry* e = d.find(rq.id);
    OpResult r;
    if (!e) {
        r.ok = false;
        r.error.code = 3;
        return r;
    }
    if (e->source.kind == "nexus" && !nx_.signed_in) {
        r.ok = false;
        r.error.code = 49;
        r.related = {e->homepage};
        return r;
    }
    auto add = [&](const CatalogEntry& x, const std::string& variant_id, const std::string& extra, const std::string& folder) {
        ModRow m = mod(folder.c_str(), true, x.source.kind == "nexus" ? "Nexus" : "GitHub", x.version.c_str(), x.online != "gameplay", {"menu/example.tpf.dcx"});
        m.areas = {"menu"};
        m.catalog = x.id;
        m.extra = extra;
        if (!variant_id.empty() && x.main_variants() > 1) {
            for (const auto& v : x.variants)
                if (!v.optional) m.variants.push_back(v.label.get("pt-BR"));
            int i = 0;
            for (const auto& v : x.variants) {
                if (v.optional) continue;
                if (v.id == variant_id) m.variant = i;
                ++i;
            }
        }
        lib_.mods.push_back(std::move(m));
    };
    for (const auto& id : e->requires_) {
        const CatalogEntry* q = rq.with_requirements ? d.find(id) : nullptr;
        bool have = false;
        for (const auto& m : lib_.mods) have = have || m.catalog == id;
        if (q && !have) {
            add(*q, "", "", q->folder_name());
            r.names.push_back(q->folder_name());
        }
    }
    std::string variant = rq.variant;
    if (variant.empty())
        for (const auto& v : e->variants)
            if (!v.optional && v.recommended) variant = v.id;
    lib_.mods.erase(std::remove_if(lib_.mods.begin(), lib_.mods.end(), [&](const ModRow& m) { return rq.replace && m.catalog == e->id && m.extra.empty(); }), lib_.mods.end());
    add(*e, variant, "", e->folder_name());
    r.names.push_back(e->folder_name());
    for (const auto& x : rq.extras) {
        for (const auto& v : e->variants)
            if (v.optional && v.id == x) {
                add(*e, "", x, e->folder_name() + " - " + v.label.get("en"));
                r.names.push_back(e->folder_name() + " - " + v.label.get("en"));
            }
    }
    for (const char* step : {"resolve", "download", "verify", "extract", "swap", "finish"})
        if (progress) progress({step, 50, 1, 2, ""});
    recompute_conflicts();
    r.name = e->folder_name();
    r.enabled = true;
    return r;
}

bool FixtureBackend::check_updates(std::vector<UpdateRow>& out, ErrorInfo&, bool) {
    out.clear();
    for (const auto& m : lib_.mods)
        if (!m.update.empty()) {
            UpdateRow u;
            u.name = m.name;
            u.installed = m.version;
            u.latest = m.update;
            u.available = true;
            u.notes = "Example notes.";
            out.push_back(u);
        }
    return true;
}

bool FixtureBackend::catalog_sources(std::vector<SourceCfgRow>& out, ErrorInfo&) {
    out = sources_;
    return true;
}

OpResult FixtureBackend::set_catalog_sources(const std::vector<SourceCfgRow>& s) {
    for (const auto& x : s)
        if (x.url.compare(0, 7, "http://") == 0) {
            OpResult r;
            r.ok = false;
            r.error.code = 40;
            r.error.subject = x.url;
            return r;
        }
    sources_ = s;
    return {};
}

OpResult FixtureBackend::collection_export(const std::string& name, const std::string& author, ShareResult& out) {
    Collection c;
    c.name = name;
    c.author = author;
    for (const auto& m : lib_.mods) {
        if (!m.extra.empty() || m.made_by_manager) continue;
        CollectionItem it;
        it.id = m.catalog;
        it.name = m.name;
        it.version = m.version;
        it.on = m.on;
        c.items.push_back(std::move(it));
    }
    if (c.items.empty()) {
        OpResult r;
        r.ok = false;
        r.error.code = 1;
        return r;
    }
    out.code = collection_to_code(c);
    out.file_text = collection_to_file_text(c);
    out.mods = int(c.items.size());
    for (const std::string& k : collection_keys(out)) my_collections_.insert(k);
    return {};
}

bool FixtureBackend::collection_plan(const std::string& text, PlanView& out, ErrorInfo& err) {
    size_t i = 0;
    while (i < text.size() && std::isspace((unsigned char)text[i])) ++i;
    auto c = (i < text.size() && text[i] == '{') ? collection_from_file_text(text) : collection_from_code(text);
    if (!c.ok()) {
        err.code = int(c.error().code);
        err.message = c.error().message;
        err.hint = c.error().hint;
        return false;
    }
    const CatalogData& d = catalog_data();
    out = PlanView{};
    out.name = c->name;
    out.author = c->author;
    out.text = collection_to_file_text(c.value());
    out.mine = my_collections_.count(collection_key(c.value())) > 0;
    for (const auto& it : c->items) {
        PlanRow p;
        p.id = it.id;
        p.name = it.name;
        p.version = it.version;
        p.homepage = it.homepage;
        const CatalogEntry* e = it.id.empty() ? nullptr : d.find(it.id);
        if (e) {
            p.name = e->name;
            if (p.homepage.empty()) p.homepage = e->homepage;
        }
        const ModRow* have = nullptr;
        for (const auto& m : lib_.mods)
            if ((!it.id.empty() && m.catalog == it.id && m.extra.empty()) || m.name == p.name) have = &m;
        if (have) {
            p.installed_version = have->version;
            bool comparable = false;
            const bool same = it.version == have->version || (compare_versions(it.version, have->version, &comparable) == 0 && comparable);
            p.state = !it.version.empty() && !have->version.empty() && !same ? "differs" : "present";
        } else if (e) {
            p.state = e->installable() ? "install" : "unavailable";
            if (p.state == "install") ++out.to_install;
            else p.note = "Downloads from Nexus Mods are not available yet.";
        } else {
            p.state = "unknown";
            p.note = "This mod is not in any catalog.";
        }
        out.rows.push_back(std::move(p));
    }
    return true;
}

OpResult FixtureBackend::collection_install(const std::string& text, bool, bool defer_nexus, const ProgressFn& progress, const std::atomic<bool>*) {
    PlanView plan;
    ErrorInfo err;
    if (!collection_plan(text, plan, err)) {
        OpResult r;
        r.ok = false;
        r.error = err;
        return r;
    }
    collection_deferred.push_back(defer_nexus);
    OpResult res;
    for (const auto& row : plan.rows)
        if (row.state == "install") {
            CatalogRequest rq;
            rq.id = row.id;
            auto r = install_catalog(rq, progress, nullptr);
            if (!r.ok) return r;
            for (auto& n : r.names) res.names.push_back(n);
        }
    if (!res.names.empty()) res.name = res.names.front();
    return res;
}

OpResult FixtureBackend::read_text_file(const std::string& path, std::string& out) {
    auto t = desmm::read_text_file(path_from_utf8(path), 4u << 20);
    OpResult r;
    if (!t.ok()) {
        r.ok = false;
        r.error.code = 2;
        return r;
    }
    out = std::move(t.value());
    return r;
}

OpResult FixtureBackend::write_text_file(const std::string& path, const std::string& text) {
    OpResult r;
    if (!write_file_atomic(path_from_utf8(path), text).ok()) {
        r.ok = false;
        r.error.code = 2;
    }
    return r;
}

OpResult FixtureBackend::prepare_art(const ProgressFn& progress, const std::atomic<bool>*, int* made) {
    for (int i = 0; i <= 9; ++i)
        if (progress) progress({"art", i * 100.0 / 9, uint64_t(i), 9, i == 0 ? "logo.png" : "13.png"});
    art_needed_ = false;
    if (made) *made = 9;
    return {};
}

}  // namespace desmm::ui

namespace desmm::ui {
void FixtureBackend::set_mod_catalog(const std::string& name, const std::string& catalog_id) {
    for (auto& m : lib_.mods)
        if (m.name == name) m.catalog = catalog_id;
}
}  // namespace desmm::ui

namespace desmm::ui {

void FixtureBackend::set_adapted() {
    int n = 0;
    for (auto& m : lib_.mods) {
        if (m.generated || n >= 2) continue;
        m.adapted = true;
        m.adapted_for = "0.2.2";
        m.nexus_mod_id = 4821 + n;
        ++n;
    }
}

void FixtureBackend::set_translation() {
    if (lib_.mods.empty()) return;
    ModRow m = lib_.mods.front();
    m.name = "Tradu\xC3\xA7\xC3\xA3o PT-BR";
    m.generated = true;
    m.catalog.clear();
    for (const auto& e : lib_.mods)
        if (e.name == m.name) return;
    lib_.mods.push_back(std::move(m));
}

}  // namespace desmm::ui

namespace desmm::ui {

bool FixtureBackend::report_set(ReportSet& out) {
    ShareResult share;
    Collection current;
    if (collection_export("My game", std::string(), share).ok)
        if (auto c = collection_from_file_text(share.file_text); c.ok()) current = c.value();
    out = make_report_set(std::move(current), saved_collections);
    return true;
}

void FixtureBackend::remember_collection(const std::string& file_text) {
    if (auto c = collection_from_file_text(file_text); c.ok()) saved_collections.insert(saved_collections.begin(), c.value());
}

}  // namespace desmm::ui

namespace desmm::ui {

void FixtureBackend::set_labels() {
    if (lib_.mods.empty()) return;
    const ModRow base = lib_.mods.back();
    auto row = [&](const char* name, const char* source, const char* version, bool online) {
        ModRow m = base;
        m.name = name;
        m.source = source;
        m.version = version;
        m.on = true;
        m.online = online;
        m.group.clear();
        m.color.clear();
        m.note.clear();
        m.catalog.clear();
        m.variants.clear();
        m.variant = -1;
        m.lose = m.win_mods = 0;
        m.problem.clear();
        m.features.clear();
        m.hints.clear();
        m.update.clear();
        m.why_offline = online ? std::vector<std::string>{} : std::vector<std::string>{"params"};
        return m;
    };
    ModRow a = row("Better Archstones", "Arquivo", "", false);
    a.adapted = true;
    a.variants = {"Viajar para qualquer archstone liberada", "Original"};
    a.variant = 0;
    ModRow b = row("Unisex Armor Simplified", "Arquivo", "", false);
    b.adapted = true;
    b.nexus_mod_id = 4821;
    ModRow c = row("Hi-Res Font Update with Button Glyphs", "Nexus", "1.00", true);
    c.update = "2.0";
    c.win_mods = 1;
    c.note = "x";
    ModRow d = row("Boletaria Reborn Graphics Pack - texturas, c\xC3\xA9u e n\xC3\xA9voa em alta defini\xC3\xA7\xC3\xA3o", "Nexus", "2.1", true);
    d.lose = 2;
    d.features = {"patches", "plugin"};
    d.just_updated = true;
    d.queued = true;
    d.hints = {{"warning", "x", "x", "x"}};
    d.variants = {"Suave", "Forte"};
    d.variant = 1;
    d.adapted = true;
    lib_.mods = {a, b, c, d};
}

}  // namespace desmm::ui
