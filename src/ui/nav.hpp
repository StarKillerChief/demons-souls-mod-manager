// SPDX-License-Identifier: MIT
// Focus / navigation graph for the player UI (ADR 0003 section 6.2), independent of RmlUi so it is unit tested
// headlessly. The UI layer feeds it the rectangles of focusable elements each time layout changes and applies the
// resulting focus to the DOM.
//
// Model (same idea as Dusklight's nav_group, written from scratch):
//   * nodes live in groups; default movement is spatial (nearest node in the pressed direction);
//   * explicit links override spatial movement ("" blocks it);
//   * a group may remember its last focused node, so entering it from another group returns there;
//   * a group may wrap vertically (end of list jumps to the other end);
//   * a modal group traps focus: only its nodes can be reached until it is popped, and popping restores the
//     focus the screen had before.
#pragma once

#include <map>
#include <string>
#include <vector>

namespace desmm::ui {

struct Rect {
    float x = 0, y = 0, w = 0, h = 0;
    float cx() const { return x + w * 0.5f; }
    float cy() const { return y + h * 0.5f; }
};

enum class Dir { Up, Down, Left, Right };

struct GroupOptions {
    bool remember = false;       ///< entering the group from outside returns to its last focused node
    bool wrap_vertical = false;  ///< Down at the last node goes to the first, Up at the first goes to the last
    bool no_side_entry = false;  ///< Left / Right from another group never land here (the footer: only Down reaches it)
    bool own_first = false;      ///< Up / Down stay in the group while it has a node that way (a scrolled list behind a fixed foot)
    bool walk_rows = false;      ///< Up / Down go to the next row of the group, wherever in that row its nodes are (a panel of mixed buttons)
    bool confine_down = false;   ///< Down never leaves the group (a panel, a list): the pages's panels are changed with Left / Right
    bool no_dir_entry = false;   ///< no direction reaches the group from outside, only an explicit link (the footer: its things have buttons of their own)
};

class NavGraph {
public:
    // --- structure (rebuilt whenever layout changes; focus and group memory survive by id) ---
    void begin_rebuild();
    void add_group(const std::string& id, GroupOptions opt = {});
    void add_node(const std::string& id, const std::string& group, Rect r, bool enabled = true);
    void link(const std::string& from, Dir d, const std::string& to);  ///< to == "" blocks the direction
    /// The node moved (its box was scrolled): where it is now, without a rebuild.
    void set_rect(const std::string& id, Rect r);
    /// Entering the group is by position again (its contents were replaced).
    void forget(const std::string& group) { memory_.erase(group); }
    /// Finishes the rebuild. If the focused node vanished, focus moves to the node nearest to where it was (or the
    /// default of its group), so a list that is rebuilt never loses focus.
    void end_rebuild();

    // --- focus ---
    const std::string& focused() const { return focused_; }
    bool focus(const std::string& id);              ///< false if unknown or disabled
    void clear_focus() { focused_.clear(); }
    bool focus_first(const std::string& group);     ///< first enabled node in reading order (top, then left)
    void set_default(const std::string& group, const std::string& node) { defaults_[group] = node; }
    /// Returns true if focus changed.
    bool move(Dir d);

    // --- modal ---
    void push_modal(const std::string& group, const std::string& focus_node = "");
    bool pop_modal();  ///< restores the focus that was active when the modal was pushed
    bool in_modal() const { return !modals_.empty(); }
    const std::string& modal_group() const;

    /// The next node in that direction inside the focused node's own group: a link, the same row (Left / Right) or the next one (Up / Down). "" = none.
    std::string next_in_group(Dir d) const;

    // --- queries (tests, UI) ---
    bool has_node(const std::string& id) const { return nodes_.count(id) != 0; }
    std::string group_of(const std::string& id) const;
    const std::string& last_in_group(const std::string& group) const;

private:
    struct Node {
        std::string group;
        Rect r;
        bool enabled = true;
        std::map<int, std::string> links;
    };
    bool reachable(const Node& n) const;
    std::string best_in(const std::string& from, Dir d, bool same_group_only) const;
    std::string next_row(const std::string& from, Dir d) const;
    std::string wrap_target(const std::string& from, Dir d) const;

    std::map<std::string, Node> nodes_;
    std::map<std::string, GroupOptions> groups_;
    std::map<std::string, std::string> defaults_;
    std::map<std::string, std::string> memory_;  ///< last focused node per group
    std::string focused_;
    Rect focused_rect_;
    struct Modal { std::string group; std::string restore; };
    std::vector<Modal> modals_;
    std::string empty_;
};

}  // namespace desmm::ui
