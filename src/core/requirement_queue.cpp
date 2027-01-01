// SPDX-License-Identifier: MIT
// See requirement_queue.hpp and docs/requirements.md.
#include "desmm/requirement_queue.hpp"
#include "desmm/collection.hpp"

#include <algorithm>
#include <fstream>
#include <cctype>
#include <set>

#include "desmm/util.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace desmm {

const char* to_string(QueueItemState s) {
    switch (s) {
        case QueueItemState::Pending: return "pending";
        case QueueItemState::Installing: return "installing";
        case QueueItemState::NeedsManualDownload: return "needs_manual_download";
        case QueueItemState::NeedsVariant: return "needs_variant";
        case QueueItemState::Done: return "done";
        case QueueItemState::Failed: return "failed";
        case QueueItemState::Skipped: return "skipped";
    }
    return "pending";
}

namespace {

QueueItemState state_from(const std::string& s) {
    for (int i = 0; i <= int(QueueItemState::Skipped); ++i)
        if (s == to_string(QueueItemState(i))) return QueueItemState(i);
    return QueueItemState::Pending;
}

bool settled(QueueItemState s) { return s == QueueItemState::Done || s == QueueItemState::Skipped; }

Json item_json(const QueueItem& i) {
    Json j = Json::object_();
    j.set("mod_id", i.mod_id);
    j.set("mod_name", i.mod_name);
    j.set("main", i.is_main);
    j.set("extra", i.is_extra);
    j.set("label", i.label);
    j.set("enable_only", i.enable_only);
    Json needs = Json::array_();
    for (int64_t v : i.needs) needs.push(Json::integer_(v));
    j.set("needs", std::move(needs));
    j.set("state", to_string(i.state));
    j.set("reason", i.state == QueueItemState::NeedsManualDownload ? "needs_manual_download" : "");
    j.set("folder", i.folder);
    j.set("target", i.target);
    j.set("variant_label", i.variant_label);
    j.set("file_id", i.file_id);
    j.set("file_name", i.file_name);
    j.set("version", i.version);
    j.set("size_bytes", i.size_bytes);
    j.set("size_slack", i.size_slack);
    j.set("replace", i.replace);
    j.set("enable", i.enable);
    if (i.archive_variant) j.set("archive_variant", *i.archive_variant);
    Json vars = Json::array_();
    for (const auto& [index, label] : i.variants) {
        Json v = Json::object_();
        v.set("index", index);
        v.set("label", label);
        vars.push(std::move(v));
    }
    j.set("variants", std::move(vars));
    Json sizes = Json::array_();
    for (const QueueItem::VariantSize& v : i.variant_sizes) {
        Json e = Json::object_();
        e.set("files", int(v.files));
        e.set("bytes", int64_t(v.bytes));
        e.set("look", v.look);
        sizes.push(std::move(e));
    }
    j.set("variant_sizes", std::move(sizes));
    j.set("manual", i.manual);
    j.set("page_url", i.page_url);
    j.set("page_opened", i.page_opened);
    j.set("offered_path", i.offered_path);
    j.set("mismatch_path", i.mismatch_path);
    j.set("mismatch_size", i.mismatch_size);
    Json base = Json::object_();
    for (const auto& [name, v] : i.baseline) {
        Json a = Json::array_();
        a.push(Json::integer_(int64_t(v.first)));
        a.push(Json::integer_(v.second));
        base.set(name, std::move(a));
    }
    j.set("baseline", std::move(base));
    j.set("variant_path", i.variant_path);
    j.set("error", i.error == ErrorCode::Ok ? "" : code_name(i.error));
    j.set("error_code", int(i.error));
    j.set("message_pt", i.message_pt);
    j.set("message", i.message);
    j.set("hint", i.hint);
    j.set("percent", i.percent);
    j.set("step", i.step);
    return j;
}

QueueItem item_from(const Json& j) {
    QueueItem i;
    i.mod_id = j.int_or("mod_id");
    i.mod_name = j.str("mod_name");
    i.is_main = j.bool_or("main");
    i.is_extra = j.bool_or("extra");
    i.label = j.str("label");
    i.enable_only = j.bool_or("enable_only");
    if (const Json* n = j.get("needs"); n && n->is_array())
        for (const Json& v : n->array) i.needs.push_back(v.integer);
    i.state = state_from(j.str("state"));
    i.folder = j.str("folder");
    i.target = j.str("target");
    i.variant_label = j.str("variant_label");
    i.file_id = j.int_or("file_id");
    i.file_name = j.str("file_name");
    i.version = j.str("version");
    i.size_bytes = uint64_t(j.int_or("size_bytes"));
    i.size_slack = uint64_t(j.int_or("size_slack"));
    i.replace = j.bool_or("replace");
    i.enable = j.bool_or("enable", true);
    if (j.get("archive_variant")) i.archive_variant = int(j.int_or("archive_variant"));
    if (const Json* v = j.get("variants"); v && v->is_array())
        for (const Json& e : v->array) i.variants.emplace_back(int(e.int_or("index")), e.str("label"));
    if (const Json* v = j.get("variant_sizes"); v && v->is_array())
        for (const Json& e : v->array) i.variant_sizes.push_back({uint64_t(e.int_or("files")), uint64_t(e.int_or("bytes")), e.bool_or("look")});
    i.manual = j.bool_or("manual");
    i.page_url = j.str("page_url");
    i.page_opened = j.bool_or("page_opened");
    i.offered_path = j.str("offered_path");
    i.mismatch_path = j.str("mismatch_path");
    i.mismatch_size = uint64_t(j.int_or("mismatch_size"));
    if (const Json* b = j.get("baseline"); b && b->is_object())
        for (const auto& [name, v] : b->object)
            if (v.is_array() && v.array.size() == 2) i.baseline[name] = {uint64_t(v.array[0].integer), v.array[1].integer};
    i.variant_path = j.str("variant_path");
    i.error = ErrorCode(int(j.int_or("error_code")));
    i.message_pt = j.str("message_pt");
    i.message = j.str("message");
    i.hint = j.str("hint");
    return i;
}

bool size_matches(const QueueItem& i, uint64_t size) {
    if (!i.size_bytes) return false;   // nothing to check against: never installed by itself
    const uint64_t d = size > i.size_bytes ? size - i.size_bytes : i.size_bytes - size;
    return d <= i.size_slack;
}

bool stat_file(const fs::path& p, uint64_t* size, int64_t* time) {
    std::error_code ec;
    if (!fs::is_regular_file(p, ec)) return false;
    *size = fs::file_size(p, ec);
    if (ec) return false;
    *time = int64_t(fs::last_write_time(p, ec).time_since_epoch().count());
    return !ec;
}

/// Where a file in Downloads came from, by the note Windows keeps beside it. A page open in the browser may start a download with any
/// name and any size, so only a file whose note names Nexus is installed without a question. Unknown: no note, or one without
/// an address (a private window, a page that made the file itself with blob: or data:, another disk): the player is asked.
enum class Origin { Nexus, Unknown, AnotherSite };
Origin origin_of(const fs::path& p) {
    fs::path mark = p;
    mark += ":Zone.Identifier";
    std::ifstream f(mark, std::ios::binary);
    std::string text(64u << 10, '\0');
    f.read(text.data(), std::streamsize(text.size()));
    if (f.gcount() == std::streamsize(text.size())) return Origin::AnotherSite;   // no browser writes this much: a name cut in half is not trusted
    text.resize(size_t(std::max<std::streamsize>(f.gcount(), 0)));
    std::string url;   // of the line that starts with HostUrl: another line (the page's own address) may have those words in it
    for (size_t at = 0; at < text.size();) {
        const size_t end = std::min(text.find_first_of("\r\n", at), text.size());
        if (text.compare(at, 8, "HostUrl=") == 0) {
            if (!url.empty()) return Origin::AnotherSite;
            url = text.substr(at + 8, end - at - 8);
        }
        at = end + 1;
    }
    if (url.compare(0, 4, "http") != 0) return Origin::Unknown;
    if (url.compare(0, 8, "https://") != 0) return Origin::AnotherSite;
    std::string host = ascii_lower(url.substr(8, url.find_first_of("/?#\\", 8) - 8));
    if (host.find('@') != std::string::npos) return Origin::AnotherSite;
    host = host.substr(0, host.find(':'));
    for (const std::string ours : {"nexusmods.com", "nexus-cdn.com"})
        if (host == ours || (host.size() > ours.size() && host.compare(host.size() - ours.size() - 1, std::string::npos, "." + ours) == 0)) return Origin::Nexus;
    return Origin::AnotherSite;
}

}  // namespace

bool matches_download_name(const std::string& file_name, const std::string& expected) {
    if (expected.empty()) return false;
    const std::string n = ascii_lower(file_name), e = ascii_lower(expected);
    if (n == e) return true;
    const size_t dot = e.rfind('.');
    const std::string stem = dot == std::string::npos ? e : e.substr(0, dot), ext = dot == std::string::npos ? std::string() : e.substr(dot);
    if (n.size() < stem.size() + ext.size() + 4 || n.compare(0, stem.size(), stem) != 0 || n.compare(n.size() - ext.size(), ext.size(), ext) != 0) return false;
    const std::string mid = n.substr(stem.size(), n.size() - stem.size() - ext.size());   // " (1)"
    if (mid.size() < 4 || mid[0] != ' ' || mid[1] != '(' || mid.back() != ')') return false;
    return std::all_of(mid.begin() + 2, mid.end() - 1, [](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; });
}

const QueueItem* QueueState::current() const { return step > 0 && step <= int(items.size()) && !finished ? &items[size_t(step - 1)] : nullptr; }

Json to_json(const QueueState& s) {
    Json j = Json::object_();
    j.set("active", s.active);
    j.set("running", s.running);
    j.set("paused", s.paused);
    j.set("cancelled", s.cancelled);
    j.set("finished", s.finished);
    j.set("failed", s.failed);
    j.set("needs_website", s.needs_website);
    j.set("files", s.files);
    j.set("mods", s.mods);
    j.set("manual_needed", s.manual_needed);
    j.set("step", s.step);
    j.set("total", s.total);
    j.set("done", s.done);
    j.set("restore_id", s.restore_id);
    Json items = Json::array_();
    for (const QueueItem& i : s.items) items.push(item_json(i));
    j.set("items", std::move(items));
    return j;
}

// The items are only removed by whoever holds run_mu_, so a cancel() during an operation never pulls them from under it.
struct RequirementQueue::Tidy {
    RequirementQueue& q;
    explicit Tidy(RequirementQueue& queue) : q(queue) { q.tidy_cancelled(); }
    ~Tidy() { q.tidy_cancelled(); }
};

void RequirementQueue::tidy_cancelled() {
    std::string unused;
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (!cancelled_ || !active_) return;
        const bool nothing = std::none_of(items_.begin(), items_.end(), [](const QueueItem& i) { return i.state == QueueItemState::Done; });
        if (nothing) unused = restore_id_;
        active_ = running_ = false;
        items_.clear();
        keys_.clear();
        collection_.reset();
        save_unlocked();
    }
    if (!unused.empty()) (void)m_.drop_restore_point_if_unused(unused);
}

RequirementQueue::RequirementQueue(Manager& manager, QueueOptions options) : m_(manager), o_(std::move(options)) {
    if (o_.file.empty()) o_.file = m_.where().manager_dir / "requirements" / "queue.json";
    load();
}

void RequirementQueue::load() {
    auto text = read_text_file(o_.file, 4u << 20);
    if (!text.ok()) return;
    auto j = Json::parse(text.value(), 4u << 20);
    if (!j.ok() || !j->is_object()) return;
    const Json* items = j->get("items");
    if (!items || !items->is_array() || items->array.empty()) return;
    for (const Json& e : items->array) items_.push_back(item_from(e));
    for (QueueItem& i : items_)
        if (i.state == QueueItemState::Installing) i.state = QueueItemState::Pending;   // the program closed in the middle
    restore_id_ = j->str("restore_id");
    paused_ = j->bool_or("paused");
    if (const Json* c = j->get("collection"); c && c->is_object() && !c->str("text").empty()) {
        PendingCollection p;
        p.text = c->str("text");
        p.player_changed = c->bool_or("player_changed");
        if (const Json* order = c->get("expected"); order && order->is_array())
            for (const Json& e : order->array) p.expected.emplace_back(e.str("name"), e.bool_or("on"));
        collection_ = std::move(p);
    }
    active_ = true;
}

void RequirementQueue::save_unlocked() {
    std::error_code ec;
    const bool all = std::all_of(items_.begin(), items_.end(), [](const QueueItem& i) { return settled(i.state); });
    if (!active_ || (all && !collection_)) {
        fs::remove(o_.file, ec);
        return;
    }
    fs::create_directories(o_.file.parent_path(), ec);
    Json j = Json::object_();
    j.set("schema", 1);
    j.set("paused", paused_);
    j.set("restore_id", restore_id_);
    Json items = Json::array_();
    for (const QueueItem& i : items_) items.push(item_json(i));
    j.set("items", std::move(items));
    if (collection_) {
        Json c = Json::object_();
        c.set("text", collection_->text);
        c.set("player_changed", collection_->player_changed);
        Json order = Json::array_();
        for (const auto& [name, on] : collection_->expected) {
            Json e = Json::object_();
            e.set("name", name);
            e.set("on", on);
            order.push(std::move(e));
        }
        c.set("expected", std::move(order));
        j.set("collection", std::move(c));
    }
    (void)write_file_atomic(o_.file, j.dump());
}

int RequirementQueue::current_index() const {
    for (size_t i = 0; i < items_.size(); ++i)
        if (!settled(items_[i].state)) return int(i);
    return -1;
}

QueueState RequirementQueue::snapshot_unlocked() const {
    QueueState s;
    s.active = active_;
    s.running = running_;
    s.paused = paused_;
    s.cancelled = cancelled_;
    s.items = items_;
    s.restore_id = restore_id_;
    s.collection = collection_;
    s.collection_result = collection_result_;
    s.collection_error = collection_error_;
    s.total = s.files = int(items_.size());
    std::set<int64_t> mods;
    for (const QueueItem& i : items_) {
        mods.insert(i.mod_id);
        if (i.manual) ++s.manual_needed;
        if (settled(i.state)) ++s.done;
        if (i.state == QueueItemState::NeedsManualDownload) s.needs_website = true;
        if (i.state == QueueItemState::Failed) s.failed = true;
    }
    s.mods = int(mods.size());
    const int c = current_index();
    s.finished = active_ && c < 0;
    s.step = c < 0 ? s.total : c + 1;
    return s;
}

QueueState RequirementQueue::state() const {
    std::lock_guard<std::mutex> lock(mu_);
    return snapshot_unlocked();
}

std::vector<QueueItem> RequirementQueue::items_of(const RequirementPlan& plan, const QueueStart& how) {
    std::vector<QueueItem> items;
    std::vector<const NexusInstallRequest*> wanted;
    if (how.main) wanted.push_back(&*how.main);
    for (const NexusInstallRequest& r : how.more) wanted.push_back(&r);
    std::set<const NexusInstallRequest*> added;
    auto add_main_files = [&](const QueueItem& base, const NexusInstallRequest& rq) {
        for (const NexusFilePick& p : rq.files) {
            QueueItem i = base;
            i.file_id = p.file_id;
            i.is_extra = p.extra;
            i.label = p.label;
            i.replace = rq.replace;
            i.enable = rq.enable;
            if (!p.extra) i.archive_variant = rq.archive_variant;
            if (!p.extra) i.variant_label = rq.archive_variant_label;   // the version a collection names
            if (p.extra) i.enable_only = false;
            if (!p.folder.empty()) {   // an update of an installed folder
                i.target = i.folder = p.folder;
                i.replace = true;
                i.enable_only = false;
                i.variant_label = rq.archive_variant_label;
            }
            items.push_back(std::move(i));
        }
        added.insert(&rq);
    };
    for (const PlanEntry& e : plan.steps) {
        if (how.only_main && !e.is_main) continue;
        QueueItem i;
        i.mod_id = e.mod_id;
        i.mod_name = e.name;
        i.is_main = e.is_main;
        i.enable_only = e.action == ReqAction::Enable;
        i.folder = e.folder;
        i.needs = e.needs;
        const auto it = std::find_if(wanted.begin(), wanted.end(), [&](const NexusInstallRequest* r) { return r->mod_id == e.mod_id; });
        const NexusInstallRequest* rq = it == wanted.end() ? nullptr : *it;
        const bool update = rq && std::any_of(rq->files.begin(), rq->files.end(), [](const NexusFilePick& p) { return !p.folder.empty(); });
        if (rq && !rq->files.empty() && (!i.enable_only || update)) {
            if (i.mod_name.empty()) i.mod_name = rq->mod_name;
            add_main_files(i, *rq);
        } else {
            if (rq) {
                i.enable = rq->enable;
                if (i.mod_name.empty()) i.mod_name = rq->mod_name;
            }
            items.push_back(std::move(i));
        }
    }
    // a chosen mod that is installed already and the screen asked for something of it: an update, another file
    for (const NexusInstallRequest* rq : wanted) {
        if (added.count(rq) || rq->files.empty() ||
            std::any_of(items.begin(), items.end(), [&](const QueueItem& i) { return i.mod_id == rq->mod_id; }))
            continue;
        QueueItem i;
        i.mod_id = rq->mod_id;
        i.mod_name = rq->mod_name;
        i.is_main = true;
        add_main_files(i, *rq);
    }
    return items;
}

Result<QueueState> RequirementQueue::preview(const RequirementPlan& plan, const QueueStart& how) const {
    QueueState s;
    s.items = items_of(plan, how);
    std::set<int64_t> mods;
    for (QueueItem& i : s.items) {
        mods.insert(i.mod_id);
        if (i.enable_only) continue;
        auto files = m_.nexus_files(i.mod_id);
        if (!files.ok()) continue;   // not signed in or offline: the count stands, name and size stay unknown
        if (const NexusFile* f = i.file_id > 0 ? files->find(i.file_id) : pick_main_file(files.value())) {
            i.file_id = f->file_id;
            i.file_name = f->file_name;
            i.size_bytes = f->size_bytes;
            i.size_slack = f->size_slack;
        }
    }
    s.total = s.files = int(s.items.size());
    s.mods = int(mods.size());
    return s;
}

Status RequirementQueue::start(const RequirementPlan& plan, const QueueStart& how) {
    std::vector<std::pair<std::string, bool>> order;
    if (!how.collection.empty()) order = current_order();
    std::unique_lock<Busy> run(run_mu_, std::try_to_lock);
    std::lock_guard<std::mutex> lock(mu_);
    if (!run.owns_lock() || (active_ && current_index() >= 0))
        return make_error(ErrorCode::AlreadyExists, "queue", "Another installation is still going on.", "Finish or cancel it first.");
    std::vector<QueueItem> items = items_of(plan, how);
    if (items.empty()) return make_error(ErrorCode::InvalidArgument, "queue", "There is nothing to install.", "");
    items_ = std::move(items);
    restore_id_.clear();
    collection_ = how.carry;
    if (!how.collection.empty()) collection_ = PendingCollection{how.collection, std::move(order), false};
    collection_result_ = CollectionOrder::None;
    collection_error_.clear();
    paused_ = cancelled_ = false;
    stop_ = false;
    active_ = true;
    seen_.clear();
    keys_.clear();
    save_unlocked();
    return ok_status();
}

OpContext RequirementQueue::watch(const OpContext& ctx, size_t i) {
    OpContext c;
    if (ctx.cancelled()) stop_ = true;
    c.cancel = &stop_;
    c.on_progress = [this, ctx, i](const Progress& p) {
        if (ctx.cancelled()) stop_ = true;
        double total = 0;
        {
            std::lock_guard<std::mutex> lock(mu_);
            if (i >= items_.size()) return;
            items_[i].percent = p.percent;
            items_[i].step = p.step;
            total = double(items_.size());
        }
        Progress q = p;
        q.percent = (double(i) * 100.0 + p.percent) / total;
        ctx.report(q);
    };
    return c;
}

void RequirementQueue::fail_item(size_t i, const Diagnostic& d) {
    std::lock_guard<std::mutex> lock(mu_);
    if (i >= items_.size()) return;
    QueueItem& it = items_[i];
    if (d.code == ErrorCode::Cancelled) {
        it.state = QueueItemState::Pending;
    } else {
        it.state = QueueItemState::Failed;
        keys_.erase(i);   // a link's key is used once: "try again" goes back to the page
        it.error = d.code;
        it.message = d.message;
        it.hint = d.hint;
        it.message_pt = (d.code == ErrorCode::ModIncompatible || d.code == ErrorCode::ModUnsafe || d.code == ErrorCode::NotApproved) && !d.related.empty() ? d.related.front() : std::string();
    }
    save_unlocked();
}

bool RequirementQueue::ensure_restore_point(const OpContext& ctx, size_t i) {
    std::string name;
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (!restore_id_.empty()) return true;
        for (const QueueItem& it : items_)
            if (it.is_main) {
                name = it.mod_name;
                break;
            }
        if (name.empty()) name = items_[i].mod_name;
    }
    auto p = m_.create_restore_point("Before installing " + name + " and what it needs", slice(watch(ctx, i), 0, 2));
    if (!p.ok()) {
        fail_item(i, p.error());
        return false;
    }
    std::lock_guard<std::mutex> lock(mu_);
    restore_id_ = p->id;
    save_unlocked();
    return true;
}

std::vector<std::pair<std::string, bool>> RequirementQueue::current_order() {
    std::vector<std::pair<std::string, bool>> out;
    if (auto ov = m_.order(); ov.ok())
        for (const OrderEntry& e : ov->effective) out.emplace_back(e.name, e.on);
    return out;
}

// Mods added or removed do not count: only the order and on / off of the ones that are in both.
void RequirementQueue::note_player_changes() {
    std::vector<std::pair<std::string, bool>> expected;
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (!collection_ || collection_->player_changed) return;
        expected = collection_->expected;
    }
    const auto now = current_order();
    auto only = [](const std::vector<std::pair<std::string, bool>>& list, const std::vector<std::pair<std::string, bool>>& other) {
        std::set<std::string> names;
        for (const auto& e : other) names.insert(e.first);
        std::vector<std::pair<std::string, bool>> out;
        for (const auto& e : list)
            if (names.count(e.first)) out.push_back(e);
        return out;
    };
    if (only(expected, now) == only(now, expected)) return;
    std::lock_guard<std::mutex> lock(mu_);
    if (collection_) collection_->player_changed = true;
    save_unlocked();
}

void RequirementQueue::remember_order() {
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (!collection_ || collection_->player_changed) return;
    }
    auto now = current_order();
    std::lock_guard<std::mutex> lock(mu_);
    if (collection_) collection_->expected = std::move(now);
    save_unlocked();
}

// After the last file: the collection's order and on / off, unless the player changed them in between.
void RequirementQueue::finish_collection() {
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (!active_ || cancelled_ || !collection_ || current_index() >= 0) return;
    }
    note_player_changes();
    PendingCollection pending;
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (!collection_) return;
        pending = *collection_;
    }
    CollectionOrder result = CollectionOrder::KeptPlayerChanges;
    std::string why;
    if (!pending.player_changed) {
        auto c = collection_from_any(pending.text);
        const Status st = c.ok() ? m_.apply_collection_order(c.value()) : Status(c.error());
        result = st.ok() ? CollectionOrder::Applied : CollectionOrder::Failed;
        if (!st.ok()) why = st.error().message;
    }
    std::lock_guard<std::mutex> lock(mu_);
    collection_result_ = result;
    collection_error_ = why;
    if (result != CollectionOrder::Failed) collection_.reset();   // else it is kept and tried again
    save_unlocked();
}

bool RequirementQueue::target_gone(size_t i) {
    std::string target;
    {
        std::lock_guard<std::mutex> lock(mu_);
        target = items_[i].target;
    }
    std::error_code ec;
    if (target.empty() || fs::is_directory(m_.where().mods_dir / path_from_utf8(target), ec)) return false;
    std::lock_guard<std::mutex> lock(mu_);
    items_[i].state = QueueItemState::Skipped;   // the player removed the mod: an update does not bring it back
    save_unlocked();
    return true;
}

bool RequirementQueue::take_variant_label(size_t i, const std::vector<ArchiveVariant>& variants) {
    std::lock_guard<std::mutex> lock(mu_);
    QueueItem& it = items_[i];
    if (it.variant_label.empty()) return false;
    const std::string label = std::move(it.variant_label);
    it.variant_label.clear();   // once
    for (const ArchiveVariant& v : variants)
        if (v.label == label) {
            it.archive_variant = v.index;
            return true;
        }
    return false;
}

// A mod overrides what it needs: it goes above its requirements in the load order (the first one wins).
void RequirementQueue::place_above_requirements(size_t i, const std::vector<std::string>& names) {
    std::vector<int64_t> needs;
    bool extra = false;
    int64_t mod = 0;
    {
        std::lock_guard<std::mutex> lock(mu_);
        needs = items_[i].needs;
        extra = items_[i].is_extra;
        mod = items_[i].mod_id;
    }
    auto installed = m_.nexus_installed();
    if (!installed.ok()) return;
    std::vector<std::string> below;
    for (int64_t id : needs)
        if (auto f = installed->find(id); f != installed->end()) below.push_back(f->second.folder);
    if (extra)
        if (auto f = installed->find(mod); f != installed->end()) below.push_back(f->second.folder);   // an extra goes above its mod
    if (below.empty()) return;
    for (const std::string& name : names) {
        auto ov = m_.order();
        if (!ov.ok()) return;
        size_t top = ov->effective.size(), mine = ov->effective.size();
        for (size_t k = 0; k < ov->effective.size(); ++k) {
            if (std::find(below.begin(), below.end(), ov->effective[k].name) != below.end()) top = std::min(top, k);
            if (ov->effective[k].name == name) mine = k;
        }
        if (mine < ov->effective.size() && top < mine) (void)m_.move(name, MoveSpec{MoveSpec::Kind::ToIndex, top});
    }
}

void RequirementQueue::finished_item(size_t i, const std::vector<std::string>& names, const std::vector<std::string>& restore_points) {
    for (const std::string& id : restore_points)
        if (!id.empty()) (void)m_.drop_restore_point_if_unused(id);   // the queue has one point for everything
    bool update = false;
    {
        std::lock_guard<std::mutex> lock(mu_);
        update = !items_[i].target.empty();
    }
    if (!update) place_above_requirements(i, names);   // an update stays where the player has it
    (void)m_.merge_apply();   // as after Install on one mod
    remember_order();
    std::lock_guard<std::mutex> lock(mu_);
    QueueItem& it = items_[i];
    it.state = QueueItemState::Done;
    if (!names.empty()) it.folder = names.front();
    it.percent = 100;
    it.error = ErrorCode::Ok;
    it.message.clear();
    it.hint.clear();
    it.offered_path.clear();
    it.mismatch_path.clear();
    it.baseline.clear();
    it.variant_path.clear();
    keys_.erase(i);
    save_unlocked();
}

std::vector<fs::path> RequirementQueue::candidates(const QueueItem& item) const {
    std::vector<fs::path> out;
    if (o_.downloads_dir.empty()) return out;
    std::error_code ec;
    for (fs::directory_iterator it(o_.downloads_dir, ec), end; !ec && it != end; it.increment(ec))
        if (matches_download_name(path_to_utf8(it->path().filename()), item.file_name)) out.push_back(it->path());
    std::sort(out.begin(), out.end());
    return out;
}

bool RequirementQueue::complete(const fs::path& p) const {
    if (o_.file_complete) return o_.file_complete(p);
    std::error_code ec;
    for (const char* tail : {".part", ".crdownload"}) {
        fs::path twin = p;
        twin += tail;
        if (fs::exists(twin, ec)) return false;
    }
#ifdef _WIN32
    // refused while a program still has the file open for writing
    HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    CloseHandle(h);
#endif
    return true;
}

void RequirementQueue::begin_waiting(size_t i, const NexusFile& f) {
    QueueItem copy;
    {
        std::lock_guard<std::mutex> lock(mu_);
        copy = items_[i];
    }
    copy.file_name = f.file_name;
    copy.size_bytes = f.size_bytes;
    copy.size_slack = f.size_slack;
    std::map<std::string, std::pair<uint64_t, int64_t>> baseline;
    std::string offered, unknown;
    int unknowns = 0;
    for (const fs::path& p : candidates(copy)) {
        uint64_t size = 0;
        int64_t time = 0;
        if (!stat_file(p, &size, &time)) continue;
        baseline[path_to_utf8(p.filename())] = {size, time};
        if (!offered.empty() || !size_matches(copy, size) || !complete(p)) continue;
        const Origin from = origin_of(p);
        if (from == Origin::Nexus) offered = path_to_utf8(p);
        else if (from == Origin::Unknown && ++unknowns == 1) unknown = path_to_utf8(p);
    }
    if (offered.empty() && unknowns == 1) offered = unknown;   // two that look the same: the player picks, or downloads it again
    const std::string url = nexus_mod_page(copy.mod_id, f.file_id);
    // one page at a time: only the item whose turn it is, once; not when the file seems to be there already
    const bool opened = offered.empty() && o_.open_page && o_.open_page(url);
    std::lock_guard<std::mutex> lock(mu_);
    QueueItem& it = items_[i];
    it.state = QueueItemState::NeedsManualDownload;
    it.manual = true;
    it.file_name = f.file_name;
    it.size_bytes = f.size_bytes;
    it.size_slack = f.size_slack;
    it.page_url = url;
    it.page_opened = opened;
    it.offered_path = offered;
    it.mismatch_path.clear();
    it.baseline = std::move(baseline);
    it.percent = 0;
    it.step.clear();
    seen_.clear();
    save_unlocked();
}

void RequirementQueue::install_item(size_t i, const OpContext& ctx) {
    note_player_changes();
    if (target_gone(i)) return;
    QueueItem item;
    std::pair<std::string, int64_t> key;
    {
        std::lock_guard<std::mutex> lock(mu_);
        items_[i].state = QueueItemState::Installing;
        items_[i].percent = 0;
        items_[i].error = ErrorCode::Ok;
        item = items_[i];
        if (auto k = keys_.find(i); k != keys_.end()) key = k->second;
        save_unlocked();
    }
    auto installed = m_.nexus_installed();
    if (!installed.ok()) return fail_item(i, installed.error());
    const auto have = installed->find(item.mod_id);
    if (have != installed->end() && !item.is_extra && !item.replace && (item.enable_only || item.file_id == 0)) {   // installed meanwhile, or only off
        if (!have->second.enabled && item.enable) {
            if (!ensure_restore_point(ctx, i)) return;
            if (auto st = m_.set_enabled(have->second.folder, true); !st.ok()) return fail_item(i, st.error());
        }
        return finished_item(i, {have->second.folder}, {});
    }
    auto files = m_.nexus_files(item.mod_id);
    if (!files.ok()) return fail_item(i, files.error());
    const NexusFile* f = item.file_id > 0 ? files->find(item.file_id) : pick_main_file(files.value());
    if (!f) return fail_item(i, make_error(ErrorCode::NotFound, std::to_string(item.mod_id), "Nexus has no file to install for this mod.", "Open the mod's page."));
    const NexusFile file = *f;
    {
        std::lock_guard<std::mutex> lock(mu_);
        items_[i].file_id = file.file_id;
        items_[i].file_name = file.file_name;
        items_[i].size_bytes = file.size_bytes;
        items_[i].size_slack = file.size_slack;
        items_[i].version = file.version;
        if (items_[i].mod_name.empty()) items_[i].mod_name = "Nexus mod " + std::to_string(item.mod_id);
        item = items_[i];
    }
    if (!ensure_restore_point(ctx, i)) return;
    NexusInstallRequest rq;
    rq.mod_id = item.mod_id;
    rq.mod_name = item.mod_name;
    rq.replace = item.replace;
    rq.enable = item.enable;
    rq.archive_variant = item.archive_variant;
    NexusFilePick p;
    p.file_id = file.file_id;
    p.extra = item.is_extra;
    p.label = !item.label.empty() ? item.label : file.name;
    p.key = key.first;
    p.expires = key.second;
    p.folder = item.target;
    rq.files.push_back(p);
    auto r = m_.install_nexus(rq, watch(ctx, i));   // the same path as Install on one mod: the API first, always
    if (!r.ok()) {
        if (r.error().code == ErrorCode::NexusNeedsWebsite) return begin_waiting(i, file);
        return fail_item(i, r.error());
    }
    if (r->status == CatalogInstallOutcome::Status::NeedsVariant) {
        if (take_variant_label(i, r->needs_variant.variants)) return install_item(i, ctx);
        std::lock_guard<std::mutex> lock(mu_);
        items_[i].state = QueueItemState::NeedsVariant;
        items_[i].variants.clear();
        items_[i].variant_sizes.clear();
        for (const auto& v : r->needs_variant.variants) {
            items_[i].variants.emplace_back(v.index, v.label);
            items_[i].variant_sizes.push_back({uint64_t(v.files), uint64_t(v.bytes), v.kind == Kind::Look});
        }
        save_unlocked();
        return;
    }
    std::vector<std::string> points;
    for (const auto& o : r->installed) points.push_back(o.restore_id);
    finished_item(i, r->names, points);
}

// The player's own download: read and copied by the normal archive install, never moved, changed or deleted.
void RequirementQueue::install_downloaded(size_t i, const fs::path& file, const OpContext& ctx) {
    note_player_changes();
    if (target_gone(i)) return;
    QueueItem item;
    {
        std::lock_guard<std::mutex> lock(mu_);
        items_[i].state = QueueItemState::Installing;
        items_[i].percent = 0;
        items_[i].received_path = path_to_utf8(file);
        item = items_[i];
        save_unlocked();
    }
    if (!ensure_restore_point(ctx, i)) return;
    const std::string mod_name = !item.mod_name.empty() ? item.mod_name : "Nexus mod " + std::to_string(item.mod_id);
    const std::string base = sanitize_mod_name(mod_name);
    std::string folder = item.is_extra ? sanitize_mod_name(base + " - " + (item.label.empty() ? std::to_string(item.file_id) : item.label)) : base;
    std::error_code ec;
    if (!item.replace && fs::exists(m_.where().mods_dir / path_from_utf8(folder), ec)) folder = sanitize_mod_name(folder + " (Nexus " + std::to_string(item.file_id) + ")");
    InstallRequest ir;
    ir.archive = file;
    ir.name = item.target.empty() ? folder : item.target;
    ir.variant = item.archive_variant;
    ir.enable = item.enable;
    ir.replace = item.replace;
    ir.version = item.version;
    ir.source.kind = "nexus";
    ir.source.url = nexus_mod_page(item.mod_id, item.file_id);
    ir.source.asset = item.file_name;
    ir.source.nexus_mod_id = item.mod_id;
    ir.source.nexus_file_id = item.file_id;
    ir.source.catalog = "nexus-" + std::to_string(item.mod_id);
    if (item.is_extra) ir.source.extra = std::to_string(item.file_id);
    else ir.source.variant_id = std::to_string(item.file_id);
    auto r = m_.install_archive(ir, watch(ctx, i));
    if (!r.ok()) return fail_item(i, r.error());
    if (r->status == InstallOutcome::Status::NeedsVariant) {
        if (take_variant_label(i, r->analysis.variants)) return install_downloaded(i, file, ctx);
        std::lock_guard<std::mutex> lock(mu_);
        items_[i].state = QueueItemState::NeedsVariant;
        items_[i].variants.clear();
        items_[i].variant_sizes.clear();
        for (const auto& v : r->analysis.variants) {
            items_[i].variants.emplace_back(v.index, v.label);
            items_[i].variant_sizes.push_back({uint64_t(v.files), uint64_t(v.bytes), v.kind == Kind::Look});
        }
        items_[i].variant_path = path_to_utf8(file);
        save_unlocked();
        return;
    }
    finished_item(i, {r->name}, {r->restore_id});
}

// Goes on while the item whose turn it is can be installed through the API. The caller holds run_mu_.
void RequirementQueue::drive(const OpContext& ctx) {
    for (;;) {
        size_t i = 0;
        {
            std::lock_guard<std::mutex> lock(mu_);
            const int c = current_index();
            if (!active_ || paused_ || stop_ || ctx.cancelled() || c < 0 || items_[size_t(c)].state != QueueItemState::Pending) break;
            i = size_t(c);
            running_ = true;
        }
        install_item(i, ctx);
    }
    {
        std::lock_guard<std::mutex> lock(mu_);
        running_ = false;
        save_unlocked();
    }
    finish_collection();
    tidy_cancelled();   // so that what is returned is already clean
}

QueueState RequirementQueue::run(const OpContext& ctx) {
    std::unique_lock<Busy> run(run_mu_, std::try_to_lock);
    if (!run.owns_lock()) return state();
    const Tidy tidy(*this);
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (!cancelled_) stop_ = false;
    }
    drive(ctx);
    return state();
}

QueueState RequirementQueue::poll(const OpContext& ctx) {
    std::unique_lock<Busy> run(run_mu_, std::try_to_lock);
    if (!run.owns_lock()) return state();
    const Tidy tidy(*this);
    size_t i = 0;
    QueueItem item;
    {
        std::lock_guard<std::mutex> lock(mu_);
        const int c = current_index();
        // the Downloads folder is looked at only while the queue is open and waits for a file
        if (!active_ || paused_ || c < 0 || items_[size_t(c)].state != QueueItemState::NeedsManualDownload) return snapshot_unlocked();
        i = size_t(c);
        item = items_[i];
        stop_ = false;
    }
    fs::path ready;
    std::vector<std::string> unknown;   // the right name and size, from nobody knows where
    bool old_known = false;             // one that is from Nexus was there already: nothing takes its place
    std::string mismatch;
    uint64_t mismatch_size = 0;
    std::map<std::string, std::pair<uint64_t, int64_t>> seen_now;
    for (const fs::path& p : candidates(item)) {
        uint64_t size = 0;
        int64_t time = 0;
        if (!stat_file(p, &size, &time)) continue;
        const std::string name = path_to_utf8(p.filename());
        seen_now[name] = {size, time};
        const auto before = item.baseline.find(name);
        if (before != item.baseline.end() && before->second == std::make_pair(size, time)) {   // was there already: offered at the start, or not
            if (size_matches(item, size)) {
                const Origin old = origin_of(p);
                old_known = old_known || old == Origin::Nexus;
                if (old == Origin::Unknown) unknown.push_back(path_to_utf8(p));
            }
            continue;
        }
        const auto last = seen_.find(name);
        if (last == seen_.end() || last->second != std::make_pair(size, time) || !complete(p)) continue;   // still being written
        const Origin from = origin_of(p);
        if (from == Origin::AnotherSite) continue;   // the player can still pick it by hand
        if (size_matches(item, size)) {
            if (from == Origin::Unknown) {
                unknown.push_back(path_to_utf8(p));
                continue;
            }
            ready = p;
            break;
        }
        mismatch = path_to_utf8(p);
        mismatch_size = size;
    }
    seen_ = std::move(seen_now);
    if (!ready.empty()) {
        install_downloaded(i, ready, ctx);
        drive(ctx);   // the next item tries the API first again
    } else if (!unknown.empty() && !old_known) {   // the player says whether this is the one; of two that look the same, none is put forward
        const std::string offer = unknown.size() == 1 ? unknown[0] : std::string();
        std::lock_guard<std::mutex> lock(mu_);
        if (items_[i].offered_path != offer) {
            items_[i].offered_path = offer;
            save_unlocked();
        }
    } else if (!mismatch.empty()) {
        std::lock_guard<std::mutex> lock(mu_);
        items_[i].mismatch_path = mismatch;
        items_[i].mismatch_size = mismatch_size;
        save_unlocked();
    }
    return state();
}

Result<QueueState> RequirementQueue::choose_file(const fs::path& file, const OpContext& ctx) {
    std::unique_lock<Busy> run(run_mu_, std::try_to_lock);
    if (!run.owns_lock()) return state();
    const Tidy tidy(*this);
    size_t i = 0;
    QueueItem item;
    {
        std::lock_guard<std::mutex> lock(mu_);
        const int c = current_index();
        if (!active_ || c < 0 || (items_[size_t(c)].state != QueueItemState::NeedsManualDownload && items_[size_t(c)].state != QueueItemState::Failed))
            return make_error(ErrorCode::InvalidArgument, "queue", "No mod is waiting for a file.", "");
        i = size_t(c);
        item = items_[i];
        stop_ = false;
        paused_ = false;
    }
    uint64_t size = 0;
    int64_t time = 0;
    if (!stat_file(file, &size, &time)) return make_error(ErrorCode::NotFound, path_to_utf8(file.filename()), "That file is not there.", "Pick the file you downloaded.");
    // the size alone is not proof (another mod's file can weigh the same) and Nexus gives no hash for a file: the name it
    // was downloaded with says which mod and which version it is; the archive's content is checked by the install itself
    if (!item.file_name.empty() && !matches_download_name(path_to_utf8(file.filename()), item.file_name))
        return make_error(ErrorCode::InvalidArgument, path_to_utf8(file.filename()), "That is not the file this mod needs: its name is different.",
                          "Pick \"" + item.file_name + "\", with the name it was downloaded with.");
    if (item.size_bytes && !size_matches(item, size))
        return make_error(ErrorCode::SizeMismatch, path_to_utf8(file.filename()), "That is not the file this mod needs: its size is different.",
                          "Download \"" + item.file_name + "\" from the page and pick it.");
    install_downloaded(i, file, ctx);
    drive(ctx);
    return state();
}

Result<QueueState> RequirementQueue::accept_offered(const OpContext& ctx) {
    std::string path;
    {
        std::lock_guard<std::mutex> lock(mu_);
        const int c = current_index();
        if (c >= 0) path = items_[size_t(c)].offered_path;
    }
    if (path.empty()) return make_error(ErrorCode::InvalidArgument, "queue", "There is no file to use.", "");
    if (origin_of(path_from_utf8(path)) == Origin::AnotherSite) return make_error(ErrorCode::InvalidArgument, "queue", "That file did not come from Nexus.", "Download it from the page, or pick it by hand.");
    return choose_file(path_from_utf8(path), ctx);
}

bool RequirementQueue::accept_link(const NxmLink& link, const OpContext& ctx) {
    std::unique_lock<Busy> run(run_mu_, std::try_to_lock);
    if (!run.owns_lock() || link.game != kNexusGameDomain || !link.has_key()) return false;
    const Tidy tidy(*this);
    {
        std::lock_guard<std::mutex> lock(mu_);
        const int c = current_index();
        if (!active_ || c < 0) return false;
        QueueItem& it = items_[size_t(c)];
        if (it.mod_id != link.mod_id || (it.state != QueueItemState::NeedsManualDownload && it.state != QueueItemState::Failed)) return false;
        if (it.is_extra && it.file_id != link.file_id) return false;
        it.file_id = link.file_id;
        it.state = QueueItemState::Pending;
        keys_[size_t(c)] = {link.key, link.expires};
        stop_ = false;
        paused_ = false;
    }
    drive(ctx);
    return true;
}

bool RequirementQueue::reopen_page() {
    std::string url;
    {
        std::lock_guard<std::mutex> lock(mu_);
        const int c = current_index();
        if (c < 0 || items_[size_t(c)].state != QueueItemState::NeedsManualDownload) return false;
        url = items_[size_t(c)].page_url;
    }
    const bool ok = o_.open_page && o_.open_page(url);
    if (ok) {
        std::lock_guard<std::mutex> lock(mu_);
        const int c = current_index();
        if (c >= 0) items_[size_t(c)].page_opened = true;
        save_unlocked();
    }
    return ok;
}

QueueState RequirementQueue::choose_variant(int variant, const OpContext& ctx) {
    std::unique_lock<Busy> run(run_mu_, std::try_to_lock);
    if (!run.owns_lock()) return state();
    const Tidy tidy(*this);
    size_t i = 0;
    std::string path;
    {
        std::lock_guard<std::mutex> lock(mu_);
        const int c = current_index();
        if (!active_ || c < 0 || items_[size_t(c)].state != QueueItemState::NeedsVariant) return snapshot_unlocked();
        i = size_t(c);
        items_[i].archive_variant = variant;
        items_[i].state = QueueItemState::Pending;
        path = items_[i].variant_path;
        stop_ = false;
    }
    if (!path.empty()) install_downloaded(i, path_from_utf8(path), ctx);
    drive(ctx);
    return state();
}

QueueState RequirementQueue::retry(const OpContext& ctx) {
    std::string received;   // the file of the failed item, when it is here and may work now: no second download
    size_t at = 0;
    {
        std::lock_guard<std::mutex> lock(mu_);
        for (size_t i = 0; i < items_.size(); ++i) {
            if (items_[i].state != QueueItemState::Failed) continue;
            std::error_code ec;
            if (received.empty() && int(i) == current_index() && !items_[i].received_path.empty() && after_failure(items_[i].error) == AfterFailure::Keep &&
                fs::exists(path_from_utf8(items_[i].received_path), ec))
                received = items_[i].received_path, at = i;
            items_[i].state = QueueItemState::Pending;
        }
        paused_ = false;
        save_unlocked();
    }
    if (!received.empty()) {
        std::unique_lock<Busy> run(run_mu_, std::try_to_lock);
        if (!run.owns_lock()) return state();
        const Tidy tidy(*this);
        {
            std::lock_guard<std::mutex> lock(mu_);
            stop_ = false;
        }
        install_downloaded(at, path_from_utf8(received), ctx);
        drive(ctx);
        return state();
    }
    return run(ctx);
}

QueueState RequirementQueue::install_main_anyway(const OpContext& ctx) {
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (running_) return snapshot_unlocked();
        for (QueueItem& it : items_) {
            if (settled(it.state)) continue;
            if (!it.is_main) it.state = QueueItemState::Skipped;
            else if (it.state == QueueItemState::Failed) it.state = QueueItemState::Pending;
        }
        paused_ = false;
        save_unlocked();
    }
    return run(ctx);
}

QueueState RequirementQueue::skip_current(const OpContext& ctx) {
    {
        std::lock_guard<std::mutex> lock(mu_);
        const int c = current_index();
        if (running_ || !active_ || c < 0) return snapshot_unlocked();
        items_[size_t(c)].state = QueueItemState::Skipped;
        items_[size_t(c)].variant_path.clear();
        paused_ = false;
        save_unlocked();
    }
    return run(ctx);
}

void RequirementQueue::pause() {
    std::lock_guard<std::mutex> lock(mu_);
    if (!active_) return;
    paused_ = true;
    save_unlocked();
}

QueueState RequirementQueue::resume(const OpContext& ctx) {
    {
        std::lock_guard<std::mutex> lock(mu_);
        paused_ = false;
        save_unlocked();
    }
    return run(ctx);
}

void RequirementQueue::cancel() {
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (!active_) return;
        cancelled_ = true;
        stop_ = true;
    }
    std::unique_lock<Busy> run(run_mu_, std::try_to_lock);
    if (run.owns_lock()) tidy_cancelled();   // else the running operation does it when it ends
}

}  // namespace desmm
