// SPDX-License-Identifier: MIT
// The Nexus part of the fixture Backend: made-up mods (their names say so), a made-up account and made-up pictures. Nothing
// is read from or written to the real Nexus, and the only thing written to disk is the pictures, into the folder the caller
// chose (the snapshot's own).
#include <algorithm>

#include "desmm/nexus.hpp"
#include "desmm/catalog.hpp"
#include "desmm/util.hpp"
#include "ui/backend_fixture.hpp"
#include "ui/image_decode.hpp"

namespace desmm::ui {

namespace {

struct Fx {
    int64_t id;
    const char* name;
    const char* author;
    const char* category;
    const char* summary;
    uint64_t downloads;
    const char* updated;
    bool manager;
};

const Fx kMods[] = {
    {4821, "Névoa suave de Boletaria (exemplo)", "Aurora", "Visuals and Graphics", "Névoa mais leve e luz mais limpa nas fortalezas. As tochas continuam como no disco, as sombras ficam mais fundas nos corredores e o céu do palácio deixa de estourar no branco quando você sai de um lugar escuro.", 32072, "2026-09-02T10:00:00Z", false},
    {1377, "Fonte maior para legendas (exemplo)", "Brasa", "User Interface", "Letras maiores e mais nítidas nos textos do jogo.", 21540, "2026-10-11T10:00:00Z", true},
    {2210, "Correção de cortes de luz (exemplo)", "Cinza", "Bug Fixes", "Tira os cortes de luz que aparecem em telas largas.", 18733, "2026-08-21T10:00:00Z", false},
    {3096, "Dificuldade ajustável (exemplo)", "Dragão", "Gameplay", "Escolha quanto os inimigos aguentam de dano.", 15310, "2026-11-01T10:00:00Z", false},
    {915, "Armaduras sem desbotar (exemplo)", "Escuro", "Models and Textures", "Cores mais fiéis nas armaduras de metal.", 9120, "2026-05-30T10:00:00Z", false},
    {2764, "Menu em alta resolução (exemplo)", "Faísca", "User Interface", "Ícones do menu redesenhados em alta resolução.", 8412, "2026-10-28T10:00:00Z", false},
    {640, "Trilha sonora alternativa (exemplo)", "Gelo", "Audio", "Troca algumas músicas dos chefes.", 4210, "2026-03-14T10:00:00Z", false},
    {1999, "Tradução de itens raros (exemplo)", "Hera", "Translation", "Nomes de itens raros revisados.", 3100, "2026-07-19T10:00:00Z", false},
    {5100, "HUD do remake para PS5 (exemplo)", "Ícaro", "User Interface", "Um HUD novo, só para o remake de PS5 (2020).", 2800, "2026-06-02T10:00:00Z", false},
    {5200, "Archstones melhores (exemplo)", "Jade", "Gameplay", "Teleporte livre entre archstones. Vem como patch para o DeSPatcher.", 2500, "2026-04-18T10:00:00Z", false},
};

constexpr size_t kPageSize = 6;

int index_of(int64_t id) {
    for (size_t i = 0; i < std::size(kMods); ++i)
        if (kMods[i].id == id) return int(i);
    return -1;
}

}  // namespace

std::vector<CatalogRow> FixtureBackend::nexus_catalog() {
    std::vector<CatalogRow> rows;
    for (size_t i = 0; i < std::size(kMods); ++i) {
        const Fx& f = kMods[i];
        CatalogRow r;
        r.id = "nexus-" + std::to_string(f.id);
        r.nexus_mod_id = f.id;
        r.name = f.name;
        r.author = f.author;
        r.description = f.summary;
        r.category = std::string(f.category).find("Visual") != std::string::npos || std::string(f.category).find("Textures") != std::string::npos || std::string(f.category).find("Interface") != std::string::npos ||
                             std::string(f.category).find("Audio") != std::string::npos
                         ? "visual"
                         : std::string(f.category).find("Fix") != std::string::npos ? "fixes" : std::string(f.category).find("Gameplay") != std::string::npos ? "gameplay" : "language";
        r.page_url = "https://www.nexusmods.com/demonssouls/mods/" + std::to_string(f.id);
        r.homepage = r.page_url;
        r.version = "1." + std::to_string(i + 1);
        r.updated = f.updated;
        r.created = f.updated;
        r.kind = "nexus";
        r.source = "Nexus";
        r.online = "unknown";
        r.size = (4 + i) * 1024 * 1024;
        r.downloads = f.downloads;
        r.installable = true;
        r.thumb_url = "https://staticdelivery.nexusmods.com/fixture/" + std::to_string(i) + (i % 2 ? ".jpeg" : ".png");
        r.supports_manager = f.manager;
        r.folder_name = sanitize_mod_name(f.name);
        r.swatch = 0x2a2a2a + uint32_t(i * 0x0b0b0b);
        rows.push_back(std::move(r));
    }
    if (random_sample) rows[1].name = "Item Randomizer (exemplo)";
    if (manager_sample) rows[1].id = "nexus-174", rows[1].nexus_mod_id = 174, rows[1].name = "Outro gerenciador (exemplo)";
    if (covered_sample && !rows.empty()) {
        CatalogRow r = rows.front();
        r.id = "nexus-192";
        r.nexus_mod_id = 192;
        r.name = r.folder_name = "Rolar em qualquer direção (exemplo)";
        r.description = "Deixa o personagem rolar para qualquer lado com a mira travada.";
        r.downloads = 90000;
        r.page_url = r.homepage = "https://www.nexusmods.com/demonssouls/mods/192";
        rows.insert(rows.begin(), r);
    }
    return rows;
}

void FixtureBackend::set_nexus_account(bool signed_in, bool premium) {
    nx_.signed_in = signed_in;
    nx_.user_known = signed_in;
    nx_.premium = signed_in && premium;
    nx_.name = signed_in ? "Jogador de exemplo" : "";
    nx_.handler_supported = true;
}

OpResult FixtureBackend::nexus_refresh_account(NexusAccount& out) {
    if (nx_.signed_in) nx_.user_known = true;
    out = nx_;
    return {};
}

OpResult FixtureBackend::nexus_sign_in(const std::string& key, NexusAccount& out) {
    OpResult r;
    if (key.size() < 8 || key.find(' ') != std::string::npos) {
        r.ok = false;
        r.error.code = 49;
        r.error.message = "That does not look like a Nexus personal key.";
        r.error.hint = "Copy the whole key and paste it again.";
        out = nx_;
        return r;
    }
    set_nexus_account(true, key.find("premium") != std::string::npos);
    out = nx_;
    return r;
}

OpResult FixtureBackend::nexus_sign_in_sso(const std::atomic<bool>*, NexusAccount& out) {
    OpResult r;
    if (!nx_.sso_available) {
        r.ok = false;
        r.error.code = 48;
    } else {
        set_nexus_account(true, true);
    }
    out = nx_;
    return r;
}

OpResult FixtureBackend::nexus_sign_out(NexusAccount& out) {
    set_nexus_account(false, false);
    out = nx_;
    return {};
}

OpResult FixtureBackend::nexus_set_handler(bool on, NexusAccount& out) {
    nx_.handler_registered = nx_.handler_ours = on;
    out = nx_;
    return {};
}

bool FixtureBackend::nexus_search(const NexusQuery& q, NexusPage& out, ErrorInfo&) {
    std::vector<CatalogRow> all = nexus_catalog();
    const std::string folded = fold_text(q.text);
    all.erase(std::remove_if(all.begin(), all.end(), [&](const CatalogRow& r) { return !folded.empty() && fold_text(r.name + " " + r.description).find(folded) == std::string::npos; }), all.end());
    if (q.sort == "recent" || q.sort == "updated") std::stable_sort(all.begin(), all.end(), [](const CatalogRow& a, const CatalogRow& b) { return a.updated > b.updated; });
    else std::stable_sort(all.begin(), all.end(), [](const CatalogRow& a, const CatalogRow& b) { return a.downloads > b.downloads; });
    out = NexusPage{};
    out.page = std::max(1, q.page);
    out.total = int64_t(all.size());
    const size_t from = size_t(out.page - 1) * kPageSize;
    for (size_t i = from; i < all.size() && i < from + kPageSize; ++i) out.rows.push_back(all[i]);
    return true;
}

bool FixtureBackend::nexus_detail(int64_t mod_id, NexusDetail& out, ErrorInfo& err) {
    const int at = covered_sample && mod_id == 192 ? 0 : index_of(mod_id);
    if (at < 0) {
        err.code = 3;
        err.message = "Nexus has no mod with that number for Demon's Souls.";
        return false;
    }
    out.row = nexus_catalog()[size_t(at)];
    out.row.detail_loaded = true;
    if (!(covered_sample && mod_id == 192)) out.row.description = kMods[at].summary;
    out.row.details = "Este é um texto de exemplo para o painel lateral: ele vem da página do mod no Nexus, sem as imagens e sem a formatação.\n\n- Funciona com a versão atual do Soulbrandt.\n- Pode ser desligado a qualquer momento.";
    if (mod_id == 5100) out.row.details = "Um HUD novo, só para o remake de PS5.";
    if (!nx_.signed_in) {
        out.row.files_note = "signin";
        return true;
    }
    auto file = [&](int64_t id, const char* label, const char* desc, uint64_t size, bool optional, bool primary, bool unsupported, const char* version) {
        CatalogVariantRow v;
        v.id = "f" + std::to_string(id);
        v.file_id = id;
        v.label = label;
        v.description = desc;
        v.size = size;
        v.optional = optional;
        v.recommended = primary;
        v.unsupported = unsupported;
        v.version = version;
        v.file_name = std::string("arquivo-") + std::to_string(id) + (unsupported ? ".7z.001" : ".zip");
        if (mod_id == 5200 && !unsupported) v.file_name = "Archstones melhores (DeSPatcher).zip";   // the name that gives such a package away
        out.row.variants.push_back(std::move(v));
    };
    file(mod_id * 10 + 1, "Pacote principal", "Tudo do mod, em qualidade alta.", 4404019, false, true, false, "1.2");
    file(mod_id * 10 + 2, "Versão leve", "Arquivos menores para PCs mais fracos.", 1153433, false, false, false, "1.2");
    file(mod_id * 10 + 3, "Céu limpo (opcional)", "Troca também as texturas do céu.", 838860, true, false, false, "1.0");
    file(mod_id * 10 + 4, "Texturas originais", "Arquivo dividido em partes (.7z.001), ainda sem suporte aqui.", 6291456, true, false, true, "0.9");
    out.row.size = 4404019;
    out.row.version = "1.2";
    return true;
}

// The sample mods: the first of the list has nine things to look at (two of them videos), the second one picture, the rest four.
bool FixtureBackend::mod_media(int64_t nexus_id, const std::string& repo, std::vector<MediaRow>& out) {
    const int at = nexus_id > 0 ? index_of(nexus_id) : 3;
    if (at < 0 || (nexus_id <= 0 && repo.empty())) return false;
    const int n = at == 0 ? 9 : at == 1 ? 1 : 4;
    for (int i = 0; i < n; ++i) {
        MediaRow m;
        m.video = n == 9 && (i == 4 || i == 8);
        m.thumb_url = m.full_url = "https://staticdelivery.nexusmods.com/" + std::to_string(at * 11 + i + 1) + ".png";
        if (m.video) m.video_id = "exemplo000" + std::to_string(i);
        out.push_back(std::move(m));
    }
    return true;
}

bool FixtureBackend::github_page(const std::string& catalog_id, CatalogRow& row) {
    const CatalogEntry* e = catalog_data().find(catalog_id);
    if (!e || e->source.repo.empty()) return false;
    row.version = e->version.empty() ? "1.0.0" : e->version;
    row.updated = "2026-12-20T12:00:00Z";
    row.size = e->size ? e->size : 48210;
    row.downloads = e->downloads ? e->downloads : 1234;
    row.details = "O que ele faz\n\n• Texto de exemplo da página do mod no GitHub.\n• Segunda linha de exemplo.\tWhat it does\n\n• Sample text of the mod's page on GitHub.\n• A second sample line.";
    return true;
}

std::string FixtureBackend::nexus_thumb(const std::string& url) {
    if (thumb_dir_.empty()) return {};
    const size_t slash = url.rfind('/');
    const std::string leaf = slash == std::string::npos ? url : url.substr(slash + 1);
    const int n = std::atoi(leaf.c_str());
    const bool jpeg = leaf.find(".jpeg") != std::string::npos;
    const std::string name = "fixture-" + std::to_string(n) + (jpeg ? ".jpg" : ".png");
    const std::filesystem::path file = path_from_utf8(thumb_dir_) / path_from_utf8(name);
    std::error_code ec;
    if (!std::filesystem::exists(file, ec)) {
        const uint32_t a = 0x2b3a52 + uint32_t(n) * 0x070a05, b = 0xb08a4a - uint32_t(n) * 0x040306;
        if (!write_image_file(file, 320, 180, synthetic_picture(320, 180, a & 0xffffff, b & 0xffffff), jpeg)) return {};
    }
    return name;
}

OpResult FixtureBackend::install_nexus(const NexusInstallUi& rq, const ProgressFn& progress, const std::atomic<bool>*) {
    nexus_installs.push_back(rq.mod_id);
    OpResult r;
    if (!nx_.signed_in) {
        r.ok = false;
        r.error.code = 49;
        return r;
    }
    if (!nx_.premium) {   // a free account: the file must be started from the page
        r.ok = false;
        r.error.code = 50;
        r.related = {"https://www.nexusmods.com/demonssouls/mods/" + std::to_string(rq.mod_id) + "?tab=files&file_id=" + std::to_string(rq.main_file)};
        return r;
    }
    for (const char* step : {"resolve", "download", "verify", "extract", "swap", "finish"})
        if (progress) progress({step, 50, 1, 2, ""});
    // one folder per file (as the core does): the first main file is the mod's own folder, any other gets "<mod> - <label>"
    auto add = [&](int64_t file_id, const std::string& folder, bool extra) {
        ModRow m;
        m.name = folder;
        m.on = true;
        m.source = "Nexus";
        m.version = "1.2";
        m.online = true;
        m.catalog = "nexus-" + std::to_string(rq.mod_id);
        m.nexus_file_id = file_id;
        if (extra) m.extra = std::to_string(file_id);
        m.areas = {"menu"};
        m.files = 1;
        m.swatch = 0x3a3a3a;
        lib_.mods.push_back(m);
        r.names.push_back(m.name);
    };
    const std::string base = sanitize_mod_name(rq.mod_name);
    auto taken = [&](const std::string& n) {
        for (const auto& m : lib_.mods)
            if (m.name == n) return true;
        return false;
    };
    if (rq.main_file > 0) add(rq.main_file, taken(base) ? base + " - " + std::to_string(rq.main_file) : base, false);
    for (size_t i = 0; i < rq.extra_files.size(); ++i)
        add(rq.extra_files[i], sanitize_mod_name(base + " - " + (i < rq.extra_labels.size() ? rq.extra_labels[i] : std::to_string(rq.extra_files[i]))), true);
    r.name = r.names.empty() ? base : r.names.front();
    r.enabled = true;
    return r;
}

OpResult FixtureBackend::install_nexus_link(const std::string& link, const ProgressFn& progress, const std::atomic<bool>*) {
    last_nexus_link = link;
    OpResult r;
    for (const char* step : {"resolve", "download", "verify", "extract", "swap", "finish"})
        if (progress) progress({step, 50, 1, 2, ""});
    if (link.find("/mods/1399/") != std::string::npos) {   // a page whose file holds several versions
        r.needs_variant = r.can_resume = true;
        r.name = "Archstones de exemplo";
        r.variants = {{0, "warpmod_a", 5, 1600000, false}, {1, "warpmod_b_nocheat", 5, 1600000, false}};
        return r;
    }
    if (link.find("/mods/1398/") != std::string::npos) {   // nothing in it is for the PS3 game
        ModRow m;
        m.name = "HUD do remake (exemplo)";
        m.on = true;
        m.source = "Nexus";
        m.catalog = "nexus-5100";
        m.problem = "no_game_files";
        lib_.mods.push_back(m);
        r.name = m.name;
        r.names = {r.name};
        r.problem = m.problem;
        r.enabled = true;
        return r;
    }
    r.name = "Fonte maior para legendas (exemplo)";
    r.names = {r.name};
    r.enabled = true;
    return r;
}

bool FixtureBackend::discard_download() { return true; }

OpResult FixtureBackend::install_choice(int variant, const ProgressFn&, const std::atomic<bool>*) {
    ModRow m;
    m.name = "Archstones de exemplo";
    m.on = true;
    m.source = "Nexus";
    m.version = std::to_string(variant);
    m.catalog = "nexus-1399";
    lib_.mods.push_back(m);
    OpResult r;
    r.name = m.name;
    r.names = {r.name};
    r.enabled = true;
    return r;
}

OpResult FixtureBackend::nexus_link_preview(const std::string& link, NxmPreview& out) {
    OpResult r;
    const auto parsed = parse_nxm_link(link);
    if (!parsed.ok()) {
        r.ok = false;
        r.error.code = 1;
        r.error.message = parsed.error().message;
        return r;
    }
    out = {"Fonte maior para legendas (exemplo)", "Fonte maior para legendas-" + std::to_string(parsed->mod_id) + "-1-1.zip", "1.1", ""};
    for (const auto& m : lib_.mods)
        if (m.catalog == "nexus-" + std::to_string(parsed->mod_id)) out.replaces = m.name;
    return r;
}

OpResult FixtureBackend::nexus_link_mod(const std::string& name, const std::string& page) {
    OpResult r;
    if (page.find("nexusmods.com/demonssouls/mods/") == std::string::npos && !std::all_of(page.begin(), page.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        r.ok = false;
        r.error.code = 1;
        r.error.message = "That is not the address of a Demon's Souls mod page on Nexus.";
        return r;
    }
    for (auto& m : lib_.mods)
        if (m.name == name) {
            m.source = "Nexus";
            m.catalog = "nexus-linked";
        }
    r.name = name;
    return r;
}

int64_t FixtureBackend::nexus_guess(const std::string& name) { return name.find("Ícones") != std::string::npos ? 2764 : 0; }

std::vector<std::string> FixtureBackend::take_nxm_links() {
    std::vector<std::string> out;
    out.swap(pending_links);
    return out;
}

}  // namespace desmm::ui
