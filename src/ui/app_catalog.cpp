// SPDX-License-Identifier: MIT
// The window's controller for the catalog (Explore), updates, collections and the first-run header art.
#include <RmlUi/Core.h>
#include <RmlUi/Core/Elements/ElementFormControl.h>

#include <algorithm>
#include <thread>
#include <chrono>
#include <ctime>

#include "desmm/media.hpp"
#include "ui/app.hpp"
#include "ui/views_catalog.hpp"
#include "ui/views_detail.hpp"
#include "ui/views_requirements.hpp"

namespace desmm::ui {

namespace {

std::string trim(std::string s) {
    while (!s.empty() && std::isspace((unsigned char)s.back())) s.pop_back();
    size_t i = 0;
    while (i < s.size() && std::isspace((unsigned char)s[i])) ++i;
    return s.substr(i);
}

size_t main_count(const CatalogRow& r) {
    return size_t(std::count_if(r.variants.begin(), r.variants.end(), [](const CatalogVariantRow& v) { return !v.optional; }));
}

}  // namespace

// --- loading the catalog --------------------------------------------------------------------------------------------

void App::ensure_catalog() {
    if (!state_.ex.loaded && !state_.ex.loading) catalog_load(true);
}

void App::catalog_load(bool network) {
    state_.ex.loading = true;
    ++busy_;
    auto view = std::make_shared<CatalogView>();
    auto err = std::make_shared<ErrorInfo>();
    auto ok = std::make_shared<bool>(false);
    net_.submit([this, network, view, err, ok] {
        *ok = be_.catalog_load(network, *view, *err);
        main_.push([this, view, err, ok] {
            --busy_;
            state_.ex.loading = false;
            if (*ok) {
                state_.ex.view = std::move(*view);
                state_.ex.loaded = true;
                github_asked_.clear();   // new rows: their pages are read again (from the copy on disk when it is recent)
                for (auto it = thumbs_tried_.begin(); it != thumbs_tried_.end();) it = it->compare(0, 6, "cover|") == 0 ? thumbs_tried_.erase(it) : std::next(it);
                nexus_fetch_thumbs();   // the pictures of entries that name one
                if (!find_catalog_row(state_.ex, state_.ex.sel)) {
                    const auto rows = visible_catalog_rows(state_);
                    state_.ex.sel = rows.empty() ? std::string() : rows.front()->id;
                }
            } else {
                state_.ex.loaded = false;
            }
            rebuild_regions();
        });
    });
    rebuild_regions();
}

void App::on_search_changed() {
    nav_.forget("cards");
    Rml::Element* t = element("q");
    if (!t) return;
    auto* fc = rmlui_dynamic_cast<Rml::ElementFormControl*>(t);
    if (!fc) return;
    const std::string v = fc->GetValue();
    if (v == state_.ex.q) return;
    state_.ex.q = v;
    if (Rml::Element* b = element("qbox")) b->SetClass("noq", v.empty());
    set_inner(element("catgrid"), explore_grid_html(state_, loc_));
    if (ctx_) ctx_->Update();
    rebuild_nav();
    dirty_ = true;
}

void App::toggle_favorite(const std::string& id) {
    if (id.empty()) return;
    ExploreState& ex = state_.ex;
    const auto at = std::find_if(ex.fav_rows.begin(), ex.fav_rows.end(), [&](const CatalogRow& r) { return r.id == id; });
    const bool add = at == ex.fav_rows.end();
    std::string name;
    if (!add) {
        name = at->name;
        ex.page_rows.push_back(*at);   // the panel may be showing it: it stays findable for this run
        ex.fav_rows.erase(std::find_if(ex.fav_rows.begin(), ex.fav_rows.end(), [&](const CatalogRow& r) { return r.id == id; }));
    } else {
        CatalogRow r;
        if (const CatalogRow* known = find_catalog_row(ex, id)) r = *known;
        else
            for (const ModRow& m : state_.lib.mods)
                if (m.catalog == id && r.id.empty()) {
                    r.id = id, r.name = m.name, r.swatch = m.swatch, r.online = m.online ? "look" : "gameplay";
                    r = favorite_from_line(favorite_line(r));
                }
        if (r.id.empty()) return;
        name = r.name;
        ex.fav_rows.insert(ex.fav_rows.begin(), std::move(r));
    }
    settings_.favs.clear();
    for (const CatalogRow& r : ex.fav_rows) settings_.favs.push_back(favorite_line(r));
    if (settings_save) settings_save(settings_);
    const std::string focus = kb_focus_;
    set_toast(loc_.tr(add ? "fav.added" : "fav.removed", {display_name(loc_, name)}));
    rebuild_regions();
    if (kb_mode_ && nav_.has_node(focus)) focus_node(focus);
}

void App::on_coll_search_changed() {
    const std::string v = typed_text("cq");
    if (v == state_.coll.q) return;
    state_.coll.q = v;
    if (Rml::Element* b = element("cqbox")) b->SetClass("noq", v.empty());
    set_inner(element("listscroll"), share_rows_html(state_, loc_));
    if (ctx_) ctx_->Update();
    rebuild_nav();
    dirty_ = true;
}

// --- installing from the catalog ------------------------------------------------------------------------------------

void App::begin_catalog_install(const std::string& id) {
    const CatalogRow* r = find_catalog_row(state_.ex, id);
    if (!r || !r->installable) return;
    bool missing = false;
    for (const auto& req : r->requires_ids)
        if (const CatalogRow* q = find_catalog_row(state_.ex, req))
            if (!installed_row_of(state_, *q)) missing = true;
    if (missing && !state_.ex.confirmed_requirements.count(id)) {
        Modal m;
        m.kind = ModalKind::Requirements;
        m.arg = id;
        return open_modal(std::move(m));
    }
    start_catalog_install(id, false);
}

void App::start_catalog_install(const std::string& id, bool allow_unverified, std::optional<int> archive_variant) {
    const CatalogRow* r = find_catalog_row(state_.ex, id);
    if (!r) return;
    if (install_route(*r) == InstallRoute::NexusPage) return start_nexus_install(id, archive_variant);
    for (const auto& j : state_.jobs)
        if (j.kind == "catalog" && j.key == id) return;   // already running
    CatalogRequest rq;
    rq.id = id;
    rq.allow_unverified = allow_unverified;
    rq.with_requirements = !state_.ex.only_this.count(id);
    rq.archive_variant = archive_variant;
    if (main_count(*r) > 1) {
        std::string pick;
        if (auto it = state_.ex.pick.find(id); it != state_.ex.pick.end()) pick = it->second;
        bool known = false;
        for (const auto& v : r->variants)
            if (!v.optional && v.id == pick) known = true;
        if (!known) {
            pick.clear();
            for (const auto& v : r->variants)
                if (!v.optional && v.recommended && pick.empty()) pick = v.id;
            for (const auto& v : r->variants)
                if (!v.optional && pick.empty()) pick = v.id;
        }
        rq.variant = pick;
    }
    if (auto it = state_.ex.extras.find(id); it != state_.ex.extras.end())
        for (const auto& x : it->second) rq.extras.push_back(x);
    for (const auto& o : r->gen_options) {
        std::string v = o.default_choice;
        if (auto it = state_.ex.options.find(id); it != state_.ex.options.end())
            if (auto jt = it->second.find(o.id); jt != it->second.end()) v = jt->second;
        rq.options[o.id] = v;
    }
    const std::string name = r->name;
    const bool generated = r->generated;
    pending_catalog_id_ = id;
    state_.ex.failed.erase(id);
    start_job(
        "catalog", name, [this, rq](const ProgressFn& pr, const std::atomic<bool>* c) { return be_.install_catalog(rq, pr, c); },
        [this, id, name](const OpResult& res) {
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
                if (res.error.code == 44) {   // the author published no SHA-256: the player decides
                    Modal m;
                    m.kind = ModalKind::Unverified;
                    m.arg = "catalog";
                    m.install_name = name;
                    open_modal(std::move(m));
                } else if (res.error.code == 49 || res.error.code == 50 || res.error.code == 52) {
                    nexus_failed(res, id, name);
                } else {
                    state_.ex.failed[id] = error_text(loc_, res.error);   // the button turns into "Try again" with this reason
                    show_error(res.error, {}, {}, {}, res.related);
                    state_.modal.error_retry = "cinstgo|" + id;
                    state_.modal.error_row = id;
                    if (state_.modal.error.subject.empty() || res.name.empty()) state_.modal.error.subject = name;
                    const AfterFailure fate = after_failure(ErrorCode(res.error.code));
                    state_.modal.error_file = player_decides(ErrorCode(res.error.code)) && be_.failed_file_kept() ? "ask" : fate == AfterFailure::Useless ? "deleted" : fate == AfterFailure::Refetch ? "refetch" : be_.failed_file_kept() ? "kept" : "";
                    rebuild_regions();
                }
                refresh_library();
                return;
            }
            state_.ex.confirmed_requirements.erase(id);
            const bool was_empty = state_.lib.mods.empty();
            if (was_empty && res.problem.empty()) state_.first_done = true;
            refresh_library(res.name);
            std::string msg = loc_.tr("toast.installed", {res.name.empty() ? name : res.name});
            if (!res.notes.empty() && res.warnings.empty()) msg += " " + res.notes.front();   // (with warnings the notes say the same again)
            set_toast(with_warnings(msg, res.warnings));
        },
        id, generated);
}

// --- updates --------------------------------------------------------------------------------------------------------

std::string App::clock_now() {
    const std::time_t now = std::time(nullptr);
    std::tm tmv{};
#ifdef _WIN32
    localtime_s(&tmv, &now);
#else
    localtime_r(&now, &tmv);
#endif
    char b[8];
    std::strftime(b, sizeof b, "%H:%M", &tmv);
    return b;
}

void App::check_updates_async(bool include_nexus, bool asked) {
    if (state_.updates_checking) return;
    state_.updates_checking = true;
    // an answer that is already known comes in no time: "checking" still has to be seen
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(asked && !snapshot_mode_ ? 700 : 0);
    ++busy_;
    auto rows = std::make_shared<std::vector<UpdateRow>>();
    auto err = std::make_shared<ErrorInfo>();
    auto ok = std::make_shared<bool>(false);
    net_.submit([this, rows, err, ok, include_nexus, asked, until] {
        *ok = be_.check_updates(*rows, *err, include_nexus);
        std::this_thread::sleep_until(until);
        main_.push([this, rows, ok, include_nexus, asked] {
            --busy_;
            state_.updates_checking = false;
            state_.updates_checked = true;
            state_.updates_failed = !*ok;
            if (asked) {
                state_.updates_at = clock_now();
                if (*ok) state_.done_btn = "updcheck", state_.done_left = 2.5;
            }
            if (*ok) {
                // the check at startup never asks Nexus, so what the last "Check for updates" found about Nexus mods stays
                for (auto it = state_.updates.begin(); it != state_.updates.end();)
                    it = (include_nexus || !it->second.nexus) ? state_.updates.erase(it) : std::next(it);
                for (auto& u : *rows)
                    if (u.available) state_.updates[u.name] = u;
                if (include_nexus)
                    for (const auto& u : *rows)
                        if (u.nexus && !u.error.empty()) {
                            set_toast(loc_.tr("nx.upd.error", {u.name, u.error}));
                            break;
                        }
                apply_updates_to_library();
            }
            rebuild_regions();
        });
    });
}

void App::apply_updates_to_library() {
    for (auto& m : state_.lib.mods) {
        auto it = state_.updates.find(m.name);
        m.update = it != state_.updates.end() && it->second.available ? it->second.latest : std::string();
    }
}

void App::start_update(const std::string& name, bool allow_unverified) {
    for (const auto& j : state_.jobs)
        if (j.kind == "update" && j.mod == name) return;
    start_job(
        "update", name, [this, name, allow_unverified](const ProgressFn& pr, const std::atomic<bool>* c) { return be_.update(name, allow_unverified, pr, c); },
        [this, name](const OpResult& r) {
            if (!r.ok && !r.cancelled && !r.manual.empty() && begin_manual(r.manual, name)) {
                // only from its Nexus page: the same queue and window as an install
            } else if (!r.ok && !r.cancelled) {
                if (r.error.code == 44) {
                    Modal m;
                    m.kind = ModalKind::Unverified;
                    m.arg = "update";
                    m.install_name = name;
                    open_modal(std::move(m));
                } else if (r.error.code == 49 || r.error.code == 50 || r.error.code == 52) {
                    OpResult nr = r;
                    auto up = state_.updates.find(name);
                    if (nr.related.empty() && up != state_.updates.end()) nr.related = {up->second.url};
                    nexus_failed(nr, {}, name);
                } else {
                    show_error(r.error, {}, {}, {}, r.related);
                }
            } else if (r.ok) {
                state_.updates.erase(name);
                set_toast(loc_.tr("toast.updated", {name}));
            }
            refresh_library(r.name);
        });
}

// --- collections ----------------------------------------------------------------------------------------------------

void App::plan_collection_from(const std::string& text, const std::string& source, bool after_install) {
    ++busy_;
    auto plan = std::make_shared<PlanView>();
    auto err = std::make_shared<ErrorInfo>();
    auto ok = std::make_shared<bool>(false);
    worker_.submit([this, text, source, after_install, plan, err, ok] {
        *ok = be_.collection_plan(text, *plan, *err);
        main_.push([this, text, source, after_install, plan, err, ok] {
            --busy_;
            CollectionsState& c = state_.coll;
            c.tab = "install";
            if (*ok) {
                c.plan = std::move(*plan);
                c.plan_source = source;
                c.review = true;
                c.error.clear();
                c.done = after_install;
                if (!after_install) c.paste = source == "code" ? text : std::string();   // after an install the field keeps what the friend sent, not the plan's file text
            } else {
                c.review = false;
                c.done = false;
                c.error = loc_.tr(source == "file" ? "coll.bad.file" : "coll.bad.code");   // the core's own sentence is English and about the format
                if (source == "code") c.paste = text;
            }
            state_.screen = Screen::Collections;
            rebuild_regions();
        });
    });
}

/// "Install" on the page: asks first when the collection's mods need others that it does not bring.
void App::ask_collection_install() {
    for (const Job& j : state_.jobs)
        if (j.kind == "collection") return;
    const std::string text = state_.coll.plan.text;
    auto plan = std::make_shared<ReqPlanUi>();
    auto known = std::make_shared<bool>(false);
    start_job(
        "collection", loc_.tr("coll.job", {state_.coll.plan.name}),
        [this, text, plan, known](const ProgressFn&, const std::atomic<bool>*) {
            *known = be_.collection_requirements(text, *plan);
            return OpResult{};
        },
        [this, text, plan, known](const OpResult& r) {
            if (r.cancelled || !state_.coll.review || state_.coll.plan.text != text) return rebuild_regions();   // cancelled, or another list by now
            coll_mode_ = CollectionMode::Plain;
            if (!*known || !plan_needs_question(*plan)) return start_collection_install(false);
            state_.req.collection = std::move(*plan);
            Modal m;
            m.kind = ModalKind::CollectionNeeds;
            open_modal(std::move(m));
        });
}

void App::start_collection_install(bool allow_unverified) {
    const std::string text = state_.coll.plan.text;
    const std::string name = state_.coll.plan.name;
    const CollectionMode mode = coll_mode_;
    start_job(
        "collection", loc_.tr("coll.job", {name}), [this, text, allow_unverified, mode](const ProgressFn& pr, const std::atomic<bool>* c) { return be_.collection_install(text, allow_unverified, mode == CollectionMode::With, pr, c); },
        [this, name, text, mode](const OpResult& r) {
            if (!r.ok && !r.cancelled) {
                if (r.error.code == 44) {
                    Modal m;
                    m.kind = ModalKind::Unverified;
                    m.arg = "collection";
                    m.install_name = name;
                    open_modal(std::move(m));
                } else {
                    show_error(r.error, {}, {}, {}, r.related);
                }
            } else if (r.ok) {
                std::vector<NexusInstallUi> rest = r.manual;
                for (NexusInstallUi& u : rest) u.only_this = mode == CollectionMode::Only;
                if (!rest.empty() && begin_manual(std::move(rest), name, text)) {
                    if (mode == CollectionMode::With) open_queue_dialog(&state_.req.collection);
                } else {
                    set_toast(loc_.tr("coll.done", {name}));
                    plan_collection_from(text, state_.coll.plan_source, true);   // the same list again: every row now reads "already installed"
                }
            }
            refresh_library();
        });
}

// --- catalog sources ------------------------------------------------------------------------------------------------

void App::open_catalog_sources() {
    ++busy_;
    auto rows = std::make_shared<std::vector<SourceCfgRow>>();
    auto err = std::make_shared<ErrorInfo>();
    auto ok = std::make_shared<bool>(false);
    worker_.submit([this, rows, err, ok] {
        *ok = be_.catalog_sources(*rows, *err);
        main_.push([this, rows, err, ok] {
            --busy_;
            if (!*ok) return show_error(*err);
            state_.ex.sources = *rows;
            Modal m;
            m.kind = ModalKind::CatalogSources;
            open_modal(std::move(m));
        });
    });
}

// --- header art -----------------------------------------------------------------------------------------------------

void App::maybe_prepare_art() {
    if (state_.art_busy || state_.screen == Screen::Setup) return;
    ++busy_;
    auto needed = std::make_shared<bool>(false);
    worker_.submit([this, needed] {
        *needed = be_.art_needed();
        if (!*needed) {
            main_.push([this] { --busy_; });
            return;
        }
        main_.push([this] {
            state_.art_busy = true;
            state_.art_pct = 0;
            state_.art_item.clear();
            if (doc_) set_inner(element("foot"), view_foot(state_, loc_));
            dirty_ = true;
        });
        auto last = std::make_shared<int>(-1);
        ProgressFn progress = [this, last](const Progress& p) {
            const int pct = int(p.percent);
            if (pct == *last) return;
            *last = pct;
            const Progress copy = p;
            main_.push([this, copy] {
                state_.art_pct = int(copy.percent);
                state_.art_item = copy.item;
                if (doc_) set_inner(element("foot"), view_foot(state_, loc_));
                dirty_ = true;
            });
        };
        int made = 0;
        const OpResult res = be_.prepare_art(progress, nullptr, &made);
        main_.push([this, res, made] {
            --busy_;
            state_.art_busy = false;
            if (made > 0 && plat_.art_ready) plat_.art_ready();
            if (doc_) set_inner(element("foot"), view_foot(state_, loc_));
            dirty_ = true;
        });
    });
}

void App::open_url_for(const std::string& url) {
    if (!url.empty()) be_.open_url(url);
}

// --- the actions ----------------------------------------------------------------------------------------------------

/// After a filter: the panel never keeps a mod that the list no longer shows; the first one takes its place, with its files.
void App::show_listed_mod() {
    ExploreState& ex = state_.ex;
    const auto rows = visible_catalog_rows(state_);
    const bool other = !find_catalog_row(ex, ex.sel) || std::none_of(rows.begin(), rows.end(), [&](const CatalogRow* r) { return r->id == ex.sel; });
    if (other) ex.sel = rows.empty() ? std::string() : rows.front()->id;
    rebuild_regions();
    if (const CatalogRow* r = find_catalog_row(ex, ex.sel); other && r && r->kind == "nexus") nexus_fetch_detail(ex.sel);
}

/// An item randomizer of somebody else: before anything is downloaded, the one that comes with this program is offered.
bool App::ask_own_randomizer(const std::vector<std::string>& p) {
    if (p.size() < 2 || (p[0] != "cinst" && p[0] != "cinstgo" && p[0] != "nxrec" && p[0] != "nxf")) return false;
    const CatalogRow* r = find_catalog_row(state_.ex, p[1]);
    if (!r || !detail::item_randomizer(r->name) || state_.ex.random_anyway.count(p[1])) return false;
    Modal m;
    m.kind = ModalKind::OwnRandomizer;
    m.install_name = p[1];
    for (const std::string& part : p) m.arg += (m.arg.empty() ? "" : "|") + part;
    open_modal(std::move(m));
    return true;
}

bool App::do_catalog_action(const std::vector<std::string>& p) {
    if (ask_own_randomizer(p)) return true;
    if (do_nexus_action(p)) return true;
    const std::string& k = p[0];
    const std::string a1 = p.size() > 1 ? p[1] : std::string();
    const std::string a2 = p.size() > 2 ? p[2] : std::string();
    const std::string a3 = p.size() > 3 ? p[3] : std::string();
    ExploreState& ex = state_.ex;

    // --- test hooks: only reachable from the snapshot driver's --do list ---
    if (k == "testshare") {   // the share file and its code, written beside `a1` (the second file is a1 + ".code")
        ++busy_;
        auto share = std::make_shared<ShareResult>();
        auto res = std::make_shared<OpResult>();
        worker_.submit([this, a1, share, res] {
            *res = be_.collection_export("e2e", "tester", *share);
            if (res->ok) {
                *res = be_.write_text_file(a1, share->file_text);
                if (res->ok) *res = be_.write_text_file(a1 + ".code", share->code);
            }
            main_.push([this, res] {
                --busy_;
                if (!res->ok) show_error(res->error);
            });
        });
        return true;
    }
    if (k == "testopen" || k == "testpaste") {   // a collection from a file, as "Open a collection" does (testpaste: the file holds a pasted code)
        ++busy_;
        auto text = std::make_shared<std::string>();
        auto res = std::make_shared<OpResult>();
        const bool pasted = k == "testpaste";
        worker_.submit([this, a1, text, res, pasted] {
            *res = be_.read_text_file(a1, *text);
            main_.push([this, text, res, pasted] {
                --busy_;
                if (!res->ok) show_error(res->error);
                else plan_collection_from(*text, pasted ? "code" : "file");
            });
        });
        return true;
    }

    // Explore: browsing (all local; nothing is fetched)
    if (k == "bsel") {
        ex.sel = a1;
        if (kb_mode_ && kb_focus_.rfind("card|", 0) == 0) {   // chosen with the keyboard / controller: the focus follows into the panel
            panel_origin_ = kb_focus_;
            panel_focus_pending_ = true;
        }
        rebuild_regions();
        if (const CatalogRow* r = find_catalog_row(ex, a1); r && r->kind == "nexus") nexus_fetch_detail(a1);
        return true;
    }
    if (k == "fav") {
        toggle_favorite(a1);
        return true;
    }
    if (k == "ccat") {
        nav_.forget("cards");   // another list: it is entered at its start
        ex.category = ex.category == a1 ? std::string() : a1;   // the chosen one again: off, back to "All"
        show_listed_mod();
        return true;
    }
    if (k == "csort") {
        nav_.forget("cards");
        const auto order = [](const std::string& s) { return s.empty() ? std::string("popular") : s; };
        const std::string before = order(ex.sort);
        ex.sort = ex.sort == a1 ? std::string() : a1;   // the chosen one again: off; nothing lit is the usual order (most downloaded first)
        const bool changed = before != order(ex.sort);
        rebuild_regions();
        if (changed && ex.source != "github" && ex.nexus_loaded) nexus_search(true);   // Nexus sorts on its side
        return true;
    }
    if (k == "csrc") {
        if (a1 == "github") return true;   // the GitHub catalogs are not offered yet ("Em breve")
        ex.source = a1;
        rebuild_regions();
        return true;
    }
    if (k == "cretry") {
        catalog_load(true);
        if (!ex.nexus_loaded) nexus_search(true);
        return true;
    }
    if (k == "cvar") {
        ex.pick[a1] = a2;
        rebuild_regions();
        return true;
    }
    if (k == "cx") {
        auto& set = ex.extras[a1];
        if (!set.erase(a2)) set.insert(a2);
        rebuild_regions();
        return true;
    }
    if (k == "copt") {
        ex.options[a1][a2] = a3;
        rebuild_regions();
        return true;
    }
    if (k == "sugptbr") {   // the empty library's suggestion: the translation, in Explore
        ex.sel = "ptbr";
        go("explore");
        return true;
    }
    if (k == "viewlib") {
        state_.screen = Screen::Library;
        state_.sel = a1;
        rebuild_regions(false);
        if (kb_mode_ && nav_.focus("row|" + a1)) focus_node("row|" + a1);   // the mod itself, not whatever is nearest
        return true;
    }
    if (k == "cauthor") {
        if (const CatalogRow* r = find_catalog_row(ex, a1))
            if (const std::string repo = github_repo_of(r->homepage); !repo.empty()) open_url_for("https://github.com/" + repo.substr(0, repo.find('/')));
        return true;
    }
    if (k == "curl") {
        if (const CatalogRow* r = find_catalog_row(ex, a1)) open_url_for(r->homepage);
        return true;
    }
    if (k == "modalurl") {
        for (const auto& l : state_.modal.error_related)
            if (l.compare(0, 8, "https://") == 0) {
                open_url_for(l);
                break;
            }
        return true;
    }

    // Explore: installing
    if (k == "cinst") {
        const CatalogRow* r = find_catalog_row(ex, a1);
        if (!r) return true;
        if (const CatalogRow* twin = github_twin(ex, *r); twin && !installed_row_of(state_, *r)) return do_catalog_action({"cinst", twin->id});   // the same mod without an account
        ex.sel = a1;
        bool running = false;
        for (const auto& j : state_.jobs) running = running || (j.kind == "catalog" && j.key == a1);
        if (!r->installable || running || installed_row_of(state_, *r)) {
            rebuild_regions();
            return true;
        }
            if (install_needs_sign_in(*r, state_.nexus.signed_in)) {
                open_nexus_login({}, "cinst|" + a1);
                return true;
            }
        if (r->kind == "nexus") {
            if (r->from_nexus() && !r->detail_loaded) {
                install_when_listed_ = a1;
                rebuild_regions();
                nexus_fetch_detail(a1);
                return true;
            }
        }
        const bool extras = r->variants.size() > main_count(*r);
        if (main_count(*r) > 1 || extras) {
            Modal m;
            m.kind = ModalKind::CatalogOptions;
            m.arg = a1;
            rebuild_regions();
            open_modal(std::move(m));
            return true;
        }
        begin_catalog_install(a1);
        return true;
    }
    if (k == "ownrndgo") {   // "Download it all the same": this mod's question is not asked again
        const std::string act = state_.modal.arg, id = state_.modal.install_name;
        close_modal();
        ex.random_anyway.insert(id);
        do_action(act);
        return true;
    }
    if (k == "cinstgo") {
        if (state_.modal.kind != ModalKind::None) close_modal();
        begin_catalog_install(a1);
        return true;
    }
    if (k == "creqgo") {
        ex.confirmed_requirements.insert(a1);
        ex.only_this.erase(a1);
        close_modal();
        start_catalog_install(a1, false);
        return true;
    }
    if (k == "creqonly") {
        ex.confirmed_requirements.insert(a1);
        ex.only_this.insert(a1);
        close_modal();
        start_catalog_install(a1, false);
        return true;
    }
    if (k == "unvgo") {
        const std::string kind = state_.modal.arg, what = state_.modal.install_name;
        close_modal();
        if (kind == "catalog") start_catalog_install(pending_catalog_id_, true);
        else if (kind == "update") start_update(what, true);
        else if (kind == "collection") start_collection_install(true);
        return true;
    }

    // updates
    if (k == "upd") {
        auto it = state_.updates.find(a1);
        if (it != state_.updates.end() && it->second.digest_missing) {
            Modal m;
            m.kind = ModalKind::Unverified;
            m.arg = "update";
            m.install_name = a1;
            open_modal(std::move(m));
            return true;
        }
        start_update(a1, false);
        return true;
    }
    if (k == "updall") {
        size_t skipped = 0;
        for (const auto& m : state_.lib.mods) {
            if (m.update.empty()) continue;
            auto it = state_.updates.find(m.name);
            if (it != state_.updates.end() && it->second.digest_missing) {
                ++skipped;
                continue;
            }
            start_update(m.name, false);
        }
        if (skipped) set_toast(loc_.tr(skipped == 1 ? "upd.skipped_one" : "upd.skipped_many", {std::to_string(skipped)}));
        return true;
    }
    if (k == "updcheck") {
        state_.updates_checked = false;
        check_updates_async(true, true);   // the player asked: Nexus is asked too
        rebuild_regions();
        return true;
    }
    if (k == "genopt") {   // the library's side panel: rebuild a generated mod with another choice (a1 = mod, a2 = option, a3 = choice)
        std::string catalog;
        for (const auto& m : state_.lib.mods)
            if (m.name == a1) catalog = m.catalog;
        if (catalog.empty()) return true;
        CatalogRequest rq;
        rq.id = catalog;
        rq.replace = true;
        rq.options[a2] = a3;
        const std::string name = a1;
        start_job(
            "switch", name, [this, rq](const ProgressFn& pr, const std::atomic<bool>* c) { return be_.install_catalog(rq, pr, c); },
            [this, name](const OpResult& r) {
                if (!r.ok && !r.cancelled) show_error(r.error, {}, {}, {}, r.related);
                refresh_library(name);
            },
            catalog, true);
        return true;
    }

    // sources
    if (k == "csources") {   // the code is kept; the button is shown as "Em breve" and does nothing for now
        set_toast(loc_.tr("soon"));
        return true;
    }
    if (k == "csourcesdev") {   // test hook: opens the list the way the button will when GitHub catalogs come
        open_catalog_sources();
        return true;
    }
    if (k == "srctog") {
        const size_t i = size_t(std::atoi(a1.c_str()));
        if (i < ex.sources.size()) ex.sources[i].enabled = !ex.sources[i].enabled;
        rebuild_regions();
        return true;
    }
    if (k == "srcrm") {
        const size_t i = size_t(std::atoi(a1.c_str()));
        if (i < ex.sources.size()) ex.sources.erase(ex.sources.begin() + long(i));
        rebuild_regions();
        return true;
    }
    if (k == "srcadd") {
        std::string url = trim(typed_text("modal-input"));
        if (url.empty()) url = trim(state_.modal.input);
        if (url.empty()) return true;
        if (url.compare(0, 7, "http://") == 0) {
            state_.modal.note = loc_.tr("csrc.insecure");
        } else {
            state_.modal.note.clear();
            ex.sources.push_back({url, true});
            state_.modal.input.clear();
        }
        rebuild_regions();
        return true;
    }
    if (k == "srcsave") {
        ++busy_;
        auto res = std::make_shared<OpResult>();
        const auto sources = ex.sources;
        worker_.submit([this, sources, res] {
            *res = be_.set_catalog_sources(sources);
            main_.push([this, res] {
                --busy_;
                if (!res->ok) {
                    state_.modal.note = res->error.code == 40 ? loc_.tr("csrc.insecure") : error_text(loc_, res->error);
                    rebuild_regions();
                    return;
                }
                close_modal();
                state_.ex.loaded = false;
                catalog_load(true);
            });
        });
        return true;
    }

    // collections
    if (k == "cshare") {
        const std::string before = state_.coll.share_text;   // "Generate again": the same mods give the same code, and the page has to say so
        ++busy_;
        auto share = std::make_shared<ShareResult>();
        auto res = std::make_shared<OpResult>();
        const std::string name = loc_.tr("coll.mygame");
        worker_.submit([this, share, res, name, before] {
            *res = be_.collection_export(name, std::string(), *share);
            main_.push([this, share, res, before] {
                --busy_;
                if (!res->ok) {
                    if (res->error.code == 1) set_toast(loc_.tr("coll.nomods"));
                    else show_error(res->error);
                    return;
                }
                state_.coll.again = before.empty() ? 0 : share->code == state_.coll.share_code && share->mods == state_.coll.share_mods ? 1 : 2;
                if (!before.empty()) state_.done_btn = "cshare", state_.done_left = 2.5;
                state_.coll.share_code = share->code;
                state_.coll.share_text = share->file_text;
                state_.coll.share_mods = share->mods;
                rebuild_regions();
            });
        });
        return true;
    }
    if (k == "ccopy") {
        if (plat_.set_clipboard && !state_.coll.share_code.empty()) {
            plat_.set_clipboard(state_.coll.share_code);   // the whole code, not the shortened one on screen
            state_.coll.copied_left = 2.0;
            set_toast(loc_.tr("coll.copied"));
            rebuild_regions();
        }
        return true;
    }
    if (k == "csave") {
        if (state_.coll.share_text.empty()) return true;
        if (const std::string dir = be_.downloads_dir(); !dir.empty()) {   // straight into Downloads, no Windows dialog
            char stamp[32];
            const std::time_t now = std::time(nullptr);
            std::tm tmv{};
#ifdef _WIN32
            localtime_s(&tmv, &now);
#else
            localtime_r(&now, &tmv);
#endif
            std::strftime(stamp, sizeof stamp, "%Y-%m-%d-%H%M", &tmv);
            const std::string path = dir + "/colecao-" + stamp + ".json";
            ++busy_;
            auto res = std::make_shared<OpResult>();
            const std::string text = state_.coll.share_text;
            worker_.submit([this, path, text, res] {
                *res = be_.write_text_file(path, text);
                if (res->ok) be_.remember_collection(text);
                main_.push([this, res, path] {
                    --busy_;
                    if (!res->ok) show_error(res->error);
                    else set_toast(loc_.tr("coll.saved", {path}));
                });
            });
            return true;
        }
        if (!plat_.pick_save_json) return true;
        plat_.pick_save_json("colecao.json", [this](const std::string& path) {
            if (path.empty()) return;
            main_.push([this, path] {
                ++busy_;
                auto res = std::make_shared<OpResult>();
                const std::string text = state_.coll.share_text;
                worker_.submit([this, path, text, res] {
                    *res = be_.write_text_file(path, text);
                    main_.push([this, res, path] {
                        --busy_;
                        if (!res->ok) show_error(res->error);
                        else set_toast(loc_.tr("coll.saved", {path}));
                    });
                });
            });
        });
        return true;
    }
    if (k == "ctab") {
        if (a1 == "share" || a1 == "install") {
            state_.coll.tab = a1;
            rebuild_regions();
        }
        return true;
    }
    if (k == "cpaste") {
        const std::string text = trim(plat_.get_clipboard ? plat_.get_clipboard() : std::string());
        if (text.empty()) {
            state_.coll.error = loc_.tr("coll.paste.empty");
            state_.coll.review = false;
            state_.coll.paste.clear();
            rebuild_regions();
            return true;
        }
        plan_collection_from(text, "code");
        return true;
    }
    if (k == "collclear") {   // not "cclear": that one empties the filters of Explore
        CollectionsState& c = state_.coll;
        c.paste.clear();
        c.error.clear();
        c.review = false;
        c.done = false;
        c.plan = PlanView{};
        rebuild_regions();
        if (kb_mode_ && nav_.has_node("main|cpaste")) focus_node("main|cpaste");
        return true;
    }
    if (k == "copenfile") {
        if (!plat_.pick_json) return true;
        plat_.pick_json([this](const std::string& path) {
            if (path.empty()) return;
            main_.push([this, path] {
                ++busy_;
                auto text = std::make_shared<std::string>();
                auto res = std::make_shared<OpResult>();
                worker_.submit([this, path, text, res] {
                    *res = be_.read_text_file(path, *text);
                    main_.push([this, text, res] {
                        --busy_;
                        if (!res->ok) {
                            state_.coll.tab = "install";
                            state_.coll.error = error_text(loc_, res->error);
                            state_.coll.review = false;
                            rebuild_regions();
                        } else {
                            plan_collection_from(*text, "file");
                        }
                    });
                });
            });
        });
        return true;
    }
    if (k == "cinstcoll") {
        const size_t i = size_t(std::atoi(a1.c_str()));
        if (i < ex.view.collections.size()) plan_collection_from(ex.view.collections[i].text, "catalog");
        return true;
    }
    if (k == "cplango") {
        state_.coll.done = false;
        ask_collection_install();
        return true;
    }
    if (k == "collall" || k == "collonly") {
        close_modal();
        coll_mode_ = k == "collall" ? CollectionMode::With : CollectionMode::Only;
        start_collection_install(false);
        return true;
    }
    if (k == "curlplan") {
        const size_t i = size_t(std::atoi(a1.c_str()));
        if (i < state_.coll.plan.rows.size()) open_url_for(state_.coll.plan.rows[i].homepage);
        return true;
    }
    return false;
}

}  // namespace desmm::ui
