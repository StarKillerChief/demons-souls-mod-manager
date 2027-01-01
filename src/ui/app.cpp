// SPDX-License-Identifier: MIT
#include "ui/app.hpp"
#include "ui/compat_ui.hpp"
#include "desmm/version.hpp"
#include "ui/views_catalog.hpp"
#include "ui/views_detail.hpp"
#include "ui/views_updates.hpp"
#include "ui/views_random.hpp"

#include <RmlUi/Core.h>
#include <RmlUi/Core/Elements/ElementFormControl.h>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <iterator>
#include "desmm/util.hpp"
#include <cstdlib>
#include <ctime>
#include <set>
#include <ctime>
#include <cstdio>

namespace desmm::ui {

// --- main queue and worker ------------------------------------------------------------------------------------------

void MainQueue::push(std::function<void()> fn) {
    {
        std::lock_guard<std::mutex> l(mu_);
        q_.push_back(std::move(fn));
    }
    if (on_push) on_push();
}

int MainQueue::drain() {
    int n = 0;
    for (;;) {
        std::function<void()> fn;
        {
            std::lock_guard<std::mutex> l(mu_);
            if (q_.empty()) break;
            fn = std::move(q_.front());
            q_.pop_front();
        }
        fn();
        ++n;
    }
    return n;
}

bool MainQueue::empty() {
    std::lock_guard<std::mutex> l(mu_);
    return q_.empty();
}

Worker::Worker(bool sync, bool drop_waiting) : sync_(sync), drop_waiting_(drop_waiting) {
    if (!sync_) th_ = std::thread([this] { loop(); });
}

Worker::~Worker() {
    {
        std::lock_guard<std::mutex> l(mu_);
        stop_ = true;
        if (drop_waiting_) q_.clear();
    }
    cv_.notify_all();
    if (th_.joinable()) th_.join();
}

void Worker::submit(std::function<void()> fn) {
    if (sync_) {
        fn();
        return;
    }
    {
        std::lock_guard<std::mutex> l(mu_);
        q_.push_back(std::move(fn));
    }
    cv_.notify_one();
}

void Worker::loop() {
    for (;;) {
        std::function<void()> fn;
        {
            std::unique_lock<std::mutex> l(mu_);
            cv_.wait(l, [&] { return stop_ || !q_.empty(); });
            if (q_.empty()) return;   // stop requested and nothing left
            fn = std::move(q_.front());
            q_.pop_front();
        }
        fn();
    }
}

// --- the event listener ---------------------------------------------------------------------------------------------

class ActionListener final : public Rml::EventListener {
public:
    explicit ActionListener(App* a) : app_(a) {}
    void ProcessEvent(Rml::Event& ev) override {
        if (ev.GetId() == Rml::EventId::Click) {
            if (app_->suppress_click_) {
                app_->suppress_click_ = false;
                return;
            }
            for (Rml::Element* e = ev.GetTargetElement(); e; e = e->GetParentNode()) {
                if (e->HasAttribute("data-act")) {
                    // Take a copy: dispatching rebuilds the document and destroys this element.
                    const std::string act = e->GetAttribute<Rml::String>("data-act", "");
                    app_->dispatch(act);
                    return;
                }
            }
        } else if (ev.GetId() == Rml::EventId::Blur) {
            Rml::Element* t = ev.GetTargetElement();
            if (t && t->GetId() == "note-input") app_->commit_note();
        } else if (ev.GetId() == Rml::EventId::Change) {
            Rml::Element* t = ev.GetTargetElement();
            if (t && t->GetId() == "q") app_->on_search_changed();
            else if (t && t->GetId() == "cq") app_->on_coll_search_changed();
        }
    }

private:
    App* app_;
};

// --- construction ---------------------------------------------------------------------------------------------------

App::App(Backend& backend, Localizer& loc, AppSettings settings, Platform platform, bool sync_worker)
    : be_(backend), loc_(loc), settings_(std::move(settings)), plat_(std::move(platform)), worker_(sync_worker), net_(sync_worker, true), pics_(sync_worker, true), signin_(sync_worker, true) {
    state_.lang = settings_.lang;
    state_.play_ask = settings_.play_ask;
    state_.fog_paused = settings_.fog_paused;
    for (const std::string& line : settings_.favs)
        if (CatalogRow r = favorite_from_line(line); !r.id.empty()) state_.ex.fav_rows.push_back(std::move(r));
    snapshot_mode_ = sync_worker;   // the snapshot driver uses the synchronous worker: its pictures hold the fog still
    main_.on_push = [this] {
        if (plat_.wake) plat_.wake();
    };
}

App::~App() {
    *abort_ = true;
    if (signin_cancel_) *signin_cancel_ = true;
    if (flow_) flow_->abort();
    detach();
}

void App::detach() {
    if (ctx_ && doc_ && listener_) {
        doc_->RemoveEventListener(Rml::EventId::Click, listener_.get());
        doc_->RemoveEventListener(Rml::EventId::Blur, listener_.get(), true);
        doc_->RemoveEventListener(Rml::EventId::Change, listener_.get(), true);
    }
    doc_ = nullptr;
    ctx_ = nullptr;
    nav_elements_.clear();
}

bool App::attach(Rml::Context* ctx, const std::string& ui_dir) {
    ctx_ = ctx;
    assets_dir_ = ui_dir.substr(0, ui_dir.find_last_of("/\\"));
    doc_ = ctx->LoadDocument(ui_dir + "/main.rml");
    if (!doc_) return false;
    listener_ = std::make_unique<ActionListener>(this);
    doc_->AddEventListener(Rml::EventId::Click, listener_.get());
    doc_->AddEventListener(Rml::EventId::Blur, listener_.get(), true);
    doc_->AddEventListener(Rml::EventId::Change, listener_.get(), true);
    doc_->Show();
    apply_fog();
    return true;
}

Rml::Element* App::element(const char* id) const { return doc_ ? doc_->GetElementById(id) : nullptr; }

void App::set_inner(Rml::Element* e, const std::string& rml) {
    if (e) e->SetInnerRML(rml);
}

void App::set_art_present(bool p) {
    if (state_.art_present == p) return;
    state_.art_present = p;
    dirty_ = true;
    if (doc_) set_inner(element("brand"), view_brand(state_, loc_));
}

void App::apply_fog() {
    // the fog itself is drawn by the window under the interface (BackdropPainter); this only repaints the About switch
    dirty_ = true;
}

bool App::fog_running() const { return !state_.fog_paused && !state_.reduce_motion && window_active_ && !snapshot_mode_; }

void App::set_window_active(bool active) {
    if (window_active_ == active) return;
    window_active_ = active;
    apply_fog();
    if (active) look_at_folder();   // back from Explorer, maybe with a folder deleted or added
}

void App::set_live_motion(bool live) {
    snapshot_mode_ = !live;
    apply_fog();
}

void App::set_reduce_motion(bool reduce) {
    if (state_.reduce_motion == reduce) return;
    state_.reduce_motion = reduce;
    apply_fog();
}

// --- regions --------------------------------------------------------------------------------------------------------

void App::rebuild() { rebuild_regions(true); }

void App::rebuild_regions(bool keep_scroll) {
    if (!doc_) return;
    float list_top = 0, side_top = 0;
    if (keep_scroll) {
        if (auto* e = element("listscroll")) list_top = e->GetScrollTop();
        if (auto* e = element("sidescroll")) side_top = e->GetScrollTop();
    }
    std::string text_value;
    if (auto* t = element("modal-input")) {
        if (auto* fc = rmlui_dynamic_cast<Rml::ElementFormControl*>(t)) text_value = fc->GetValue();
        if (!text_value.empty()) state_.modal.input = text_value;
    }
    if (auto* t = element("wtitle")) set_inner(t, view_titlebar_title(loc_));
    set_inner(element("brand"), view_brand(state_, loc_));
    set_inner(element("gamepill"), view_gamepill(state_, loc_));
    set_inner(element("navhost"), view_nav(state_, loc_));
    set_inner(element("play"), view_play(state_, loc_));
    set_inner(element("screen"), view_screen(state_, loc_));
    set_inner(element("tray"), view_tray(state_, loc_));
    if (auto* t = element("tray")) t->SetClass("show", !state_.jobs.empty());
    set_inner(element("foot"), view_foot(state_, loc_));
    const std::string modal = view_modal(state_, loc_);
    set_inner(element("modal"), modal);
    if (auto* t = element("scrim")) t->SetClass("show", !modal.empty());
    if (auto* t = element("modal")) {
        const ModalKind mk = state_.modal.kind;
        t->SetClass("wide", mk == ModalKind::Randomizer);
        t->SetClass("nxc", mk == ModalKind::NexusLogin && !state_.nexus.signed_in);
        t->SetClass("req", mk == ModalKind::Needs || mk == ModalKind::CollectionNeeds || mk == ModalKind::Requirements || mk == ModalKind::Queue || mk == ModalKind::QueueManual);
        t->SetClass("rnd", mk == ModalKind::Randomizer || mk == ModalKind::RandoDone || mk == ModalKind::RandoSpoiler);
    }
    const std::string drop = view_drop(state_, loc_);
    set_inner(element("drop"), drop);
    set_inner(element("toastbox"), view_toast(state_, loc_));
    if (auto* t = element("drop")) t->SetClass("show", !drop.empty());
    if (auto* t = element("win")) t->SetClass("pad", state_.prompt != "kbm");
    if (state_.osk.open || state_.viewer.open) render_overlays();

    fit_height();
    if (ctx_) ctx_->Update();   // layout, so the scroll offsets and the nav rectangles are right
    fit_description();
    if (keep_scroll) {
        if (auto* e = element("listscroll")) e->SetScrollTop(list_top);
        if (auto* e = element("sidescroll")) e->SetScrollTop(side_top);
        if (ctx_) ctx_->Update();
    }
    rebuild_nav();
    refresh_ctx();
    dirty_ = true;
    if (follow_in_ > 0) return;   // the ring is walking down the list: ask for nothing yet
    req_fetch_selected();
    fetch_shown_media();
    fetch_shown_page();
    fetch_missing_covers();
}

/// "Read more" is there only when the text really goes on: measured, because it depends on the width of the panel.
void App::fit_description() {
    Rml::ElementList text, link;
    if (!doc_) return;
    doc_->GetElementsByClassName(text, "pdesc");
    doc_->GetElementsByClassName(link, "dmore");
    if (text.empty() || link.empty()) return;
    const bool open = text[0]->IsClassSet("open");
    if (open) {   // how tall would it be closed?
        text[0]->SetClass("open", false);
        ctx_->Update();
    }
    const bool more = text[0]->GetScrollHeight() > text[0]->GetClientHeight() * 1.25f;   // a third line, not the rounding of two
    if (open || !more) text[0]->SetClass("open", true);
    if (!more) {
        Rml::Element* row = link[0]->GetParentNode();
        row->RemoveChild(link[0]);
        if (!row->HasChildNodes()) row->SetProperty("display", "none");
    }
    ctx_->Update();
}

// --- the header always fits ---------------------------------------------------------------------------------------------
//
// The header (tabs, the key hints, "install from this computer", the Nexus account, Play) used to be squeezed by media queries on the window
// width. Its real width also depends on the text (a long Nexus name, a longer translation), so it is now measured: after every layout the
// pieces' real boxes are checked and the header goes one step tighter until nothing overflows, overlaps or spills its text out of its own box.
// Steps (classes hl1..hl5 on #win, cumulative; see the end of mm.rcss): 1 key hints go (the prompt bar shows them), the title plate gets narrower;
// 2 the plate goes; 3 "install from this computer" keeps its icon; 4 tabs and chips tighten; 5 the Nexus chip shows only its name.

/// Laid out now: neither it nor an ancestor is display:none (a hidden element keeps its last box, which would fool the measurements).
static bool laid_out(Rml::Element* e) {
    for (; e; e = e->GetParentNode())
        if (e->GetComputedValues().display() == Rml::Style::Display::None) return false;
    return true;
}

bool App::header_fits() const {
    Rml::Element* host = element("navhost");
    if (!host) return true;
    Rml::Element* nav = host->GetFirstChild();
    if (!nav) return true;
    const float host_left = host->GetAbsoluteLeft(), host_right = host_left + host->GetClientWidth();
    float prev_right = -1e9f;
    for (int i = 0; i < nav->GetNumChildren(); ++i) {
        Rml::Element* c = nav->GetChild(i);
        if (!laid_out(c) || c->GetOffsetWidth() <= 0.5f || c->IsClassSet("sp")) continue;
        const float l = c->GetAbsoluteLeft(), r = l + c->GetOffsetWidth();
        if (l < host_left - 0.5f || r > host_right + 0.5f) return false;   // runs out of the host (the host clips it)
        if (l < prev_right - 0.5f) return false;                           // sits on its neighbour
        prev_right = r;
    }
    // text that is wider than its own box (a key hint); the tabs and chips have children that stick out on purpose (badge, dashed frame), and a
    // text that spilled out of a tab would sit on its neighbour, which the check above already catches
    Rml::ElementList boxes;
    host->QuerySelectorAll(boxes, ".kc");
    for (Rml::Element* b : boxes) {
        if (!laid_out(b) || b->GetOffsetWidth() <= 0.5f) continue;
        if (b->GetScrollWidth() > b->GetClientWidth() + 1.5f) return false;
    }
    Rml::Element* play = element("play");
    Rml::Element* hero = element("hero");
    if (play && hero && play->GetOffsetWidth() > 0.5f && play->GetAbsoluteLeft() + play->GetOffsetWidth() > hero->GetAbsoluteLeft() + hero->GetOffsetWidth() + 0.5f) return false;
    return true;
}

void App::fit_header() {
    Rml::Element* win = element("win");
    if (!win || !ctx_) return;
    static const char* const kLevels[] = {"hl1", "hl2", "hl3", "hl4", "hl5"};
    int level = 0;
    for (;; ++level) {
        for (int i = 0; i < 5; ++i) win->SetClass(kLevels[i], i < level);
        ctx_->Update();
        if (header_fits() || level >= 5) break;
    }
    header_level_ = level;
}

// The prompt bar always fits too: key hints, verbs and links no longer shrink (a shrunk key cap pushed its letters against the right edge and
// glued the verbs to the next cap), so when the bar is too wide it goes one step tighter: fl1 closer spacing, fl2 the "from this computer" hint
// goes (the header button does the same), fl3 smaller type, fl4 the "open the mods folder" link goes.
void App::set_maximized(bool on) {
    if (Rml::Element* b = element("bmax")) b->SetClass("two", on);
}

bool App::footer_fits() const {
    Rml::Element* foot = element("foot");
    if (!foot) return true;
    const float left = foot->GetAbsoluteLeft(), right = left + foot->GetClientWidth();
    float prev_right = -1e9f;
    bool in_prompts = false;
    std::function<bool(Rml::Element*)> walk = [&](Rml::Element* group) {
        for (int i = 0; i < group->GetNumChildren(); ++i) {
            Rml::Element* c = group->GetChild(i);
            if (!laid_out(c) || c->GetOffsetWidth() <= 0.5f || c->IsClassSet("sp")) continue;
            if (c->IsClassSet("prompts")) {
                in_prompts = true;
                if (!walk(c)) return false;
                in_prompts = false;
                continue;
            }
            const float l = c->GetAbsoluteLeft(), r = l + c->GetOffsetWidth();
            if (l < left - 0.5f || r > right + 0.5f) return false;
            if (l < prev_right + (in_prompts ? -0.5f : 12.f)) return false;   // the links keep a clear gap from the prompts and from each other
            prev_right = r;
        }
        return true;
    };
    return walk(foot);
}

void App::fit_footer() {
    Rml::Element* win = element("win");
    if (!win || !ctx_) return;
    static const char* const kLevels[] = {"fl1", "fl2", "fl3", "fl4"};
    int level = 0;
    for (;; ++level) {
        for (int i = 0; i < 4; ++i) win->SetClass(kLevels[i], i < level);
        ctx_->Update();
        if (footer_fits() || level >= 4) break;
    }
    footer_level_ = level;
}

void App::rebuild_nav() {
    if (!doc_) return;
    fit_height();
    fit_header();
    fit_footer();
    nav_elements_.clear();
    nav_order_.clear();
    nav_.begin_rebuild();
    Rml::ElementList els;
    doc_->QuerySelectorAll(els, "[data-nav]");
    std::map<std::string, int> seen;
    std::set<std::string> groups;
    for (Rml::Element* e : els) {
        const std::string group = e->GetAttribute<Rml::String>("data-nav", "main");
        if (!groups.count(group)) {
            GroupOptions o;
            o.remember = group == "list" || group == "cards";
            o.own_first = group == "list" || group == "cards";   // a card scrolled out of sight is still the one above, not the filter that looks nearer
            o.walk_rows = group == "side";
            o.confine_down = group == "side" || group == "list" || group == "cards";
            o.no_dir_entry = group == "foot";   // everything there has a button of its own (or Tab, on a keyboard)
            nav_.add_group(group, o);
            groups.insert(group);
        }
        std::string key = e->GetAttribute<Rml::String>("data-key", "");
        if (key.empty()) key = group + "|" + e->GetAttribute<Rml::String>("data-act", e->GetTagName());
        const int n = seen[key]++;
        if (n) key += "#" + std::to_string(n);
        e->SetAttribute("data-id", key);
        const Rml::Vector2f off = e->GetAbsoluteOffset(Rml::BoxArea::Border);
        const Rml::Vector2f size = e->GetBox().GetSize(Rml::BoxArea::Border);
        // The modal (when open) is the only reachable group; the rest are left out of the graph.
        nav_.add_node(key, group, Rect{off.x, off.y, size.x, size.y}, size.x > 0 && size.y > 0 && laid_out(e));   // a hidden element keeps the size it had
        nav_elements_[key] = e;
        nav_order_.push_back(key);
    }
    // data-chain: the elements sharing a chain name are linked Up / Down in document order, so a screen that stacks a list, a
    // button row and a bar can be walked with Down alone (the setup screen).
    {
        std::map<std::string, std::string> last_of;
        for (const std::string& id : nav_order_) {
            auto it = nav_elements_.find(id);
            if (it == nav_elements_.end()) continue;
            std::string chain = it->second->GetAttribute<Rml::String>("data-chain", "");
            if (chain.empty() && state_.screen == Screen::Explore && state_.modal.kind == ModalKind::None && id.rfind("side|", 0) == 0) chain = "explore-side";   // the panel reads top to bottom
            if (chain.empty() && state_.modal.kind != ModalKind::None && id.rfind("modal|", 0) == 0) chain = "modal";   // a dialog reads top to bottom: Down always reaches the buttons
            if (chain.empty()) continue;
            auto prev = last_of.find(chain);
            if (prev != last_of.end()) {
                nav_.link(prev->second, Dir::Down, id);
                nav_.link(id, Dir::Up, prev->second);
            }
            last_of[chain] = id;
        }
    }
    // Explore: Down from the picture is the first thing to install; the author's links are between them, on the way up
    if (state_.screen == Screen::Explore && state_.modal.kind == ModalKind::None && nav_elements_.count("side|photo"))
        for (const std::string& id : nav_order_)
            if (id.rfind("side|nxf|", 0) == 0 || id.rfind("side|nxrec|", 0) == 0 || id.rfind("side|cinst", 0) == 0) {
                nav_.link("side|photo", Dir::Down, id);
                break;
            }
    // Explore: Down from a tab is the search field, the first thing of the page, also when the field is so wide that something else is nearer
    if (state_.screen == Screen::Explore && state_.modal.kind == ModalKind::None && nav_elements_.count("filters|input"))
        for (const auto& [id, e] : nav_elements_)
            if (id.rfind("tabs|", 0) == 0) nav_.link(id, Dir::Down, "filters|input");
    // Collections: the same field over the player's own mods, under the two tabs
    if (state_.screen == Screen::Collections && state_.modal.kind == ModalKind::None && nav_elements_.count("main|input")) {
        const auto cx = nav_elements_.find("main|cqclear");
        const bool x = cx != nav_elements_.end() && cx->second->GetBox().GetSize().x > 0;
        nav_.link("main|input", Dir::Right, x ? "main|cqclear" : "");
        if (x) nav_.link("main|cqclear", Dir::Left, "main|input");
    }
    // the X that empties the search sits inside the field: Right of the field is the X, Left of it the field, whatever is near
    if (auto x = nav_elements_.find("filters|qclear"); x != nav_elements_.end() && x->second->GetBox().GetSize().x > 0 && nav_elements_.count("filters|input")) {
        nav_.link("filters|input", Dir::Right, "filters|qclear");
        nav_.link("filters|qclear", Dir::Left, "filters|input");
        if (nav_elements_.count("filters|csort|popular")) nav_.link("filters|qclear", Dir::Right, "filters|csort|popular");
    } else if (nav_elements_.count("filters|input") && nav_elements_.count("filters|csort|popular")) {
        nav_.link("filters|input", Dir::Right, "filters|csort|popular");   // no X in an empty field: the order buttons are next to it
    }
    // Restore: the "create" button stands between the tabs and the list, also when the rows are so wide that a tab looks nearer
    if (nav_elements_.count("main|rpnew")) {
        for (const auto& [id, e] : nav_elements_)
            if (id.rfind("tabs|go|", 0) == 0) nav_.link(id, Dir::Down, "main|rpnew");
        nav_.link("main|rpnew", Dir::Right, "");
        // the list is two columns, "go back to this point" and the bin: Down from the button above is the first row's "go back"
        std::vector<int> rows;
        for (const auto& [id, e] : nav_elements_)
            if (id.rfind("list|rpgo|", 0) == 0) rows.push_back(std::atoi(id.c_str() + 10));
        std::sort(rows.begin(), rows.end());
        for (size_t i = 0; i < rows.size(); ++i) {
            const std::string go = "list|rpgo|" + std::to_string(rows[i]), bin = "list|rpdel|" + std::to_string(rows[i]);
            for (const std::string& id : {go, bin}) {
                const std::string kind = id == go ? "list|rpgo|" : "list|rpdel|";
                nav_.link(id, Dir::Up, i ? kind + std::to_string(rows[i - 1]) : std::string("main|rpnew"));
                nav_.link(id, Dir::Down, i + 1 < rows.size() ? kind + std::to_string(rows[i + 1]) : std::string());
            }
            nav_.link(go, Dir::Left, "");
            nav_.link(go, Dir::Right, bin);
            nav_.link(bin, Dir::Left, go);
            nav_.link(bin, Dir::Right, "");
        }
        if (!rows.empty()) nav_.link("main|rpnew", Dir::Down, "list|rpgo|" + std::to_string(rows.front()));
    }
    // Collections: Down from the page's two tabs is the first thing under them, and its row of buttons ends at the last one
    if (state_.screen == Screen::Collections && state_.modal.kind == ModalKind::None) {
        for (const char* to : {"crow|0", "main|ccopy|box", "main|cpaste|box", "main|go|lib"})
            if (nav_elements_.count(to)) {
                for (const char* tab : {"main|ctab|share", "main|ctab|install"}) nav_.link(tab, Dir::Down, to);
                nav_.link(to, Dir::Up, state_.coll.tab == "install" ? "main|ctab|install" : "main|ctab|share");
                break;
            }
        nav_.link("main|ctab|share", Dir::Left, "");
        nav_.link("main|ctab|share", Dir::Right, "main|ctab|install");
        nav_.link("main|ctab|install", Dir::Left, "main|ctab|share");
        nav_.link("main|ctab|install", Dir::Right, "");
        // the list: Down from its last mod is the page's main button, and Right of any mod too, so a long list never has to be walked to its end
        size_t rows = 0;
        while (nav_elements_.count("crow|" + std::to_string(rows))) ++rows;
        const std::string go = nav_elements_.count("main|cplango") ? "main|cplango" : nav_elements_.count("main|cshare") ? "main|cshare" : "";
        if (rows && !go.empty()) {
            for (size_t r = 0; r < rows; ++r) {
                const std::string n = std::to_string(r), page = "main|curlplan|" + n;
                nav_.link("crow|" + n, Dir::Left, "");
                nav_.link("crow|" + n, Dir::Right, nav_elements_.count(page) ? page : go);
                if (nav_elements_.count(page)) {
                    nav_.link(page, Dir::Left, "crow|" + n);
                    nav_.link(page, Dir::Right, go);
                }
            }
            const std::string last = "crow|" + std::to_string(rows - 1);
            nav_.link(last, Dir::Down, go);
            for (const std::string& b : {go, std::string("main|collclear")})
                if (nav_elements_.count(b)) nav_.link(b, Dir::Up, last);
            nav_.link(go, Dir::Left, last);
            nav_.link(go, Dir::Right, nav_elements_.count("main|collclear") ? "main|collclear" : "");
            if (nav_elements_.count("main|collclear")) nav_.link("main|collclear", Dir::Right, "");
        }
        if (nav_elements_.count("main|ccopy")) {
            nav_.link("main|ccopy|box", Dir::Down, "main|ccopy");
            nav_.link("main|cshare", Dir::Right, "");
        }
    }
    // The bar at the top and the one at the bottom are read sideways: Left and Right walk along the bar and stop at its ends. On a wide
    // window the gaps inside a bar are larger than the way to the filters or the panel, which would look nearer.
    {
        std::vector<std::pair<float, std::string>> bars[2];
        for (const auto& [id, e] : nav_elements_) {
            const std::string g = nav_.group_of(id);
            const int bar = g == "tabs" || g == "top" ? 0 : g == "foot" ? 1 : -1;
            if (bar >= 0 && laid_out(e) && e->GetBox().GetSize(Rml::BoxArea::Border).x > 0) bars[bar].emplace_back(e->GetAbsoluteOffset(Rml::BoxArea::Border).x, id);
        }
        for (auto& bar : bars) {
            std::sort(bar.begin(), bar.end());
            if (&bar == &bars[1] && state_.screen == Screen::Library && state_.modal.kind == ModalKind::None) {   // the list ends in the button of the card under it
                std::string last;
                for (const std::string& id : nav_order_)
                    if (id.rfind("row|", 0) == 0) {
                        nav_.link(id, Dir::Left, "");
                        last = id;
                    }
                if (!last.empty() && nav_elements_.count("main|openmods")) {
                    nav_.link(last, Dir::Down, "main|openmods");
                    nav_.link("main|openmods", Dir::Up, last);
                    nav_.link("main|openmods", Dir::Down, "");
                    const bool reload = nav_elements_.count("main|refreshlib") > 0;
                    nav_.link("main|openmods", Dir::Left, reload ? "main|refreshlib" : last);
                    if (reload) {
                        nav_.link("main|refreshlib", Dir::Up, last);
                        nav_.link("main|refreshlib", Dir::Left, last);
                        nav_.link("main|refreshlib", Dir::Down, "main|openmods");   // under it in a small window, beside it in a large one
                        nav_.link("main|refreshlib", Dir::Right, "main|openmods");
                    }
                }
            }
            for (size_t i = 0; i < bar.size(); ++i) {
                nav_.link(bar[i].second, Dir::Left, i ? bar[i - 1].second : std::string());
                nav_.link(bar[i].second, Dir::Right, i + 1 < bar.size() ? bar[i + 1].second : std::string());
            }
        }
    }
    nav_.end_rebuild();
    if (state_.modal.kind != ModalKind::None && !nav_.in_modal()) nav_.push_modal("modal");
    if (state_.modal.kind == ModalKind::None && nav_.in_modal()) nav_.pop_modal();
    // re-apply the focus ring
    if (kb_mode_ && !nav_.focused().empty()) focus_node(nav_.focused());
    if (panel_focus_pending_) focus_panel_when_ready();
    if (!focus_after_refresh_.empty() && !state_.jobs.size()) {
        const std::string id = focus_after_refresh_;
        focus_after_refresh_.clear();
        if (nav_.focus(id)) focus_node(id);
    }
    mark_active_panel();
}

bool App::test_focus_nav(const std::string& id) {
    if (!nav_.has_node(id)) return false;
    for (const char* box : {"listscroll", "sidescroll"})   // measured as on a screen just opened, whatever the probe looked at before
        if (Rml::Element* e = element(box)) e->SetScrollTop(0);
    for (const char* group : {"cards", "list", "filters"}) nav_.forget(group);
    kb_mode_ = true;
    focus_node(id);
    return nav_.focused() == id;
}

/// The panel that holds the focus gets the bright frame; the box the right stick scrolls gets the stick's hints on its scroll bar.
void App::mark_active_panel() {
    if (!doc_) return;
    Rml::Element* focus = nullptr;
    if (kb_mode_ && !kb_focus_.empty())
        if (auto it = nav_elements_.find(kb_focus_); it != nav_elements_.end()) focus = it->second;
    Rml::Element* panel = nullptr;
    for (Rml::Element* e = focus; e && !panel; e = e->GetParentNode())
        if (e->IsClassSet("pane") || e->IsClassSet("side")) panel = e;
    Rml::Element* sc = kb_mode_ && state_.prompt != "kbm" ? stick_scroller() : nullptr;
    Rml::ElementList marked;
    doc_->QuerySelectorAll(marked, ".pane, .side");
    for (Rml::Element* e : marked) e->SetClass("act", e == panel);
    marked.clear();
    doc_->QuerySelectorAll(marked, ".clist");
    for (Rml::Element* e : marked) e->SetClass("act", focus && e->Contains(focus));
    marked.clear();
    doc_->QuerySelectorAll(marked, ".stkon");
    for (Rml::Element* e : marked)
        if (e != sc) e->SetClass("stkon", false);
    if (sc) sc->SetClass("stkon", true);
}

// Explore, keyboard / controller: A on a card moves the focus into the side panel, onto the first thing to install, once the
// panel has its files. B (handle_ui_action) brings it back to the card.
void App::focus_panel_when_ready() {
    if (state_.screen != Screen::Explore || state_.modal.kind != ModalKind::None) {
        panel_focus_pending_ = false;
        return;
    }
    const CatalogRow* r = find_catalog_row(state_.ex, state_.ex.sel);
    if (!r) {
        panel_focus_pending_ = false;
        return;
    }
    if (nav_.has_node("side|photo") && nav_.focus("side|photo")) {   // the pictures first; Down goes on to Install
        panel_focus_pending_ = false;
        return focus_node("side|photo");
    }
    if (r->from_nexus() && !r->detail_loaded && r->files_note.empty()) return;   // no picture: wait for the files
    panel_focus_pending_ = false;
    for (const char* prefix : {"side|nxf|", "side|nxrec|", "side|cinstgo|", "side|"})
        for (const std::string& id : nav_order_)
            if (id.rfind(prefix, 0) == 0 && nav_.focus(id)) {
                focus_node(id);
                return;
            }
}

void App::focus_node(const std::string& id) {
    clear_kb_focus();
    auto it = nav_elements_.find(id);
    if (it == nav_elements_.end()) return;
    nav_.focus(id);
    kb_focus_ = id;
    it->second->SetClass("kb", true);
    if (Rml::Element* fb = element("fbox")) fb->SetClass("on", id.rfind("filters|", 0) == 0);
    it->second->ScrollIntoView(Rml::ScrollIntoViewOptions(Rml::ScrollAlignment::Nearest, Rml::ScrollAlignment::Nearest));
    scroll_to_edges(it->second);
    refresh_ctx(it->second);
    if (const bool photo = id == "side|photo"; photo != state_.photo_focus) {
        state_.photo_focus = photo;
        refresh_prompts();
    }
    if (state_.screen == Screen::Restore && (id.rfind("list|rpgo|", 0) == 0 || id.rfind("list|rpdel|", 0) == 0)) {   // the panel follows: only one row is ever lit
        const std::string act = it->second->GetAttribute<Rml::String>("data-act", "");
        const int at = std::atoi(act.substr(act.find('|') + 1).c_str());
        if (at != state_.rsel) return do_action("rsel|" + std::to_string(at));
    }
    if (!test_hold_panel && state_.screen == Screen::Library && state_.modal.kind == ModalKind::None && id.rfind("row|", 0) == 0 && id.substr(4) != state_.sel) return follow_row(id.substr(4));
    mark_active_panel();
    dirty_ = true;
}

// "Nearest" only brings the focused element into view, so the title above the first button of a panel stays cut off. The first
// focusable thing of a scrolling box shows the very top of it, the last one the very bottom (the mouse wheel reaches both).
void App::scroll_to_edges(Rml::Element* el) {
    Rml::Element* sc = el ? el->GetParentNode() : nullptr;
    while (sc && !(sc->GetScrollHeight() > sc->GetClientHeight() + 1 && sc->GetClientHeight() > 0 && sc->GetTagName() != "body" && sc->GetId() != "win")) sc = sc->GetParentNode();
    if (!sc) return;
    const float y = el->GetAbsoluteOffset(Rml::BoxArea::Border).y;
    bool first = true, last = true;
    for (const auto& [id, e] : nav_elements_) {
        if (e == el || !sc->Contains(e)) continue;
        const float ey = e->GetAbsoluteOffset(Rml::BoxArea::Border).y;
        if (ey < y - 0.5f) first = false;
        if (ey > y + 0.5f) last = false;
    }
    if (first) return sc->SetScrollTop(0);
    // whole, with a little air: "nearest" may leave the edge of a button a few pixels outside, and the bottom may lie past the last one
    const float air = 6.f * (ctx_ ? ctx_->GetDensityIndependentPixelRatio() : 1.f), h = el->GetBox().GetSize(Rml::BoxArea::Border).y;
    const float top = y - sc->GetAbsoluteOffset(Rml::BoxArea::Padding).y, below = top + h - sc->GetClientHeight();
    const bool fits = h + 2 * air <= sc->GetClientHeight();
    if (last) sc->SetScrollTop(std::min(sc->GetScrollHeight() - sc->GetClientHeight(), fits ? sc->GetScrollTop() + top - air : 1e9f));
    else if (fits && top < air) sc->SetScrollTop(sc->GetScrollTop() + top - air);
    else if (fits && below > -air) sc->SetScrollTop(sc->GetScrollTop() + below + air);
}

// --- the context line and the prompt glyphs ------------------------------------------------------------------------------

std::string App::hint_for(Rml::Element* e) const {
    for (; e; e = e->GetParentNode()) {
        if (e->HasAttribute("data-hint")) return e->GetAttribute<Rml::String>("data-hint", "");
        const std::string act = e->GetAttribute<Rml::String>("data-act", "");
        if (act.empty()) continue;
        const auto bar = act.find('|');
        const std::string verb = act.substr(0, bar);
        if (bar != std::string::npos) {
            const auto bar2 = act.find('|', bar + 1);
            const std::string key = "hint." + verb + "." + act.substr(bar + 1, bar2 == std::string::npos ? std::string::npos : bar2 - bar - 1);
            if (loc_.has(key)) return loc_.tr(key);
        }
        if (loc_.has("hint." + verb)) return loc_.tr("hint." + verb);
    }
    return {};
}

void App::refresh_ctx(Rml::Element* hover) {
    if (!doc_) return;
    Rml::Element* e = hover;
    if (!e && kb_mode_ && !kb_focus_.empty()) {
        auto it = nav_elements_.find(kb_focus_);
        if (it != nav_elements_.end()) e = it->second;
    }
    // a window on top: the line belongs to the page behind it, which is not changing (the owner, 27/12)
    const bool covered = state_.modal.kind != ModalKind::None;
    if (covered && !ctx_text_.empty() && ctx_lang_ == state_.lang) return fit_ctx();
    std::string text = covered ? std::string() : hint_for(e);
    if (text.empty()) {
        const char* key = "ctx.lib";
        switch (state_.screen) {
            case Screen::Setup: key = "ctx.setup"; break;
            case Screen::Library: key = "ctx.lib"; break;
            case Screen::Explore: key = "ctx.explore"; break;
            case Screen::Collections: key = state_.coll.tab == "install" ? "ctx.coll.install" : "ctx.coll.share"; break;
            case Screen::Restore: key = "ctx.restore"; break;
        }
        text = loc_.tr(key);
    }
    ctx_lang_ = state_.lang;
    if (text == ctx_text_) {
        fit_ctx();
        return;
    }
    ctx_text_ = text;
    set_inner(element("ctxtext"), html_escape(text));
    fit_ctx();
    dirty_ = true;
}

void App::fit_height() {
    Rml::Element* win = element("win");
    if (!win || !ctx_) return;
    const float ratio = ctx_->GetDensityIndependentPixelRatio();
    win->SetClass("mid", ratio > 0 && float(ctx_->GetDimensions().y) / ratio < 860.f);   // the first page is set tighter, so it fits without a scroll bar
    win->SetClass("short", ratio > 0 && float(ctx_->GetDimensions().y) / ratio < 760.f);
    win->SetClass("snug", ratio > 0 && float(ctx_->GetDimensions().x) / ratio < 1400.f);   // Explore's filters stay on one line
    win->SetClass("narrow", ratio > 0 && float(ctx_->GetDimensions().x) / ratio < 1300.f);
    win->SetClass("tiny", ratio > 0 && float(ctx_->GetDimensions().x) / ratio < 1160.f);
}

// The line under the header: the versions (or their update buttons) are never cut. The profile name goes first, then the caption when it
// would not fit whole.
void App::fit_ctx() {
    Rml::Element* win = element("win");
    Rml::Element* text = element("ctxtext");
    if (!win || !text || !ctx_) return;
    win->SetClass("un1", false);
    win->SetClass("un3", false);
    auto cut = [&] {
        ctx_->Update();
        return text->GetScrollWidth() > text->GetClientWidth() + 1.f;
    };
    if (!cut()) return;
    win->SetClass("un1", true);
    if (cut()) win->SetClass("un3", true);
}

void App::sync_prompt_style() {
    const DeviceTracker& t = router_.tracker();
    std::string style = "kbm";
    if (t.device() == Device::Controller) style = (t.family() == PadFamily::Xbox || t.family() == PadFamily::Nintendo) ? "xbox" : "ps";
    prompt_gen_ = t.generation();
    const bool options = t.family() == PadFamily::PS4 || t.family() == PadFamily::PS5;
    if (style == state_.prompt && options == state_.pad_options) return;
    state_.pad_options = options;
    state_.prompt = style;
    rebuild_regions();
}

void App::clear_kb_focus() {
    if (!kb_focus_.empty()) {
        auto it = nav_elements_.find(kb_focus_);
        if (it != nav_elements_.end()) it->second->SetClass("kb", false);
        if (Rml::Element* fb = element("fbox")) fb->SetClass("on", false);
    }
    kb_focus_.clear();
    mark_active_panel();
}

// --- startup --------------------------------------------------------------------------------------------------------

void App::after_setup_info(const SetupInfo& si) {
    state_.setup = si;
    state_.setup_checked = true;
    state_.program_version = si.version;
}

void App::start() {
    if (!loc_.set_language(settings_.lang)) loc_.set_language("pt-BR");
    state_.lang = loc_.language();
    load_thumb_index();
    after_setup_info(be_.setup_info());
    if (!state_.setup.program_found || !state_.setup.mods_supported || !settings_.setup_done) {
        state_.screen = Screen::Setup;
        rebuild();
        return;
    }
    state_.screen = Screen::Library;
    state_.lib_loaded = false;
    rebuild();
    refresh_library();
    check_updates_async();
    check_releases_async();
    refresh_nexus_account(false);   // who is signed in (no network: only the saved key's presence)
    maybe_prepare_art();
}

// --- library ---------------------------------------------------------------------------------------------------------

void App::look_at_folder() {
    if (looking_ || !state_.lib_loaded || state_.screen == Screen::Setup || !state_.jobs.empty()) return;
    looking_ = true;
    ++busy_;
    auto now = std::make_shared<std::string>();
    worker_.submit([this, now] {
        *now = be_.library_stamp();
        main_.push([this, now] {
            --busy_;
            looking_ = false;
            if (*now != lib_stamp_ && state_.jobs.empty()) refresh_library();
        });
    });
}

void App::refresh_library(const std::string& select_after, std::function<void()> then) {
    ++busy_;
    if (!snapshot_mode_ && !subs_check_) {   // behind everything else; most of the time only a look at a few files
        subs_check_ = true;
        ++busy_;
        worker_.submit([this] {
            const bool put_in = be_.complete_movie_subtitles();
            main_.push([this, put_in] {
                --busy_;
                subs_check_ = false;
                if (put_in) set_toast(loc_.tr("ptbr.subs.in"));
            });
        });
    }
    auto lib = std::make_shared<LibraryView>();
    auto err = std::make_shared<ErrorInfo>();
    auto ok = std::make_shared<bool>(false);
    auto stamp = std::make_shared<std::string>();
    worker_.submit([this, lib, err, ok, stamp, select_after, then] {
        *ok = be_.load_library(*lib, *err);
        *stamp = be_.library_stamp();
        main_.push([this, lib, err, ok, stamp, select_after, then] {
            --busy_;
            lib_stamp_ = *stamp;
            if (*ok) {
                if (state_.lib_loaded)
                    for (const ModRow& m : lib->mods)
                        if (m.problem == "no_game_files" && !m.made_by_manager && m.source != "Pasta" && !m.compat.blocks &&
                            std::none_of(state_.lib.mods.begin(), state_.lib.mods.end(), [&](const ModRow& o) { return o.name == m.name; }))
                            wrong_game_ = m.name;
                state_.lib = std::move(*lib);
                state_.lib_loaded = true;
                apply_updates_to_library();
                if (!select_after.empty()) state_.sel = select_after;
                bool have = false;
                for (const auto& m : state_.lib.mods) have = have || m.name == state_.sel;
                if (!have) state_.sel = state_.lib.mods.empty() ? std::string() : state_.lib.mods.front().name;
                settle_in_ = state_.lib.combine_due ? 1.2 : -1;
                state_.settling = state_.lib.combine_due;
                rebuild_regions();
                library_fetch_thumbs();
                check_clashes();
            } else {
                show_error(*err);
            }
            if (then) then();
            for (const ModRow& r : state_.lib.mods) gone_told_.erase(r.name);
            if (state_.modal.kind == ModalKind::None && state_.jobs.empty() && !state_.osk.open &&
                std::any_of(state_.lib.gone.begin(), state_.lib.gone.end(), [&](const GoneMod& g) { return !gone_told_.count(g.name); })) {
                for (const GoneMod& g : state_.lib.gone) gone_told_.insert(g.name);
                Modal m;
                m.kind = ModalKind::Gone;
                open_modal(std::move(m));
            }
            if (!wrong_game_.empty() && state_.modal.kind == ModalKind::None) {
                Modal m;
                m.kind = ModalKind::WrongGame;
                m.arg = std::exchange(wrong_game_, {});
                for (const ModRow& r : state_.lib.mods)
                    if (r.name == m.arg)
                        if (const CatalogRow* c = r.catalog.empty() ? nullptr : find_catalog_row(state_.ex, r.catalog)) m.pick = compat_of_row(*c).ps5 || compat_of_row(*c).ps5_maybe;
                open_modal(std::move(m));
            }
        });
        // In sync mode main_ must be drained by the caller; the snapshot driver does that.
    });
}

void App::changed_order() {
    settle_in_ = -1;
    settle_stop_->store(true);   // a combined mod being made now would be of the old order
}

void App::tick_settle(double dt) {
    if (follow_in_ > 0 && (follow_in_ -= dt) <= 0) {
        follow_in_ = -1;
        select_mod(state_.sel);   // the ring rests: now ask for what the panel lacks
    }
    if (settle_in_ <= 0 || settling_ || moves_waiting_ > 0 || (settle_in_ -= dt) > 0) return;
    settle_in_ = -1;
    settling_ = true;
    auto stop = settle_stop_ = std::make_shared<std::atomic<bool>>(false);
    worker_.submit([this, stop] {
        be_.settle_order(stop.get());
        main_.push([this, stop] {
            settling_ = false;
            if (!stop->load()) refresh_library();   // stopped: the change that stopped it reads the list
        });
    });
}

/// The ring came to another mod of the list: its panel comes along, at its top. Questions to the internet wait until the ring rests.
void App::follow_row(const std::string& name) {
    state_.sel = name;
    follow_in_ = 0.3;
    if (Rml::Element* e = element("sidescroll")) e->SetScrollTop(0);
    rebuild_regions();
}

void App::select_mod(const std::string& name) {
    state_.sel = name;
    follow_in_ = -1;
    if (state_.nexus.signed_in)   // who made it stands at the top of the panel: asked once per mod
        for (const auto& m : state_.lib.mods)
            if (m.name == name && m.catalog.compare(0, 6, "nexus-") == 0)
                if (const CatalogRow* r = find_catalog_row(state_.ex, m.catalog); !r || r->author.empty()) open_mod_page(name);
    rebuild_regions();
}

bool App::is_manager_mod(const std::string& name) const {
    for (const auto& m : state_.lib.mods)
        if (m.name == name) return m.made_by_manager;
    return false;
}

std::string App::with_warnings(std::string base, const std::vector<std::string>& w) const {
    size_t shown = 0;
    for (const auto& line : w) {
        if (line.empty() || shown == 2) continue;
        // the translation's build tool speaks of the movie subtitles: the same in this window's words and language
        const bool subs = line.find("legendas") != std::string::npos && line.find("filmes") != std::string::npos;
        const bool never = line.find("0.2 ou mais novo") != std::string::npos || line.find("esta versao") != std::string::npos || line.find("esta vers\xC3\xA3o") != std::string::npos;
        base += "\n" + (subs ? loc_.tr(never ? "ptbr.subs.never" : "ptbr.subs.later") : line);
        ++shown;
    }
    size_t rest = 0;
    for (const auto& line : w)
        if (!line.empty()) ++rest;
    if (rest > shown) base += "\n" + loc_.tr("toast.more_warnings", {std::to_string(rest - shown)});
    return base;
}

std::string App::with_notes(std::string base, const std::vector<std::pair<std::string, std::string>>& notes) const {
    for (const auto& [key, list] : notes) base += "\n" + loc_.tr(key, {list});
    return base;
}

std::string clash_key(const std::string& a, const std::string& b) { return a < b ? a + "|" + b : b + "|" + a; }

/// "These two get in each other's way": a warning; the player keeps both or says which one stays on.
void App::ask_clash(const std::string& mod, const std::string& other) {
    Modal m;
    m.kind = ModalKind::Clash;
    m.arg = mod;
    m.install_name = other;
    for (const auto& r : state_.lib.mods)
        if (r.name == mod)
            for (const auto& c : r.clash)
                if (c.name == other) m.input = loc_.language().compare(0, 2, "pt") == 0 ? c.why_pt : c.why_en;
    open_modal(std::move(m));
}

/// Two such mods may end up on by an install, a collection or by hand: warned once, then the rows keep the remark.
void App::check_clashes() {
    if (state_.modal.kind != ModalKind::None || state_.osk.open || state_.screen == Screen::Setup || state_.lib.profile.usable || !state_.jobs.empty()) return;
    for (const auto& a : state_.lib.mods)
        for (const auto& c : a.clash)
            for (const auto& b : state_.lib.mods) {
                if (b.name != c.name || a.name >= b.name) continue;
                const std::string key = clash_key(a.name, b.name);
                if (settings_.clash_ok.count(key)) continue;
                if (!a.on || !b.on) clash_asked_.erase(key);
                else if (clash_asked_.insert(key).second) return ask_clash(a.name, b.name);
            }
}

void App::toggle_mod(const std::string& name) {
    if (is_manager_mod(name)) return set_toast(loc_.tr("merged.fixed"));
    if (state_.lib.profile.usable) return set_toast(loc_.tr("profile.readonly"));   // the game ignores load_order.txt: nothing would change
    for (const auto& m : state_.lib.mods)
        if (m.name == name && !m.on)
            for (const auto& c : m.clash)
                for (const auto& o : state_.lib.mods)
                    if (o.name == c.name && o.on && !settings_.clash_ok.count(clash_key(name, c.name))) return ask_clash(name, c.name);
    bool now_on = false;
    for (auto& m : state_.lib.mods)
        if (m.name == name) {
            m.on = !m.on;
            now_on = m.on;
            if (random_moves_keys(m)) set_toast(loc_.tr("rnd.keys.warn"));
        }
    rebuild_regions();
    changed_order();
    ++busy_;
    ++moves_waiting_;
    auto res = std::make_shared<OpResult>();
    worker_.submit([this, name, now_on, res] {
        *res = be_.set_enabled(name, now_on);
        main_.push([this, res] {
            --busy_;
            --moves_waiting_;
            if (!res->ok) show_error(res->error);
            if (moves_waiting_ == 0) refresh_library();
        });
    });
}

void App::move_mod(const std::string& name, int how, unsigned amount) {
    if (is_manager_mod(name)) return set_toast(loc_.tr("merged.fixed"));
    if (state_.lib.profile.usable) return set_toast(loc_.tr("profile.readonly"));
    // optimistic local move for up / down by one
    auto& v = state_.lib.mods;
    auto it = std::find_if(v.begin(), v.end(), [&](const ModRow& m) { return m.name == name; });
    if (it == v.end()) return;
    const size_t i = size_t(it - v.begin());
    if (how == 0 && i > 0 && v[i - 1].made_by_manager) return;   // the combined mod stays on top
    if (how == 0 && i > 0) std::swap(v[i], v[i - 1]);
    else if (how == 1 && i + 1 < v.size()) std::swap(v[i], v[i + 1]);
    else if (how == 0 || how == 1) return;
    rebuild_regions();
    changed_order();
    ++busy_;
    ++moves_waiting_;
    auto res = std::make_shared<OpResult>();
    worker_.submit([this, name, how, amount, res] {
        *res = be_.move(name, how, amount);
        main_.push([this, res] {
            --busy_;
            --moves_waiting_;
            if (!res->ok) show_error(res->error);
            if (moves_waiting_ == 0) refresh_library();   // pressed again meanwhile: the list on the screen is ahead of the file, do not jump back
        });
    });
}

void App::drop_mod_at(const std::string& name, int target_index) {
    if (state_.lib.profile.usable) return set_toast(loc_.tr("profile.readonly"));
    auto& v = state_.lib.mods;
    auto it = std::find_if(v.begin(), v.end(), [&](const ModRow& m) { return m.name == name; });
    if (it == v.end() || target_index < 0) return;
    const int from = int(it - v.begin());
    if (target_index > from) --target_index;   // the target index counts after the mod is taken out
    target_index = std::clamp(target_index, 0, int(v.size()) - 1);
    if (target_index == from) return;
    ModRow row = std::move(*it);
    v.erase(it);
    v.insert(v.begin() + target_index, std::move(row));
    rebuild_regions();
    changed_order();
    ++busy_;
    auto res = std::make_shared<OpResult>();
    worker_.submit([this, name, target_index, res] {
        *res = be_.move(name, 4, unsigned(target_index));
        main_.push([this, res] {
            --busy_;
            if (!res->ok) show_error(res->error);
            refresh_library();
        });
    });
}

void App::set_group(const std::string& name, const std::string& group) {
    // Put the mod beside the last mod of that group so each group is one block in the list.
    int target = -1;
    if (!group.empty())
        for (size_t i = 0; i < state_.lib.mods.size(); ++i)
            if (state_.lib.mods[i].group == group && state_.lib.mods[i].name != name) target = int(i) + 1;
    for (auto& m : state_.lib.mods)
        if (m.name == name) m.group = group;
    ++busy_;
    auto res = std::make_shared<OpResult>();
    const bool can_order = !state_.lib.profile.usable;   // with a mod profile the order is not ours to change
    worker_.submit([this, name, group, target, can_order, res] {
        MetaChange c;
        c.has_group = true;
        c.group = group;
        *res = be_.set_meta(name, c);
        if (res->ok && target >= 0 && can_order) {
            // Moving to index: when the mod is above the block the index shifts by one.
            int idx = target;
            *res = be_.move(name, 4, unsigned(idx));
        }
        main_.push([this, res] {
            --busy_;
            if (!res->ok) show_error(res->error);
            refresh_library();
        });
    });
    rebuild_regions();
}

void App::commit_note() {
    auto* t = element("note-input");
    if (!t) return;
    auto* fc = rmlui_dynamic_cast<Rml::ElementFormControl*>(t);
    if (!fc) return;
    const std::string name = t->GetAttribute<Rml::String>("data-mod", "");
    const std::string text = fc->GetValue();
    for (auto& m : state_.lib.mods)
        if (m.name == name) {
            if (m.note == text) return;
            m.note = text;
        }
    ++busy_;
    auto res = std::make_shared<OpResult>();
    worker_.submit([this, name, text, res] {
        MetaChange c;
        c.has_note = true;
        c.note = text;
        *res = be_.set_meta(name, c);
        main_.push([this, res] {
            --busy_;
            if (!res->ok) show_error(res->error);
            // no rebuild: the field may have the keyboard; the tag shows at the next refresh
        });
    });
}

// --- jobs -----------------------------------------------------------------------------------------------------------

void App::cancel_all_jobs() {
    for (auto& j : state_.jobs) j.cancel->store(true);
    if (settle_in_ > 0 || moves_waiting_ > 0) worker_.submit([this] { be_.settle_order(nullptr); });   // closed before it was due
    settle_in_ = -1;
}

Job* App::find_job(int id) {
    for (auto& j : state_.jobs)
        if (j.id == id) return &j;
    return nullptr;
}

void App::start_job(const std::string& kind, const std::string& mod, std::function<OpResult(const ProgressFn&, const std::atomic<bool>*)> work,
                    std::function<void(const OpResult&)> done, const std::string& key, bool generated) {
    if (state_.upd.busy) return set_toast(loc_.tr("up.busy"));   // the program is about to be replaced
    Job job;
    job.id = state_.next_job++;
    job.kind = kind;
    job.mod = mod;
    job.key = key;
    job.generated = generated;
    job.step = "snapshot";
    const int id = job.id;
    auto cancel = job.cancel;
    state_.jobs.push_back(job);
    rebuild_regions();
    auto last = std::make_shared<int>(-1);
    worker_.submit([this, id, cancel, work, done, last] {
        ProgressFn progress = [this, id, last](const Progress& p) {
            const int pct = int(p.percent);
            if (pct == *last && p.done != p.total) return;
            *last = pct;
            const Progress copy = p;
            main_.push([this, id, copy] {
                if (Job* j = find_job(id)) {
                    j->percent = std::max(j->percent, copy.percent);
                    j->step = copy.step;
                    // Only the tray and the per-mod bars change; a full rebuild would drop a field the user is typing in.
                    if (auto* t = element("tray")) set_inner(t, view_tray(state_, loc_));
                    if (!text_field_focused()) rebuild_regions();
                    dirty_ = true;
                }
            });
        };
        OpResult res = work(progress, cancel.get());
        main_.push([this, id, res, done] {
            auto it = std::find_if(state_.jobs.begin(), state_.jobs.end(), [&](const Job& j) { return j.id == id; });
            if (it != state_.jobs.end()) state_.jobs.erase(it);
            done(res);
        });
    });
}

void App::show_error(const ErrorInfo& e, const std::string& mod, const std::string& title_key, const std::string& problem, const std::vector<std::string>& related) {
    Modal m;
    m.kind = ModalKind::Error;
    m.error = e;
    m.error_related = related;
    m.error_mod = mod;
    m.error_title_key = title_key;
    m.error_problem = problem;
    open_modal(std::move(m));
}

void App::open_modal(Modal m) {
    state_.modal = std::move(m);
    rebuild_regions();
    if (kb_mode_) {
        nav_.focus_first("modal");
        // a question that opens on its answer: the thing the person came for
        std::string first_mod;   // the list of mods opens on its first line, not on the path above it
        if (state_.modal.kind == ModalKind::HelpMods)
            for (const auto& m : state_.lib.mods)
                for (const char* act : {"modal|report|", "modal|helpmod|"})
                    if (first_mod.empty() && nav_elements_.count(act + m.name)) first_mod = act + m.name;
        const std::string main_button = !first_mod.empty() ? first_mod : state_.modal.kind == ModalKind::Play ? "modal|playok" : state_.modal.kind == ModalKind::Reinstall ? "modal|reinstallok|" + state_.modal.arg
                                      : state_.modal.kind == ModalKind::Report ? (state_.modal.arg.empty() ? "modal|reportok" : "modal|repissue")
                                      : state_.modal.kind == ModalKind::Language ? "modal|langset|" + state_.lang
                                      : state_.modal.kind == ModalKind::Needs ? "modal|reqall"   // the links to the web are before it
                                      : state_.modal.kind == ModalKind::CollectionNeeds ? (nav_elements_.count("modal|collall") ? "modal|collall" : "modal|collonly") : std::string();
        if (!main_button.empty()) nav_.focus(main_button);
        if (!nav_.focused().empty()) focus_node(nav_.focused());
    }
}

void App::close_modal() {
    if (state_.modal.kind == ModalKind::Gone && !state_.modal.pick) {   // read, and nothing to put back: the order forgets them
        state_.lib.gone.clear();
        ++busy_;
        auto stamp = std::make_shared<std::string>();
        worker_.submit([this, stamp] {
            be_.forget_missing();
            *stamp = be_.library_stamp();
            main_.push([this, stamp] {
                --busy_;
                lib_stamp_ = *stamp;
            });
        });
    }
    if (state_.modal.kind == ModalKind::NexusLogin) stop_website_sign_in();   // closing the window is giving up
    state_.modal = Modal{};
    rebuild_regions();
}

// --- install --------------------------------------------------------------------------------------------------------

void App::begin_install(const std::string& path, bool replace) {
    if (state_.screen == Screen::Setup) return;
    ++busy_;
    auto an = std::make_shared<AnalysisResult>();
    worker_.submit([this, path, replace, an] {
        *an = be_.analyze(path);
        main_.push([this, path, replace, an] {
            --busy_;
            if (!an->ok) {
                show_error(an->error);
                return;
            }
            if (an->compat.blocks) {   // made for another tool: say so before anything is extracted (BUG-006)
                ErrorInfo e;
                e.code = 80;
                e.subject = an->suggested_name;
                e.detail_pt = compat_headline(an->compat, "pt-BR");
                e.message = compat_headline(an->compat, "en");
                show_error(e, an->suggested_name);
                return;
            }
            if (an->already_installed && !replace) {
                ErrorInfo e;
                e.code = 4;
                e.subject = an->suggested_name;
                Modal m;
                m.kind = ModalKind::Error;
                m.error = e;
                m.error_mod = an->suggested_name;
                m.install_path = path;
                open_modal(std::move(m));
                return;
            }
            if (an->needs_choice) {
                Modal m;
                m.kind = ModalKind::InstallVariants;
                m.install_path = path;
                m.install_name = an->suggested_name;
                m.variants = an->variants;
                m.pick = an->variants.empty() ? 0 : an->variants.front().index;
                m.input = replace ? "replace" : "";
                open_modal(std::move(m));
                return;
            }
            run_install(path, an->suggested_name, -1, replace);
        });
    });
}

void App::run_install(const std::string& path, const std::string& name, int variant, bool replace) {
    const bool was_empty = state_.lib.mods.empty();
    start_job(
        "install", name,
        [this, path, variant, replace](const ProgressFn& p, const std::atomic<bool>* c) { return be_.install(path, "", variant, replace, p, c); },
        [this, was_empty](const OpResult& r) {
            if (r.cancelled) {
                refresh_library();
                return;
            }
            if (!r.ok) {
                show_error(r.error);
                refresh_library();
                return;
            }
            if (was_empty && r.problem.empty()) state_.first_done = true;
            refresh_library(r.name);
            // A changed program is read by the game's own Fix it, not here (docs/143 4g): say so instead of calling it an error.
            if (r.problem == "program") set_toast(loc_.tr("toast.program_fix", {r.name}));
            else if (r.profile_active) set_toast(loc_.tr("toast.installed_profile", {r.name}));
            else set_toast(with_warnings(with_notes(loc_.tr("toast.installed", {r.name}), r.install_notes), r.warnings));
        });
}

// --- restore --------------------------------------------------------------------------------------------------------

void App::refresh_restore(bool reload_diff) {
    ++busy_;
    auto rows = std::make_shared<std::vector<RestoreRow>>();
    auto err = std::make_shared<ErrorInfo>();
    auto ok = std::make_shared<bool>(false);
    worker_.submit([this, rows, err, ok, reload_diff] {
        *ok = be_.restore_list(*rows, *err);
        main_.push([this, rows, err, ok, reload_diff] {
            --busy_;
            if (*ok) {
                state_.restore_loaded = true;
                state_.restore = std::move(*rows);
                if (state_.rsel >= int(state_.restore.size())) state_.rsel = std::max(0, int(state_.restore.size()) - 1);
                if (restore_focus_) {   // after a deletion the focus goes to the point that took the place
                    restore_focus_ = false;
                    if (state_.restore.empty()) focus_after_refresh_ = "main|rpnew";
                    else focus_after_refresh_ = "list|rpdel|" + std::to_string(restore_group(loc_, state_.restore, size_t(state_.rsel), int64_t(std::time(nullptr))).last);
                }
                state_.diff.clear();
                rebuild_regions();
                if (reload_diff) load_diff();
            } else {
                show_error(*err);
            }
        });
    });
}

void App::load_diff() {
    if (state_.restore.empty() || size_t(state_.rsel) >= state_.restore.size()) return;
    const std::string id = state_.restore[size_t(state_.rsel)].id;
    const int want = state_.rsel;
    ++busy_;
    auto rows = std::make_shared<std::vector<DiffRow>>();
    auto err = std::make_shared<ErrorInfo>();
    auto ok = std::make_shared<bool>(false);
    worker_.submit([this, id, want, rows, err, ok] {
        *ok = be_.restore_diff(id, *rows, *err);
        main_.push([this, want, rows, ok] {
            --busy_;
            if (*ok && state_.rsel == want) {
                state_.diff = std::move(*rows);
                rebuild_regions();
            }
        });
    });
}

// --- game state -----------------------------------------------------------------------------------------------------

void App::apply_game_state(bool running) {
    if (state_.lib.game_running == running) return;
    state_.lib.game_running = running;
    if (!running) state_.game_notice_dismissed = false;
    rebuild_regions();
    if (!running) refresh_library();   // a queued change may apply now
}

void App::poll_game() {
    if (poll_inflight_) return;
    poll_inflight_ = true;
    auto running = std::make_shared<bool>(false);
    worker_.submit([this, running] {
        *running = be_.game_running();
        main_.push([this, running] {
            poll_inflight_ = false;
            apply_game_state(*running);
        });
    });
}

void App::set_toast(const std::string& t, bool bad) {
    state_.toast = t;
    state_.toast_bad = bad;
    state_.toast_check = false;
    toast_left_ = 6.0 + double(t.size() > 60 ? (t.size() - 60) / 40 : 0);   // longer messages stay a little longer
    if (doc_) {
        set_inner(element("foot"), view_foot(state_, loc_));
        set_inner(element("toastbox"), view_toast(state_, loc_));
    }
    dirty_ = true;
}

void App::change_language(const std::string& lang) {
    if (!loc_.set_language(lang)) return;
    state_.lang = lang;
    settings_.lang = lang;
    if (settings_save) settings_save(settings_);
    rebuild_regions();
}

// --- actions --------------------------------------------------------------------------------------------------------

namespace {
std::vector<std::string> split_bar(const std::string& s) {
    std::vector<std::string> out;
    size_t i = 0;
    for (;;) {
        const size_t j = s.find('|', i);
        if (j == std::string::npos) {
            out.push_back(s.substr(i));
            return out;
        }
        out.push_back(s.substr(i, j - i));
        i = j + 1;
    }
}
}  // namespace

void App::dispatch(const std::string& action) { do_action(action); }

void App::go(const std::string& where) {
    if (where == "lib") {
        state_.screen = Screen::Library;
        look_at_folder();
    }
    else if (where == "explore") {
        state_.screen = Screen::Explore;
        ensure_catalog();
        ensure_nexus();
    } else if (where == "coll") {
        state_.screen = Screen::Collections;
        ensure_catalog();
    } else if (where == "restore") {
        state_.screen = Screen::Restore;
        if (kb_mode_) focus_after_refresh_ = "main|rpnew";   // the page opens on what it is for
        rebuild_regions(false);
        refresh_restore();
        return;
    }
    rebuild_regions(false);
}

std::string App::typed_text(const char* id) const {
    if (auto* t = element(id))
        if (auto* fc = rmlui_dynamic_cast<Rml::ElementFormControl*>(t)) return fc->GetValue();
    return {};
}

void App::do_action(const std::string& act) {
    const auto p = split_bar(act);
    const std::string& k = p[0];
    const std::string a1 = p.size() > 1 ? p[1] : std::string();
    const std::string a2 = p.size() > 2 ? p[2] : std::string();
    if (do_overlay_action(p)) return;
    if (do_random_action(p)) return;
    if (do_catalog_action(p)) return;
    if (do_requirement_action(p)) return;
    if (do_update_action(p)) return;

    // --- test hooks: only reachable from the snapshot driver's --do list ---
    if (k == "testinstall") return begin_install(a1);
    if (k == "dropat") return drop_mod_at(a1, std::atoi(a2.c_str()));   // what a finished drag does
    if (k == "testreport") {
        auto res = std::make_shared<OpResult>();
        worker_.submit([this, a1, res] {
            *res = be_.make_report(a1);
            main_.push([this, res, a1] {
                if (!res->ok) show_error(res->error);
                else set_toast(loc_.tr("toast.report", {a1}));
            });
        });
        return;
    }
    if (k == "key") {
        static const std::map<std::string, Key> keys = {{"Up", Key::Up}, {"Down", Key::Down}, {"Left", Key::Left}, {"Right", Key::Right}, {"Enter", Key::Enter},
                                                        {"Escape", Key::Escape}, {"PageUp", Key::PageUp}, {"PageDown", Key::PageDown}, {"R", Key::R}, {"Tab", Key::Tab}};
        auto it = keys.find(a1);
        if (it != keys.end()) {
            on_key(it->second, true);
            on_key(it->second, false);
        }
        return;
    }
    if (k == "type") {
        if (ctx_) ctx_->ProcessTextInput(a1);
        return;
    }
    if (k == "focus") {   // focus a text field by id
        if (Rml::Element* e = element(a1.c_str())) e->Focus();
        return;
    }
    if (k == "prompt") {   // test hook: show the prompt glyphs of a device (kbm | ps | xbox)
        state_.prompt = a1;
        prompt_gen_ = router_.tracker().generation();
        return rebuild_regions();
    }
    if (k == "go") return go(a1);
    if (k == "sel") return select_mod(a1);
    if (k == "fogtog") {   // About: the moving fog on / off (remembered); Windows' own "no animations" always wins
        if (state_.reduce_motion) return;
        state_.fog_paused = !state_.fog_paused;
        settings_.fog_paused = state_.fog_paused;
        if (settings_save) settings_save(settings_);
        apply_fog();
        return rebuild_regions();
    }
    if (k == "stab") {
        state_.stab = a1;
        if (kb_mode_ && a2 == "go") focus_after_refresh_ = "side|stab|" + a1;   // from a button that is not on that tab
        if (a1 == "page") open_mod_page(state_.sel);   // fetches the page's files when the entry is not loaded yet
        return rebuild_regions();
    }
    if (k == "reinstall") {
        Modal m;
        m.kind = ModalKind::Reinstall;
        m.arg = a1;
        return open_modal(std::move(m));
    }
    if (k == "modpage") return open_library_page(a1);
    if (k == "ghauthor") {
        for (const auto& m : state_.lib.mods)
            if (m.name == a1)
                if (const std::string who = github_owner(library_page_of(state_, m)); !who.empty()) open_url_for("https://github.com/" + who);
        return;
    }
    if (k == "refreshlib") {
        refresh_library({}, [this] {
            state_.done_btn = "refreshlib", state_.done_left = 2.5;
            if (state_.modal.kind == ModalKind::None) set_toast(detail::plural(loc_, "lib.reloaded", size_t(std::count_if(state_.lib.mods.begin(), state_.lib.mods.end(), [](const ModRow& m) { return !m.made_by_manager; }))));
            rebuild_regions();
        });
        return;
    }
    if (k == "goneback") {   // put back what was deleted by accident
        std::vector<std::string> names;
        for (const GoneMod& g : state_.lib.gone)
            if (!g.reinstall_how.empty()) names.push_back(g.name);
        state_.modal.pick = 1;
        close_modal();
        for (const std::string& n : names) do_action("reinstallok|" + n);
        return;
    }
    if (k == "reinstallok") {
        if (state_.modal.kind != ModalKind::None) close_modal();
        const std::string name = a1;
        start_job(
            "reinstall", name, [this, name](const ProgressFn& pr, const std::atomic<bool>* c) { return be_.reinstall(name, pr, c); },
            [this, name](const OpResult& r) {
                if (!r.ok && !r.cancelled) show_error(r.error, name);
                else if (r.ok) set_toast(loc_.tr("toast.reinstalled", {name}));
                refresh_library(r.name.empty() ? name : r.name);
            });
        return;
    }
    if (k == "tog") return toggle_mod(a1);
    if (k == "clashboth") {   // warned, and wants both: on, in the order that hurts least, and not asked again
        const std::string a = state_.modal.arg, b = state_.modal.install_name;
        std::string above;
        int at_a = -1, at_b = -1;
        for (size_t i = 0; i < state_.lib.mods.size(); ++i) {
            const ModRow& r = state_.lib.mods[i];
            if (r.name == a) at_a = int(i);
            if (r.name == b) at_b = int(i);
            if (r.name == a)
                for (const auto& c : r.clash)
                    if (c.name == b) above = c.above;
        }
        close_modal();
        if (at_a < 0 || at_b < 0) return;
        const int from = above == a ? at_a : at_b, to = above == a ? at_b : at_a;
        const bool lift = !above.empty() && from > to;
        ++busy_;
        auto res = std::make_shared<OpResult>();
        worker_.submit([this, a, b, above, lift, to, res] {
            if (lift) *res = be_.move(above, 4, unsigned(to));
            if (!lift || res->ok) *res = be_.set_enabled(a, true);
            if (res->ok) *res = be_.set_enabled(b, true);
            main_.push([this, res, a, b, above, lift] {
                --busy_;
                if (!res->ok) show_error(res->error);
                else {
                    settings_.clash_ok.insert(clash_key(a, b));
                    if (settings_save) settings_save(settings_);
                    set_toast(lift ? loc_.tr("clash.both.lift", {display_name(loc_, above)}) : loc_.tr("clash.both.done"));
                }
                refresh_library();
            });
        });
        return;
    }
    if (k == "clashkeep") {   // this one stays on, the other goes off
        const std::string keep = a1, drop = state_.modal.arg == a1 ? state_.modal.install_name : state_.modal.arg;
        close_modal();
        ++busy_;
        auto res = std::make_shared<OpResult>();
        worker_.submit([this, keep, drop, res] {
            *res = be_.set_enabled(drop, false);
            if (res->ok) *res = be_.set_enabled(keep, true);
            main_.push([this, res, keep] {
                --busy_;
                if (!res->ok) show_error(res->error);
                else set_toast(loc_.tr("clash.done", {display_name(loc_, keep)}));
                refresh_library();
            });
        });
        return;
    }
    if (k == "mv") return move_mod(a1, std::atoi(a2.c_str()) < 0 ? 0 : 1, 1);
    if (k == "above") {
        for (const auto& m : state_.lib.mods)
            if (m.name == a1 && !m.lose_to.empty()) {
                // put it directly above the mod that wins its files
                for (size_t i = 0; i < state_.lib.mods.size(); ++i)
                    if (state_.lib.mods[i].name == m.lose_to) return drop_mod_at(a1, int(i));
            }
        return;
    }
    if (k == "color") {
        for (auto& m : state_.lib.mods)
            if (m.name == state_.sel) m.color = a1;
        const std::string name = state_.sel;
        ++busy_;
        auto res = std::make_shared<OpResult>();
        worker_.submit([this, name, a1, res] {
            MetaChange c;
            c.has_color = true;
            c.color = a1;
            *res = be_.set_meta(name, c);
            main_.push([this, res] {
                --busy_;
                if (!res->ok) show_error(res->error);
            });
        });
        return rebuild_regions();
    }
    if (k == "group") return set_group(state_.sel, a1);
    if (k == "newgroup") {
        Modal m;
        m.kind = ModalKind::NewGroup;
        return open_modal(std::move(m));
    }
    if (k == "ngok") {
        std::string name = typed_text("modal-input");
        if (name.empty()) name = state_.modal.input;
        close_modal();
        if (!name.empty()) set_group(state_.sel, name);
        return;
    }
    if (k == "close") return state_.modal.kind == ModalKind::InstallVariants ? ask_give_up() : close_modal();
    if (k == "vdrop") return give_up_install();
    if (k == "ps3wrong") {   // "it is for the PS3": a message to us, ready in the browser; the player sends it
        if (const CatalogRow* r = find_catalog_row(state_.ex, a1)) be_.open_url(wrong_ps5_url(state_, loc_, *r));
        return;
    }
    if (k == "dtog") {   // the drop review: tick or untick a file
        const size_t i = size_t(std::atoi(a1.c_str()));
        if (i < state_.modal.drops.size() && state_.modal.drops[i].status != "invalid") state_.modal.drops[i].checked = !state_.modal.drops[i].checked;
        return rebuild_regions();
    }
    if (k == "dropgo") return install_dropped();
    if (k == "testdrop") {   // test hook: what a drop of these files (| separated) does
        for (size_t i = 1; i < p.size(); ++i) drop_batch_.push_back(p[i]);
        return review_drops();
    }
    if (k == "quick") {   // a line of the quick menu: the menu goes away, then the thing happens
        close_modal();
        return do_action(a1);
    }
    if (k == "updcentre") {
        Modal m;
        m.kind = ModalKind::UpdateCentre;
        open_modal(std::move(m));
        if (!state_.updates_checked && !state_.updates_checking) check_updates_async(true);   // the button says "check": opening the window is asking
        return check_releases_async();
    }
    if (k == "unotes") {
        if (!state_.upd_notes_open.erase(a1)) state_.upd_notes_open.insert(a1);
        return rebuild_regions();
    }
    if (k == "instfile") {
        if (state_.modal.kind == ModalKind::PcPick) close_modal();
        if (plat_.pick_zip) plat_.pick_zip([this](const std::string& path) {
            if (!path.empty()) main_.push([this, path] { begin_install(path); });
        });
        return;
    }

    if (k == "ignore") {
        std::string version;
        for (auto& m : state_.lib.mods)
            if (m.name == a1) {
                version = m.update;
                m.update.clear();   // hide the badge now; the record below keeps it hidden until a newer version appears
                state_.updates.erase(a1);
            }
        ++busy_;
        auto res = std::make_shared<OpResult>();
        worker_.submit([this, a1, version, res] {
            MetaChange c;
            c.has_ignored = true;
            c.ignored_update = version;
            *res = be_.set_meta(a1, c);
            main_.push([this, res] {
                --busy_;
                if (!res->ok) show_error(res->error);
            });
        });
        return rebuild_regions();
    }
    if (k == "cancel") {
        if (Job* j = find_job(std::atoi(a1.c_str()))) j->cancel->store(true);
        return;
    }
    if (k == "rm") {
        if (is_manager_mod(a1)) return set_toast(loc_.tr("merged.fixed"));
        Modal m;
        m.kind = ModalKind::Uninstall;
        m.arg = a1;
        return open_modal(std::move(m));
    }
    if (k == "rmok") {
        close_modal();
        const std::string name = a1;
        if (kb_mode_) {
            const auto& ms = state_.lib.mods;
            for (size_t i = 0; i < ms.size(); ++i)
                if (ms[i].name == name) {
                    if (i + 1 < ms.size()) focus_after_refresh_ = "row|" + ms[i + 1].name;
                    else if (i > 0) focus_after_refresh_ = "row|" + ms[i - 1].name;
                }
        }
        start_job(
            "uninstall", name, [this, name](const ProgressFn& pr, const std::atomic<bool>* c) { return be_.uninstall(name, pr, c); },
            [this](const OpResult& r) {
                if (!r.ok && !r.cancelled) show_error(r.error);
                state_.sel.clear();
                refresh_library();
            });
        return;
    }
    if (k == "fix") {
        const std::string name = a1;
        start_job(
            "fix", name, [this, name](const ProgressFn& pr, const std::atomic<bool>* c) { return be_.fix(name, pr, c); },
            [this](const OpResult& r) {
                if (!r.ok && !r.cancelled) show_error(r.error);
                refresh_library(r.name);
            });
        return;
    }
    if (k == "var") {
        const std::string name = a1;
        const int v = std::atoi(a2.c_str());
        for (const auto& m : state_.lib.mods)
            if (m.name == name && m.variant == v) return;
        start_job(
            "switch", name, [this, name, v](const ProgressFn& pr, const std::atomic<bool>* c) { return be_.switch_variant(name, v, pr, c); },
            [this](const OpResult& r) {
                if (!r.ok && !r.cancelled) show_error(r.error);
                refresh_library(r.name);
            });
        return;
    }
    if (k == "vpick") {
        state_.modal.pick = std::atoi(a1.c_str());
        return rebuild_regions();
    }
    if (k == "vok") {
        if (state_.modal.arg == "queue|") {   // a file of the download queue that holds several versions
            const int pick = state_.modal.pick;
            close_modal();
            if (NexusFlow* f = nexus_flow()) f->choose_variant(pick);
            return;
        }
        if (state_.modal.arg == "choice|") {   // the file is here already: only the version was missing
            const int pick = state_.modal.pick;
            close_modal();
            if (version_chosen_) std::exchange(version_chosen_, nullptr)(pick);
            return;
        }
        if (state_.modal.arg.rfind("cat|", 0) == 0) {   // a catalog download that holds several versions inside
            const std::string id = state_.modal.arg.substr(4);
            const int pick = state_.modal.pick;
            close_modal();
            return start_catalog_install(id, false, pick);
        }
        const std::string path = state_.modal.install_path, name = state_.modal.install_name;
        const int v = state_.modal.pick;
        const bool replace = state_.modal.input == "replace";
        close_modal();
        return run_install(path, name, v, replace);
    }
    if (k == "replace") {   // the "a mod with that name exists" error: install over it
        const std::string path = state_.modal.install_path;
        close_modal();
        return begin_install(path, true);
    }
    if (k == "modalretry") {   // "Try again" on an error: close it and do the same thing again
        const std::string again = state_.modal.error_retry;
        close_modal();
        if (again.empty()) return refresh_library();
        return do_action(again);
    }
    if (k == "retry") {
        close_modal();
        return refresh_library();
    }
    if (k == "openfolder") return be_.open_mod_folder(a1);
    if (k == "openmods") return be_.open_mods_folder();
    if (k == "play") {
        if (!can_play(state_)) return;
        if (!state_.play_ask) return do_action("playok");
        state_.play_noask = false;
        Modal m;
        m.kind = ModalKind::Play;
        return open_modal(std::move(m));
    }
    if (k == "playnoask") {   // the tick in "Play now?": counts when Play is pressed
        state_.play_noask = !state_.play_noask;
        return rebuild_regions();
    }
    if (k == "playask") {   // About: ask again, or not
        state_.play_ask = !state_.play_ask;
        settings_.play_ask = state_.play_ask;
        if (settings_save) settings_save(settings_);
        return rebuild_regions();
    }
    if (k == "playok") {
        const bool never = state_.modal.kind == ModalKind::Play && state_.play_noask;
        close_modal();
        if (!can_play(state_)) return;
        if (never) do_action("playask");
        set_toast(loc_.tr(never ? "play.opening.direct" : "play.opening"));
        auto res = std::make_shared<OpResult>();
        ++busy_;
        worker_.submit([this, res] {
            *res = be_.launch_game();
            main_.push([this, res] {
                --busy_;
                if (!res->ok) show_error(res->error);
                else poll_in_ = 1.0;
            });
        });
        return;
    }
    if (k == "foundok") {
        state_.found_notice = false;
        return rebuild_regions();
    }
    if (k == "firstok") {
        state_.first_done = false;
        return rebuild_regions();
    }
    if (k == "gameclosed") {
        state_.game_notice_dismissed = true;
        poll_in_ = 0;
        return rebuild_regions();
    }
    if (k == "lang") return change_language(a1);
    if (k == "langs") {
        Modal m;
        m.kind = ModalKind::Language;
        return open_modal(std::move(m));
    }
    if (k == "langset") {
        close_modal();
        return change_language(a1);
    }
    if (k == "winmin") {
        if (plat_.minimize) plat_.minimize();
        return;
    }
    if (k == "winmax") {
        if (plat_.maximize) plat_.maximize();
        return;
    }
    if (k == "winclose") {
        if (plat_.close) plat_.close();
        return;
    }
    if (k == "setup_pick" || k == "fpgo") {   // the folder picker lives in the app; the Windows dialog is only its last choice
        ++busy_;
        auto lf = std::make_shared<FolderListing>();
        const std::string start = state_.setup.program_dir.empty() ? std::string() : state_.setup.program_dir;
        worker_.submit([this, lf, start] {
            *lf = be_.list_folder(start.empty() ? std::string() : start);
            main_.push([this, lf] {
                --busy_;
                Modal m;
                m.kind = ModalKind::FolderPick;
                m.arg = lf->path;
                m.parent = lf->parent;
                m.names = lf->names;
                open_modal(std::move(m));
            });
        });
        return;
    }
    if (k == "fpopen" || k == "fpup") {
        std::string target;
        if (k == "fpup") target = state_.modal.parent;
        else {
            const size_t i = size_t(std::atoi(a1.c_str()));
            if (i >= state_.modal.names.size()) return;
            const std::string& cur = state_.modal.arg;
            target = cur.empty() ? state_.modal.names[i] + "\\" : (cur.back() == '\\' || cur.back() == '/' ? cur : cur + "\\") + state_.modal.names[i];
        }
        ++busy_;
        auto lf = std::make_shared<FolderListing>();
        worker_.submit([this, lf, target] {
            *lf = be_.list_folder(target);
            main_.push([this, lf] {
                --busy_;
                if (state_.modal.kind != ModalKind::FolderPick) return;
                state_.modal.arg = lf->path;
                state_.modal.parent = lf->parent;
                state_.modal.names = lf->names;
                rebuild_regions();
            });
        });
        return;
    }
    if (k == "fpdialog" || k == "fpuse") {
        const std::string chosen = state_.modal.arg;
        close_modal();
        auto take = [this](const std::string& dir) {
            if (dir.empty()) return;
            main_.push([this, dir] {
                flow_.reset();   // the download queue belongs to the folder being left
                ++busy_;
                auto si = std::make_shared<SetupInfo>();
                worker_.submit([this, dir, si] {
                    *si = be_.choose_program(dir);
                    main_.push([this, si] {
                        --busy_;
                        after_setup_info(*si);
                        if (si->program_found) {
                            settings_.program_dir = si->program_dir;
                            if (settings_save) settings_save(settings_);
                        }
                        rebuild_regions(false);
                    });
                });
            });
        };
        if (k == "fpuse") take(chosen);
        else if (plat_.pick_folder) plat_.pick_folder(take);
        return;
    }
    if (k == "setup_copy") {   // pick one of the copies the search found
        const size_t i = size_t(std::atoi(a1.c_str()));
        if (i >= state_.setup.copies.size()) return;
        const std::string dir = state_.setup.copies[i].dir;
        if (dir == state_.setup.program_dir) return;
        flow_.reset();   // the download queue belongs to the folder being left
        ++busy_;
        auto si = std::make_shared<SetupInfo>();
        worker_.submit([this, dir, si] {
            *si = be_.choose_program(dir);
            main_.push([this, si] {
                --busy_;
                after_setup_info(*si);
                rebuild_regions(false);
            });
        });
        return;
    }
    if (k == "setup_retry") {
        flow_.reset();   // the download queue belongs to the folder being left
        ++busy_;
        auto si = std::make_shared<SetupInfo>();
        worker_.submit([this, si] {
            *si = be_.choose_program("");
            main_.push([this, si] {
                --busy_;
                after_setup_info(*si);
                rebuild_regions(false);
            });
        });
        return;
    }
    if (k == "setup_continue") {
        if (!state_.setup.mods_supported) return;
        settings_.setup_done = true;
        settings_.program_dir = state_.setup.program_dir;
        if (settings_save) settings_save(settings_);
        state_.screen = Screen::Library;
        state_.show_stepper = true;
        state_.found_notice = state_.setup.mods_present > 0;
        rebuild_regions(false);
        refresh_library();
        check_updates_async();
        check_releases_async();
        maybe_prepare_art();
        return;
    }
    if (k == "rsel") {
        state_.rsel = std::atoi(a1.c_str());
        state_.diff.clear();
        rebuild_regions();
        return load_diff();
    }
    if (k == "rpnew") {
        Modal m;
        m.kind = ModalKind::RestoreNew;
        m.input = loc_.tr("rpn.default");
        return open_modal(std::move(m));
    }
    if (k == "rpok") {
        std::string label = typed_text("modal-input");
        if (label.empty()) label = state_.modal.input;
        close_modal();
        ++busy_;
        auto res = std::make_shared<OpResult>();
        worker_.submit([this, label, res] {
            *res = be_.restore_create(label, nullptr);
            main_.push([this, res] {
                --busy_;
                if (!res->ok) show_error(res->error);
                state_.rsel = 0;
                refresh_restore();
                set_toast(loc_.tr("toast.rp_created"));
            });
        });
        return;
    }
    if (k == "rpgo") {
        state_.rsel = std::atoi(a1.c_str());
        Modal m;
        m.kind = ModalKind::RestoreApply;
        m.arg = a1;
        state_.diff.clear();
        open_modal(std::move(m));
        return load_diff();
    }
    if (k == "rpdel") {
        Modal m;
        m.kind = ModalKind::RestoreDelete;
        m.arg = a1;
        return open_modal(std::move(m));
    }
    if (k == "rpdelok") {
        const RestoreGroup g = restore_group(loc_, state_.restore, size_t(std::atoi(a1.c_str())), int64_t(std::time(nullptr)));
        std::vector<std::string> ids;
        for (size_t i = g.first; i <= g.last && i < state_.restore.size(); ++i) ids.push_back(state_.restore[i].id);
        close_modal();
        if (ids.empty()) return;
        ++busy_;
        auto res = std::make_shared<OpResult>();
        worker_.submit([this, ids, res, at = g.first] {
            *res = be_.restore_delete(ids);
            main_.push([this, res, at, n = ids.size()] {
                --busy_;
                if (!res->ok) show_error(res->error);
                else set_toast(loc_.tr(n > 1 ? "toast.rp_deleted.n" : "toast.rp_deleted", {std::to_string(n)}));
                state_.rsel = int(at);
                restore_focus_ = kb_mode_;
                refresh_restore();
            });
        });
        return;
    }
    if (k == "rpgook") {
        const size_t i = size_t(std::atoi(a1.c_str()));
        if (i >= state_.restore.size()) return;
        const std::string id = state_.restore[i].id;
        close_modal();
        start_job(
            "restore", loc_.tr("rp.job"), [this, id](const ProgressFn& pr, const std::atomic<bool>* c) { return be_.restore_apply(id, pr, c); },
            [this](const OpResult& r) {
                if (!r.ok && !r.cancelled) show_error(r.error);
                else if (r.ok) set_toast(loc_.tr("toast.rp_done"));
                refresh_library();
                refresh_restore();
            });
        return;
    }
    if (k == "toastx") {
        state_.toast.clear();
        toast_left_ = 0;
        if (doc_) set_inner(element("toastbox"), view_toast(state_, loc_));
        rebuild_nav();
        return;
    }
    if (k == "reportfromerr") {
        close_modal();
        return do_action("report");
    }
    if (k == "report") {
        Modal m;
        m.kind = ModalKind::Report;
        m.install_name = a1;   // "report|<mod>": the problem is with that mod
        state_.rep = ReportState{};
        open_modal(std::move(m));
        return load_report_mods();
    }
    if (k == "reportok") {   // write the report straight into Downloads: no Windows dialog; the modal then says where it went
        const std::string dir = be_.downloads_dir();
        if (dir.empty()) return do_action("repother");
        char stamp[32];
        const std::time_t now = std::time(nullptr);
        std::tm tmv{};
#ifdef _WIN32
        localtime_s(&tmv, &now);
#else
        localtime_r(&now, &tmv);
#endif
        std::strftime(stamp, sizeof stamp, "%Y-%m-%d-%H%M", &tmv);
        const std::string path = std::filesystem::path(dir + (loc_.language().compare(0, 2, "pt") == 0 ? "/desmm-relatorio-" : "/desmm-report-") + stamp + ".zip").make_preferred().string();
        ++busy_;
        auto res = std::make_shared<OpResult>();
        const std::string about = state_.modal.install_name;
        const std::string code = report_code_text();
        worker_.submit([this, path, res, about, code] {
            *res = be_.make_report(path, code);
            main_.push([this, res, path, about] {
                --busy_;
                if (!res->ok) return show_error(res->error);
                Modal m;
                m.kind = ModalKind::Report;
                m.install_name = about;
                m.arg = path;
                open_modal(std::move(m));
            });
        });
        return;
    }
    if (k == "repshow") {
        if (!state_.modal.arg.empty()) be_.reveal_in_folder(state_.modal.arg);
        return;
    }
    if (k == "repcopy") {
        if (plat_.set_clipboard && !state_.modal.arg.empty()) {
            plat_.set_clipboard(state_.modal.arg);
            set_toast(loc_.tr("rep.copied"));
        }
        return;
    }
    if (k == "repissue") return open_report_issue();
    if (k == "repother") {   // when the folder cannot be written or the person wants it elsewhere; the window stays: opening the issue comes next
        const std::string about = state_.modal.install_name;
        const std::string code = report_code_text();
        if (plat_.pick_save_zip) plat_.pick_save_zip("desmm-report.zip", [this, about, code](const std::string& path) {
            if (path.empty()) return;   // cancelled: the window is still there, as it was
            main_.push([this, path, about, code] {
                ++busy_;
                auto res = std::make_shared<OpResult>();
                worker_.submit([this, path, res, about, code] {
                    *res = be_.make_report(path, code);
                    main_.push([this, res, path, about] {
                        --busy_;
                        if (!res->ok) return show_error(res->error);
                        Modal m;
                        m.kind = ModalKind::Report;
                        m.install_name = about;
                        m.arg = path;
                        m.note = "elsewhere";
                        open_modal(std::move(m));
                    });
                });
            });
        });
        return;
    }
    if (k == "pcpick") {   // "Install from this computer": recent downloads in a list first, the file dialog only as the last choice
        if (state_.modal.kind != ModalKind::None || state_.screen == Screen::Setup) return;
        ++busy_;
        auto files = std::make_shared<std::vector<LocalFile>>();
        worker_.submit([this, files] {
            *files = be_.list_downloads(30);
            main_.push([this, files] {
                --busy_;
                if (state_.modal.kind != ModalKind::None) return;
                Modal m;
                m.kind = ModalKind::PcPick;
                m.arg = be_.downloads_dir();
                for (const auto& f : *files) {
                    DropItem it;
                    it.path = f.path;
                    it.name = f.name;
                    it.status = "file";
                    it.checked = false;
                    it.detail = human_size(f.size) + " · " + format_date_unix(f.modified_unix, state_.lang);
                    m.drops.push_back(std::move(it));
                }
                open_modal(std::move(m));
            });
        });
        return;
    }
    if (k == "pcgo") {
        std::vector<std::string> picked;
        for (const auto& it : state_.modal.drops)
            if (it.checked) picked.push_back(it.path);
        close_modal();
        if (picked.empty()) return;
        drop_batch_ = std::move(picked);
        return review_drops();
    }
    if (k == "about") {
        Modal m;
        m.kind = ModalKind::About;
        return open_modal(std::move(m));
    }
    if (k == "licenses") {
        Modal m;
        m.kind = ModalKind::Licenses;
        std::ifstream f(path_from_utf8(assets_dir_ + "/licenses/third-party.txt"), std::ios::binary);
        m.arg.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
        if (m.arg.empty()) m.arg = "(licenses/third-party.txt is missing from the program's assets folder)";
        return open_modal(std::move(m));
    }
}

// --- timers ---------------------------------------------------------------------------------------------------------

bool App::update(double dt) {
    if (router_.tracker().generation() != prompt_gen_) sync_prompt_style();
    if (drop_review_due_ && !state_.dragging && state_.modal.kind == ModalKind::None) review_drops();
    const int ran = main_.drain();
    if (ran) dirty_ = true;
    pump_nxm();   // a link that waited for a dialog to close
    offer_self_update();
    offer_nexus_login();
    tick_nexus_flow(dt);
    tick_queue_dialog(dt);
    poll_in_ -= dt;
    if (poll_in_ <= 0 && state_.screen != Screen::Setup) {
        poll_in_ = 2.5;
        poll_game();
    }
    if (state_.done_left > 0 && (state_.done_left -= dt) <= 0) {
        state_.done_left = 0;
        state_.done_btn.clear();
        rebuild_regions();
    }
    if (state_.coll.copied_left > 0) {
        state_.coll.copied_left -= dt;
        if (state_.coll.copied_left <= 0) {
            state_.coll.copied_left = 0;
            rebuild_regions();
            dirty_ = true;
        }
    }
    if (toast_left_ > 0) {
        toast_left_ -= dt;
        if (toast_left_ <= 0) {
            state_.toast.clear();
            if (doc_) {
        set_inner(element("foot"), view_foot(state_, loc_));
        set_inner(element("toastbox"), view_toast(state_, loc_));
    }
            dirty_ = true;
        }
    }
    tick_settle(dt);
    scroll_by_stick(dt);
    tick_osk_hold(dt);
    tick_play_hold(dt);
    if (media_dirty_) refresh_media();
    if (player_) place_video();
    std::vector<UiAction> acts;
    router_.update(float(dt), acts);
    for (UiAction a : acts) handle_ui_action(a);
    if (ctx_) ctx_->Update();
    const bool d = dirty_;
    dirty_ = false;
    return d || animating();
}

int App::next_wake_ms() const {
    const bool pulsing = state_.first_done && state_.screen == Screen::Library && !state_.lib.game_running;
    if (osk_hold_ != UiAction::None || media_dirty_ || play_hold_ >= 0) return 16;
    if (scroll_v_ != 0) return 8;   // the right stick is held: scroll smoothly
    if (pulsing) return 33;
    int ms = int(std::max(0.0, poll_in_) * 1000.0) + 1;
    if (state_.screen == Screen::Setup) ms = -1;
    if (flow_ && flow_->active()) ms = ms < 0 ? 300 : std::min(ms, 300);
    if (state_.modal.kind == ModalKind::Queue || state_.modal.kind == ModalKind::QueueManual) ms = ms < 0 ? 300 : std::min(ms, 300);
    for (double due : {settle_in_, follow_in_})
        if (due > 0) ms = ms < 0 ? int(due * 1000) + 1 : std::min(ms, int(due * 1000) + 1);
    if (toast_left_ > 0) ms = ms < 0 ? int(toast_left_ * 1000) + 1 : std::min(ms, int(toast_left_ * 1000) + 1);
    if (state_.done_left > 0) ms = ms < 0 ? int(state_.done_left * 1000) + 1 : std::min(ms, int(state_.done_left * 1000) + 1);
    if (state_.coll.copied_left > 0) ms = ms < 0 ? int(state_.coll.copied_left * 1000) + 1 : std::min(ms, int(state_.coll.copied_left * 1000) + 1);
    // the fog drifts a few pixels a second: ten frames a second look smooth and keep an idle window cheap on a weak PC
    // (five on the software renderer; see docs/performance.md)
    if (fog_running()) ms = ms < 0 ? fog_interval_ms_ : std::min(ms, fog_interval_ms_);
    return ms;
}

bool App::animating() const {
    // The Play button pulses after the first install; nothing else in the document animates on its own (progress arrives
    // as events). The fog is not here: it moves under the document and never makes it draw again (see fog_running()).
    return scroll_v_ != 0 || (state_.first_done && state_.screen == Screen::Library && !state_.lib.game_running);
}

// --- mouse / drag ---------------------------------------------------------------------------------------------------

void App::on_mouse_move(int x, int y) {
    if (kb_mode_) {
        kb_mode_ = false;
        clear_kb_focus();
    }
    std::vector<UiAction> none;
    router_.feed(InputEvent::mouse_move(), none);   // device switch only (no actions)
    if (drag_mouse_down_) drag_update(x, y);
    if (ctx_ && !drag_mouse_down_) refresh_ctx(ctx_->GetElementAtPoint(Rml::Vector2f(float(x), float(y))));
    dirty_ = true;
}

void App::on_mouse_button(int x, int y, bool down) {
    kb_mode_ = false;
    if (down) {
        drag_mouse_down_ = false;
        dragging_ = false;
        if (ctx_ && state_.screen == Screen::Library && state_.modal.kind == ModalKind::None) {
            Rml::Element* e = ctx_->GetElementAtPoint(Rml::Vector2f(float(x), float(y)));
            Rml::Element* row = nullptr;
            bool on_control = false;
            for (Rml::Element* c = e; c; c = c->GetParentNode()) {
                if (c->IsClassSet("switch") || c->IsClassSet("arr") || c->GetTagName() == "button") on_control = true;
                if (c->IsClassSet("row")) {
                    row = c;
                    break;
                }
            }
            if (row && !on_control) {
                drag_name_ = row->GetAttribute<Rml::String>("data-mod", "");
                drag_x0_ = x;
                drag_y0_ = y;
                drag_mouse_down_ = !drag_name_.empty();
            }
        }
        suppress_click_ = false;
    } else {
        if (drag_mouse_down_ && dragging_) {
            drag_finish(x, y);
            suppress_click_ = true;
        }
        drag_mouse_down_ = false;
        dragging_ = false;
    }
    dirty_ = true;
}

void App::drag_update(int x, int y) {
    if (!dragging_) {
        if (std::abs(x - drag_x0_) + std::abs(y - drag_y0_) < 8) return;
        dragging_ = true;
    }
    // mark the row under the pointer as the drop target
    drag_target_ = -1;
    for (const auto& c : nav_elements_) {
        if (c.second->IsClassSet("droptop")) c.second->SetClass("droptop", false);
        if (c.second->IsClassSet("dropbottom")) c.second->SetClass("dropbottom", false);
    }
    Rml::Element* e = ctx_ ? ctx_->GetElementAtPoint(Rml::Vector2f(float(x), float(y))) : nullptr;
    for (Rml::Element* c = e; c; c = c->GetParentNode())
        if (c->IsClassSet("row")) {
            const std::string name = c->GetAttribute<Rml::String>("data-mod", "");
            const Rml::Vector2f off = c->GetAbsoluteOffset(Rml::BoxArea::Border);
            const float h = c->GetBox().GetSize(Rml::BoxArea::Border).y;
            const bool upper = float(y) < off.y + h * 0.5f;
            for (size_t i = 0; i < state_.lib.mods.size(); ++i)
                if (state_.lib.mods[i].name == name) drag_target_ = int(i) + (upper ? 0 : 1);
            c->SetClass(upper ? "droptop" : "dropbottom", true);
            break;
        }
    dirty_ = true;
}

void App::drag_finish(int x, int y) {
    (void)x;
    (void)y;
    const int target = drag_target_;
    const std::string name = drag_name_;
    drag_cancel();
    if (target >= 0) drop_mod_at(name, target);
}

void App::drag_cancel() {
    for (const auto& c : nav_elements_) {
        c.second->SetClass("droptop", false);
        c.second->SetClass("dropbottom", false);
    }
    dragging_ = false;
    drag_mouse_down_ = false;
    drag_target_ = -1;
}

// --- drop files -----------------------------------------------------------------------------------------------------

void App::on_drop_begin() {
    if (state_.screen == Screen::Setup) return;
    drop_batch_.clear();
    state_.dragging = true;
    rebuild_regions();
}

void App::on_drop_end() {
    if (!state_.dragging) return;
    state_.dragging = false;
    rebuild_regions();
    if (!drop_batch_.empty()) drop_review_due_ = true;
}

void App::on_drop_file(const std::string& path) {
    if (state_.screen == Screen::Setup) return;
    state_.dragging = false;
    drop_batch_.push_back(path);
    drop_review_due_ = true;   // reviewed once the event loop has handed over everything that was dropped together
    rebuild_regions();
}

namespace {
// "Mod name v1.2.zip" -> "1.2": the version a file name suggests (the archive itself carries none the manager can read)
std::string version_in_name(const std::string& file) {
    const size_t slash = file.find_last_of("/\\");
    const std::string n = slash == std::string::npos ? file : file.substr(slash + 1);
    for (size_t i = 0; i < n.size(); ++i) {
        if (!std::isdigit(static_cast<unsigned char>(n[i]))) continue;
        if (i > 0 && std::isalnum(static_cast<unsigned char>(n[i - 1])) && n[i - 1] != 'v' && n[i - 1] != 'V') continue;
        size_t j = i;
        int dots = 0;
        while (j < n.size() && (std::isdigit(static_cast<unsigned char>(n[j])) || (n[j] == '.' && j + 1 < n.size() && std::isdigit(static_cast<unsigned char>(n[j + 1]))))) dots += n[j++] == '.';
        if (dots >= 1) return n.substr(i, j - i);
        i = j;
    }
    return {};
}
}  // namespace

void App::review_drops() {
    std::vector<std::string> paths = std::move(drop_batch_);
    drop_batch_.clear();
    drop_review_due_ = false;
    if (paths.empty() || state_.screen == Screen::Setup) return;
    ++busy_;
    auto items = std::make_shared<std::vector<DropItem>>();
    worker_.submit([this, paths, items] {
        for (const auto& path : paths) {
            DropItem it;
            it.path = path;
            const AnalysisResult an = be_.analyze(path);
            it.version = version_in_name(path);
            if (!an.ok) {
                it.status = "invalid";
                it.detail = error_text(loc_, an.error);
                it.checked = false;
                const size_t slash = path.find_last_of("/\\");
                it.name = slash == std::string::npos ? path : path.substr(slash + 1);
            } else if (an.compat.blocks) {
                it.status = "invalid";
                it.detail = compat_headline(an.compat, loc_.language());
                it.checked = false;
                it.name = an.suggested_name;
            } else {
                it.name = an.suggested_name;
                it.replace = an.already_installed;
                it.variants = an.needs_choice ? int(an.variants.size()) : 0;
                it.status = an.needs_choice ? "choice" : "new";
            }
            items->push_back(std::move(it));
        }
        main_.push([this, items] {
            --busy_;
            for (auto& it : *items) {
                if (it.status == "invalid") continue;
                const ModRow* inst = nullptr;
                for (const auto& m : state_.lib.mods)
                    if (m.name == it.name) inst = &m;
                if (!it.replace) continue;
                it.detail = inst ? inst->version : std::string();
                bool comparable = false;
                const int cmp = (!it.version.empty() && !it.detail.empty()) ? compare_versions(it.version, it.detail, &comparable) : 0;
                if (it.status == "choice") continue;
                if (comparable && cmp > 0) it.status = "update";
                else if (comparable && cmp < 0) {
                    it.status = "newer";
                    it.checked = false;
                } else if (comparable) it.status = "same";
                else it.status = "replace";
            }
            Modal m;
            m.kind = ModalKind::DropReview;
            m.drops = std::move(*items);
            open_modal(std::move(m));
        });
    });
}

void App::install_dropped() {
    std::vector<DropItem> picked;
    for (const auto& it : state_.modal.drops)
        if (it.checked && it.status != "invalid") picked.push_back(it);
    close_modal();
    bool asked = false;
    for (const auto& it : picked) {
        if (it.status == "choice") {   // the versions inside are asked about one archive at a time
            if (!asked) begin_install(it.path, it.replace);
            asked = true;
            continue;
        }
        run_install(it.path, it.name, -1, it.replace);
    }
}

// --- keyboard / controller ------------------------------------------------------------------------------------------

bool App::text_field_focused() const {
    if (!ctx_) return false;
    if (state_.osk.open) return true;
    Rml::Element* f = ctx_->GetFocusElement();
    if (!f) return false;
    const std::string& tag = f->GetTagName();
    return tag == "input" || tag == "textarea";
}

bool App::on_key(Key k, bool down, bool shift, bool ctrl) {
    if (state_.osk.open) {
        if (down) osk_key_press(k, ctrl);
        return true;
    }
    if (state_.viewer.open && (ctrl || k == Key::Tab)) return true;   // nothing under the picture answers
    if (ctrl && k == Key::O) {
        if (down && state_.modal.kind == ModalKind::None && state_.screen != Screen::Setup) do_action("pcpick");
        else if (down && state_.modal.kind == ModalKind::PcPick) do_action("instfile");   // the same shortcut inside the dialog: look in another folder
        return true;
    }
    if (k == Key::F5) {   // the list again, as in Explorer
        if (down && state_.modal.kind == ModalKind::None && state_.screen == Screen::Library) do_action("refreshlib");
        return true;
    }
    if (shift && k == Key::U && !text_field_focused()) {   // U is the Mod Manager's update, Shift+U is Soulbrandt's
        if (down && state_.modal.kind == ModalKind::None && state_.screen != Screen::Setup) do_action("gameupd");
        return true;
    }
    if (ctrl && k == Key::V && state_.screen == Screen::Collections && state_.coll.tab == "install" && state_.modal.kind == ModalKind::None && !text_field_focused()) {
        if (down) do_action("cpaste");   // Ctrl+V on the install tab pastes the code from the clipboard
        return true;
    }
    if (text_field_focused()) {
        // A text field has the keyboard: typing belongs to RmlUi. Only Esc and (in a one-line field) Enter are ours.
        if (!down) return false;
        if (k == Key::Tab) {   // leave the field and go on in the Tab order
            ctx_->GetFocusElement()->Blur();
            kb_mode_ = true;
            tab_focus(!shift);
            return true;
        }
        if (k == Key::Escape) {
            if (state_.modal.kind != ModalKind::None) close_modal();
            else if (Rml::Element* f = ctx_->GetFocusElement()) f->Blur();
            return true;
        }
        if (k == Key::Enter && ctx_->GetFocusElement()->GetTagName() == "input") {
            if (state_.modal.kind != ModalKind::None) confirm_text_dialog();
            else if (state_.screen == Screen::Explore) do_action("nxsearch");
            return true;
        }
        return false;
    }
    if (k == Key::Tab) {
        if (down) {
            router_.tracker().note(InputEvent::key_down(k));
            kb_mode_ = true;
            tab_focus(!shift);
        }
        return true;
    }
    std::vector<UiAction> acts;
    if (down) router_.feed(InputEvent::key_down(k), acts);
    else router_.feed(InputEvent::key_up(k), acts);
    for (UiAction a : acts) handle_ui_action(a);
    return !acts.empty();
}

constexpr double kPlayTap = 0.25, kPlayHold = 0.7;   // up to the first it is a tap; from there the button fills, and letting go early does nothing

/// What holding hold_btn_ does can be done now.
bool App::hold_allowed() const {
    if (state_.modal.kind != ModalKind::None || state_.osk.open || state_.viewer.open || state_.screen == Screen::Setup) return false;
    if (hold_btn_ == PadButton::RightStick) return !state_.reduce_motion;
    return hold_btn_ == PadButton::Start ? can_play(state_) : game_update_available(state_);
}

void App::show_play_hold() {
    Rml::Element* fill = element(hold_btn_ == PadButton::Start ? "playfill" : hold_btn_ == PadButton::RightStick ? "fogfill" : "gamefill");
    if (!fill) return;
    const int pct = play_hold_ < kPlayTap ? 0 : int(std::min(1.0, (play_hold_ - kPlayTap) / (kPlayHold - kPlayTap)) * 100);   // a tap shows nothing
    fill->SetProperty("width", std::to_string(pct) + "%");
    dirty_ = true;
}

void App::tick_play_hold(double dt) {
    if (play_hold_ < 0) return;
    if (!hold_allowed()) {   // something else came up meanwhile
        play_hold_ = -1;
        return show_play_hold();
    }
    play_hold_ += std::min(dt, 0.1);   // a long sleep before the first frame must not count
    show_play_hold();
    if (play_hold_ < kPlayHold) return;
    play_hold_ = -1;
    show_play_hold();
    kb_mode_ = true;
    do_action(hold_btn_ == PadButton::Start ? "play" : hold_btn_ == PadButton::RightStick ? "fogtog" : "gameupd");
}

void App::on_pad_button(PadButton b, bool down, PadFamily f) {
    if (nexus_window_open()) {   // the controller is that window's; letting go still ends what began here
        flow_->pad_button(b, down, f);
        if (down) return;
    }
    if (b == PadButton::Start || b == PadButton::Back || b == PadButton::RightStick) {
        const PadButton before = hold_btn_;
        if (play_hold_ < 0) hold_btn_ = b;
        if (down && play_hold_ < 0 && hold_allowed()) {
            router_.tracker().note(InputEvent::pad_down(b, f));
            sync_prompt_style();
            play_hold_ = 0;
            return;
        }
        if (down && play_hold_ >= 0 && b != hold_btn_) return;   // both at once: the first one goes on
        if (play_hold_ < 0) hold_btn_ = before;
        if (!down && play_hold_ >= 0 && b == hold_btn_) {   // a tap is the button's usual job; a hold given up half way is a change of mind: nothing
            const bool tap = play_hold_ < kPlayTap;
            play_hold_ = -1;
            show_play_hold();
            if (!tap) return;
            return handle_ui_action(b == PadButton::Start ? UiAction::Primary : b == PadButton::RightStick ? UiAction::Fog : UiAction::Select);
        }
    }
    std::vector<UiAction> acts;
    router_.feed(down ? InputEvent::pad_down(b, f) : InputEvent::pad_up(b, f), acts);
    for (UiAction a : acts) handle_ui_action(a);
    const UiAction held = b == PadButton::West ? UiAction::Search : b == PadButton::North ? UiAction::Context : UiAction::None;
    if (held != UiAction::None && state_.osk.open && down) osk_hold(held);
    else if (held != UiAction::None && held == osk_hold_) osk_hold(UiAction::None);
}

void App::on_pad_axis(PadAxis a, float v, PadFamily f) {
    std::vector<UiAction> acts;
    if (nexus_window_open()) flow_->pad_axis(a, v, f), v = 0;
    if (a == PadAxis::RightY) {
        const float before = scroll_v_;
        scroll_v_ = state_.osk.open || state_.viewer.open ? 0.f : stick_scroll_speed(v);
        router_.feed(InputEvent::pad_axis(a, v, f), acts);   // only so the hints follow the device
        if (scroll_v_ != 0 && !kb_mode_) {
            kb_mode_ = true;
            if (ctx_) ctx_->ProcessMouseLeave();
            mark_active_panel();
        }
        if (scroll_v_ == 0 && before != 0) refocus_visible();
        return;
    }
    router_.feed(InputEvent::pad_axis(a, v, f), acts);
    for (UiAction x : acts) handle_ui_action(x);
}

void App::on_pad_connected(PadFamily f) {
    std::vector<UiAction> acts;
    router_.feed(InputEvent::pad_connected(f), acts);
}

Rml::Element* App::scroller_of(Rml::Element* e) const {
    for (Rml::Element* sc = e ? e->GetParentNode() : nullptr; sc; sc = sc->GetParentNode())
        if (sc->GetScrollHeight() > sc->GetClientHeight() + 1 && sc->GetClientHeight() > 0 && sc->GetId() != "win" && sc->GetTagName() != "body") return sc;
    return nullptr;
}

void App::refresh_nav_rects() {
    for (const auto& [id, e] : nav_elements_) {
        const Rml::Vector2f off = e->GetAbsoluteOffset(Rml::BoxArea::Border), size = e->GetBox().GetSize(Rml::BoxArea::Border);
        nav_.set_rect(id, Rect{off.x, off.y, size.x, size.y});
    }
}

Rml::Element* App::stick_scroller() const {
    auto f = nav_elements_.find(nav_.focused());
    if (f != nav_elements_.end()) {
        if (Rml::Element* sc = scroller_of(f->second)) return sc;
        for (Rml::Element* e = f->second; e; e = e->GetParentNode())   // inside a panel the stick is that panel's, even when all of it shows already
            if (e->IsClassSet("pane") || e->IsClassSet("side")) return nullptr;
    }
    if (state_.modal.kind != ModalKind::None) {
        for (const auto& [id, e] : nav_elements_)
            if (id.rfind("modal|", 0) == 0)
                if (Rml::Element* sc = scroller_of(e)) return sc;
        if (Rml::Element* box = element("modal")) {   // a text nobody can focus (the licences): the box that scrolls it
            Rml::ElementList inside;
            box->QuerySelectorAll(inside, ".lic, .mscroll, .dlist");
            for (Rml::Element* e : inside)
                if (e->GetClientHeight() > 0 && e->GetScrollHeight() > e->GetClientHeight() + 1) return e;
        }
        return nullptr;
    }
    for (const char* id : {"listscroll", "sidescroll"})
        if (Rml::Element* e = element(id); e && e->GetScrollHeight() > e->GetClientHeight() + 1) return e;
    return nullptr;
}

void App::scroll_by_stick(double dt) {
    if (scroll_v_ == 0 || !ctx_) return;
    Rml::Element* sc = stick_scroller();
    if (!sc) return;
    const float step = scroll_v_ * 2400.f * ctx_->GetDensityIndependentPixelRatio() * float(std::min(dt, 0.05));   // a long sleep before the first frame must not jump
    const float top = std::clamp(sc->GetScrollTop() + step, 0.f, std::max(0.f, sc->GetScrollHeight() - sc->GetClientHeight()));
    if (top == sc->GetScrollTop()) return;
    sc->SetScrollTop(top);
    dirty_ = true;
}

bool App::refocus_visible() {
    auto f = nav_elements_.find(nav_.focused());
    if (f == nav_elements_.end()) return false;
    Rml::Element* sc = scroller_of(f->second);
    if (!sc) return false;
    const float top = sc->GetAbsoluteOffset(Rml::BoxArea::Padding).y, bottom = top + sc->GetClientHeight();
    auto shown = [&](Rml::Element* e) {   // how much of it shows, 0..1 (1 when it fills the box)
        const float y = e->GetAbsoluteOffset(Rml::BoxArea::Border).y, h = e->GetBox().GetSize(Rml::BoxArea::Border).y;
        return h <= 0 ? 0.f : (std::min(y + h, bottom) - std::max(y, top)) / std::min(h, bottom - top);
    };
    if (shown(f->second) >= 0.5f) return false;
    const std::string group = nav_.group_of(f->first);
    const Rml::Vector2f was = f->second->GetAbsoluteOffset(Rml::BoxArea::Border);
    std::string best;
    float bd = 0;
    for (const auto& [id, e] : nav_elements_) {
        if (nav_.group_of(id) != group || !sc->Contains(e)) continue;
        const float part = shown(e);
        if (part < 0.5f) continue;
        const Rml::Vector2f p = e->GetAbsoluteOffset(Rml::BoxArea::Border);
        const float d = std::fabs(p.y - was.y) + std::fabs(p.x - was.x) * 0.5f + (1.f - std::min(part, 1.f)) * 2000.f;   // whole ones first, then the nearest, same column
        if (best.empty() || d < bd) best = id, bd = d;
    }
    if (best.empty() || !nav_.focus(best)) return false;
    if (kb_mode_) {   // the ring only: the box stays where the player left it
        const float keep = sc->GetScrollTop();
        focus_node(best);
        sc->SetScrollTop(keep);
    }
    return true;
}

void App::toggle_filters() {
    if (state_.modal.kind != ModalKind::None || state_.screen != Screen::Explore) return;
    refresh_nav_rects();
    if (nav_.group_of(nav_.focused()) == "filters") {
        const std::string back = nav_.last_in_group("cards");
        if (back.empty() || !nav_.focus(back)) nav_.focus_first("cards");
    } else {
        nav_.focus("filters|input");   // always the search field: the other filters are to its right and below
    }
    if (!nav_.focused().empty()) focus_node(nav_.focused());
}

void App::move_focus(Dir d) {
    if ((d == Dir::Left || d == Dir::Right) && nav_.focused() == "side|photo") {   // on the picture: the one before / after; Left of the first goes back to the list
        const std::string id = shown_media_id();
        const MediaSet* g = media_of(state_, id);
        if (g && step_media(id, g->at + (d == Dir::Right ? 1 : -1))) return;
        if (d == Dir::Right) return;
        const std::string home = state_.screen == Screen::Explore ? "card|" + id : "row|" + state_.sel;   // the mod these pictures are of, not whatever is nearest
        if (nav_.has_node(home)) return focus_node(home);
    }
    refresh_nav_rects();
    if (nav_.focused().empty()) {
        if (state_.modal.kind != ModalKind::None) nav_.focus_first("modal");
        else if (state_.screen == Screen::Setup) {
            // the marked copy first (spec 02), else the first thing
            for (size_t i = 0; i < state_.setup.copies.size(); ++i)
                if (state_.setup.copies[i].dir == state_.setup.program_dir && nav_.focus("setup|setup_copy|" + std::to_string(i))) break;
            if (nav_.focused().empty()) nav_.focus_first("setup");
        }
        else if (state_.screen != Screen::Restore || !nav_.focus("main|rpnew")) nav_.focus_first("list");
        if (nav_.focused().empty()) nav_.focus_first("cards");
        if (nav_.focused().empty()) nav_.focus_first("main");
        if (!nav_.focused().empty()) focus_node(nav_.focused());
        return;
    }
    const char* tab = state_.screen == Screen::Library ? "lib" : state_.screen == Screen::Explore ? "explore" : state_.screen == Screen::Collections ? "coll" : "restore";
    const std::string current_tab = std::string("tabs|go|") + tab, from = nav_.focused();
    if (d == Dir::Up && from.rfind("foot|", 0) == 0 && nav_.has_node(foot_origin_)) return focus_node(foot_origin_);   // back to where the bar was entered from
    if (change_panel(d)) return;
    if (nav_.move(d)) {
        if (nav_.focused().rfind("tabs|go|", 0) == 0) top_origin_.clear();   // back at the pages: Down starts a page again
        if (nav_.focused().rfind("foot|", 0) == 0 && from.rfind("foot|", 0) != 0) foot_origin_ = from;
        // coming up from the page, the tabs are entered at the current one, not at whichever happens to be above
        const bool enters = d == Dir::Up && from.rfind("tabs|", 0) != 0 && nav_.focused().rfind("tabs|", 0) == 0 && nav_elements_.count(current_tab);
        focus_node(enters ? current_tab : nav_.focused());
        return;
    }
    // nothing further in that direction: a scrolling box still shows what is above / below the focused thing
    if ((d == Dir::Up || d == Dir::Down) && nav_elements_.count(nav_.focused())) {
        Rml::Element* sc = nav_elements_[nav_.focused()]->GetParentNode();
        while (sc && !(sc->GetScrollHeight() > sc->GetClientHeight() + 1 && sc->GetClientHeight() > 0 && sc->GetId() != "win")) sc = sc->GetParentNode();
        if (sc) {
            const float max_top = sc->GetScrollHeight() - sc->GetClientHeight();
            const float before = sc->GetScrollTop();
            // down to the end, but never so far that the thing with the ring leaves the box: the player would lose sight of it
            const float own = nav_elements_[nav_.focused()]->GetAbsoluteOffset(Rml::BoxArea::Border).y - sc->GetAbsoluteOffset(Rml::BoxArea::Padding).y;
            sc->SetScrollTop(d == Dir::Up ? 0.f : std::max(before, std::min(max_top, before + own - 8.f)));
            dirty_ = true;
            if (d != Dir::Up || before > 1.f) return;
        }
        // Up from the top of a page always reaches the tabs, also from a button that sits under an empty part of the header
        if (d == Dir::Up && state_.modal.kind == ModalKind::None && state_.screen != Screen::Setup && nav_.focused().rfind("tabs|", 0) != 0 && nav_.focused().rfind("top|", 0) != 0) {
            focus_node(current_tab);
        }
    }
}

/// The two panels of Library and Explore: Up and Down stay in the one that has the ring (Up from the top of the right one is the header above it),
/// Left and Right change the panel. True when this press was dealt with here.
bool App::change_panel(Dir d) {
    if (state_.modal.kind != ModalKind::None || (state_.screen != Screen::Library && state_.screen != Screen::Explore)) return false;
    const std::string from = nav_.focused(), g = nav_.group_of(from);
    if (d == Dir::Down && (g == "top" || g == "tabs") && from.rfind("tabs|go|", 0) != 0 && nav_.has_node(top_origin_)) {
        focus_node(top_origin_);
        return true;
    }
    if (g == "side") {
        if (!nav_.next_in_group(d).empty()) return false;
        if (d == Dir::Up) {
            if (auto f = nav_elements_.find(from); f != nav_elements_.end())
                if (Rml::Element* sc = scroller_of(f->second); sc && sc->GetScrollTop() > 1.f) {   // first what is still hidden above it
                    sc->SetScrollTop(0.f);
                    dirty_ = true;
                    return true;
                }
            if (nav_.focus("tabs|pcpick")) {
                top_origin_ = from;
                focus_node("tabs|pcpick");
                return true;
            }
            return false;
        }
        if (d == Dir::Right) return true;
        if (d == Dir::Left) {
            const bool explore = state_.screen == Screen::Explore;
            for (const std::string& id : {nav_.last_in_group(explore ? "cards" : "list"), explore ? "card|" + state_.ex.sel : "row|" + state_.sel})
                if (!id.empty() && nav_.focus(id)) {
                    focus_node(id);
                    return true;
                }
        }
        return false;
    }
    if (d == Dir::Right && (g == "filters" || g == "main") && nav_.next_in_group(d).empty()) {   // past the last button of a row: the other panel, never the header
        const Rml::Vector2f at = nav_elements_.count(from) ? nav_elements_[from]->GetAbsoluteOffset(Rml::BoxArea::Border) : Rml::Vector2f(0, 0);
        std::string best;
        float bd = 0;
        for (const auto& [id, e] : nav_elements_) {
            if (nav_.group_of(id) != "side" || !laid_out(e)) continue;
            const float y = e->GetAbsoluteOffset(Rml::BoxArea::Border).y, h = e->GetBox().GetSize(Rml::BoxArea::Border).y;
            if (Rml::Element* sc = scroller_of(e)) {   // only what shows
                const float top = sc->GetAbsoluteOffset(Rml::BoxArea::Padding).y;
                if (y + h * 0.5f < top || y + h * 0.5f > top + sc->GetClientHeight()) continue;
            }
            const float dist = std::fabs(y - at.y);
            if (best.empty() || dist < bd) best = id, bd = dist;
        }
        if (!best.empty() && nav_.focus(best)) focus_node(best);
        return true;
    }
    return false;
}

void App::tab_focus(bool forward) {
    const int n = int(nav_order_.size());
    if (n == 0) return;
    int cur = -1;
    for (int i = 0; i < n; ++i)
        if (nav_order_[i] == nav_.focused()) cur = i;
    for (int step = 1; step <= n; ++step) {
        const int i = cur < 0 ? (forward ? step - 1 : n - step) : ((cur + (forward ? step : n - step)) % n);
        if (nav_.focus(nav_order_[i])) {
            focus_node(nav_order_[i]);
            return;
        }
    }
}

void App::click_focused() {
    if (nav_.focused().empty()) return;
    auto it = nav_elements_.find(nav_.focused());
    if (it == nav_elements_.end()) return;
    Rml::Element* e = it->second;
    const std::string& tag = e->GetTagName();
    if (tag == "input" || tag == "textarea") {
        if (router_.tracker().device() == Device::Controller && open_osk(e)) return;   // no keyboard in hand: the one on the screen
        e->Focus();
        return;
    }
    const std::string act = e->GetAttribute<Rml::String>("data-act", "");
    if (!act.empty()) dispatch(act);
}

void App::open_library_page(const std::string& name) {
    for (const auto& m : state_.lib.mods) {
        if (m.name != name) continue;
        if (const std::string page = library_page_of(state_, m); !page.empty()) open_url_for(page);
        else set_toast(loc_.tr("lib.nopage"));
        return;
    }
}

void App::handle_ui_action(UiAction a) {
    const bool pad_or_key = true;
    (void)pad_or_key;
    if (a != UiAction::None && state_.osk.open) return osk_action(a);
    if (a != UiAction::None && state_.viewer.open) return viewer_action(a);
    const bool was_kb = kb_mode_;
    if (a != UiAction::None) kb_mode_ = true;
    if (!was_kb && kb_mode_ && ctx_) ctx_->ProcessMouseLeave();   // what the resting mouse points at stops looking selected; it comes back when the mouse moves
    if (a != UiAction::Accept) panel_focus_pending_ = false;
    // Scrolled away with the wheel or the stick: the first press only brings the ring to something that shows.
    if ((a == UiAction::Up || a == UiAction::Down || a == UiAction::Left || a == UiAction::Right || a == UiAction::Accept || a == UiAction::Context) && refocus_visible()) return;
    // After the mouse, the first direction press only brings the ring back where it was (it does not also move it).
    if (!was_kb && (a == UiAction::Up || a == UiAction::Down || a == UiAction::Left || a == UiAction::Right) && !nav_.focused().empty() && nav_elements_.count(nav_.focused())) {
        focus_node(nav_.focused());
        return;
    }
    const bool in_modal = state_.modal.kind != ModalKind::None;
    if (state_.modal.kind == ModalKind::Quick) {   // each line's own button
        const char* act = a == UiAction::Context ? "help" : a == UiAction::Search ? "coopshare" : a == UiAction::Fog ? "fogtog" : a == UiAction::TabNext ? "openmods" : a == UiAction::TabPrev ? "langs" : a == UiAction::PageDown ? "about" : a == UiAction::PageUp ? "updgame" : a == UiAction::Select ? "updmm" : nullptr;
        if (act) {
            if (nav_elements_.count(std::string("modal|quick|") + act)) do_action(std::string("quick|") + act);
            return;
        }
        if (a == UiAction::Primary) {   // the first line, Play: opening the menu was the question, so this starts the game
            if (nav_elements_.count("modal|quick|playok")) return do_action("quick|playok");
            return close_modal();
        }
    }
    switch (a) {
        case UiAction::Up: move_focus(Dir::Up); break;
        case UiAction::Down: move_focus(Dir::Down); break;
        case UiAction::Left: move_focus(Dir::Left); break;
        case UiAction::Right: move_focus(Dir::Right); break;
        case UiAction::Accept:
            if (!in_modal && state_.screen == Screen::Library && kb_focus_.rfind("row|", 0) == 0) {   // the panel shows this mod already: go on into it
                if (nav_.focus("side|stab|" + state_.stab)) return focus_node("side|stab|" + state_.stab);   // its tabs: nothing there acts at once
                for (const std::string& id : nav_order_)
                    if (id.rfind("side|", 0) == 0 && nav_.focus(id)) return focus_node(id);
                break;
            }
            click_focused();
            break;
        case UiAction::Back:
            if (!in_modal && state_.screen == Screen::Explore && kb_focus_.rfind("side|", 0) == 0 && !panel_origin_.empty() && nav_.has_node(panel_origin_)) {
                focus_node(panel_origin_);   // from the panel back to the card it was opened from
                break;
            }
            if (!in_modal && state_.screen == Screen::Library && kb_focus_.rfind("side|", 0) == 0 && nav_.has_node("row|" + state_.sel)) {   // from the panel back to its mod
                focus_node("row|" + state_.sel);
                break;
            }
            if (in_modal && state_.modal.kind == ModalKind::SelfUpdating) do_action("selfcancel");
            else if (in_modal && state_.modal.kind == ModalKind::QueueManual) do_action("reqlater");
            else if (in_modal && state_.modal.kind == ModalKind::InstallVariants) ask_give_up();
            else if (in_modal) close_modal();
            else if (state_.screen == Screen::Explore || state_.screen == Screen::Collections || state_.screen == Screen::Restore) go("lib");
            break;
        case UiAction::TabPrev:
        case UiAction::TabNext: {
            if (in_modal || state_.screen == Screen::Setup) break;
            const Screen order[] = {Screen::Library, Screen::Explore, Screen::Collections, Screen::Restore};
            int i = 0;
            for (int j = 0; j < 4; ++j)
                if (order[j] == state_.screen) i = j;
            i = (i + (a == UiAction::TabNext ? 1 : 3)) % 4;
            // the ring does not stay on the tab (or thing) of the screen being left: two tabs would look selected
            clear_kb_focus();
            nav_.clear_focus();
            go(i == 0 ? "lib" : i == 1 ? "explore" : i == 2 ? "coll" : "restore");
            break;
        }
        case UiAction::Context:
            if (!in_modal && kb_focus_.rfind("row|", 0) == 0) {   // the same button as on Explore: the mod's page (Nexus or GitHub)
                open_library_page(kb_focus_.substr(4));
            }
            else if (!in_modal && state_.photo_focus) open_media_page();   // on a video: the video itself
            else if (!in_modal && state_.screen == Screen::Explore) {   // Y: the mod's page. The card under the ring, else the one whose panel is open
                const std::string id = kb_focus_.rfind("card|", 0) == 0 ? kb_focus_.substr(5) : state_.ex.sel;
                if (const CatalogRow* r = find_catalog_row(state_.ex, id)) do_action((r->from_nexus() ? "nxpage|" : "curl|") + id);
            }
            break;
        case UiAction::Filters:   // L3
            if (state_.screen == Screen::Library && !in_modal) do_action("openmods");   // the button on the card that counts the mods
            else toggle_filters();
            break;
        case UiAction::Fog:   // a tap of R3: the button beside "Mods folder" (L3). Holding R3 is the fog, on every tab
            if (state_.screen == Screen::Library && !in_modal) do_action("refreshlib");
            break;
        case UiAction::Search:    // Square / X: turn the mod on or off (Triangle / Y is always "open in the browser")
            if (in_modal && state_.modal.kind == ModalKind::PcPick) do_action("instfile");   // in "install from the computer": look in another folder
            else if (!in_modal && kb_focus_.rfind("row|", 0) == 0) toggle_mod(kb_focus_.substr(4));
            break;
        case UiAction::Primary:   // Start: the screen's main action
            if (in_modal) break;
            if (state_.screen != Screen::Setup) {
                Modal m;
                m.kind = ModalKind::Quick;
                open_modal(std::move(m));
            } else if (state_.setup.mods_supported) do_action("setup_continue");
            break;
        case UiAction::Select:    // View / Share: the program's update while there is one, else install from the computer
            if (!in_modal && state_.screen != Screen::Setup) do_action(manager_update_available(state_) ? "selfupd" : "pcpick");
            break;
        case UiAction::Update:    // U
            if (!in_modal && state_.screen != Screen::Setup && manager_update_available(state_)) do_action("selfupd");
            break;
        case UiAction::PageUp:
        case UiAction::PageDown:
            if (!in_modal && state_.screen == Screen::Collections) {   // L2 / R2: the page's own two tabs
                const std::string tab = a == UiAction::PageUp ? "share" : "install";
                do_action("ctab|" + tab);
                for (const char* id : {"main|cplango", "main|cpaste", "main|cshare", "main|ccopy"})   // on to what the tab is for
                    if (nav_.has_node(id)) return focus_node(id);
                focus_node("main|ctab|" + tab);
                break;
            }
            if (kb_focus_.rfind("row|", 0) == 0) {
                const std::string name = kb_focus_.substr(4);
                move_mod(name, a == UiAction::PageUp ? 0 : 1, 1);
            }
            break;
        default: break;
    }
}

}  // namespace desmm::ui
