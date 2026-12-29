// SPDX-License-Identifier: MIT
// The on-screen keyboard (a controller on a text field), the pictures of a mod's page and the full window viewer.
#include <RmlUi/Core.h>
#include <RmlUi/Core/Elements/ElementFormControl.h>

#include <algorithm>

#include "desmm/media.hpp"
#include "ui/app.hpp"
#include "ui/views.hpp"
#include "ui/views_catalog.hpp"

namespace desmm::ui {

namespace {
/// The number of a https://www.nexusmods.com/demonssouls/mods/N address; 0 when it is not one.
int64_t nexus_id_of_page(const std::string& url) {
    const std::string head = "https://www.nexusmods.com/demonssouls/mods/";
    return url.compare(0, head.size(), head) == 0 ? std::atoll(url.c_str() + head.size()) : 0;
}

constexpr double kHoldDelay = 0.40, kHoldStep = 0.06;   // a held erase / space repeats like Soulbrandt's own keyboard
}

// --- keyboard -------------------------------------------------------------------------------------------------------

bool App::open_osk(Rml::Element* field) {
    auto* fc = rmlui_dynamic_cast<Rml::ElementFormControl*>(field);
    if (!fc) return false;
    OskState k;
    k.element = field->GetId();
    k.go = loc_.tr("osk.confirm");
    if (k.element == "q") {
        k.field = OskField::Search;
        k.title = loc_.tr("osk.t.search");
        k.go = loc_.tr("osk.search");
    } else if (k.element == "cq") {
        k.field = OskField::Search;
        k.title = loc_.tr("coll.search");
        k.go = loc_.tr("osk.search");
    } else if (k.element == "note-input") {
        k.field = OskField::Note;
        k.title = loc_.tr("osk.t.note");
    } else if (k.element == "modal-input") {
        switch (state_.modal.kind) {
            case ModalKind::RestoreNew: k.field = OskField::Name; k.limit = 40; k.title = loc_.tr("osk.t.restore"); break;
            case ModalKind::NewGroup: k.field = OskField::Name; k.limit = 40; k.title = loc_.tr("osk.t.group"); break;
            case ModalKind::NexusLogin: k.field = OskField::Key; k.title = loc_.tr("osk.t.key"); break;
            case ModalKind::CatalogSources: k.field = OskField::Address; k.title = loc_.tr("osk.t.catalog"); break;
            case ModalKind::NexusLink: k.field = OskField::Address; k.title = loc_.tr("osk.t.link"); break;
            default: return false;
        }
    } else return false;
    k.text = fc->GetValue();
    k.caret = utf8_length(k.text);
    k.open = true;
    state_.osk = std::move(k);
    osk_hold_ = UiAction::None;
    if (plat_.text_input) plat_.text_input(true);
    render_overlays();
    return true;
}

void App::close_osk(bool commit) {
    if (!state_.osk.open) return;
    const OskState k = state_.osk;
    state_.osk = OskState{};   // the typed text (it may be a key) does not stay behind
    osk_hold_ = UiAction::None;
    if (plat_.text_input) plat_.text_input(false);
    render_overlays();
    if (!commit) return;
    if (k.element == "cq") {   // the list is already here: it narrows at once
        if (auto* fc = rmlui_dynamic_cast<Rml::ElementFormControl*>(element("cq"))) fc->SetValue(k.text);
        state_.coll.q = k.text;
        rebuild_regions();
        return focus_node("main|input");
    }
    if (k.field == OskField::Search) state_.ex.q = k.text;
    if (k.element == "modal-input" && !k.hidden()) state_.modal.input = k.text;
    if (auto* fc = rmlui_dynamic_cast<Rml::ElementFormControl*>(element(k.element.c_str()))) fc->SetValue(k.text);
    if (k.field == OskField::Search) do_action("nxsearch");
    else if (k.field == OskField::Note) commit_note();
    else confirm_text_dialog();
}

/// Enter in a dialog's text field (also the keyboard's own confirm key).
void App::confirm_text_dialog() {
    switch (state_.modal.kind) {
        case ModalKind::RestoreNew: do_action("rpok"); break;
        case ModalKind::NewGroup: do_action("ngok"); break;
        case ModalKind::CatalogSources: do_action("srcadd"); break;
        case ModalKind::NexusLogin: do_action("nxlogingo"); break;
        case ModalKind::NexusLink: do_action("nxlinkgo"); break;
        default: break;
    }
}

void App::osk_function(OskFn f) {
    OskState& k = state_.osk;
    switch (f) {
        case OskFn::Shift: k.shift = !k.shift; break;
        case OskFn::Alt: k.alt = !k.alt; break;
        case OskFn::Space: osk_insert(k, " "); break;
        case OskFn::Erase: osk_erase(k); break;
        case OskFn::Back: return close_osk(false);
        case OskFn::Go:
            if (k.can_confirm()) return close_osk(true);
            break;
    }
    render_overlays();
}

void App::osk_action(UiAction a) {
    OskState& k = state_.osk;
    switch (a) {
        case UiAction::Up: osk_move(k, Dir::Up); break;
        case UiAction::Down: osk_move(k, Dir::Down); break;
        case UiAction::Left: osk_move(k, Dir::Left); break;
        case UiAction::Right: osk_move(k, Dir::Right); break;
        case UiAction::Accept:
            if (k.row == kOskRows) return osk_function(osk_fn_at(k.col));
            osk_insert(k, osk_key(k, k.row, k.col));
            break;
        case UiAction::Search: return osk_function(OskFn::Erase);
        case UiAction::Context: return osk_function(OskFn::Space);
        case UiAction::PageUp: return osk_function(OskFn::Shift);
        case UiAction::PageDown: return osk_function(OskFn::Alt);
        case UiAction::Primary: return osk_function(OskFn::Go);
        case UiAction::Back: return osk_function(OskFn::Back);
        case UiAction::TabPrev: osk_caret(k, -1); break;
        case UiAction::TabNext: osk_caret(k, 1); break;
        default: return;
    }
    render_overlays();
}

/// The PC's keyboard while the on-screen one is open.
void App::osk_key_press(Key key, bool ctrl) {
    OskState& k = state_.osk;
    router_.tracker().note(InputEvent::key_down(key));
    if (key == Key::Enter) return osk_function(OskFn::Go);
    if (key == Key::Escape) return osk_function(OskFn::Back);
    if (key == Key::Backspace) osk_erase(k);
    else if (key == Key::Left) osk_caret(k, -1);
    else if (key == Key::Right) osk_caret(k, 1);
    else if (key == Key::Home) k.caret = 0;
    else if (key == Key::End) k.caret = utf8_length(k.text);
    else if (key == Key::V && ctrl && plat_.get_clipboard) osk_insert(k, plat_.get_clipboard());
    else return;
    render_overlays();
}

bool App::on_text(const std::string& utf8) {
    if (!state_.osk.open) return false;
    if (osk_insert(state_.osk, utf8)) render_overlays();
    return true;
}

void App::tick_osk_hold(double dt) {
    if (osk_hold_ == UiAction::None || !state_.osk.open) return;
    osk_hold_in_ -= dt;
    int steps = 0;
    while (osk_hold_in_ <= 0 && steps < 4) {
        osk_hold_in_ += kHoldStep;
        ++steps;
        if (osk_hold_ == UiAction::Search) osk_erase(state_.osk);
        else osk_insert(state_.osk, " ");
    }
    if (steps) render_overlays();
}

void App::osk_hold(UiAction a) {
    osk_hold_ = a;
    osk_hold_in_ = kHoldDelay;
}

// --- both overlays --------------------------------------------------------------------------------------------------

void App::render_overlays() {
    if (!doc_) return;
    const std::string osk = view_osk(state_, loc_), viewer = view_viewer(state_, loc_);
    set_inner(element("viewer"), viewer);
    set_inner(element("osk"), osk);
    if (auto* e = element("viewer")) e->SetClass("show", !viewer.empty());
    if (auto* e = element("osk")) e->SetClass("show", !osk.empty());
    if (auto* e = element("win")) e->SetClass("over", !osk.empty() || !viewer.empty());   // the prompt bar stays lit above them
    refresh_prompts();
    dirty_ = true;
}

/// Only the prompts of the footer: what the buttons do depends on what has the focus.
void App::refresh_prompts() {
    std::string h = view_prompts(state_, loc_);
    set_inner(element("prompts"), h);
    if (h != prompts_fitted_) {   // other prompts, another width: without this a longer set was drawn over the links beside it
        prompts_fitted_ = std::move(h);
        fit_footer();
    }
    dirty_ = true;
}

// --- pictures and videos --------------------------------------------------------------------------------------------

std::string App::shown_media_id() const { return shown_media(state_); }

void App::fetch_shown_media() {
    const std::string id = shown_media_id();
    if (id.empty()) return;
    int64_t nexus = 0;
    std::string repo, thumb;
    if (state_.screen == Screen::Explore) {
        const CatalogRow* r = find_catalog_row(state_.ex, id);
        if (!r) return;
        nexus = r->nexus_mod_id > 0 ? r->nexus_mod_id : nexus_id_of_page(r->homepage);
        repo = github_repo_of(r->homepage);
        thumb = r->thumb;
    } else {
        for (const auto& m : state_.lib.mods) {
            if (m.name != state_.sel) continue;
            nexus = m.nexus_mod_id > 0 ? m.nexus_mod_id : m.catalog.compare(0, 6, "nexus-") == 0 ? std::atoll(m.catalog.c_str() + 6) : nexus_id_of_page(m.page_url);
            repo = github_repo_of(m.page_url);
            if (auto t = state_.thumb_index.find(m.catalog); t != state_.thumb_index.end()) thumb = t->second;
        }
    }
    if (nexus <= 0 && repo.empty()) return;
    MediaSet& g = state_.media[id];
    if (!g.loaded && !g.loading) {
        g.loading = true;
        if (g.items.empty() && !thumb.empty()) {   // the card's picture stands in until the list arrives, so the panel does not jump
            MediaRow m;
            m.thumb = thumb;
            g.items.push_back(std::move(m));
            media_dirty_ = true;
        }
        ++busy_;
        auto list = std::make_shared<std::vector<MediaRow>>();
        net_.submit([this, id, nexus, repo, list] {
            const bool ok = be_.mod_media(nexus, repo, *list);
            main_.push([this, id, list, ok] {
                --busy_;
                MediaSet& s = state_.media[id];
                s.loading = false;
                s.loaded = true;
                if (ok && !list->empty()) {
                    if (!s.items.empty() && list->front().thumb.empty() && !list->front().video) list->front().thumb = s.items.front().thumb;
                    s.items = std::move(*list);
                    s.at = 0;
                    for (const MediaRow& m : s.items)
                        if (m.thumb.empty()) fetch_picture(id, m.thumb_url, false);
                }
                media_dirty_ = true;
            });
        });
        return;
    }
    if (!g.loaded || g.items.empty()) return;
    const int at = std::clamp(g.at, 0, int(g.items.size()) - 1);
    for (int i : {at, at + 1, at - 1})   // the one shown and, in the viewer, the ones beside it
        if (i >= 0 && i < int(g.items.size()) && (i == at || state_.viewer.open) && g.items[size_t(i)].full.empty()) fetch_picture(id, g.items[size_t(i)].full_url, true);
}

void App::fetch_picture(const std::string& id, const std::string& url, bool full) {
    if (url.empty() || !pictures_asked_.insert(id + (full ? "|f|" : "|t|") + url).second) return;
    ++busy_;
    pics_.submit([this, id, url, full] {
        const std::string name = be_.nexus_thumb(url);
        main_.push([this, id, url, full, name] {
            --busy_;
            auto it = state_.media.find(id);
            if (it == state_.media.end()) return;
            MediaSet& g = it->second;
            for (size_t i = 0; i < g.items.size(); ++i) {
                MediaRow& m = g.items[i];
                if ((full ? m.full_url : m.thumb_url) != url) continue;
                if (!name.empty()) {
                    (full ? m.full : m.thumb) = name;
                } else if (!full && !m.video) {   // it could not be read: it is not shown as an empty box
                    g.items.erase(g.items.begin() + std::ptrdiff_t(i));
                    if (g.at > int(i) || g.at >= int(g.items.size())) g.at = std::max(0, g.at - 1);
                }
                break;
            }
            if (id == shown_media_id()) media_dirty_ = true;
        });
    });
}

void App::refresh_media() {
    media_dirty_ = false;
    if (state_.viewer.open) {
        if (!media_of(state_, state_.viewer.id)) return close_viewer();
        return render_overlays();
    }
    if (state_.screen == Screen::Explore && state_.modal.kind == ModalKind::None && element("sidescroll")) {   // only the panel: the search field may have the keyboard
        Rml::Element* side = element("sidescroll");
        const float top = side->GetScrollTop();
        set_inner(side, explore_side_html(state_, loc_));
        if (ctx_) ctx_->Update();
        fit_description();
        side->SetScrollTop(top);
        rebuild_nav();
        refresh_ctx();
        dirty_ = true;
    } else if (state_.screen == Screen::Library && state_.stab == "img" && state_.modal.kind == ModalKind::None) {
        rebuild_regions();
    }
}

bool App::step_media(const std::string& id, int to) {
    auto it = state_.media.find(id);
    if (it == state_.media.end() || to < 0 || to >= int(it->second.items.size()) || to == it->second.at) return false;
    stop_video();
    it->second.at = to;
    state_.viewer.failed = state_.viewer.refused = false;
    fetch_shown_media();
    refresh_media();
    return true;
}

void App::open_viewer(const std::string& id) {
    if (!media_of(state_, id)) return;
    state_.viewer = ViewerState{};
    state_.viewer.open = true;
    state_.viewer.id = id;
    if (const CatalogRow* r = find_catalog_row(state_.ex, id)) state_.viewer.title = display_name(loc_, r->name);
    for (const auto& m : state_.lib.mods)
        if (state_.screen == Screen::Library && media_key(m) == id) state_.viewer.title = display_name(loc_, m.name);
    fetch_shown_media();
    render_overlays();
}

void App::close_viewer() {
    stop_video();
    state_.viewer = ViewerState{};
    render_overlays();
    if (pictures_asked_.size() > 40) Rml::ReleaseTextures();   // big pictures do not pile up in video memory; what shows is loaded again
    refresh_media();
}

void App::viewer_action(UiAction a) {
    const MediaSet* g = media_of(state_, state_.viewer.id);
    if (!g) return close_viewer();
    const MediaRow m = g->items[size_t(std::clamp(g->at, 0, int(g->items.size()) - 1))];
    switch (a) {
        case UiAction::Left:
        case UiAction::TabPrev: step_media(state_.viewer.id, g->at - 1); break;
        case UiAction::Right:
        case UiAction::TabNext: step_media(state_.viewer.id, g->at + 1); break;
        case UiAction::Accept:
            if (m.video && state_.viewer.failed) open_media_page();   // "Open on YouTube" is where Play was
            else if (m.video) play_video();
            break;
        case UiAction::Context: open_media_page(); break;
        case UiAction::Back:
            if (state_.viewer.playing) {
                stop_video();
                render_overlays();
            } else close_viewer();
            break;
        default: break;
    }
}

void App::open_media_page() {
    const std::string id = shown_media_id();
    const MediaSet* g = media_of(state_, id);
    if (!g) return;
    const MediaRow& m = g->items[size_t(std::clamp(g->at, 0, int(g->items.size()) - 1))];
    if (m.video) {
        const std::string url = "https://www.youtube.com/watch?v=" + m.video_id;
        stop_video();
        render_overlays();
        return open_url_for(url);
    }
    if (state_.screen == Screen::Explore) {
        if (const CatalogRow* r = find_catalog_row(state_.ex, id)) do_action((r->from_nexus() ? "nxpage|" : "curl|") + id);
        return;
    }
    open_library_page(state_.sel);
}

void App::play_video() {
    if (player_) return player_->toggle_pause();
    const MediaSet* g = media_of(state_, state_.viewer.id);
    if (!g || !state_.viewer.open) return;
    const MediaRow& m = g->items[size_t(std::clamp(g->at, 0, int(g->items.size()) - 1))];
    if (!m.video) return;
    VideoEvents ev;   // they arrive from inside the player: what they ask for is done on the next turn
    const int turn = ++video_turn_;
    ev.failed = [this, turn](const std::string& why) {
        main_.push([this, turn, refused = video_refused_by_owner(why)] {
            if (turn != video_turn_) return;
            stop_video();
            state_.viewer.failed = state_.viewer.open;
            state_.viewer.refused = refused;
            render_overlays();
        });
    };
    ev.closed = [this, turn] {
        main_.push([this, turn] {
            if (turn != video_turn_) return;
            stop_video();
            render_overlays();
        });
    };
    ev.open_external = [this](const std::string& url) {
        main_.push([this, url] {
            if (video_link_allowed(url)) open_url_for(url);
        });
    };
    if (plat_.video_player) player_ = plat_.video_player(m.video_id, std::move(ev));
    state_.viewer.playing = player_ != nullptr;
    state_.viewer.failed = !player_;
    render_overlays();
    place_video();
}

void App::stop_video() {
    ++video_turn_;
    player_.reset();
    state_.viewer.playing = false;
}

void App::place_video() {
    Rml::Element* e = element("vpic");
    if (!player_ || !e) return;
    if (ctx_) ctx_->Update();
    const Rml::Vector2f at = e->GetAbsoluteOffset(Rml::BoxArea::Padding);
    player_->set_bounds(int(at.x), int(at.y), int(e->GetClientWidth()), int(e->GetClientHeight()));
}

bool App::do_overlay_action(const std::vector<std::string>& p) {
    const std::string& k = p[0];
    if (k == "oskx") osk_clear(state_.osk), render_overlays();
    else if (k == "oskk" && p.size() > 2) osk_insert(state_.osk, osk_key(state_.osk, std::atoi(p[1].c_str()), std::atoi(p[2].c_str()))), render_overlays();
    else if (k == "oskf" && p.size() > 1) osk_function(OskFn(std::clamp(std::atoi(p[1].c_str()), 0, 5)));
    else if (k == "gopen" && p.size() > 1) open_viewer(p[1]);
    else if (k == "gstep" && p.size() > 2) step_media(p[1], (media_of(state_, p[1]) ? media_of(state_, p[1])->at : 0) + std::atoi(p[2].c_str()));
    else if (k == "gpick" && p.size() > 2) step_media(p[1], std::atoi(p[2].c_str()));
    else if (k == "vplay") play_video();
    else if (k == "vopen") open_media_page();
    else if (k == "vclose") close_viewer();
    else return false;
    return true;
}

}  // namespace desmm::ui
