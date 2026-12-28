// SPDX-License-Identifier: MIT
// The controller's part about newer versions: the background check, Soulbrandt's notice, this program's own update and the
// "playing with friends" banner.
#include <cstdlib>

#include "ui/app.hpp"
#include "ui/update_service.hpp"
#include "ui/views.hpp"
#include "ui/views_updates.hpp"

namespace desmm::ui {

void App::set_updates(UpdateService* service) {
    updates_ = service;
    state_.upd.current = service ? service->current_version() : std::string();
}

void App::check_releases_async() {
    if (!updates_ || state_.upd.checking || state_.upd.busy) return;
    state_.upd.checking = true;
    ++busy_;
    auto found = std::make_shared<ReleaseCheck>();
    net_.submit([this, found] {
        *found = updates_->check();
        main_.push([this, found] {
            --busy_;
            state_.upd.checking = false;
            if (state_.upd.busy) {
                check_asked_.clear();
                return;
            }
            state_.upd.rel = *found;   // offline: empty, and nothing is said
            offer_due_ = offer_update_ && manager_update_available(state_);
            offer_update_ = false;
            rebuild_regions();
            say_checked();
        });
    });
}

/// The player asked in the quick menu: a newer version opens its window, anything else is one line at the foot.
void App::say_checked() {
    if (check_asked_.empty()) return;
    const bool game = check_asked_ == "game";
    check_asked_.clear();
    const ReleaseCheck& r = state_.upd.rel;
    if (game ? game_update_available(state_) : manager_update_available(state_)) {
        offer_due_ = false;
        set_toast("");
        return do_action(game ? "gameupd" : "selfupd");
    }
    if (!(game ? r.game_ok : r.manager_ok)) set_toast(loc_.tr("up.chk.fail"));
    else if (!game) set_toast(loc_.tr("up.chk.mm", {state_.upd.current}));
    else set_toast(state_.program_version.empty() ? loc_.tr("up.chk.game.unknown", {r.game_version}) : loc_.tr("up.chk.game", {state_.program_version}));
    set_inner(element("toastbox"), view_toast(state_, loc_));
}

/// The newer version is the first thing asked, as soon as nothing else is on the screen or running. "Later" leaves the button in the strip.
void App::offer_self_update() {
    if (!offer_due_ || state_.modal.kind != ModalKind::None || state_.screen == Screen::Setup || state_.osk.open || state_.viewer.open || !state_.jobs.empty() || (flow_ && flow_->active())) return;
    offer_due_ = false;
    open_self_update();
}

/// Said once, when the program opens again after an update (or after one that was undone).
void App::show_update_result(bool ok) {
    if (ok) {
        set_toast(loc_.tr("up.done", {state_.upd.current}));
        state_.toast_check = true;
    } else {
        offer_update_ = offer_due_ = false;   // it was just tried
        set_toast(loc_.tr("up.undone", {state_.upd.current}));
    }
    set_inner(element("toastbox"), view_toast(state_, loc_));
    rebuild_nav();
}

void App::open_self_update() {
    if (!updates_ || !manager_update_available(state_) || state_.upd.busy) return;
    // never while a mod is being changed (the Nexus window's downloads are not among the jobs)
    if (!state_.jobs.empty() || (flow_ && flow_->active())) return set_toast(loc_.tr("up.busy"));
    Modal m;
    m.kind = ModalKind::SelfUpdate;
    open_modal(std::move(m));
}

void App::start_self_update() {
    if (!updates_ || state_.upd.busy) return;
    if (!state_.jobs.empty() || (flow_ && flow_->active())) {
        close_modal();
        return set_toast(loc_.tr("up.busy"));
    }
    state_.upd.busy = true;
    state_.upd.phase = "download";
    state_.upd.done = 0;
    state_.upd.total = state_.upd.rel.manager_size;
    state_.upd.fail = updates::Fail::None;
    state_.upd.cancel = std::make_shared<std::atomic<bool>>(false);
    Modal m;
    m.kind = ModalKind::SelfUpdating;
    open_modal(std::move(m));
    auto cancel = state_.upd.cancel;
    auto last = std::make_shared<int>(-1);
    ++busy_;
    worker_.submit([this, cancel, last] {
        const UpdateProgress progress = [this, last](const std::string& phase, uint64_t done, uint64_t total) {
            const int step = total ? int(done * 100 / total) : 0;
            const int key = step + (phase == "download" ? 0 : phase == "verify" ? 1000 : 2000);
            if (key == *last) return;
            *last = key;
            main_.push([this, phase, done, total] {
                if (!state_.upd.busy) return;
                state_.upd.phase = phase;
                state_.upd.done = done;
                state_.upd.total = total;
                if (state_.modal.kind == ModalKind::SelfUpdating) rebuild_regions();
            });
        };
        const updates::StageResult r = updates_->prepare(progress, cancel.get());
        main_.push([this, r, cancel] {
            --busy_;
            if (hold_self_update_) return;   // a picture of the progress dialog
            state_.upd.busy = false;
            if (cancel->load() || r.fail == updates::Fail::Cancelled) return close_modal();
            updates::StageResult result = r;
            if (result.ok() && !updates_->apply()) result = {updates::Fail::ReadOnly, "the updater could not be started"};
            if (!result.ok()) {
                state_.upd.fail = result.fail;
                Modal f;
                f.kind = ModalKind::SelfUpdateFailed;
                return open_modal(std::move(f));
            }
            state_.upd.busy = true;   // nothing else may start now: the window is closing
            cancel_all_jobs();
            if (plat_.close) plat_.close();
        });
    });
}

void App::load_report_mods() {
    ++busy_;
    auto set = std::make_shared<ReportSet>();
    auto ok = std::make_shared<bool>(false);
    worker_.submit([this, set, ok] {
        *ok = be_.report_set(*set);
        main_.push([this, set, ok] {
            --busy_;
            if (!*ok) return;
            state_.rep.mods = std::move(*set);
            state_.rep.loaded = true;
            if (state_.modal.kind == ModalKind::Report) rebuild_regions();
        });
    });
}

/// What the .zip carries as collection-code.txt ("" = nothing to add).
std::string App::report_code_text() const {
    const ReportSet& r = state_.rep.mods;
    if (!state_.rep.include || !r.any) return "";
    std::string t = "Mods on: " + std::to_string(r.on) + "\n";
    if (!r.collection.empty()) t += "Collection: " + r.collection + "\n";
    return t + "\n" + (r.code.empty() ? r.file_text : r.code + "\n");
}

/// A prefilled new issue in the browser. Nothing is uploaded: the person reviews it, attaches the .zip and submits.
void App::open_report_issue() {
    IssueFacts f;
    const std::string& path = state_.modal.arg;
    const size_t slash = path.find_last_of("/\\");
    f.report_file = slash == std::string::npos ? path : path.substr(slash + 1);
    f.manager_version = state_.upd.current.empty() ? std::string(DESMM_VERSION) : state_.upd.current;
    f.game_version = state_.program_version;
    for (const auto& m : state_.lib.mods)
        if (m.name == state_.modal.install_name) {
            f.mod_name = display_name(loc_, m.name);
            f.mod_version = m.version;
            f.nexus_mod_id = m.nexus_mod_id;
        }
    if (state_.rep.include) f.mods = state_.rep.mods;
    const Issue issue = build_issue(loc_, f);
    if (!issue.clipboard.empty() && plat_.set_clipboard) {
        plat_.set_clipboard(issue.clipboard);
        set_toast(loc_.tr("rep.clip"));
        rebuild_regions();
    }
    be_.open_url(issue.url);
}

bool App::do_update_action(const std::vector<std::string>& p) {
    const std::string& k = p[0];
    if (k == "help" || k == "helpmods") {
        Modal m;
        m.kind = k == "help" ? ModalKind::Help : ModalKind::HelpMods;
        open_modal(std::move(m));
        return true;
    }
    if (k == "helpmod" && p.size() > 1) {   // the author's own page, with the facts on the clipboard
        for (const auto& m : state_.lib.mods)
            if (m.name == p[1]) {
                const std::string page = mod_page_of(m);
                if (page.empty()) break;
                if (plat_.set_clipboard) {
                    plat_.set_clipboard(author_message(state_, loc_, m));
                    set_toast(loc_.tr("help.copied"));
                }
                close_modal();
                open_url_for(page);
                break;
            }
        return true;
    }
    if (k == "helpask") {
        close_modal();
        be_.open_url(build_request_url(state_, loc_));
        return true;
    }
    if (k == "repinc") {
        state_.rep.include = !state_.rep.include;
        rebuild_regions();
        return true;
    }
    if (k == "repcopycode") {
        const std::string text = state_.rep.mods.code.empty() ? state_.rep.mods.file_text : state_.rep.mods.code;
        if (plat_.set_clipboard && !text.empty()) {
            plat_.set_clipboard(text);
            set_toast(loc_.tr("coll.copied"));
            rebuild_regions();
        }
        return true;
    }
    if (k == "updgame" || k == "updmm") {   // the quick menu: update, or look for one
        const bool game = k == "updgame";
        if (game ? game_update_available(state_) : manager_update_available(state_)) {
            do_action(game ? "gameupd" : "selfupd");
            return true;
        }
        if (!updates_ || state_.upd.busy) {   // never a button that answers nothing
            set_toast(loc_.tr(state_.upd.busy ? "up.chk.busy" : "up.chk.fail"));
            set_inner(element("toastbox"), view_toast(state_, loc_));
            return true;
        }
        check_asked_ = game ? "game" : "mm";
        set_toast(loc_.tr("up.chk.busy"));
        set_inner(element("toastbox"), view_toast(state_, loc_));
        check_releases_async();   // one already on its way answers for this too
        return true;
    }
    if (k == "selfupd") {
        if (state_.modal.kind == ModalKind::None) open_self_update();
        return true;
    }
    if (k == "selfgo") {
        start_self_update();
        return true;
    }
    if (k == "selfcancel") {
        if (state_.upd.cancel) state_.upd.cancel->store(true);
        state_.upd.busy = false;
        hold_self_update_ = false;
        close_modal();
        return true;
    }
    if (k == "selfnotes" || k == "selfpage") {
        open_url_for(state_.upd.rel.manager_page);
        return true;
    }
    if (k == "gameupd") {
        if (game_update_available(state_)) {
            Modal m;
            m.kind = ModalKind::SoulbrandtUpdate;
            open_modal(std::move(m));
        }
        return true;
    }
    if (k == "gameopen") {   // Soulbrandt updates itself: opening it is all we do (the same road as Play)
        close_modal();
        do_action("play");
        return true;
    }
    if (k == "gamenotes") {
        open_url_for(state_.upd.rel.game_page);
        return true;
    }
    if (k == "coopshare") {
        state_.coll.tab = "share";
        state_.coll.share_code.clear();
        state_.coll.share_text.clear();
        go("coll");
        bool any_on = false;
        for (const auto& m : state_.lib.mods) any_on = any_on || (m.on && !m.made_by_manager && m.extra.empty());
        if (any_on) do_action("cshare");   // the code is ready when the page opens
        return true;
    }
    return false;
}

}  // namespace desmm::ui
