// SPDX-License-Identifier: MIT
#include "ui/nexus_flow.hpp"

#include <algorithm>
#include <cstdio>
#include <map>

#include "desmm/nexus.hpp"
#include "desmm/util.hpp"
#include "ui/nexus_window_logic.hpp"

namespace fs = std::filesystem;

namespace desmm::ui {

bool NexusView::operator==(const NexusView& o) const {
    if (rows.size() != o.rows.size()) return false;
    for (size_t i = 0; i < rows.size(); ++i)
        if (rows[i].name != o.rows[i].name || rows[i].state != o.rows[i].state || rows[i].tone != o.rows[i].tone) return false;
    return title == o.title && heading == o.heading && sub == o.sub && warning == o.warning && progress == o.progress && back == o.back && reload == o.reload &&
           open_browser == o.open_browser && close == o.close && premium == o.premium && pad == o.pad && pad_options == o.pad_options &&
           ask_title == o.ask_title && ask_name == o.ask_name && ask_body == o.ask_body && ask_keep == o.ask_keep && ask_stop == o.ask_stop && card_move == o.card_move && card_click == o.card_click && hint_move == o.hint_move && hint_click == o.hint_click && hint_scroll == o.hint_scroll;
}

Status queue_manual_downloads(Manager& manager, RequirementQueue& queue, std::vector<NexusInstallRequest> wanted, const std::string& collection,
                              const std::set<int64_t>& skip) {
    QueueState old = queue.state();
    if (old.running) return make_error(ErrorCode::AlreadyExists, "queue", "Another installation is still going on.", "Wait for it to finish.");
    if (old.active && old.finished && old.collection) old = queue.run();   // the files are in, the order is not yet
    std::optional<PendingCollection> carry = old.collection;
    if (old.active && !old.finished) {
        // what the player asked for before and did not get yet goes into the new queue
        std::map<int64_t, NexusInstallRequest> before;
        std::vector<int64_t> order;
        for (const QueueItem& i : old.items) {
            if (!i.is_main || i.state == QueueItemState::Done || i.state == QueueItemState::Skipped) continue;
            auto [it, added] = before.try_emplace(i.mod_id);
            NexusInstallRequest& r = it->second;
            if (added) {
                order.push_back(i.mod_id);
                r.mod_id = i.mod_id;
                r.mod_name = i.mod_name;
                r.enable = i.enable;
                r.replace = i.replace;
            }
            if (i.archive_variant) r.archive_variant = i.archive_variant;
            if (!i.variant_label.empty()) r.archive_variant_label = i.variant_label;
            if (i.file_id > 0) {
                NexusFilePick p;
                p.file_id = i.file_id;
                p.extra = i.is_extra;
                p.label = i.label;
                p.folder = i.target;
                r.files.push_back(p);
            }
        }
        std::vector<NexusInstallRequest> merged;
        for (int64_t id : order)
            if (std::none_of(wanted.begin(), wanted.end(), [&](const NexusInstallRequest& w) { return w.mod_id == id; })) merged.push_back(before[id]);
        // The same mod asked for again: the new choice replaces the old one, except where they are different installed
        // folders (two files of one mod being updated, or an update beside a new file).
        for (NexusInstallRequest& w : wanted) {
            const auto was = before.find(w.mod_id);
            if (was == before.end()) continue;
            const bool all_updates = std::all_of(w.files.begin(), w.files.end(), [](const NexusFilePick& p) { return !p.folder.empty(); });
            for (const NexusFilePick& o : was->second.files) {
                const bool keep = o.folder.empty() ? all_updates
                                                   : std::none_of(w.files.begin(), w.files.end(), [&](const NexusFilePick& p) { return p.folder == o.folder; });
                if (keep) w.files.push_back(o);
            }
        }
        merged.insert(merged.end(), wanted.begin(), wanted.end());
        wanted = std::move(merged);
        queue.cancel();   // what is installed stays
    }
    std::vector<int64_t> roots;
    for (const NexusInstallRequest& r : wanted) roots.push_back(r.mod_id);
    auto plan = manager.plan_requirements(roots, skip);
    if (!plan.ok()) return plan.error();
    // "only this mod" / "only the collection": the plan lists what is needed, the queue leaves it out
    std::erase_if(plan->steps, [&](const PlanEntry& e) { return !e.is_main && skip.count(e.mod_id); });
    QueueStart how;
    how.more = std::move(wanted);
    how.collection = collection;   // a new collection replaces a pending one: it is the newer wish
    how.carry = std::move(carry);
    return queue.start(plan.value(), how);
}

NexusFlow::NexusFlow(NexusFlowDeps deps) : d_(std::move(deps)) {}

NexusFlow::~NexusFlow() {
    *alive_ = false;
    if (window_) window_->close();
}

void NexusFlow::log(const std::string& line) const {
    if (d_.log) d_.log("nexus window: " + line);
}

const QueueItem* NexusFlow::waiting(const QueueState& s) {
    const QueueItem* c = s.current();
    return c && c->state == QueueItemState::NeedsManualDownload ? c : nullptr;
}

void NexusFlow::run(std::function<void(const OpContext&)> op) {
    busy_ = true;
    const std::shared_ptr<bool> alive = alive_;
    cancel_ = std::make_shared<std::atomic<bool>>(false);
    d_.run([op = std::move(op), cancel = cancel_](const OpContext& ctx) {
        OpContext c = ctx;
        c.cancel = cancel.get();
        op(c);
    }, [this, alive] {
        if (!*alive) return;
        busy_ = installing_ = false;
        settle();
    });
}

/// The page asks for the account the first time only; the API key opens no session on the website.
void NexusFlow::signed_in_there() {
    first_time_ = false;
    std::error_code ec;
    if (!d_.profile_dir.empty() && fs::is_directory(d_.profile_dir, ec)) (void)write_file_atomic(d_.profile_dir / "signed-in", "1");
}

/// The sign-in comes before the mod's page: the page would only send the player there after the click.
void NexusFlow::ask_account(const std::string& then) {
    signing_in_ = true;
    log("sign-in first, then " + redact_address(then));
    window_->navigate(sign_in_address(then));
    show(d_.queue->state());
}

void NexusFlow::open_page(const std::string& url) {
    if (!session_checked_) {
        session_checked_ = true;
        if (first_time_) return ask_account(url);
    }
    log("open " + redact_address(url));
    window_->navigate(url);
}

void NexusFlow::resume() {
    active_ = true;
    std::error_code fec;
    first_time_ = !d_.profile_dir.empty() && !fs::exists(d_.profile_dir / "signed-in", fec);
    fallback_ = window_failed_ = false;   // a new try
    browser_page_.clear();
    page_.clear();
    warning_.clear();
    if (busy_) return;
    clean_downloads();
    RequirementQueue* q = d_.queue;
    const bool failed = q->state().failed;
    run([q, failed](const OpContext& ctx) {
        if (failed) (void)q->retry(ctx);
        else (void)q->resume(ctx);
    });
    if (busy_) show(d_.queue->state());
}

void NexusFlow::settle() {
    if (!active_) return;
    const QueueState s = d_.queue->state();
    int done = 0;
    for (const QueueItem& i : s.items)
        if (i.state == QueueItemState::Done) ++done;
    // the queue empties itself when everything is installed
    const bool finished = !s.active || s.finished;
    const bool one_more = done > installed_count_;
    if (one_more || finished) {
        installed_count_ = done;
        if (d_.installed) d_.installed();
    }
    if (finished) return end(NexusFlowEnd::Finished);
    if (stopping_) return leave(one_more ? NexusStop::None : NexusStop::Install);   // it may have been in already when the answer came
    if (!arrived_.empty() && !busy_) return on_download_done(fs::path(arrived_));
    const QueueItem* c = s.current();
    if (!c) return;
    if (c->state == QueueItemState::NeedsVariant) return end(NexusFlowEnd::NeedsVariant);
    if (c->state == QueueItemState::Failed) return end(NexusFlowEnd::Failed);
    if (const QueueItem* w = waiting(s)) {
        if (!fallback_) {
            if (!window_ && d_.make_window && !window_failed_) window_ = d_.make_window(*this);
            if (window_ && !window_->is_open()) {
                session_checked_ = false;
                signing_in_ = first_time_;   // it opens on the sign-in
                const NexusView v = view(s);
                if (window_->open(v)) {
                    shown_ = v;
                    page_.clear();
                } else {
                    return on_failed("the window could not be made");
                }
                if (fallback_) return;   // it failed while opening
            }
            if (!window_) return on_failed("no window");
            if (page_ != w->page_url) {
                page_ = w->page_url;
                downloading_ = false;
                open_page(page_);
            }
        } else if (browser_page_ != w->page_url) {
            browser_page_ = w->page_url;
            if (w->offered_path.empty() && d_.open_browser) d_.open_browser(w->page_url);
        }
    }
    show(s);
}

void NexusFlow::tick() {
    if (!active_) return;
    const QueueState s = d_.queue->state();
    show(s);
    if (busy_ || downloading_ || s.paused) return;
    if (!waiting(s) || !arrived_.empty()) return settle();
    // a file the player got with the normal browser arrives in Downloads
    RequirementQueue* q = d_.queue;
    run([q](const OpContext& ctx) { (void)q->poll(ctx); });
}

void NexusFlow::end(NexusFlowEnd why) {
    const QueueState s = d_.queue->state();
    active_ = why == NexusFlowEnd::Fallback;   // in the fallback the queue still watches Downloads
    downloading_ = installing_ = asking_ = stopping_ = false;
    arrived_.clear();
    warning_.clear();
    if (why != NexusFlowEnd::Fallback && why != NexusFlowEnd::NeedsVariant) installed_count_ = 0;
    if (window_) window_->close();
    if (d_.ended) d_.ended(why, s);
    stopped_ = NexusStop::None;
}

/// The received file that waits for a version choice; "" when it is not in the manager's own folder.
fs::path NexusFlow::kept_file(const QueueState& s) const {
    const QueueItem* c = s.current();
    if (!c || c->variant_path.empty()) return {};
    const fs::path p = path_from_utf8(c->variant_path);
    return p.parent_path() == d_.download_dir ? p : fs::path();
}

/// Received files that no item of the queue waits with (the program was closed in the middle of something).
void NexusFlow::clean_downloads() const {
    const QueueState s = d_.queue->state();
    std::error_code ec;
    std::vector<fs::path> old;
    for (fs::directory_iterator it(d_.download_dir, ec), last; !ec && it != last; it.increment(ec)) {
        std::error_code e;
        const bool used = std::any_of(s.items.begin(), s.items.end(), [&](const QueueItem& i) { return path_from_utf8(i.variant_path) == it->path(); });
        if (!used && it->is_regular_file(e)) old.push_back(it->path());
    }
    for (const fs::path& p : old) fs::remove(p, ec);
}

void NexusFlow::give_up_current() {
    if (busy_) return;
    RequirementQueue* q = d_.queue;
    const QueueState s = q->state();
    const fs::path kept = kept_file(s);
    const auto forget = [kept] {
        std::error_code ec;
        if (!kept.empty()) fs::remove(kept, ec);
    };
    const bool any_in = std::any_of(s.items.begin(), s.items.end(), [](const QueueItem& i) { return i.state == QueueItemState::Done; });
    if (s.total - s.done <= 1 && !any_in) {
        q->cancel();
        forget();
        return end(NexusFlowEnd::Cancelled);
    }
    active_ = true;
    run([q, forget](const OpContext& ctx) {
        forget();
        (void)q->skip_current(ctx);
    });
}

void NexusFlow::choose_variant(int variant) {
    if (busy_) return;
    active_ = true;
    RequirementQueue* q = d_.queue;
    const fs::path kept = kept_file(q->state());
    run([q, variant, kept](const OpContext& ctx) {
        const QueueState after = q->choose_variant(variant, ctx);
        const bool still_needed = std::any_of(after.items.begin(), after.items.end(),
                                              [&](const QueueItem& i) {
                                                  return path_from_utf8(i.variant_path) == kept && i.state != QueueItemState::Done &&
                                                         !(i.state == QueueItemState::Failed && after_failure(i.error) != AfterFailure::Keep && !player_decides(i.error));
                                              });
        std::error_code ec;
        if (!kept.empty() && !still_needed) fs::remove(kept, ec);
    });
}

bool NexusFlow::offer_link(const std::string& text) {
    if (!active_ || busy_) return false;
    auto link = parse_nxm_link(text);
    if (!link.ok()) return false;
    const QueueState s = d_.queue->state();
    const QueueItem* w = waiting(s);
    if (!w || w->mod_id != link->mod_id || w->file_id != link->file_id) return false;
    RequirementQueue* q = d_.queue;
    const NxmLink l = link.value();   // its key is used once and never logged
    run([q, l](const OpContext& ctx) { (void)q->accept_link(l, ctx); });
    return true;
}

void NexusFlow::on_address(const std::string& url) {
    const bool sign_in = is_sign_in_address(url);
    const bool was = signing_in_;
    if (sign_in || was) log("at " + redact_address(url));   // where the sign-in goes: site and path only
    signing_in_ = sign_in;
    if (was && !sign_in) signed_in_there();
    const QueueState s = d_.queue->state();
    const QueueItem* w = waiting(s);
    // signed in, but Nexus left the player somewhere else: back to the file's page, once
    if (was && !sign_in && w && window_ && !is_mod_page(url, w->mod_id)) {
        log("signed in, open " + redact_address(w->page_url));
        window_->navigate(w->page_url);
    }
    show(s);
}

bool NexusFlow::on_download_start(const std::string& url, const std::string& disposition, int64_t total, fs::path* target) {
    const QueueState s = d_.queue->state();
    const QueueItem* w = waiting(s);
    if (!active_ || !w || downloading_ || !arrived_.empty()) {
        log("download refused (nothing expects it) " + redact_address(url));
        return false;
    }
    const std::string name = download_file_name(disposition, url);
    if (!download_name_ok(w->file_name, name) || (total > 0 && !download_size_ok(w->size_bytes, w->size_slack, uint64_t(total)))) {
        warning_ = d_.loc->tr("nxw.wrong", {name.empty() ? "?" : name, w->file_name});
        log("download refused (not the expected file) " + redact_address(url));
        show(s);
        return false;
    }
    std::error_code ec;
    fs::create_directories(d_.download_dir, ec);
    if (first_time_) signed_in_there();   // it gave the file: there is an account
    const fs::path to = d_.download_dir / path_from_utf8(name);
    fs::remove(to, ec);   // our own folder: an older copy of the same file
    if (ec) {
        warning_ = d_.loc->tr("nxw.cannot_save", {name});
        show(s);
        return false;
    }
    *target = to;
    warning_.clear();
    downloading_ = true;
    received_ = 0;
    total_ = total > 0 ? total : int64_t(w->size_bytes);
    log("download started " + redact_address(url));
    show(s);
    return true;
}

void NexusFlow::set_download(uint64_t received, int64_t total) {
    downloading_ = true;
    received_ = received;
    if (total > 0) total_ = total;
}

void NexusFlow::on_download_progress(uint64_t received, int64_t total) {
    if (!downloading_) return;
    set_download(received, total);
    show(d_.queue->state());
}

void NexusFlow::on_download_done(const fs::path& file) {
    downloading_ = false;
    if (!active_) return;
    if (busy_) {   // the queue is being looked at: handed over right after
        arrived_ = file;
        return;
    }
    arrived_.clear();
    const QueueState s = d_.queue->state();
    const QueueItem* w = waiting(s);
    if (!w) return settle();   // installed meanwhile (the same file in Downloads)
    std::error_code ec;
    const uint64_t size = fs::file_size(file, ec);
    if (ec || !download_name_ok(w->file_name, path_to_utf8(file.filename())) || !download_size_ok(w->size_bytes, w->size_slack, size)) {
        fs::remove(file, ec);
        warning_ = d_.loc->tr("nxw.wrong", {path_to_utf8(file.filename()), w->file_name});
        log("received file does not match, removed");
        if (window_) window_->navigate(w->page_url);
        return show(s);
    }
    RequirementQueue* q = d_.queue;
    const fs::path f = file;
    const int64_t mod = w->mod_id, file_id = w->file_id;
    installing_ = true;
    run([q, f, mod, file_id](const OpContext& ctx) {
        const auto r = q->choose_file(f, ctx);
        if (!r.ok()) return;
        // installed: the copy is not needed any more (kept while a version still has to be chosen, or after a failure)
        for (const QueueItem& i : r->items)
            if (i.mod_id == mod && i.file_id == file_id && i.state != QueueItemState::Done && !(i.state == QueueItemState::Pending && ctx.cancelled()) &&
                !(i.state == QueueItemState::Failed && after_failure(i.error) != AfterFailure::Keep && !player_decides(i.error))) return;
        std::error_code e;
        std::filesystem::remove(f, e);
    });
    if (busy_) show(d_.queue->state());
}

void NexusFlow::on_download_interrupted(const fs::path& file) {
    downloading_ = false;
    std::error_code ec;
    fs::remove(file, ec);
    warning_ = d_.loc->tr("nxw.interrupted");
    log("download interrupted");
    show(d_.queue->state());
}

void NexusFlow::on_nxm(const std::string& link) {
    if (!offer_link(link)) log("a download link for another file was ignored");
}

void NexusFlow::on_open_external(const std::string& url) {
    Address a;
    if (d_.open_browser && parse_address(url, a) && (a.scheme == "https" || a.scheme == "http")) d_.open_browser(url);
}

void NexusFlow::on_open_in_browser() {
    const QueueState s = d_.queue->state();
    if (const QueueItem* w = waiting(s); w && d_.open_browser) d_.open_browser(w->page_url);
}

NexusStop NexusFlow::working(const QueueState& s) const {
    if (downloading_) return NexusStop::Download;
    const QueueItem* c = s.current();
    return installing_ || !arrived_.empty() || (busy_ && c && c->state == QueueItemState::Installing) ? NexusStop::Install : NexusStop::None;
}

/// Closing in the middle of a download or an installation asks first; with nothing going on the window just closes.
void NexusFlow::on_close() {
    if (asking_ || stopping_) return;
    const QueueState s = d_.queue->state();
    if (working(s) == NexusStop::None) return leave(NexusStop::None);
    asking_ = true;
    show(s);
}

void NexusFlow::on_ask(bool stop) {
    if (!asking_) return;
    asking_ = false;
    const QueueState s = d_.queue->state();
    const NexusStop what = working(s);
    if (stop && what == NexusStop::Download) return leave(what);
    if (stop && what == NexusStop::Install) {
        if (!arrived_.empty()) {   // not begun yet
            std::error_code ec;
            fs::remove(arrived_, ec);
            arrived_.clear();
            return leave(what);
        }
        stopping_ = true;
        *cancel_ = true;
    }
    show(d_.queue->state());
}

void NexusFlow::leave(NexusStop what) {
    stopped_ = what;
    const QueueState s = d_.queue->state();
    // one mod, and the player closed its window: it must not come back by itself with the next one
    if (s.total - s.done <= 1 && !s.collection) {
        end(NexusFlowEnd::Closed);
        d_.queue->cancel();
        return;
    }
    d_.queue->pause();
    log("closed, the queue is kept");
    end(NexusFlowEnd::Later);
}

void NexusFlow::on_failed(const std::string& why) {
    if (fallback_ || !active_) return;
    fallback_ = window_failed_ = true;
    log("not available (" + why + "), using the browser");
    const QueueState s = d_.queue->state();
    end(NexusFlowEnd::Fallback);
    if (const QueueItem* w = waiting(s); w && browser_page_ != w->page_url) {
        browser_page_ = w->page_url;
        if (w->offered_path.empty() && d_.open_browser) d_.open_browser(w->page_url);
    }
}

void NexusFlow::show(const QueueState& s) {
    if (asking_ && working(s) == NexusStop::None) asking_ = false;   // it ended by itself: nothing left to ask
    if (!window_ || !window_->is_open() || !s.active) return;
    const NexusView v = view(s);
    if (v == shown_) return;
    shown_ = v;
    window_->set_view(v);
}

namespace {

std::string megabytes(uint64_t bytes, bool comma) {
    const double mb = double(bytes) / 1048576.0;
    char b[32];
    std::snprintf(b, sizeof b, mb >= 10 || mb == 0 ? "%.0f" : "%.1f", mb);
    std::string s = b;
    if (comma) std::replace(s.begin(), s.end(), '.', ',');
    return s;
}

std::string item_label(const QueueItem& i, const Localizer& loc) {
    std::string name = !i.mod_name.empty() ? i.mod_name : loc.tr("nxw.unnamed", {std::to_string(i.mod_id)});
    if (i.is_extra && !i.label.empty()) name += " · " + i.label;
    return name;
}

}  // namespace

NexusView NexusFlow::view(const QueueState& s) const {
    const Localizer& loc = *d_.loc;
    NexusView v;
    v.title = loc.tr("nxw.title");
    v.back = loc.tr("nxw.back");
    v.reload = loc.tr("nxw.reload");
    v.open_browser = loc.tr("nxw.open_browser");
    v.close = loc.tr("nxw.close");
    v.premium = loc.tr("nxw.premium");
    if (d_.pad) v.pad = d_.pad(v.pad_options);
    v.card_move = loc.tr("nxw.card.move");
    v.card_click = loc.tr("nxw.card.click");
    v.hint_move = loc.tr("nxw.pad.move");
    v.hint_click = loc.tr("nxw.pad.click");
    v.hint_scroll = loc.tr("nxw.pad.scroll");

    const QueueItem* c = s.current();
    const std::string name = c ? item_label(*c, loc) : std::string();
    const int left = s.total - s.done;
    int current = -1;
    for (size_t i = 0; i < s.items.size(); ++i) {
        const QueueItem& it = s.items[i];
        NexusRow r;
        r.name = std::to_string(i + 1) + ". " + item_label(it, loc);
        const bool now = c && int(i) == s.step - 1;
        if (now) current = int(i);
        if (it.state == QueueItemState::Done) {
            r.state = loc.tr("nxw.row.done") + " \xE2\x9C\x93";
            r.tone = RowTone::Done;
        } else if (it.state == QueueItemState::Failed) {
            r.state = loc.tr("nxw.row.failed");
            r.tone = RowTone::Failed;
        } else if (!now) {
            r.state = loc.tr("nxw.row.queued");
        } else {
            r.tone = RowTone::Waiting;
            if (downloading_) {
                const int pct = total_ > 0 ? int(std::min<uint64_t>(100, received_ * 100 / uint64_t(total_))) : 0;
                r.state = loc.tr("nxw.row.downloading") + " \xC2\xB7 " + std::to_string(pct) + "%";
            } else if (installing_ || it.state == QueueItemState::Installing || it.state == QueueItemState::Pending) {
                r.state = loc.tr("nxw.row.installing");
            } else {
                r.state = loc.tr(signing_in_ ? "nxw.row.signin" : "nxw.row.click");
            }
        }
        v.rows.push_back(std::move(r));
    }
    // a long queue: the rows around the current one, and how many more there are
    constexpr int kRows = 5;
    if (int(v.rows.size()) > kRows) {
        const int from = std::clamp(current - 1, 0, int(v.rows.size()) - kRows);
        const int hidden = int(v.rows.size()) - (kRows - 1);
        std::vector<NexusRow> part(v.rows.begin() + from, v.rows.begin() + from + (kRows - 1));
        NexusRow more;
        more.name = loc.tr("nxw.more", {std::to_string(hidden)});
        part.push_back(std::move(more));
        v.rows = std::move(part);
    }

    const bool comma = loc.language() == "pt-BR";
    if (downloading_) {
        v.heading = loc.tr("nxw.downloading", {name});
        v.progress = total_ > 0 ? float(std::min(1.0, double(received_) / double(total_))) : 0.f;
        v.sub = loc.tr("nxw.downloading.sub", {megabytes(received_, comma), megabytes(uint64_t(std::max<int64_t>(0, total_)), comma)});
    } else if (stopping_) {
        v.heading = loc.tr("nxw.stopping", {name});
        v.sub = loc.tr("nxw.stopping.sub");
    } else if (c && (installing_ || c->state != QueueItemState::NeedsManualDownload)) {
        v.heading = loc.tr("nxw.installing", {name});
        v.sub = loc.tr("nxw.installing.sub");
        v.progress = float(std::clamp(c->percent / 100.0, 0.0, 1.0));
    } else if (signing_in_) {
        v.heading = loc.tr("nxw.signin");
        v.sub = name.empty() ? loc.tr("nxw.signin.sub") : loc.tr("nxw.signin.then", {name});
    } else {
        v.heading = loc.tr("nxw.click");
        v.sub = loc.tr(left <= 1 ? "nxw.click.last" : "nxw.click.next");
    }
    if (!warning_.empty() && !downloading_) {
        v.sub = warning_;
        v.warning = true;
    } else if (c && !c->mismatch_path.empty() && !downloading_) {
        v.sub = loc.tr("nxw.wrong", {path_to_utf8(path_from_utf8(c->mismatch_path).filename()), c->file_name});
        v.warning = true;
    }
    if (asking_) {
        const bool file = !downloading_;   // the file is here: it is the installation that would stop
        v.ask_title = loc.tr(file ? "nxw.ask.install" : "nxw.ask.download");
        v.ask_name = name;
        v.ask_body = loc.tr(file ? "nxw.ask.install.body" : "nxw.ask.download.body");
        if (left > 1) v.ask_body += " " + loc.tr("nxw.ask.rest");
        v.ask_keep = loc.tr(file ? "nxw.ask.install.keep" : "nxw.ask.download.keep");
        v.ask_stop = loc.tr(file ? "nxw.ask.install.stop" : "nxw.ask.download.stop");
        v.hint_move = loc.tr("nxw.pad.choose");
        v.hint_click = loc.tr("nxw.pad.select");
        v.hint_scroll.clear();   // the way back is on its own button, in the question
    }
    return v;
}

}  // namespace desmm::ui
