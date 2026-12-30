// SPDX-License-Identifier: MIT
// The core's requirement plan and download queue as the plain rows the window shows (docs/requirements.md).
#include <fstream>
#include <cstdlib>

#include "desmm/collection.hpp"
#include "desmm/manager.hpp"
#include "desmm/requirement_queue.hpp"
#include "desmm/util.hpp"
#include "ui/backend_core.hpp"

namespace fs = std::filesystem;

namespace desmm::ui {

namespace {

ReqItem item_of(const PlanEntry& e) {
    ReqItem r;
    r.mod_id = e.mod_id;
    r.name = e.name;
    r.action = to_string(e.action);
    r.main = e.is_main;
    r.likely = e.likely_covered;
    r.size = e.size_bytes;
    if (!e.needed_by.empty()) r.asked_by = e.needed_by.front();
    if (e.action == ReqAction::NotNeeded) r.why = e.by_manager ? "manager" : e.tested_without ? "tested" : e.covered_pt.empty() ? "ps3" : "soulbrandt";
    if (e.action == ReqAction::Unavailable) r.why = e.notes;
    return r;
}

}  // namespace

namespace {

void fill(const RequirementPlan& plan, ReqPlanUi& out) {
    out = {};
    out.complete = plan.complete;
    for (const PlanEntry& e : plan.steps) out.steps.push_back(item_of(e));
    for (const PlanEntry& e : plan.others) out.others.push_back(item_of(e));
}

}  // namespace

bool CoreBackend::requirement_plan(int64_t mod_id, ReqPlanUi& out) {
    Manager* m = mgr(nullptr);
    if (!m || mod_id <= 0) return false;
    auto plan = m->plan_requirements({mod_id});
    if (!plan.ok()) return false;
    fill(plan.value(), out);
    return true;
}

bool CoreBackend::collection_requirements(const std::string& text, ReqPlanUi& out) {
    Manager* m = mgr(nullptr);
    if (!m) return false;
    auto c = collection_from_any(text);
    if (!c.ok()) return false;
    auto items = m->plan_collection(c.value());
    if (!items.ok()) return false;
    std::vector<int64_t> roots;   // what this collection would fetch from Nexus
    std::map<int64_t, std::string> names;
    for (const PlanItem& p : items->items) {
        if (p.item.id.compare(0, 6, "nexus-") != 0) continue;
        const int64_t id = std::atoll(p.item.id.c_str() + 6);
        if (id <= 0) continue;
        names[id] = p.name;
        if (p.state == "install") roots.push_back(id);
    }
    if (roots.empty()) return false;
    auto plan = m->plan_requirements(roots);
    if (!plan.ok()) return false;
    // a mod the collection brings is never "missing": one that is here and off gets the collection's own on / off
    std::erase_if(plan->steps, [&](const PlanEntry& e) { return !e.is_main && names.count(e.mod_id); });
    for (PlanEntry& e : plan->steps)
        if (e.name.empty() && names.count(e.mod_id)) e.name = names[e.mod_id];
    fill(plan.value(), out);
    return true;
}

namespace {
/// A file this program received itself (the Nexus window's folder), never one of the player's own.
bool own_download(const QueueItem& it, const fs::path& manager_dir) {
    return !it.received_path.empty() && path_from_utf8(it.received_path).parent_path() == manager_dir / "nexus-downloads";
}
}  // namespace

bool CoreBackend::failed_file_kept() {
    std::error_code ec;
    if (RequirementQueue* q = manual_queue())
        for (const QueueItem& it : q->state().items)
            if (it.state == QueueItemState::Failed && own_download(it, path_from_utf8(manual_dir())) && fs::exists(path_from_utf8(it.received_path), ec)) return true;
    Manager* m = mgr(nullptr);
    return m && m->failed_download_kept();
}

void CoreBackend::discard_failed_file() {
    std::error_code ec;
    if (RequirementQueue* q = manual_queue())
        for (const QueueItem& it : q->state().items)
            if (it.state == QueueItemState::Failed && own_download(it, path_from_utf8(manual_dir()))) fs::remove(path_from_utf8(it.received_path), ec);
    if (Manager* m = mgr(nullptr)) m->discard_failed_download();
}

namespace {
/// Windows' own mark of a downloaded file: Explorer and SmartScreen then warn before anything in it runs. A disk without such marks (exFAT) keeps the file as it is.
void mark_from_internet(const fs::path& file) {
    fs::path mark = file;
    mark += ":Zone.Identifier";
    std::ofstream(mark, std::ios::binary) << "[ZoneTransfer]\r\nZoneId=3\r\n";
}
}  // namespace

std::string CoreBackend::keep_failed_file(const std::string& mod_name) {
    std::error_code ec;
    fs::path from, name;
    if (RequirementQueue* q = manual_queue())
        for (const QueueItem& it : q->state().items)
            if (it.state == QueueItemState::Failed && own_download(it, path_from_utf8(manual_dir())) && fs::exists(path_from_utf8(it.received_path), ec)) from = path_from_utf8(it.received_path), name = from.filename();
    if (from.empty())
        if (Manager* m = mgr(nullptr))
            if (from = m->failed_download(); !from.empty()) {   // our own copy is named by its fingerprint
                std::string plain;
                for (const char c : mod_name) plain += static_cast<unsigned char>(c) < 32 || std::string_view("<>:\"/\\|?*").find(c) != std::string_view::npos ? '_' : c;
                while (!plain.empty() && (plain.back() == '.' || plain.back() == ' ')) plain.pop_back();
                name = path_from_utf8((plain.empty() ? std::string("mod") : plain) + path_to_utf8(from.extension()));
            }
    const fs::path dir = path_from_utf8(downloads_dir());
    if (from.empty() || !fs::is_directory(dir, ec)) return {};
    fs::path to = dir / name;
    for (int i = 2; fs::exists(to, ec) && i < 1000; ++i) to = dir / path_from_utf8(path_to_utf8(name.stem()) + " (" + std::to_string(i) + ")" + path_to_utf8(name.extension()));
    if (fs::exists(to, ec)) return {};   // nothing of the player's is replaced
    fs::rename(from, to, ec);
    if (ec) {   // another disk
        ec.clear();
        if (!fs::copy_file(from, to, ec) || ec) return {};
        fs::remove(from, ec);
    }
    mark_from_internet(to);
    return path_to_utf8(to.filename());
}

bool CoreBackend::complete_movie_subtitles() {
    Manager* m = mgr(nullptr);
    return m && m->complete_movie_subtitles();
}

bool CoreBackend::queue_ui(QueueUi& out) {
    RequirementQueue* q = manual_queue();
    if (!q) return false;
    const QueueState s = q->state();
    if (!s.active) return false;
    out = {};
    out.active = true;
    out.finished = s.finished;
    out.failed = s.failed;
    out.done = s.done;
    out.total = s.total;
    out.mods = s.mods;
    for (size_t i = 0; i < s.items.size(); ++i) {
        const QueueItem& it = s.items[i];
        QueueLine l;
        l.name = it.mod_name;
        if (it.is_extra && !it.label.empty()) l.name += " \xC2\xB7 " + it.label;
        l.chosen = it.is_main && !it.is_extra;
        switch (it.state) {
            case QueueItemState::Pending: l.state = "pending"; break;
            case QueueItemState::Installing: l.state = "installing"; break;
            case QueueItemState::NeedsManualDownload: l.state = "waiting"; break;
            case QueueItemState::NeedsVariant: l.state = "variant"; break;
            case QueueItemState::Done: l.state = "done"; break;
            case QueueItemState::Failed: l.state = "failed"; break;
            case QueueItemState::Skipped: l.state = "skipped"; break;
        }
        l.percent = int(it.percent);
        l.downloading = it.step == "download";
        out.lines.push_back(std::move(l));
        if (it.state == QueueItemState::Failed) {
            out.failed_name = it.mod_name;
            out.failed_main = it.is_main && !it.is_extra;
            out.failed_error.code = int(it.error);
            out.failed_error.message = it.message;
            out.failed_error.hint = it.hint;
            out.failed_error.subject = it.mod_name;
            out.failed_error.detail_pt = it.message_pt;
            const AfterFailure fate = after_failure(it.error);
            out.failed_final = fate == AfterFailure::Useless;
            if (!it.received_path.empty() && !own_download(it, path_from_utf8(manual_dir()))) out.failed_file = "theirs";
            else if (player_decides(it.error) && failed_file_kept()) out.failed_file = "ask";
            else if (fate != AfterFailure::Keep) out.failed_file = fate == AfterFailure::Refetch ? "refetch" : "deleted";
            else if (failed_file_kept()) out.failed_file = "kept";
        }
    }
    if (const QueueItem* c = s.current(); c && c->state == QueueItemState::NeedsManualDownload) {
        out.file_name = c->file_name;
        out.page_url = c->page_url;
        out.size = c->size_bytes;
        out.offered = c->offered_path;
        out.mismatch = !c->mismatch_path.empty();
    }
    return true;
}

}  // namespace desmm::ui
