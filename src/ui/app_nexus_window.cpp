// SPDX-License-Identifier: MIT
// The App's side of the Nexus download window: single mods and collections that get "needs the website" go through one
// queue (nexus_flow.hpp). Premium accounts never come here.
#include "desmm/util.hpp"
#include "ui/app.hpp"

namespace desmm::ui {

bool App::begin_manual(std::vector<NexusInstallUi> requests, const std::string& name, const std::string& collection_text) {
    if (requests.empty() || !be_.manual_queue()) return false;
    manual_collection_ = collection_text;
    start_job(
        "catalog", name,
        [this, requests = std::move(requests)](const ProgressFn& pr, const std::atomic<bool>* c) { return be_.queue_manual(requests, pr, c); },
        [this](const OpResult& res) {
            refresh_library();
            if (res.cancelled) return;
            if (!res.ok) return show_error(res.error);
            if (NexusFlow* f = nexus_flow()) f->resume();
        },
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
    d.log = [this](const std::string& line) { be_.log_line(line); };
    flow_ = std::make_unique<NexusFlow>(std::move(d));
    return flow_.get();
}

void App::nexus_flow_ended(NexusFlowEnd end, const QueueState& s) {
    const QueueItem* c = s.current();
    switch (end) {
        case NexusFlowEnd::Finished: {
            if (state_.modal.kind == ModalKind::NexusSite) close_modal();
            state_.ex.waiting.clear();
            set_toast(loc_.tr("nxw.done"));
            const std::string text = std::move(manual_collection_);
            manual_collection_.clear();
            refresh_library();
            check_updates_async(true);
            if (text.empty()) return;
            // the same collection once more: nothing left to download, so this only puts its order and on / off in place
            start_job(
                "collection", loc_.tr("nxw.job_order"),
                [this, text](const ProgressFn& pr, const std::atomic<bool>* cancel) { return be_.collection_install(text, true, pr, cancel); },
                [this](const OpResult& r) {
                    if (!r.ok && !r.cancelled) show_error(r.error);
                    refresh_library();
                },
                "nexus-window-order", false);
            return;
        }
        case NexusFlowEnd::Later:
            set_toast(loc_.tr("nxw.kept"));
            return refresh_library();
        case NexusFlowEnd::Fallback: {   // the message the program already had: download it on the website
            if (!c) return;
            Modal m;
            m.kind = ModalKind::NexusSite;
            m.arg = "nexus-" + std::to_string(c->mod_id);
            m.install_name = c->mod_name;
            m.input = c->page_url;
            return open_modal(std::move(m));
        }
        case NexusFlowEnd::NeedsVariant: {
            if (!c) return;
            Modal m;
            m.kind = ModalKind::InstallVariants;
            m.arg = "queue|";
            m.install_name = c->mod_name;
            for (const auto& [index, label] : c->variants) {
                VariantChoice v;
                v.index = index;
                v.label = label;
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
            return show_error(e, c->mod_name);
        }
    }
}

void App::tick_nexus_flow(double dt) {
    if (!flow_ || !flow_->active()) return;
    flow_tick_ -= dt;
    if (flow_tick_ > 0) return;
    flow_tick_ = 1.0;
    flow_->tick();
}

}  // namespace desmm::ui
