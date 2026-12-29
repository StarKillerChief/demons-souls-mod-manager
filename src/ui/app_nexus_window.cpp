// SPDX-License-Identifier: MIT
// The App's side of the Nexus download window: single mods and collections that get "needs the website" go through one
// queue (nexus_flow.hpp). Premium accounts never come here.
#include "desmm/util.hpp"
#include "ui/app.hpp"

namespace desmm::ui {

bool App::begin_manual(std::vector<NexusInstallUi> requests, const std::string& name, const std::string& collection_text) {
    if (requests.empty() || !be_.manual_queue()) return false;
    start_job(
        "catalog", name,
        [this, requests = std::move(requests), collection_text](const ProgressFn& pr, const std::atomic<bool>* c) { return be_.queue_manual(requests, collection_text, pr, c); },
        [this](const OpResult& res) { queue_job_done(res); },
        "nexus-window", false);
    return true;
}

NexusFlow* App::nexus_flow() {
    if (flow_) return flow_.get();
    RequirementQueue* queue = be_.manual_queue();
    if (!queue) return nullptr;
    NexusFlowDeps d;
    d.queue = queue;
    d.loc = &loc_;
    d.download_dir = path_from_utf8(be_.manual_dir()) / "nexus-downloads";
    d.profile_dir = path_from_utf8(be_.manual_dir()) / "nexus-browser";
    d.make_window = plat_.nexus_window;
    d.run = [this](std::function<void(const OpContext&)> op, std::function<void()> after) {
        worker_.submit([this, op = std::move(op), after = std::move(after), abort = abort_] {
            OpContext c;
            c.cancel = abort.get();
            op(c);
            main_.push(after);
        });
    };
    d.open_browser = [this](const std::string& url) { open_url_for(url); };
    d.ended = [this](NexusFlowEnd end, const QueueState& s) { nexus_flow_ended(end, s); };
    d.installed = [this] { refresh_library(); };
    d.pad = [this](bool& options) { return options = state_.pad_options, state_.prompt == "kbm" ? std::string() : state_.prompt; };
    d.log = [this](const std::string& line) { be_.log_line(line); };
    flow_ = std::make_unique<NexusFlow>(std::move(d));
    return flow_.get();
}

void App::nexus_flow_ended(NexusFlowEnd end, const QueueState& s) {
    const QueueItem* c = s.current();
    const NexusStop what = flow_ ? flow_->stopped() : NexusStop::None;
    std::string stopped = what == NexusStop::None ? "" : loc_.tr(what == NexusStop::Download ? "nxw.stopped.download" : "nxw.stopped.install", {c ? c->mod_name : std::string()});
    if (!stopped.empty() && end == NexusFlowEnd::Later) stopped += " ";
    switch (end) {
        case NexusFlowEnd::Finished: {
            if (state_.modal.kind == ModalKind::NexusSite || state_.modal.kind == ModalKind::Queue || state_.modal.kind == ModalKind::QueueManual) close_modal();
            state_.ex.waiting.clear();
            refresh_library();
            check_updates_async(true);
            if (state_.screen == Screen::Collections && state_.coll.review && !state_.coll.done)   // the list on the page says "already installed" now
                plan_collection_from(state_.coll.plan.text, state_.coll.plan_source, true);
            // the queue has already put a collection in order, or left it as the player changed it
            if (s.collection_result == CollectionOrder::KeptPlayerChanges) {
                set_toast(loc_.tr("nxw.order_kept"));
                toast_left_ = 30;
            } else if (s.collection_result == CollectionOrder::Failed) {
                ErrorInfo e;
                e.message = s.collection_error;
                show_error(e);
            } else {
                std::string left;   // "install the chosen mod anyway" skipped what it needs: do not say everything is in
                for (const QueueItem& i : s.items)
                    if (i.state == QueueItemState::Skipped) left += (left.empty() ? "" : ", ") + i.mod_name;
                set_toast(left.empty() ? loc_.tr("nxw.done") : loc_.tr(gave_up_ == left ? "vx.done_rest" : "nxw.done_without", {left}));
                gave_up_.clear();
                if (!left.empty()) toast_left_ = 30;
            }
            return;
        }
        case NexusFlowEnd::Later:
            if (state_.modal.kind == ModalKind::Queue || state_.modal.kind == ModalKind::QueueManual) close_modal();
            set_toast(stopped + loc_.tr(s.total - s.done > 1 ? "nxw.kept_many" : "nxw.kept_one", {std::to_string(s.total - s.done)}), !stopped.empty());
            return refresh_library();
        case NexusFlowEnd::Closed:
            if (state_.modal.kind == ModalKind::Queue || state_.modal.kind == ModalKind::QueueManual) close_modal();
            set_toast(stopped.empty() ? loc_.tr("nxw.closed", {c ? c->mod_name : std::string()}) : stopped, true);
            return refresh_library();
        case NexusFlowEnd::Cancelled:
            set_toast(loc_.tr("vx.done", {c ? c->mod_name : std::string()}), true);
            gave_up_.clear();
            return refresh_library();
        case NexusFlowEnd::Fallback: {   // no window: the file comes from the normal browser and is picked up from Downloads
            if (!c || !be_.queue_ui(state_.req.queue)) return;
            Modal m;
            m.kind = ModalKind::QueueManual;
            return open_modal(std::move(m));
        }
        case NexusFlowEnd::NeedsVariant: {
            if (!c) return;
            Modal m;
            m.kind = ModalKind::InstallVariants;
            m.arg = "queue|";
            m.install_name = c->mod_name;
            for (size_t n = 0; n < c->variants.size(); ++n) {
                VariantChoice v;
                v.index = c->variants[n].first;
                v.label = c->variants[n].second;
                if (n < c->variant_sizes.size()) v.files = size_t(c->variant_sizes[n].files), v.bytes = c->variant_sizes[n].bytes, v.online = c->variant_sizes[n].look;
                m.variants.push_back(std::move(v));
            }
            m.pick = m.variants.empty() ? 0 : m.variants.front().index;
            return open_modal(std::move(m));
        }
        case NexusFlowEnd::Failed: {
            if (!c) return;
            ErrorInfo e;
            e.code = int(c->error);
            e.message = c->message;
            e.hint = c->hint;
            refresh_library();
            if (be_.queue_ui(state_.req.queue) && state_.req.queue.failed) {   // the queue's own window: try again, or the chosen mod anyway
                Modal m;
                m.kind = ModalKind::Queue;
                return open_modal(std::move(m));
            }
            return show_error(e, c->mod_name);
        }
    }
}

bool App::nexus_window_open() const { return flow_ && flow_->window_open(); }

void App::raise_nexus_window() {
    if (flow_) flow_->activate();
}

void App::tick_nexus_flow(double dt) {
    if (!flow_ || !flow_->active()) return;
    flow_tick_ -= dt;
    if (flow_tick_ > 0) return;
    flow_tick_ = 1.0;
    flow_->tick();
}

}  // namespace desmm::ui
