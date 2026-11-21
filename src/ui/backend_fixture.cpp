// SPDX-License-Identifier: MIT
#include "ui/backend_fixture.hpp"

#include <algorithm>
#include <ctime>
#include <map>

namespace desmm::ui {

namespace {

ModRow mod(const char* name, bool on, const char* src, const char* ver, bool online, std::vector<std::string> files) {
    ModRow m;
    m.name = name;
    m.on = on;
    m.source = src;
    m.version = ver;
    m.online = online;
    m.files = files.size();
    for (auto& f : files) m.file_rows.push_back({f, false, ""});
    return m;
}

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
    // the library of the mockup
    ModRow ptbr = mod(kPtbr, true, "GitHub", "0.1.2", true, {"font/na_english/dsfont24.tpf.dcx", "msg/na_english/menu.msgbnd.dcx", "menu/menu.tpf.dcx", "menu/menu.drb"});
    ptbr.color = "#5e7d3b";
    ptbr.group = "Idioma";
    ModRow flare = mod(kFlare, true, "Nexus", "1.9", true, {"sfx/frpg_sfxbnd_commoneffects.ffxbnd.dcx"});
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
    lib_.mods = {ptbr, flare, fog, hdui, rebal};
    for (auto& m : lib_.mods) {
        m.areas.clear();
        for (const auto& r : m.file_rows) {
            const std::string top = r.path.substr(0, r.path.find('/'));
            if (std::find(m.areas.begin(), m.areas.end(), top) == m.areas.end()) m.areas.push_back(top);
        }
    }
    setup_.mods_present = 5;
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
        m.lose = m.win = 0;
        m.lose_to.clear();
        if (!m.on) continue;
        for (const auto& r : m.file_rows) providers[r.path].push_back(m.name);
    }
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
            } else {
                r.lost = true;
                r.other = p.front();
                ++m.lose;
                if (m.lose_to.empty()) m.lose_to = p.front();
            }
        }
        std::stable_sort(m.file_rows.begin(), m.file_rows.end(), [](const FileRow& a, const FileRow& b) { return a.lost > b.lost; });
    }
}

bool FixtureBackend::load_library(LibraryView& out, ErrorInfo&) {
    out = lib_;
    out.game_running = running_;
    return true;
}

OpResult FixtureBackend::set_enabled(const std::string& name, bool on) {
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

OpResult FixtureBackend::update(const std::string& name, const ProgressFn& progress, const std::atomic<bool>*) {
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

OpResult FixtureBackend::restore_apply(const std::string&, const ProgressFn& progress, const std::atomic<bool>*) {
    if (progress) progress({"restore", 70, 1, 2, ""});
    return {};
}

}  // namespace desmm::ui
