// SPDX-License-Identifier: MIT
// The window's side of requirements: asking what a mod needs, the question before installing, and the queue's dialogs.
// The queue itself is the core's (desmm/requirement_queue.hpp) and the Nexus window drives it (ui/nexus_flow.hpp).
#include <algorithm>

#include "desmm/util.hpp"
#include "ui/app.hpp"
#include "ui/views_catalog.hpp"
#include "ui/views_requirements.hpp"

namespace desmm::ui {

/// The side panel shows what the selected Nexus mod needs: asked once per row, when it is opened.
void App::req_fetch_selected() {
    if (state_.screen != Screen::Explore) return;
    const CatalogRow* r = find_catalog_row(state_.ex, state_.ex.sel);
    if (!r || !r->from_nexus() || state_.req.asked.count(r->id)) return;
    const std::string id = r->id;
    const int64_t mod = r->nexus_mod_id;
    state_.req.asked.insert(id);
    ++busy_;
    auto plan = std::make_shared<ReqPlanUi>();
    auto ok = std::make_shared<bool>(false);
    net_.submit([this, id, mod, plan, ok] {
        *ok = be_.requirement_plan(mod, *plan);
        main_.push([this, id, plan, ok] {
            --busy_;
            if (!*ok) return;
            state_.req.plans[id] = std::move(*plan);
            rebuild_regions();
        });
    });
}

/// Installs `rq` (the row `id`): asks first when the mod needs others, else `only_this` at once.
void App::install_with_requirements(const std::string& id, const NexusInstallUi& rq, const std::string& name, std::function<void(bool)> run) {
    req_pending_ = {id, rq, name, std::move(run)};
    const auto ask = [this, id] {
        const auto it = state_.req.plans.find(id);
        if (it != state_.req.plans.end() && plan_needs_question(it->second)) {
            Modal m;
            m.kind = ModalKind::Needs;
            m.arg = id;
            return open_modal(std::move(m));
        }
        const auto go = req_pending_.run;
        if (go) go(false);
    };
    if (state_.req.plans.count(id)) return ask();
    state_.req.asked.insert(id);
    auto plan = std::make_shared<ReqPlanUi>();
    auto known = std::make_shared<bool>(false);
    const int64_t mod = rq.mod_id;
    start_job(
        "catalog", name,
        [this, mod, plan, known](const ProgressFn&, const std::atomic<bool>*) {
            *known = be_.requirement_plan(mod, *plan);
            return OpResult{};
        },
        [this, id, plan, known, ask](const OpResult& res) {
            if (res.cancelled) return;
            if (*known) state_.req.plans[id] = std::move(*plan);
            ask();
        },
        id, false);
}

/// The queue's dialog, with the list the plan gave until the queue has its own.
void App::open_queue_dialog(const ReqPlanUi* plan) {
    QueueUi q;
    if (plan) {
        for (const ReqItem& i : plan->steps) q.lines.push_back({i.name, i.main, "pending", 0, false});
        q.total = q.mods = int(q.lines.size());
        q.active = true;
    } else if (!be_.queue_ui(q)) {
        return;
    }
    state_.req.queue = std::move(q);
    state_.req.refused.clear();
    Modal m;
    m.kind = ModalKind::Queue;
    open_modal(std::move(m));
}

/// About twice a second while a queue dialog is open: what the queue says now.
void App::tick_queue_dialog(double dt) {
    const ModalKind k = state_.modal.kind;
    if (k != ModalKind::Queue && k != ModalKind::QueueManual) return;
    queue_tick_ -= dt;
    if (queue_tick_ > 0) return;
    queue_tick_ = 0.4;
    QueueUi q;
    if (!be_.queue_ui(q) || !q.active || q.total == 0) return;
    const std::string before = requirement_modal_html(state_, loc_);
    std::swap(state_.req.queue, q);
    if (requirement_modal_html(state_, loc_) == before) return;
    rebuild_regions();
    dirty_ = true;
}

/// The "queue" job ended: what the dialog and the window do next.
void App::queue_job_done(const OpResult& res) {
    state_.req.refused.clear();
    refresh_library();
    if (res.cancelled) return;
    if (!res.ok) {
        if (state_.modal.kind == ModalKind::Queue) close_modal();
        return show_error(res.error);
    }
    QueueUi q;
    if (be_.queue_ui(q) && q.failed) {   // never tried again by itself: the dialog offers it
        state_.req.queue = q;
        Modal m;
        m.kind = ModalKind::Queue;
        return open_modal(std::move(m));
    }
    if (NexusFlow* f = nexus_flow()) f->resume();
}

bool App::do_requirement_action(const std::vector<std::string>& p) {
    const std::string& k = p[0];
    const std::string a1 = p.size() > 1 ? p[1] : std::string();
    if (k == "reqall") {
        const PendingInstall pending = req_pending_;
        const auto it = state_.req.plans.find(pending.id);
        const std::optional<ReqPlanUi> plan = it == state_.req.plans.end() ? std::nullopt : std::optional<ReqPlanUi>(it->second);
        close_modal();
        state_.req.plans.erase(pending.id);   // what is installed changes
        state_.req.asked.erase(pending.id);
        if (begin_manual({pending.request}, pending.name)) open_queue_dialog(plan ? &*plan : nullptr);
        else if (pending.run) pending.run(false);
        return true;
    }
    if (k == "reqonly") {
        const auto go = req_pending_.run;
        close_modal();
        if (go) go(true);
        return true;
    }
    if (k == "reqfix") {   // the Library: "install what is missing"
        for (const ModRow& m : state_.lib.mods) {
            if (m.name != a1) continue;
            if (!state_.nexus.signed_in) {
                open_nexus_login({}, "reqfix|" + a1);
                return true;
            }
            NexusInstallUi rq;
            for (const auto& [name, on] : std::vector<std::pair<std::string, bool>>{{m.name, m.on}}) rq.mod_name = name, rq.enable = on;
            rq.mod_id = m.nexus_mod_id > 0 ? m.nexus_mod_id : m.catalog.compare(0, 6, "nexus-") == 0 ? std::atoll(m.catalog.c_str() + 6) : 0;
            if (rq.mod_id <= 0) rq.mod_id = be_.nexus_guess(m.name);
            if (rq.mod_id > 0 && begin_manual({rq}, m.name)) open_queue_dialog(nullptr);
            return true;
        }
        return true;
    }
    if (k == "queueshow") {   // the tray's entry brings the dialog back (a1 = "manual": snapshots of the waiting one)
        open_queue_dialog(nullptr);
        if (a1 == "manual" && state_.modal.kind == ModalKind::Queue) state_.modal.kind = ModalKind::QueueManual, rebuild_regions();
        return true;
    }
    if (k == "reqbg") {
        close_modal();
        return true;
    }
    if (k == "reqlater") {
        close_modal();
        if (flow_ && flow_->active()) flow_->on_close();
        return true;
    }
    if (k == "reqdel") {   // the file of the failed one goes, and the rest of the queue with it
        be_.discard_failed_file();
        do_action("reqcancel");
        set_toast(loc_.tr("fail.file.deleted"));
        return true;
    }
    if (k == "reqkeep") {   // the same, but the file goes to the player's Downloads
        const std::string name = be_.keep_failed_file(state_.req.queue.failed_name);
        if (name.empty()) {   // the dialog stays: the file is still where it was
            set_toast(loc_.tr("fail.file.keep_failed"), true);
            return true;
        }
        do_action("reqcancel");
        set_toast(loc_.tr("fail.file.saved", {name}));
        return true;
    }
    if (k == "reqrnd") {
        be_.discard_failed_file();
        set_toast(loc_.tr("fail.file.deleted"));
        do_action("reqcancel");
        do_action("rnd");
        return true;
    }
    if (k == "reqcancel") {
        close_modal();
        if (RequirementQueue* q = be_.manual_queue()) q->cancel();
        for (const Job& j : state_.jobs)
            if (j.key == "nexus-window") j.cancel->store(true);
        flow_.reset();
        refresh_library();
        return true;
    }
    if (k == "reqreopen") {
        if (!state_.req.queue.page_url.empty()) open_url_for(state_.req.queue.page_url);
        return true;
    }
    if (k == "reqchoose" || k == "requse" || k == "reqretry" || k == "reqanyway" || k == "reqskip") {
        RequirementQueue* q = be_.manual_queue();
        if (!q) return true;
        const auto run = [this, q](std::function<void(const OpContext&)> op) {
            ++busy_;
            worker_.submit([this, op = std::move(op), abort = abort_] {
                OpContext c;
                c.cancel = abort.get();
                op(c);
                main_.push([this] {
                    --busy_;
                    queue_job_done({});
                });
            });
        };
        if (k == "requse") run([q](const OpContext& c) { (void)q->accept_offered(c); });
        else if (k == "reqretry") run([q](const OpContext& c) { (void)q->retry(c); });
        else if (k == "reqskip") be_.discard_failed_file(), run([q](const OpContext& c) { (void)q->skip_current(c); });
        else if (k == "reqanyway") run([q](const OpContext& c) { (void)q->install_main_anyway(c); });
        else if (plat_.pick_zip)
            plat_.pick_zip([this, q](const std::string& path) {
                if (path.empty()) return;
                main_.push([this, q, path] {
                    ++busy_;
                    state_.req.refused.clear();
                    worker_.submit([this, q, path, abort = abort_] {
                        OpContext c;
                        c.cancel = abort.get();
                        const auto r = q->choose_file(path_from_utf8(path), c);
                        const std::optional<ErrorCode> why = r.ok() ? std::nullopt : std::optional<ErrorCode>(r.error().code);
                        main_.push([this, why, path] {
                            --busy_;
                            if (!why) return queue_job_done({});
                            const std::string name = path_to_utf8(path_from_utf8(path).filename());
                            const char* key = *why == ErrorCode::SizeMismatch ? "queue.refused_size" : *why == ErrorCode::NotFound ? "queue.refused_gone" : "queue.refused_name";
                            state_.req.refused = loc_.tr(key, {name, state_.req.queue.file_name});
                            rebuild_regions();
                            dirty_ = true;
                        });
                    });
                });
            });
        return true;
    }
    return false;
}

}  // namespace desmm::ui
