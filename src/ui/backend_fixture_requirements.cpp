// SPDX-License-Identifier: MIT
// Made-up requirements and a made-up download queue, so the requirement screens can be drawn without Nexus.
#include "ui/backend_fixture.hpp"

namespace desmm::ui {

namespace {

ReqItem item(int64_t id, const char* name, const char* action, bool main = false, uint64_t mb = 0, const char* why = "") {
    ReqItem r;
    r.mod_id = id;
    r.name = name;
    r.action = action;
    r.main = main;
    r.size = mb * 1024 * 1024;
    r.why = why;
    return r;
}

}  // namespace

bool FixtureBackend::requirement_plan(int64_t mod_id, ReqPlanUi& out) {
    out = {};
    if (covered_sample && mod_id == 192) {
        out.steps = {item(192, "Rolar em qualquer direção (exemplo)", "install", true, 4)};
        return true;
    }
    if (mod_id == 3096) {   // "Dificuldade ajustável": one to fetch, one here already, one Soulbrandt does, one the manager does
        out.steps = {item(2210, "Correção de cortes de luz (exemplo)", "install", false, 19), item(3096, "Dificuldade ajustável (exemplo)", "install", true, 12)};
        out.others = {item(915, "Armaduras sem desbotar (exemplo)", "installed"), item(8, "Gray outline removal", "not_needed", false, 0, "tested"),
                      item(0, "DeS-BNDBuild", "not_needed", false, 0, "manager")};
        if (outside_sample) {
            out.others = {item(0, "ReShade", "external"), item(0, ".NET Framework 4.8", "external")};
            for (ReqItem& i : out.others) i.asked_by = mod_id;
        }
        return true;
    }
    return false;
}

bool FixtureBackend::collection_requirements(const std::string&, ReqPlanUi& out) {
    out = collection_needs;
    return !out.steps.empty() || !out.others.empty();
}

bool FixtureBackend::queue_ui(QueueUi& out) {
    if (sample_queue.lines.empty()) {   // what "Install all" of the sample mod looks like half way
        out = {};
        out.active = true;
        out.done = 1;
        out.total = out.mods = 2;
        out.lines = {{"Correção de cortes de luz (exemplo)", false, "done", 100, false}, {"Dificuldade ajustável (exemplo)", true, "installing", 64, true}};
        out.file_name = "correcao-de-cortes-de-luz.zip";
        out.page_url = "https://www.nexusmods.com/demonssouls/mods/2210?tab=files&file_id=1";
        out.size = 19 * 1024 * 1024;
        return true;
    }
    out = sample_queue;
    return true;
}

void FixtureBackend::set_missing_requirement(const std::string& mod) {
    for (ModRow& m : lib_.mods)
        if (m.name == mod)
            m.needs = {{915, "Armaduras sem desbotar (exemplo)", "ok"}, {2210, "Correção de cortes de luz (exemplo)", "missing"}};
}

void FixtureBackend::prepare_requirement_screen(const std::string& screen) {
    outside_sample = screen == "req-outside" || screen == "req-outside-panel";
    manager_sample = screen == "req-manager";
    random_sample = screen.rfind("req-ownrnd", 0) == 0;
    if (screen == "req-soulbrandt") {
        covered_sample = true;
        SetupInfo si = setup_info();
        si.version = "0.2.2";   // the version whose own roll setting covers the sample mod
        set_setup_override(si);
    }
    if (screen == "req-collection" || screen == "req-collection-long" || screen == "req-collection-hand") {
        ReqPlanUi& p = collection_needs;
        p.steps = {item(2210, "Correção de cortes de luz (exemplo)", "install", false, 19), item(915, "Armaduras sem desbotar (exemplo)", "install", false, 6),
                   item(3096, "Dificuldade ajustável (exemplo)", "install", true, 12)};
        p.others = {item(8, "Gray outline removal", "not_needed", false, 0, "tested"), item(0, "DeS-BNDBuild", "not_needed", false, 0, "manager")};
        if (screen == "req-collection-long")
            for (int n = 0; n < 24; ++n) p.steps.push_back(item(4000 + n, "Mod de exemplo com um nome comprido para testar a lista", "install", true, 3));
        if (screen == "req-collection-hand") p.steps.erase(p.steps.begin(), p.steps.begin() + 2), p.others = {item(0, "Ferramenta de exemplo", "external")};
    }
    if (screen == "req-update")
        for (ModRow& m : lib_.mods)
            if (m.nexus_mod_id == 2210) m.catalog = "nexus-2210";
    if (screen == "req-library") set_missing_requirement("Armas rebalanceadas (exemplo)");
    if (screen.rfind("req-failed", 0) == 0) {   // req-failed (never works), -kept (may work later), -random (our own randomizer is offered)
        QueueUi q;
        q.active = q.failed = q.failed_main = true;
        q.total = q.mods = 1;
        q.failed_name = screen == "req-failed-random" ? "Item Randomizer (exemplo)" : "Mod de exemplo";
        q.lines = {{q.failed_name, true, "failed", 0, false}};
        q.failed_error.code = screen == "req-failed-kept" ? 21 : 80;
        q.failed_error.subject = q.failed_name;
        q.failed_error.message = "Sample.";
        q.failed_error.detail_pt = screen == "req-failed-random" ? "O arquivo é um programa para rodar no PC, fora do jogo, e não arquivos prontos do jogo. Por segurança, o Mod Manager não executa programas que vêm em mods."
                                                                 : "Isto é um save de PS3, não um mod. O Mod Manager não instala saves.";
        q.failed_final = screen != "req-failed-kept";
        q.failed_file = q.failed_final ? "ask" : "kept";
        sample_queue = q;
    }
    if (screen == "req-manual") {
        QueueUi q;
        q.active = true;
        q.total = q.mods = 2;
        q.lines = {{"Correção de cortes de luz (exemplo)", false, "waiting", 0, false}, {"Dificuldade ajustável (exemplo)", true, "pending", 0, false}};
        q.file_name = "correcao-de-cortes-de-luz.zip";
        q.page_url = "https://www.nexusmods.com/demonssouls/mods/2210?tab=files&file_id=1";
        q.size = 19 * 1024 * 1024;
        sample_queue = q;
    }
}

std::vector<std::string> FixtureBackend::requirement_steps(const std::string& screen) const {
    if (screen == "req-library") return {"sel|Armas rebalanceadas (exemplo)"};
    if (screen.rfind("req-failed", 0) == 0) return {"queueshow"};
    if (screen == "req-fav") return {"go|explore", "fav|nexus-3096", "fav|nexus-2210", "bsel|nexus-3096"};
    if (screen == "req-fav-only") return {"go|explore", "fav|nexus-3096", "fav|nexus-2210", "ccat|fav"};
    if (screen == "req-ownrnd") return {"go|explore", "bsel|" + std::string("nexus-1377")};
    if (screen == "req-ownrnd-ask") return {"go|explore", "bsel|" + std::string("nexus-1377"), "cinst|" + std::string("nexus-1377")};
    if (screen == "req-update") return {"go|explore", "bsel|nexus-2210"};   // an installed mod of Nexus with a newer version
    if (screen == "req-fav-none") return {"go|explore", "ccat|fav"};
    if (screen == "req-queue") return {"queueshow"};
    if (screen == "req-manual") return {"queueshow|manual"};
    if (screen == "req-soulbrandt") return {"go|explore", "bsel|nexus-192"};
    if (screen == "req-manager") return {"go|explore", "bsel|nexus-174"};
    if (screen == "req-outside-panel") return {"go|explore", "bsel|nexus-3096"};
    if (screen == "req-panel") return {"go|explore", "bsel|nexus-3096"};
    if (screen == "req-modal" || screen == "req-outside") return {"go|explore", "bsel|nexus-3096", "cinstgo|nexus-3096"};
    return {};
}

}  // namespace desmm::ui
