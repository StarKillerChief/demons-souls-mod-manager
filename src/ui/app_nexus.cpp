// SPDX-License-Identifier: MIT
// The window's controller for Nexus Mods: the account, searching, pictures, a mod's files, installing (Premium through the
// API, free accounts through the website's download link), linking a hand-installed mod, and the nxm:// handler switch.
// The player's key is read from the sign-in field once, handed to the Backend and never kept in the state.
#include <RmlUi/Core.h>
#include <RmlUi/Core/Elements/ElementFormControl.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>

#include "desmm/catalog.hpp"   // fold_text
#include "desmm/nexus.hpp"     // parse_nxm_link
#include "ui/app.hpp"

#include <utility>
#include "ui/compat_ui.hpp"
#include "ui/views_catalog.hpp"

namespace desmm::ui {

namespace {

std::string trim(std::string s) {
    while (!s.empty() && std::isspace((unsigned char)s.back())) s.pop_back();
    size_t i = 0;
    while (i < s.size() && std::isspace((unsigned char)s[i])) ++i;
    return s.substr(i);
}

}  // namespace

// --- the account ----------------------------------------------------------------------------------------------------

void App::refresh_nexus_account(bool validate) {
    ++busy_;
    auto acc = std::make_shared<NexusAccount>();
    const bool checked = state_.nexus_checked;
    net_.submit([this, acc, validate, checked] {
        *acc = be_.nexus_account();
        bool did_check = false;
        if (validate && acc->signed_in && !checked) {   // a short request that also tells Premium from free
            NexusAccount fresh;
            if (be_.nexus_refresh_account(fresh).ok) *acc = fresh;
            did_check = true;
        }
        main_.push([this, acc, did_check] {
            --busy_;
            state_.nexus = *acc;
            nexus_known_ = true;
            if (did_check) state_.nexus_checked = true;
            rebuild_regions();
            library_fetch_thumbs();
        });
    });
}

/// The first visit to Explore opens the window with the key's steps by itself, once: finding out at the first Install is late (the owner, 27/12).
void App::offer_nexus_login() {
    if (!offer_nexus_ || settings_.nexus_offered || !nexus_known_ || state_.nexus.signed_in) return;
    if (state_.screen != Screen::Explore || state_.modal.kind != ModalKind::None || state_.osk.open || state_.viewer.open || offer_due_) return;
    settings_.nexus_offered = true;
    if (settings_save) settings_save(settings_);
    open_nexus_login();
}

void App::open_nexus_login(const std::string& note, const std::string& then) {
    after_key_ = then;
    Modal m;
    m.kind = ModalKind::NexusLogin;
    m.note = note;
    open_modal(std::move(m));
    if (state_.nexus.signed_in && !state_.nexus_checked) refresh_nexus_account(true);
}

/// What goes on after any way of signing in.
void App::nexus_signed_in(const NexusAccount& account) {
    state_.nexus_checked = true;
    set_toast(loc_.tr("nxa.done", {account.name}));
    if (state_.modal.kind == ModalKind::NexusLogin) close_modal();
    if (!pending_nxm_.empty()) {   // a website download link was waiting for the sign-in
        const std::string link = pending_nxm_;
        pending_nxm_.clear();
        if (pending_nxm_approved_) run_nxm_install(link);
        else on_nxm_link(link);
    }
    for (auto& r : state_.ex.nexus_rows) {   // the files of the selected mod can be listed now
        if (!r.variants.empty()) continue;   // known already: the Install that goes on below needs them
        r.detail_loaded = false;
        r.variants.clear();
        r.files_note.clear();
    }
    const std::string then = std::exchange(after_key_, std::string());
    if (!then.empty()) return do_action(then);   // the Install that asked for the key
    if (const CatalogRow* sel = find_catalog_row(state_.ex, state_.ex.sel); sel && sel->kind == "nexus") nexus_fetch_detail(sel->id);
}

/// The browser does the rest; nothing here blocks, and the player can give up at any moment.
void App::sign_in_on_website() {
    if (state_.nexus_waiting) return;
    state_.modal.note.clear();
    state_.nexus_waiting = true;
    const auto cancel = std::make_shared<std::atomic<bool>>(false);
    signin_cancel_ = cancel;
    rebuild_regions();
    auto acc = std::make_shared<NexusAccount>();
    auto res = std::make_shared<OpResult>();
    signin_.submit([this, cancel, acc, res] {
        *res = be_.nexus_sign_in_sso(cancel.get(), *acc);
        main_.push([this, cancel, acc, res] {
            if (signin_cancel_ == cancel) {
                signin_cancel_.reset();
                state_.nexus_waiting = false;
            }
            if (!res->ok) {
                if (*cancel) return;   // given up: nothing to say
                if (state_.modal.kind == ModalKind::NexusLogin) state_.modal.note = res->error.code == 49 || res->error.code == 6 ? loc_.tr("nxa.web.refused") : res->error.code == 54 ? loc_.tr("nxa.web.busy") : error_text(loc_, res->error);
                if (plat_.raise) plat_.raise();
                rebuild_regions();
                return;
            }
            state_.nexus = *acc;
            if (*cancel) {   // given up in the very last moment: signed in, but nothing goes on by itself
                after_key_.clear();
                rebuild_regions();
                return;
            }
            if (plat_.raise) plat_.raise();   // the browser is in front
            nexus_signed_in(*acc);
        });
    });
}

void App::stop_website_sign_in() {
    if (signin_cancel_) *signin_cancel_ = true;
    signin_cancel_.reset();
    state_.nexus_waiting = false;
}

// --- browsing -------------------------------------------------------------------------------------------------------

void App::ensure_nexus() {
    if (!state_.ex.nexus_loaded && !state_.ex.nexus_loading) nexus_search(true);
    refresh_nexus_account(true);
}

void App::nexus_search(bool reset) {
    ExploreState& ex = state_.ex;
    if (ex.nexus_loading && !reset) return;
    NexusQuery q;
    const std::string typed = trim(ex.q);
    q.text = fold_text(typed).size() >= 2 ? typed : std::string();
    q.sort = ex.sort == "recent" || ex.sort == "updated" ? ex.sort : "popular";
    q.page = reset ? 1 : ex.nexus_pages + 1;
    if (reset) ++ex.nexus_gen;
    const int gen = ex.nexus_gen;
    ex.nexus_loading = true;
    ex.nexus_error.clear();
    ++busy_;
    auto page = std::make_shared<NexusPage>();
    auto err = std::make_shared<ErrorInfo>();
    auto ok = std::make_shared<bool>(false);
    net_.submit([this, q, gen, reset, page, err, ok] {
        *ok = be_.nexus_search(q, *page, *err);
        main_.push([this, q, gen, reset, page, err, ok] {
            --busy_;
            ExploreState& ex2 = state_.ex;
            if (gen != ex2.nexus_gen) return;   // a newer search is under way: this answer is old
            ex2.nexus_loading = false;
            if (*ok) {
                if (reset) ex2.nexus_rows.clear();
                for (auto& r : page->rows) {
                    bool have = false;
                    for (const auto& x : ex2.nexus_rows) have = have || x.id == r.id;
                    if (!have) ex2.nexus_rows.push_back(std::move(r));
                }
                ex2.nexus_loaded = true;
                ex2.nexus_pages = q.page;
                ex2.nexus_total = page->total;
                ex2.nexus_stale = page->stale;
                ex2.nexus_q = q.text.empty() ? std::string() : trim(ex2.q);
                ex2.nexus_sort = q.sort;
            } else {
                ex2.nexus_error = error_text(loc_, *err);
                if (reset) ex2.nexus_loaded = false;
            }
            const auto rows = visible_catalog_rows(state_);
            // a mod that is not in the list being shown does not stay in the panel beside it
            if (!find_catalog_row(ex2, ex2.sel) || (!rows.empty() && std::none_of(rows.begin(), rows.end(), [&](const CatalogRow* r) { return r->id == ex2.sel; })))
                ex2.sel = rows.empty() ? std::string() : rows.front()->id;
            rebuild_regions();
            nexus_fetch_thumbs();
            if (const CatalogRow* sel = find_catalog_row(ex2, ex2.sel); sel && sel->kind == "nexus") nexus_fetch_detail(sel->id);
        });
    });
    rebuild_regions();
}

// The pictures are cached on disk by the backend (<manager>\cache\nexus\thumbs); this small index next to them remembers which picture
// belongs to which catalog entry, so the Library shows an installed mod's picture without visiting Explore first.
void App::load_thumb_index() {
    const std::string dir = be_.thumb_dir();
    if (dir.empty()) return;
    std::ifstream f(std::filesystem::u8path(dir) / "thumb-index", std::ios::binary);
    for (std::string line; std::getline(f, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t tab = line.find('\t');
        if (tab == std::string::npos || tab == 0 || tab + 1 >= line.size()) continue;
        const std::string name = line.substr(tab + 1);
        if (name.find_first_of("/\\:") != std::string::npos || name.find("..") != std::string::npos) continue;
        state_.thumb_index[line.substr(0, tab)] = name;
    }
}

void App::note_thumb(const std::string& id, const std::string& file) {
    state_.thumb_index[id] = file;
    const std::string dir = be_.thumb_dir();
    if (dir.empty()) return;
    std::error_code ec;
    const std::filesystem::path d = std::filesystem::u8path(dir);
    std::filesystem::create_directories(d, ec);
    const std::filesystem::path tmp = d / "thumb-index.tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        for (const auto& [k, v] : state_.thumb_index) f << k << '\t' << v << '\n';
        if (!f) return;
    }
    std::filesystem::rename(tmp, d / "thumb-index", ec);
}

void App::nexus_fetch_thumbs() {
    auto todo = std::make_shared<std::vector<std::pair<std::string, std::string>>>();
    for (const auto* rows : {&state_.ex.nexus_rows, &state_.ex.page_rows, &state_.ex.view.rows, &state_.ex.fav_rows})
        for (const auto& r : *rows)
            if (r.thumb.empty() && !r.thumb_url.empty() && !thumbs_tried_.count(r.id)) {
                todo->emplace_back(r.id, r.thumb_url);
                thumbs_tried_.insert(r.id);
            }
    if (todo->empty()) return;
    ++busy_;
    pics_.submit([this, todo] {
        for (const auto& [id, url] : *todo) {
            const std::string name = be_.nexus_thumb(url);
            if (name.empty()) continue;
            main_.push([this, id, name] {
                CatalogRow* r = find_row(state_.ex, id);
                if (!r) return;
                r->thumb = name;
                note_thumb(id, name);
                if (state_.screen == Screen::Library) rebuild_regions();   // the row and the panel show the mod's own picture
                if (state_.screen == Screen::Explore && doc_) {
                    set_inner(element("catgrid"), explore_grid_html(state_, loc_));
                    if (state_.ex.sel == id) rebuild_regions();   // the side panel shows the same picture
                    if (ctx_) ctx_->Update();
                    rebuild_nav();
                    dirty_ = true;
                }
            });
        }
        main_.push([this] { --busy_; });
    });
}

/// A mod that lives on GitHub has no picture in its catalog entry: the first picture of its page is its cover, in the lists too.
/// Asked once; the file name is remembered with the others.
/// The GitHub mod whose page is on screen (Explore's panel, the Library's "Mod page" tab): its version, downloads and text, asked once.
void App::fetch_shown_page() {
    std::string id;
    if (state_.screen == Screen::Explore) {
        if (const CatalogRow* r = explore_selected(state_)) id = r->id;
    } else if (state_.screen == Screen::Library) {
        for (const auto& m : state_.lib.mods)
            if (m.name == state_.sel) id = m.catalog;
    }
    const CatalogRow* r = id.empty() ? nullptr : find_catalog_row(state_.ex, id);
    if (!r || r->from_nexus() || r->detail_loaded || github_repo_of(r->homepage).empty() || !github_asked_.insert(id).second) return;
    ++busy_;
    auto got = std::make_shared<CatalogRow>();
    net_.submit([this, id, got] {
        const bool ok = be_.github_page(id, *got);
        main_.push([this, id, got, ok] {
            --busy_;
            CatalogRow* to = find_row(state_.ex, id);
            if (!to || !ok) return;
            to->detail_loaded = true;
            if (!got->version.empty()) to->version = got->version;
            if (!got->updated.empty()) to->updated = got->updated;
            if (got->size) to->size = got->size;
            if (got->downloads) to->downloads = got->downloads;
            to->details = got->details;
            media_dirty_ = true;   // only the panel is drawn again: the search field may have the keyboard
            if (state_.screen == Screen::Library && state_.modal.kind == ModalKind::None) rebuild_regions();
        });
    });
}

void App::fetch_missing_covers() {
    if (state_.screen != Screen::Library && state_.screen != Screen::Explore) return;
    std::vector<std::pair<std::string, std::string>> todo;   // catalog id, repository
    auto want = [&](const std::string& id, const std::string& page) {
        const std::string repo = id.empty() || state_.thumb_index.count(id) ? std::string() : github_repo_of(page);
        if (!repo.empty() && thumbs_tried_.insert("cover|" + id).second) todo.emplace_back(id, repo);
    };
    for (const auto& r : state_.ex.view.rows)
        if (r.thumb.empty() && r.nexus_mod_id <= 0) want(r.id, r.homepage);
    if (state_.screen == Screen::Library)
        for (const auto& m : state_.lib.mods)
            if (m.nexus_mod_id <= 0) want(m.catalog, m.page_url);
    for (const auto& [id, repo] : todo) {
        ++busy_;
        pics_.submit([this, id = id, repo = repo] {
            std::vector<MediaRow> list;
            std::string name;
            if (be_.mod_media(0, repo, list))
                for (const MediaRow& m : list)
                    if (!m.video && !m.thumb_url.empty() && !(name = be_.nexus_thumb(m.thumb_url)).empty()) break;
            main_.push([this, id, name] {
                --busy_;
                if (name.empty()) return;
                note_thumb(id, name);
                if (state_.screen == Screen::Library) rebuild_regions();
                else if (state_.screen == Screen::Explore && doc_) {
                    set_inner(element("catgrid"), explore_grid_html(state_, loc_));
                    if (ctx_) ctx_->Update();
                    rebuild_nav();
                    dirty_ = true;
                }
            });
        });
    }
}

/// A Library row that came from Nexus has no card in the Explore grid: a bare stub carries its page, its details and its picture.
void App::ensure_nexus_stub(const ModRow& m) {
    ExploreState& ex = state_.ex;
    if (m.catalog.compare(0, 6, "nexus-") != 0 || find_catalog_row(ex, m.catalog)) return;
    CatalogRow r;
    r.id = m.catalog;
    r.kind = "nexus";
    r.source = "Nexus";
    r.name = m.name;
    r.nexus_mod_id = std::atoll(m.catalog.c_str() + 6);
    r.page_url = "https://www.nexusmods.com/demonssouls/mods/" + std::to_string(r.nexus_mod_id);
    r.swatch = m.swatch;
    r.installable = true;
    r.online = m.online ? "look" : "gameplay";
    ex.page_rows.push_back(std::move(r));
}

/// Every installed Nexus mod gets its own Nexus picture in the Library (rows and panel), not only the ones the player looked at in Explore:
/// one background request per mod without a cached picture (the picture and the page's details come together), made once per run.
void App::library_fetch_thumbs() {
    if (!state_.nexus.signed_in) return;
    for (const auto& m : state_.lib.mods) {
        if (m.catalog.compare(0, 6, "nexus-") != 0 || state_.thumb_index.count(m.catalog) || library_thumbs_tried_.count(m.catalog)) continue;
        library_thumbs_tried_.insert(m.catalog);
        ensure_nexus_stub(m);
        nexus_fetch_detail(m.catalog);
    }
}

void App::open_mod_page(const std::string& mod_name) {
    const ModRow* m = nullptr;
    for (const auto& x : state_.lib.mods)
        if (x.name == mod_name) m = &x;
    if (!m || m->catalog.empty()) return;
    ExploreState& ex = state_.ex;
    if (!find_catalog_row(ex, m->catalog)) {
        if (m->catalog.compare(0, 6, "nexus-") == 0) {   // a stub the page fills in; it stays out of the Explore grid
            ensure_nexus_stub(*m);
        } else {
            ensure_catalog();   // the catalog's own entries come with its list
            return;
        }
    }
    if (const CatalogRow* r = find_catalog_row(ex, m->catalog); r && r->kind == "nexus") nexus_fetch_detail(m->catalog);
}

void App::nexus_fetch_detail(const std::string& id) {
    CatalogRow* r = find_row(state_.ex, id);
    if (!r || !r->from_nexus() || r->detail_loaded || detail_pending_.count(id)) return;
    detail_pending_.insert(id);
    ++busy_;
    const int64_t mod_id = r->nexus_mod_id;
    auto d = std::make_shared<NexusDetail>();
    auto err = std::make_shared<ErrorInfo>();
    auto ok = std::make_shared<bool>(false);
    net_.submit([this, id, mod_id, d, err, ok] {
        *ok = be_.nexus_detail(mod_id, *d, *err);
        main_.push([this, id, d, err, ok] {
            --busy_;
            detail_pending_.erase(id);
            CatalogRow* r2 = find_row(state_.ex, id);
            if (!r2) return;
            r2->detail_loaded = true;
            if (*ok) {
                const CatalogRow& n = d->row;
                if (!n.description.empty()) r2->description = n.description;
                r2->details = n.details;
                if (!n.version.empty()) r2->version = n.version;
                if (n.size) r2->size = n.size;
                r2->variants = n.variants;
                r2->files_note = n.files_note;
                r2->supports_manager = n.supports_manager;
                if (r2->thumb_url.empty()) r2->thumb_url = n.thumb_url;
                if (r2->author.empty()) r2->author = n.author;    // a page opened from the Library starts as a bare stub
                if (r2->category.empty() || r2->category == "") r2->category = n.category;
                if (!r2->downloads) r2->downloads = n.downloads;
                if (r2->updated.empty()) r2->updated = n.updated;
                if (r2->created.empty()) r2->created = n.created;
            } else {
                r2->files_note = "error: " + error_text(loc_, *err);
            }
            rebuild_regions();
            nexus_fetch_thumbs();
            if (install_when_listed_ == id) {   // Install was pressed before the files were known
                install_when_listed_.clear();
                if (*ok && state_.screen == Screen::Explore && state_.ex.sel == id && state_.modal.kind == ModalKind::None) do_action("cinst|" + id);
            }
        });
    });
}

// --- installing -----------------------------------------------------------------------------------------------------

void App::start_nexus_install(const std::string& id, std::optional<int> archive_variant) {
    const CatalogRow* r = find_catalog_row(state_.ex, id);
    if (!r) return;
    for (const auto& j : state_.jobs)
        if (j.kind == "catalog" && j.key == id) return;   // already running
    if (!state_.nexus.signed_in) return open_nexus_login({}, "cinst|" + id);
    const CatalogVariantRow* main = selected_variant(state_.ex, *r);
    if (!main || main->unsupported) {
        set_toast(loc_.tr("nx.pick_file"));
        return;
    }
    NexusInstallUi rq;
    rq.mod_id = r->nexus_mod_id;
    rq.mod_name = r->name;
    rq.main_file = main->file_id;
    rq.archive_variant = archive_variant;
    if (auto it = state_.ex.extras.find(id); it != state_.ex.extras.end())
        for (const auto& v : r->variants)
            if (v.optional && !v.unsupported && it->second.count(v.id)) {
                rq.extra_files.push_back(v.file_id);
                rq.extra_labels.push_back(v.label);
            }
    const std::string name = r->name;
    install_with_requirements(id, rq, name, [this, id, name, rq](bool only_this) mutable {
    rq.only_this = only_this;
    start_job(
        "catalog", name, [this, rq](const ProgressFn& pr, const std::atomic<bool>* c) { return be_.install_nexus(rq, pr, c); },
        [this, id, name, rq](const OpResult& res) {
            if (res.cancelled) {
                refresh_library();
                return;
            }
            if (res.needs_variant) {
                Modal m;
                m.kind = ModalKind::InstallVariants;
                m.arg = "cat|" + id;
                m.install_name = res.name.empty() ? name : res.name;
                m.variants = res.variants;
                m.pick = res.variants.empty() ? 0 : res.variants.front().index;
                open_modal(std::move(m));
                return;
            }
            if (!res.ok) {
                if (res.error.code != 50 || !begin_manual({rq}, name)) nexus_failed(res, id, name);
                refresh_library();
                return;
            }
            const bool was_empty = state_.lib.mods.empty();
            if (was_empty && res.problem.empty()) state_.first_done = true;
            state_.ex.waiting.erase(id);
            refresh_library(res.name);
            set_toast(with_warnings(loc_.tr("toast.installed", {res.name.empty() ? name : res.name}), res.warnings));
        },
        id, false);
    });
}

void App::start_nexus_file(const std::string& id, const std::string& vid) {
    const CatalogRow* r = find_catalog_row(state_.ex, id);
    if (!r) return;
    const CatalogVariantRow* v = nullptr;
    for (const auto& x : r->variants)
        if (x.id == vid) v = &x;
    if (!v) return;
    const std::string key = id + "|" + vid;
    for (const auto& j : state_.jobs)
        if (j.kind == "catalog" && j.key == key) return;   // already running
    if (!state_.nexus.signed_in) return open_nexus_login({}, "nxf|" + key);
    if (compat_of_row(*r).pre_block || compat_of_file(*r, *v).pre_block) {   // never hand the game a mod that cannot load (spec 08)
        set_toast(loc_.tr("compat.blocked", {compat_headline(compat_of_row(*r).pre_block ? compat_of_row(*r) : compat_of_file(*r, *v), state_.lang)}));
        return;
    }
    if (v->unsupported) {
        set_toast(loc_.tr("nx.pick_file"));
        return;
    }
    NexusInstallUi rq;
    rq.mod_id = r->nexus_mod_id;
    rq.mod_name = r->name;
    if (v->optional) {
        rq.extra_files.push_back(v->file_id);
        rq.extra_labels.push_back(v->label);
    } else {
        rq.main_file = v->file_id;
    }
    state_.ex.file_failed.erase(key);
    const std::string name = r->name + " · " + pick_text(v->label, state_.lang);
    const std::string row_name = r->name;
    install_with_requirements(id, rq, row_name, [this, id, vid, key, name, row_name, rq](bool only_this) mutable {
    rq.only_this = only_this;
    const std::function<void(const OpResult&)> done = [this, id, vid, key, name, row_name, rq](const OpResult& res) {
            if (res.cancelled) {
                state_.ex.rec_queue.erase(id);
                refresh_library();
                return;
            }
            if (!res.ok && res.error.code == 50) {   // the window takes this file and the ones that were to follow it
                NexusInstallUi all = rq;
                if (auto q = state_.ex.rec_queue.find(id); q != state_.ex.rec_queue.end())
                    if (const CatalogRow* row = find_catalog_row(state_.ex, id))
                        for (const std::string& next : q->second)
                            for (const auto& x : row->variants)
                                if (x.id == next) {
                                    if (x.optional) {
                                        all.extra_files.push_back(x.file_id);
                                        all.extra_labels.push_back(x.label);
                                    } else if (all.main_file == 0) {
                                        all.main_file = x.file_id;
                                    }
                                }
                if (begin_manual({all}, row_name)) {
                    state_.ex.rec_queue.erase(id);
                    refresh_library();
                    return;
                }
            }
            if (!res.ok) {
                state_.ex.rec_queue.erase(id);
                state_.ex.file_failed[key] = error_text(loc_, res.error);
                nexus_failed(res, id, row_name, "nxf|" + id + "|" + vid);
                refresh_library();
                return;
            }
            const bool was_empty = state_.lib.mods.empty();
            if (was_empty && res.problem.empty()) state_.first_done = true;
            state_.ex.waiting.erase(id);
            refresh_library(res.name);
            set_toast(with_warnings(loc_.tr("toast.installed", {res.name.empty() ? name : res.name}), res.warnings));
            auto q = state_.ex.rec_queue.find(id);
            if (q != state_.ex.rec_queue.end()) {
                if (q->second.empty()) {
                    state_.ex.rec_queue.erase(q);
                } else {
                    const std::string next = q->second.front();
                    q->second.erase(q->second.begin());
                    start_nexus_file(id, next);
                }
            }
    };
    start_job(
        "catalog", name, [this, rq](const ProgressFn& pr, const std::atomic<bool>* c) { return be_.install_nexus(rq, pr, c); },
        [this, id, key, name, row_name, done](const OpResult& res) {
            if (!res.needs_variant) return done(res);
            std::vector<std::string> next;   // "Install the recommended" goes on after the answer
            const auto q = state_.ex.rec_queue.find(id);
            const bool more = q != state_.ex.rec_queue.end();
            if (more) next = std::move(q->second), state_.ex.rec_queue.erase(q);
            ask_version(res, row_name, key, [this, id, more, next, done](const OpResult& r) {
                if (more) state_.ex.rec_queue[id] = next;
                done(r);
            });
        },
        key, false);
    });
}

// What to tell the player when a Nexus call failed: sign in, use the website, wait, or the plain message.
void App::nexus_failed(const OpResult& res, const std::string& row_id, const std::string& name, const std::string& retry) {
    const CatalogRow* r = row_id.empty() ? nullptr : find_catalog_row(state_.ex, row_id);
    switch (res.error.code) {
        case 49:
            state_.nexus.signed_in = false;
            return open_nexus_login({}, !retry.empty() ? retry : row_id.empty() ? std::string() : "cinst|" + row_id);
        case 50: {
            Modal m;
            m.kind = ModalKind::NexusSite;
            m.arg = row_id;
            m.install_name = r ? r->name : name;
            m.input = !res.related.empty() ? res.related.front() : (r ? r->page_url : std::string());
            m.pick = r && r->supports_manager ? 1 : 0;
            return open_modal(std::move(m));
        }
        case 52:
            return show_error(res.error, {}, "nx.err.expired_title", {}, res.related);
        default:
            show_error(res.error, r ? r->name : name, {}, {}, res.related);
            state_.modal.error_row = row_id;   // the buttons that follow from the cause (open the page, try again)
            state_.modal.error_retry = retry;
            rebuild_regions();
            return;
    }
}

void App::on_nxm_link(const std::string& link) {
    if (state_.screen == Screen::Setup) return;
    if (flow_ && flow_->offer_link(link)) return;   // the file the download window is waiting for
    if (plat_.raise) plat_.raise();
    if (take_awaited_link(link)) return run_nxm_install(link);
    // Anyone can make the browser send a link: nothing happens until the player has seen what it is and agreed.
    if (state_.modal.kind == ModalKind::NxmConfirm && state_.modal.arg == link) return;
    if (nxm_queue_.size() >= 5 || std::find(nxm_queue_.begin(), nxm_queue_.end(), link) != nxm_queue_.end()) return;
    nxm_queue_.push_back(link);
    pump_nxm();
}

bool App::take_awaited_link(const std::string& link) {
    const auto parsed = parse_nxm_link(link);
    if (!parsed.ok()) return false;
    for (auto it = state_.ex.waiting.begin(); it != state_.ex.waiting.end(); ++it) {
        const CatalogRow* r = find_catalog_row(state_.ex, *it);
        if (*it == "nexus-" + std::to_string(parsed->mod_id) || (r && r->nexus_mod_id == parsed->mod_id)) {
            state_.ex.waiting.erase(it);   // one press of Install, one link
            rebuild_regions();
            return true;
        }
    }
    return false;
}

void App::pump_nxm() {
    if (nxm_previewing_ || nxm_queue_.empty() || state_.modal.kind != ModalKind::None || state_.screen == Screen::Setup) return;
    const std::string link = nxm_queue_.front();
    nxm_queue_.pop_front();
    nxm_previewing_ = true;
    ++busy_;
    auto info = std::make_shared<NxmPreview>();
    auto res = std::make_shared<OpResult>();
    net_.submit([this, link, info, res] {
        *res = be_.nexus_link_preview(link, *info);
        main_.push([this, link, info, res] {
            --busy_;
            nxm_previewing_ = false;
            if (!res->ok) {
                if (res->error.code == 49) {   // sign in, and the same link comes back to be asked about
                    pending_nxm_ = link;
                    pending_nxm_approved_ = false;
                }
                nexus_failed(*res, {}, {});
                return;
            }
            if (state_.modal.kind != ModalKind::None) return nxm_queue_.push_front(link);   // a dialog opened meanwhile
            Modal m;
            m.kind = ModalKind::NxmConfirm;
            m.arg = link;
            m.install_name = info->mod_name;
            m.input = info->version.empty() ? info->file_name : info->file_name + " (" + info->version + ")";
            m.parent = info->replaces;
            open_modal(std::move(m));
        });
    });
}

void App::ask_give_up() {
    Modal& m = state_.modal;
    if (m.arg.empty()) return close_modal();   // the player's own file: nothing was downloaded
    m.giving_up = !m.giving_up;
    rebuild_regions();
}

void App::give_up_install() {
    const std::string arg = state_.modal.arg, name = state_.modal.install_name;
    close_modal();
    version_chosen_ = nullptr;
    if (arg == "queue|") {
        gave_up_ = name;
        if (NexusFlow* f = nexus_flow()) f->give_up_current();
        return;
    }
    state_.ex.rec_queue.clear();
    ++busy_;
    worker_.submit([this, name] {
        const bool gone = be_.discard_download();
        main_.push([this, name, gone] {
            --busy_;
            set_toast(loc_.tr(gone ? "vx.done" : "vx.done_only", {name}));
            refresh_library();
        });
    });
}

void App::ask_version(const OpResult& res, const std::string& name, const std::string& key, std::function<void(const OpResult&)> done) {
    Modal m;
    m.kind = ModalKind::InstallVariants;
    m.arg = "choice|";
    m.install_name = res.name.empty() ? name : res.name;
    m.variants = res.variants;
    m.pick = res.variants.empty() ? 0 : res.variants.front().index;
    version_chosen_ = [this, name, key, done](int v) {
        start_job("catalog", name, [this, v](const ProgressFn& pr, const std::atomic<bool>* c) { return be_.install_choice(v, pr, c); }, done, key, false);
    };
    refresh_library();
    open_modal(std::move(m));
}

void App::run_nxm_install(const std::string& link) {
    auto done = [this, link](const OpResult& res) {
        if (res.cancelled) {
            refresh_library();
            return;
        }
        if (!res.ok) {
            if (res.error.code == 49) {   // sign in, and the same link is tried again
                pending_nxm_ = link;
                pending_nxm_approved_ = true;
            }
            nexus_failed(res, {}, {});
            refresh_library();
            return;
        }
        state_.ex.waiting.clear();
        refresh_library(res.name);
        set_toast(with_warnings(loc_.tr("toast.installed", {res.name}), res.warnings));
        check_updates_async(true);
    };
    start_job(
        "catalog", loc_.tr("nx.job.link"), [this, link](const ProgressFn& pr, const std::atomic<bool>* c) { return be_.install_nexus_link(link, pr, c); },
        [this, done](const OpResult& res) {
            if (res.needs_variant) return ask_version(res, loc_.tr("nx.job.link"), "nxm", done);
            done(res);
        },
        "nxm", false);
}

// --- the actions ----------------------------------------------------------------------------------------------------

bool App::do_nexus_action(const std::vector<std::string>& p) {
    const std::string& k = p[0];
    const std::string a1 = p.size() > 1 ? p[1] : std::string();
    const std::string a2 = p.size() > 2 ? p[2] : std::string();
    ExploreState& ex = state_.ex;

    if (k == "testnxm") {   // snapshot / end-to-end hook: a link arrives as if the website's button was clicked
        on_nxm_link(a1);
        return true;
    }
    if (k == "nxmok") {   // "yes" to the link the dialog describes
        if (state_.modal.kind != ModalKind::NxmConfirm) return true;
        const std::string link = state_.modal.arg;
        close_modal();
        run_nxm_install(link);
        return true;
    }
    if (k == "nxsearch") {
        nav_.forget("cards");
        const std::string typed = typed_text("q");
        if (!typed.empty() || ex.q.empty()) ex.q = typed;
        nexus_search(true);
        return true;
    }
    if (k == "qclear") {   // the X in the search field
        if (Rml::Element* t = element("q")) t->SetAttribute("value", std::string());
        ex.q.clear();
        nexus_search(true);
        focus_node("filters|input");
        return true;
    }
    if (k == "cqclear") {   // the same X over the player's own mods in Collections
        if (Rml::Element* t = element("cq")) t->SetAttribute("value", std::string());
        state_.coll.q.clear();
        rebuild_regions();
        focus_node("main|input");
        return true;
    }
    if (k == "errdel") {   // the failed download goes
        be_.discard_failed_file();
        close_modal();
        set_toast(loc_.tr("fail.file.deleted"));
        return true;
    }
    if (k == "errkeep") {
        const std::string mod = state_.modal.error_mod.empty() ? state_.modal.error.subject : state_.modal.error_mod;
        const std::string name = be_.keep_failed_file(mod);
        close_modal();
        set_toast(name.empty() ? loc_.tr("fail.file.keep_failed") : loc_.tr("fail.file.saved", {name}), name.empty());
        return true;
    }
    if (k == "errrnd") {
        if (state_.modal.kind == ModalKind::Error && be_.failed_file_kept()) be_.discard_failed_file(), set_toast(loc_.tr("fail.file.deleted"));
        close_modal();
        do_action("rnd");
        return true;
    }
    if (k == "nxmore") {
        nexus_search(false);
        return true;
    }
    if (k == "fps3" || k == "fprog") {   // the two filters beside the categories
        nav_.forget("cards");
        (k == "fps3" ? ex.ps3_only : ex.hide_programs) = !(k == "fps3" ? ex.ps3_only : ex.hide_programs);
        show_listed_mod();
        return true;
    }
    if (k == "cclear") {
        ex.ps3_only = false;
        ex.hide_programs = false;
        ex.category.clear();
        ex.q.clear();
        rebuild_regions();
        return true;
    }
    if (k == "descmore") {
        if (!ex.desc_open.erase(a1)) ex.desc_open.insert(a1);
        rebuild_regions();
        return true;
    }
    if (k == "nxauthor") {
        if (const CatalogRow* r = find_catalog_row(ex, a1); r && !r->author.empty()) {
            std::string enc;
            for (unsigned char ch : r->author) {
                if (std::isalnum(ch) || ch == '-' || ch == '_' || ch == '.') enc += char(ch);
                else {
                    char b[4];
                    std::snprintf(b, sizeof b, "%%%02X", ch);
                    enc += b;
                }
            }
            open_url_for("https://www.nexusmods.com/profile/" + enc + "/mods");
        }
        return true;
    }
    if (k == "nxf") {   // one file of a Nexus page
        start_nexus_file(a1, a2);
        return true;
    }
    if (k == "nxrec") {   // "Install the recommended": the author's recommended main files, one after the other
        const CatalogRow* r = find_catalog_row(ex, a1);
        if (!r) return true;
        if (const CatalogRow* twin = github_twin(ex, *r); twin && !installed_row_of(state_, *r)) return do_catalog_action({"cinst", twin->id});   // the same mod without an account
        std::vector<std::string> todo;
        bool any_rec = false;
        for (const auto& v : r->variants)
            if (!v.optional && !v.unsupported && v.recommended) any_rec = true;
        for (const auto& v : r->variants) {
            if (v.optional || v.unsupported || installed_file_row(state_, *r, v)) continue;
            if (any_rec ? v.recommended : todo.empty()) todo.push_back(v.id);
        }
        if (todo.empty()) return true;
        const std::string first = todo.front();
        todo.erase(todo.begin());
        ex.rec_queue[a1] = todo;
        start_nexus_file(a1, first);
        return true;
    }
    if (k == "nxretry") {
        nexus_search(ex.nexus_rows.empty());
        return true;
    }
    if (k == "nxdetail") {
        if (CatalogRow* r = find_row(ex, a1)) {
            r->detail_loaded = false;
            r->files_note.clear();
            rebuild_regions();
            nexus_fetch_detail(a1);
        }
        return true;
    }
    if (k == "reqpage") return open_url_for("https://www.nexusmods.com/demonssouls/mods/" + std::to_string(std::atoll(a1.c_str())) + "?tab=description"), true;   // what it needs from outside Nexus is linked there, by its author
    if (k == "nxpage") {
        if (const CatalogRow* r = find_catalog_row(ex, a1)) {
            const CatalogVariantRow* v = selected_variant(ex, *r);
            open_url_for(v && v->file_id ? "https://www.nexusmods.com/demonssouls/mods/" + std::to_string(r->nexus_mod_id) + "?tab=files&file_id=" + std::to_string(v->file_id) : r->page_url);
        }
        return true;
    }
    if (k == "nxsiteopen") {   // from the "this file needs the website" modal
        const std::string url = state_.modal.input, row = a1;
        const bool button = state_.modal.pick == 1;
        close_modal();
        open_url_for(url);
        if (button && !row.empty()) {
            ex.waiting.insert(row);
            set_toast(loc_.tr("nx.waiting_toast"));
            rebuild_regions();
        }
        return true;
    }
    if (k == "nxwaitstop") {
        ex.waiting.erase(a1);
        rebuild_regions();
        return true;
    }
    if (k == "nxinstfile") {
        close_modal();
        do_action("instfile");
        return true;
    }

    // the account
    if (k == "nxlogin") {
        open_nexus_login();
        return true;
    }
    if (k == "nxkeypage") {   // the anchor only scrolls; without it the page still opens (not verified on the live site)
        open_url_for("https://www.nexusmods.com/settings/api-keys#personal-api-key");
        return true;
    }
    if (k == "nxpaste") {   // for the mouse and the controller: no Ctrl+V needed
        std::string key = trim(plat_.get_clipboard ? plat_.get_clipboard() : std::string());
        state_.modal.note = key.empty() ? loc_.tr("nxa.paste.empty") : std::string();
        rebuild_regions();
        if (!key.empty())
            if (auto* f = rmlui_dynamic_cast<Rml::ElementFormControl*>(element("modal-input"))) f->SetValue(key);
        std::fill(key.begin(), key.end(), '\0');
        return true;
    }
    if (k == "nxlogingo") {
        std::string key = trim(typed_text("modal-input"));
        if (key.empty()) {
            state_.modal.note = loc_.tr("nxa.empty");
            rebuild_regions();
            return true;
        }
        ++busy_;
        auto acc = std::make_shared<NexusAccount>();
        auto res = std::make_shared<OpResult>();
        net_.submit([this, key = std::move(key), acc, res]() mutable {
            *res = be_.nexus_sign_in(key, *acc);
            std::fill(key.begin(), key.end(), '\0');   // the key does not outlive the call
            main_.push([this, acc, res] {
                --busy_;
                state_.nexus = *acc;
                if (!res->ok) {
                    if (state_.modal.kind == ModalKind::NexusLogin) {
                        state_.modal.note = res->error.code == 49 ? loc_.tr("nxa.refused") : error_text(loc_, res->error);
                        rebuild_regions();
                    }
                    return;
                }
                nexus_signed_in(*acc);
            });
        });
        return true;
    }
    if (k == "nxsso") {
        sign_in_on_website();
        return true;
    }
    if (k == "nxssostop") {
        stop_website_sign_in();
        rebuild_regions();
        return true;
    }
    if (k == "nxlogout") {
        if (flow_) {   // the window first: its browser holds the profile that signing out deletes (the queue is kept)
            if (RequirementQueue* q = be_.manual_queue(); q && flow_->active()) q->pause();
            flow_.reset();
        }
        ++busy_;
        auto acc = std::make_shared<NexusAccount>();
        auto res = std::make_shared<OpResult>();
        net_.submit([this, acc, res] {
            *res = be_.nexus_sign_out(*acc);
            main_.push([this, acc, res] {
                --busy_;
                state_.nexus = *acc;
                state_.nexus_checked = false;
                if (!res->ok) return show_error(res->error);
                for (auto& r : state_.ex.nexus_rows) {
                    r.detail_loaded = false;
                    r.variants.clear();
                }
                set_toast(loc_.tr("nxa.signed_out"));
                rebuild_regions();
                if (const CatalogRow* sel = find_catalog_row(state_.ex, state_.ex.sel); sel && sel->kind == "nexus") nexus_fetch_detail(sel->id);
            });
        });
        return true;
    }
    if (k == "nxhandler") {   // a1: on | off, a2: keep (the "this file needs the website" modal stays open)
        const bool on = a1 == "on";
        ++busy_;
        auto acc = std::make_shared<NexusAccount>();
        auto res = std::make_shared<OpResult>();
        net_.submit([this, on, acc, res] {
            *res = be_.nexus_set_handler(on, *acc);
            main_.push([this, on, acc, res] {
                --busy_;
                state_.nexus = *acc;
                if (!res->ok) {
                    show_error(res->error);
                    return;
                }
                set_toast(loc_.tr(on ? "nxh.toast.on" : "nxh.toast.off"));
                rebuild_regions();
            });
        });
        return true;
    }

    // linking a hand-installed mod to its page
    if (k == "nxlink") {
        ++busy_;
        auto guess = std::make_shared<int64_t>(0);
        worker_.submit([this, a1, guess] {
            *guess = be_.nexus_guess(a1);
            main_.push([this, a1, guess] {
                --busy_;
                Modal m;
                m.kind = ModalKind::NexusLink;
                m.arg = a1;
                if (*guess > 0) m.input = "https://www.nexusmods.com/demonssouls/mods/" + std::to_string(*guess);
                open_modal(std::move(m));
            });
        });
        return true;
    }
    if (k == "nxlinkgo") {
        std::string text = trim(typed_text("modal-input"));
        if (text.empty()) text = trim(state_.modal.input);
        const std::string name = state_.modal.arg;
        if (text.empty()) {
            state_.modal.note = loc_.tr("nxl.empty");
            rebuild_regions();
            return true;
        }
        ++busy_;
        auto res = std::make_shared<OpResult>();
        worker_.submit([this, name, text, res] {
            *res = be_.nexus_link_mod(name, text);
            main_.push([this, name, res] {
                --busy_;
                if (!res->ok) {
                    if (state_.modal.kind == ModalKind::NexusLink) {
                        state_.modal.note = res->error.code == 49 ? loc_.tr("nxa.need") : error_text(loc_, res->error);
                        rebuild_regions();
                    } else {
                        show_error(res->error);
                    }
                    return;
                }
                close_modal();
                set_toast(loc_.tr("nxl.done", {name}));
                refresh_library(name);
                check_updates_async(true);
            });
        });
        return true;
    }
    return false;
}

}  // namespace desmm::ui
