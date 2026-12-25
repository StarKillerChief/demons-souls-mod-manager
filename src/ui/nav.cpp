// SPDX-License-Identifier: MIT
#include "ui/nav.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace desmm::ui {

void NavGraph::begin_rebuild() {
    nodes_.clear();
    groups_.clear();
}

void NavGraph::add_group(const std::string& id, GroupOptions opt) { groups_[id] = opt; }

void NavGraph::add_node(const std::string& id, const std::string& group, Rect r, bool enabled) {
    Node n;
    n.group = group;
    n.r = r;
    n.enabled = enabled;
    nodes_[id] = std::move(n);
}

void NavGraph::link(const std::string& from, Dir d, const std::string& to) {
    auto it = nodes_.find(from);
    if (it != nodes_.end()) it->second.links[static_cast<int>(d)] = to;
}

void NavGraph::set_rect(const std::string& id, Rect r) {
    auto it = nodes_.find(id);
    if (it != nodes_.end()) it->second.r = r;
}

void NavGraph::end_rebuild() {
    auto f = nodes_.find(focused_);
    if (f != nodes_.end() && f->second.enabled && reachable(f->second)) {
        focused_rect_ = f->second.r;
        return;
    }
    if (focused_.empty() && modals_.empty()) return;  // nothing was focused: stay that way until asked
    // Focus vanished: pick the nearest reachable node to where it was.
    std::string best;
    float bd = std::numeric_limits<float>::max();
    for (const auto& [id, n] : nodes_) {
        if (!n.enabled || !reachable(n)) continue;
        if (const auto g = groups_.find(n.group); g != groups_.end() && g->second.no_dir_entry) continue;   // never dropped into the footer
        float dx = n.r.cx() - focused_rect_.cx(), dy = n.r.cy() - focused_rect_.cy();
        float d = dx * dx + dy * dy;
        if (d < bd) { bd = d; best = id; }
    }
    focused_ = best;
    if (!best.empty()) {
        focused_rect_ = nodes_[best].r;
        memory_[nodes_[best].group] = best;
    }
}

const std::string& NavGraph::modal_group() const { return modals_.empty() ? empty_ : modals_.back().group; }

bool NavGraph::reachable(const Node& n) const { return modals_.empty() || n.group == modals_.back().group; }

std::string NavGraph::group_of(const std::string& id) const {
    auto it = nodes_.find(id);
    return it == nodes_.end() ? std::string() : it->second.group;
}

const std::string& NavGraph::last_in_group(const std::string& group) const {
    auto it = memory_.find(group);
    return it == memory_.end() ? empty_ : it->second;
}

bool NavGraph::focus(const std::string& id) {
    auto it = nodes_.find(id);
    if (it == nodes_.end() || !it->second.enabled || !reachable(it->second)) return false;
    focused_ = id;
    focused_rect_ = it->second.r;
    memory_[it->second.group] = id;
    return true;
}

bool NavGraph::focus_first(const std::string& group) {
    std::string best;
    const Node* bn = nullptr;
    for (const auto& [id, n] : nodes_) {
        if (n.group != group || !n.enabled || !reachable(n)) continue;
        if (!bn || n.r.y < bn->r.y - 0.5f || (std::fabs(n.r.y - bn->r.y) <= 0.5f && n.r.x < bn->r.x)) { bn = &n; best = id; }
    }
    return !best.empty() && focus(best);
}

std::string NavGraph::best_in(const std::string& from, Dir d, bool same_group_only) const {
    auto fi = nodes_.find(from);
    if (fi == nodes_.end()) return {};
    const Rect& c = fi->second.r;
    std::string best;
    float bs = std::numeric_limits<float>::max();
    for (const auto& [id, n] : nodes_) {
        if (id == from || !n.enabled || !reachable(n)) continue;
        if (same_group_only && n.group != fi->second.group) continue;
        if ((d == Dir::Left || d == Dir::Right) && n.group != fi->second.group) {
            const auto g = groups_.find(n.group);
            if (g != groups_.end() && g->second.no_side_entry) continue;
        }
        if (n.group != fi->second.group)
            if (const auto g = groups_.find(n.group); g != groups_.end() && g->second.no_dir_entry) continue;
        float dx = n.r.cx() - c.cx(), dy = n.r.cy() - c.cy();
        float primary, cross;
        switch (d) {
            case Dir::Up: primary = -dy; cross = std::fabs(dx); break;
            case Dir::Down: primary = dy; cross = std::fabs(dx); break;
            case Dir::Left: primary = -dx; cross = std::fabs(dy); break;
            default: primary = dx; cross = std::fabs(dy); break;
        }
        if (primary <= 0.5f) continue;  // must be beyond the current node's center in that direction
        // Nodes whose extent overlaps the current one on the cross axis are strongly preferred (a row below a row).
        bool overlap = (d == Dir::Up || d == Dir::Down) ? (n.r.x < c.x + c.w && n.r.x + n.r.w > c.x) : (n.r.y < c.y + c.h && n.r.y + n.r.h > c.y);
        // A node must lie inside the 90 degree cone of the direction (or overlap on the cross axis): pressing Down on a
        // button in the right panel must not jump to a far-left row just because it is lower. Odd layouts use link().
        if (!overlap && cross > primary) continue;
        float s = primary + cross * (overlap ? 0.5f : 3.0f);
        if (s < bs) { bs = s; best = id; }
    }
    return best;
}

std::string NavGraph::next_row(const std::string& from, Dir d) const {
    auto fi = nodes_.find(from);
    if (fi == nodes_.end()) return {};
    const Rect& c = fi->second.r;
    auto beyond = [&](const Rect& r) {   // its middle is past this row's edge
        return d == Dir::Down ? r.cy() > c.y + c.h - 1.f && r.cy() > c.cy() + 1.f : r.cy() < c.y + 1.f && r.cy() < c.cy() - 1.f;
    };
    const Rect* row = nullptr;   // the nearest thing on the next row
    for (const auto& [id, n] : nodes_)
        if (id != from && n.enabled && reachable(n) && n.group == fi->second.group && beyond(n.r))
            if (!row || (d == Dir::Down ? n.r.cy() < row->cy() : n.r.cy() > row->cy())) row = &n.r;
    if (!row) return {};
    std::string best;
    float bd = std::numeric_limits<float>::max();
    for (const auto& [id, n] : nodes_) {   // of that row, the one nearest sideways
        if (id == from || !n.enabled || !reachable(n) || n.group != fi->second.group || !beyond(n.r)) continue;
        if (n.r.cy() < row->y || n.r.cy() > row->y + row->h) continue;
        const float gap = std::max({n.r.x - (c.x + c.w), c.x - (n.r.x + n.r.w), 0.f}) * 1000.f + std::fabs(n.r.cx() - c.cx());
        if (gap < bd) { bd = gap; best = id; }
    }
    return best;
}

std::string NavGraph::next_in_group(Dir d) const {
    auto fi = nodes_.find(focused_);
    if (fi == nodes_.end()) return {};
    if (auto lk = fi->second.links.find(static_cast<int>(d)); lk != fi->second.links.end()) return lk->second;
    if (d == Dir::Up || d == Dir::Down) return next_row(focused_, d);
    const Rect& c = fi->second.r;
    std::string best;
    float bd = std::numeric_limits<float>::max();
    for (const auto& [id, n] : nodes_) {
        if (id == focused_ || !n.enabled || !reachable(n) || n.group != fi->second.group) continue;
        if (!(n.r.y < c.y + c.h && n.r.y + n.r.h > c.y)) continue;
        const float dx = d == Dir::Right ? n.r.cx() - c.cx() : c.cx() - n.r.cx();
        if (dx > 0.5f && dx < bd) { bd = dx; best = id; }
    }
    return best;
}

std::string NavGraph::wrap_target(const std::string& from, Dir d) const {
    auto fi = nodes_.find(from);
    if (fi == nodes_.end()) return {};
    std::string best;
    const Node* bn = nullptr;
    for (const auto& [id, n] : nodes_) {
        if (n.group != fi->second.group || !n.enabled || !reachable(n)) continue;
        bool better = !bn || (d == Dir::Down ? n.r.cy() < bn->r.cy() : n.r.cy() > bn->r.cy());
        if (better) { bn = &n; best = id; }
    }
    return best;
}

bool NavGraph::move(Dir d) {
    auto fi = nodes_.find(focused_);
    if (fi == nodes_.end()) {
        // Nothing focused yet: any direction focuses the modal's / default group's first node.
        if (!modals_.empty()) return focus_first(modals_.back().group);
        for (const auto& [g, n] : defaults_)
            if (focus(n)) return true;
        return false;
    }
    const Node& cur = fi->second;
    auto lk = cur.links.find(static_cast<int>(d));
    if (lk != cur.links.end()) {
        if (lk->second.empty()) return false;  // explicitly blocked
        return lk->second != focused_ && focus(lk->second);
    }
    std::string target;
    const auto own = groups_.find(cur.group);
    if ((d == Dir::Up || d == Dir::Down) && own != groups_.end() && own->second.walk_rows) target = next_row(focused_, d);
    else if ((d == Dir::Up || d == Dir::Down) && own != groups_.end() && own->second.own_first) target = best_in(focused_, d, true);
    if (target.empty() && d == Dir::Down && own != groups_.end() && own->second.confine_down) return false;
    if (target.empty()) target = best_in(focused_, d, false);
    if (target.empty()) {
        auto g = groups_.find(cur.group);
        if ((d == Dir::Up || d == Dir::Down) && g != groups_.end() && g->second.wrap_vertical) target = wrap_target(focused_, d);
        if (target.empty() || target == focused_) return false;
    }
    // Entering another group that remembers its position: go there instead of the geometric nearest.
    const std::string& tg = nodes_.at(target).group;
    if (tg != cur.group) {
        auto g = groups_.find(tg);
        if (g != groups_.end() && g->second.remember) {
            auto m = memory_.find(tg);
            if (m != memory_.end()) {
                auto mn = nodes_.find(m->second);
                if (mn != nodes_.end() && mn->second.enabled) target = m->second;
            }
        }
    }
    return focus(target);
}

void NavGraph::push_modal(const std::string& group, const std::string& focus_node) {
    modals_.push_back({group, focused_});
    if (!focus_node.empty() && focus(focus_node)) return;
    auto m = memory_.find(group);
    if (m != memory_.end() && focus(m->second)) return;
    focus_first(group);
}

bool NavGraph::pop_modal() {
    if (modals_.empty()) return false;
    std::string restore = modals_.back().restore;
    modals_.pop_back();
    if (!restore.empty()) focus(restore);
    return true;
}

}  // namespace desmm::ui
