// SPDX-License-Identifier: MIT
// The window's controller: owns the AppState, turns clicks / keys / controller input into actions, runs the long
// operations on a worker thread (the UI never blocks) and keeps the RmlUi document in step with the state.
#pragma once

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "ui/video_player.hpp"
#include "ui/app_state.hpp"
#include "ui/input.hpp"
#include "ui/loc.hpp"
#include "ui/model.hpp"
#include "ui/nav.hpp"
#include "ui/nexus_flow.hpp"
#include "ui/views.hpp"

namespace Rml {
class Context;
class Element;
class ElementDocument;
class EventListener;
}  // namespace Rml

namespace desmm::ui {

/// What the app remembers between runs.
struct AppSettings {
    std::string lang = "pt-BR";
    std::string program_dir;      // the Soulbrandt folder the player picked
    bool setup_done = false;
    bool fog_paused = false;      // the player paused the animated fog behind the window
    bool nexus_offered = false;   // the Nexus key window already opened by itself, on the first visit to Explore
    bool play_ask = true;         // "Play now?" before the game opens (off = the player ticked "do not ask again")
    std::vector<std::string> favs;    // the favorites, one line each (see favorite_line)
    std::set<std::string> clash_ok;   // "mod a|mod b": the player keeps both on, warned; not asked again
};

/// A thread safe queue of things to run on the main (UI) thread.
class MainQueue {
public:
    void push(std::function<void()> fn);
    /// Runs everything queued; returns how many ran.
    int drain();
    bool empty();
    std::function<void()> on_push;   // wakes the event loop (called from any thread)

private:
    std::mutex mu_;
    std::deque<std::function<void()>> q_;
};

/// One background thread running tasks in order. In `sync` mode (snapshots) a task runs at once on the caller.
class Worker {
public:
    explicit Worker(bool sync, bool drop_waiting = false);   // drop_waiting: what has not started is forgotten when the program closes
    ~Worker();
    void submit(std::function<void()> fn);
    bool sync() const { return sync_; }

private:
    void loop();
    bool sync_, drop_waiting_;
    bool stop_ = false;
    std::mutex mu_;
    std::condition_variable cv_;
    std::deque<std::function<void()>> q_;
    std::thread th_;
};

/// Hooks to the platform that the controller needs but does not implement.
struct Platform {
    std::function<void()> minimize, maximize, close, wake;   // maximize toggles maximized / restored
    std::function<void(const std::function<void(const std::string&)>& chosen)> pick_folder;     // calls back with "" if cancelled
    std::function<void(const std::function<void(const std::string&)>& chosen)> pick_zip;        // open file
    std::function<void(const std::string& default_name, const std::function<void(const std::string&)>& chosen)> pick_save_zip;
    std::function<void(const std::function<void(const std::string&)>& chosen)> pick_json;           // a collection file to open
    std::function<void(const std::string& default_name, const std::function<void(const std::string&)>& chosen)> pick_save_json;
    std::function<void(const std::string& text)> set_clipboard;
    std::function<std::string()> get_clipboard;                  // the text on the clipboard ("" if none)
    std::function<void()> art_ready;     // the header pictures were just made: load them
    std::function<void()> raise;         // bring the window to the front (a download link arrived from the browser)
    NexusWindowFactory nexus_window;     // the Nexus download window; null = the browser only
    std::function<void(bool on)> text_input;   // the on-screen keyboard is open: the PC's keyboard sends text too
    VideoPlayerFactory video_player;     // a YouTube video over the viewer's picture; null = the browser only
};

class App {
public:
    App(Backend& backend, Localizer& loc, AppSettings settings, Platform platform, bool sync_worker);
    ~App();

    /// Loads the document (assets/ui/main.rml) into the context. False if it cannot be loaded.
    bool attach(Rml::Context* ctx, const std::string& ui_dir);
    /// Drops every pointer into RmlUi (call before Rml::Shutdown).
    void detach();
    /// First screen: decides between setup, the empty library and the list. Call once after attach.
    void start();

    // --- input from the platform ---
    void on_mouse_move(int x, int y);
    void on_mouse_button(int x, int y, bool down);
    /// True when the app used the key (navigation, Esc, Enter in a one-line field); false = hand it to RmlUi (typing).
    bool on_key(Key k, bool down, bool shift = false, bool ctrl = false);
    void on_pad_button(PadButton b, bool down, PadFamily family);
    void on_pad_axis(PadAxis a, float v, PadFamily family);
    bool nexus_window_open() const;   // the download window is in front: this one does nothing until it closes
    void set_maximized(bool on);   // the title bar's middle button: one square = maximize, two = back to a window
    void raise_nexus_window();
    void on_pad_connected(PadFamily family);
    void on_drop_begin();
    void on_drop_end();
    void on_drop_file(const std::string& path);
    /// A Nexus download link (nxm://) from the browser. The file the program is waiting for is installed; any other link is
    /// only installed after the player agrees to it.
    void on_nxm_link(const std::string& link);
    /// True when a text field has the keyboard: key events then belong to RmlUi, apart from Esc / Enter / Tab.
    bool text_field_focused() const;

    /// Advances timers and queued main-thread work. Returns true if the document changed and must be drawn again (the
    /// moving fog does not count: the window repaints the backdrop on its own while fog_running()).
    bool update(double dt);
    /// Milliseconds until the next timed thing (poll, animation) wants attention; -1 = nothing pending (sleep).
    int next_wake_ms() const;
    bool animating() const;

    void dispatch(const std::string& action);   // the one entry point for clicks, keys and the snapshot --do hook
    void set_art_present(bool present);
    /// The window lost / got the focus or was minimised / restored: the fog stands still while nobody looks at it.
    void set_window_active(bool active);
    /// The player's Windows setting "Show animations" is off: the fog never moves, whatever the player chose here.
    void set_reduce_motion(bool reduce);
    /// Test tooling (--bench): lets a fixture run animate like the real window (snapshots hold the fog still).
    void set_live_motion(bool live);
    /// How often the moving fog is redrawn (100 ms; the window asks for 200 ms on the software renderer, where a frame
    /// costs CPU time).
    /// Shows the floating message (snapshots and tests; the program itself calls this when something finishes).
    void show_toast(const std::string& text, bool bad = false) { set_toast(text, bad); }
    void show_install_toast(const std::string& text, const std::vector<std::string>& warnings) { set_toast(with_warnings(text, warnings)); }
    void set_fog_interval_ms(int ms) { fog_interval_ms_ = ms > 0 ? ms : 100; }
    /// The background fog is moving now (not paused by the player, by Windows' setting, or by an inactive window).
    bool fog_running() const;
    bool art_present() const { return state_.art_present; }
    const AppState& state() const { return state_; }
    Localizer& loc() { return loc_; }
    MainQueue& main_queue() { return main_; }
    std::function<void(const AppSettings&)> settings_save;   // persists the settings (the platform decides where)
    /// Re-renders every region from the state (language change, resize, first show).
    void rebuild();
    /// Snapshot helpers: set what a screen needs without going through the backend.
    AppState& mutable_state() { return state_; }
    void rebuild_nav();
    /// Typed text (the platform sends every text event here first): true when the on-screen keyboard took it.
    bool on_text(const std::string& utf8);
    /// Pictures of the panel are still arriving (snapshots wait for them).
    bool media_pending() const { return media_dirty_; }
    /// Newer versions (null = never asked). Call before start().
    void set_updates(UpdateService* service);
    /// The program was opened again by its own update: says how it went.
    void show_update_result(bool ok);
    /// Snapshots: the progress dialog stays open half way, for its picture.
    void set_hold_self_update(bool hold) { hold_self_update_ = hold; }
    /// The program opened with a newer version waiting: ask once, before anything else.
    void set_offer_update(bool on) { offer_update_ = on; }
    void set_offer_nexus(bool on) { offer_nexus_ = on; }
    /// Test hook: the header's current squeeze level (0 = everything shown; see fit_header).
    int header_level() const { return header_level_; }
    int footer_level() const { return footer_level_; }
    /// Test hook (scripted input runs, desmm-ui --input-script): the navigation graph, the id that has the focus ring and the
    /// element behind a navigation id. Read only; nothing a player can reach.
    const NavGraph& nav() const { return nav_; }
    const std::string& kb_focus() const { return kb_focus_; }
    const DeviceTracker& router_tracker() const { return router_.tracker(); }
    Rml::Element* nav_element(const std::string& id) const {
        auto it = nav_elements_.find(id);
        return it == nav_elements_.end() ? nullptr : it->second;
    }
    const std::map<std::string, Rml::Element*>& nav_elements() const { return nav_elements_; }
    Rml::ElementDocument* document() const { return doc_; }
    /// Test hook for the scripted runs' `edges` probe only: puts the focus ring on a navigation id as if the player had
    /// moved there (the probe then presses a real direction from it). False when the id is not reachable now.
    bool test_focus_nav(const std::string& id);
    bool test_hold_panel = false;   // a probe walks over the list: the panel stays on the mod it had
    /// Asks every running job to stop (the window is closing).
    void cancel_all_jobs();
    bool pending_work() const { return !state_.jobs.empty() || busy_ > 0; }

private:
    friend class ActionListener;
    // regions
    void rebuild_regions(bool keep_scroll = true);
    void set_inner(Rml::Element* e, const std::string& rml);
    // actions
    void do_action(const std::string& act);
    void go(const std::string& where);
    void select_mod(const std::string& name);
    void refresh_library(const std::string& select_after = {}, std::function<void()> then = {});
    void look_at_folder();                    // reads the list again if the mods folder changed behind our back
    void refresh_restore(bool reload_diff = true);
    void load_diff();
    void toggle_mod(const std::string& name);
    void move_mod(const std::string& name, int how, unsigned amount);
    void drop_mod_at(const std::string& name, int target_index);
    void begin_install(const std::string& path, bool replace = false);
    void review_drops();                       // analyse what was dropped, then ask (the drop review)
    void install_dropped();                    // the review's "Install N"
    void run_install(const std::string& path, const std::string& name, int variant, bool replace);
    void start_job(const std::string& kind, const std::string& mod, std::function<OpResult(const ProgressFn&, const std::atomic<bool>*)> work,
                   std::function<void(const OpResult&)> done, const std::string& key = {}, bool generated = false);
    // --- the catalog, updates, collections, header art (app_catalog.cpp) ---
    void show_listed_mod();
    bool ask_own_randomizer(const std::vector<std::string>& p);
    bool do_catalog_action(const std::vector<std::string>& p);
    bool do_random_action(const std::vector<std::string>& p);   // app_random.cpp
    void start_random(const std::string& code);
    void ensure_catalog();
    void catalog_load(bool network);
    void on_search_changed();
    void on_coll_search_changed();
    void toggle_favorite(const std::string& id);
    void begin_catalog_install(const std::string& id);
    void start_catalog_install(const std::string& id, bool allow_unverified, std::optional<int> archive_variant = std::nullopt);
    void check_updates_async(bool include_nexus = false, bool asked = false);   // asked: the player pressed the button and has to see it work
    static std::string clock_now();   // "22:41"
    // --- Nexus Mods (app_nexus.cpp) ---
    bool do_nexus_action(const std::vector<std::string>& p);
    void ensure_nexus();
    void nexus_search(bool reset);
    void nexus_fetch_thumbs();
    void library_fetch_thumbs();
    void ensure_nexus_stub(const ModRow& m);
    void nexus_fetch_detail(const std::string& id);
    void refresh_nexus_account(bool validate);
    /// `then` is what the player asked for: it goes on by itself once the key is in.
    void open_nexus_login(const std::string& note = {}, const std::string& then = {});
    std::string after_key_, install_when_listed_;   // that action; the mod whose files are still being read
    bool take_awaited_link(const std::string& link);   // the player pressed Install and this is the page's answer
    void pump_nxm();                                   // asks about the next link, once no other dialog is open
    void run_nxm_install(const std::string& link);
    /// The download holds several versions: asks which one, then goes on with the file that is here and calls `done` with the result.
    void ask_version(const OpResult& res, const std::string& name, const std::string& key, std::function<void(const OpResult&)> done);
    void ask_give_up();       // "Cancel" in the version question: says what is deleted before doing it
    void give_up_install();
    std::string lib_stamp_;   // the mods folder as the list on the screen was read from it
    bool looking_ = false;
    std::set<std::string> gone_told_;   // deleted folders already told about
    std::string wrong_game_;  // just installed, and the game reads nothing of it: said as soon as no dialog is open
    std::string gave_up_;     // the queued mod left out that way
    std::function<void(int)> version_chosen_;
    void changed_order();          // the player changed the order or an on / off: the slow part waits until they are done
    void tick_settle(double dt);
    void follow_row(const std::string& name);
    double settle_in_ = -1, follow_in_ = -1;
    bool settling_ = false;
    std::shared_ptr<std::atomic<bool>> settle_stop_ = std::make_shared<std::atomic<bool>>(false);
    int moves_waiting_ = 0;   // order changes not written yet: the list is read again after the last one
    void start_nexus_install(const std::string& id, std::optional<int> archive_variant = std::nullopt);
    /// Installs one file of a Nexus page (its own folder); `from_queue` = a step of "Install the recommended".
    void start_nexus_file(const std::string& id, const std::string& variant_id);
    void focus_panel_when_ready();
    /// The Library's "Mod page" tab: makes sure the entry of the selected mod is loaded (a Nexus page is fetched on its own).
    void open_mod_page(const std::string& mod_name);
    void apply_fog();
    std::string prompts_fitted_;   // the prompts the bar was last fitted for
    void nexus_failed(const OpResult& res, const std::string& row_id, const std::string& name, const std::string& retry = {});
    void apply_updates_to_library();
    void start_update(const std::string& name, bool allow_unverified);
    void plan_collection_from(const std::string& text, const std::string& source, bool after_install = false);
    /// How a collection's Nexus mods are installed: Plain when it needs nothing else, With what it needs, or Only the collection.
    enum class CollectionMode { Plain, With, Only };
    CollectionMode coll_mode_ = CollectionMode::Plain;
    void ask_collection_install();
    void start_collection_install(bool allow_unverified);
    void open_catalog_sources();
    void maybe_prepare_art();
    void open_url_for(const std::string& url);
    void show_error(const ErrorInfo& e, const std::string& mod = {}, const std::string& title_key = {}, const std::string& problem = {}, const std::vector<std::string>& related = {});
    void open_modal(Modal m);
    void close_modal();
    void commit_note();
    void set_group(const std::string& name, const std::string& group);
    void apply_game_state(bool running);
    void poll_game();
    void set_toast(const std::string& t, bool bad = false);   // bad: in red, something was not done
    /// "Installed" plus what the build tool asked the player to know (the first two remarks, then "+N").
    std::string with_warnings(std::string base, const std::vector<std::string>& warnings) const;
    std::string with_notes(std::string base, const std::vector<std::pair<std::string, std::string>>& notes) const;   // InstallNote texts
    bool is_manager_mod(const std::string& name) const;   // the combined texture pack: no toggle, move or uninstall
    Job* find_job(int id);
    void change_language(const std::string& lang);
    void after_setup_info(const SetupInfo& si);
    std::string typed_text(const char* id) const;
    // --- the on-screen keyboard, the pictures and the viewer (app_overlay.cpp) ---
    bool open_osk(Rml::Element* field);
    void close_osk(bool commit);
    void confirm_text_dialog();
    void osk_function(OskFn f);
    void osk_action(UiAction a);
    void osk_key_press(Key key, bool ctrl);
    void osk_hold(UiAction a);
    void tick_osk_hold(double dt);
    void render_overlays();
    void refresh_prompts();
    std::string shown_media_id() const;    // whose pictures the screen shows now ("" = none)
    void fetch_shown_media();
    void fetch_missing_covers();
    void fetch_shown_page();
    void fetch_picture(const std::string& id, const std::string& url, bool full);
    void refresh_media();
    bool step_media(const std::string& id, int to);
    void open_viewer(const std::string& id);
    void close_viewer();
    void viewer_action(UiAction a);
    void open_media_page();
    void open_library_page(const std::string& name);
    void play_video();
    void stop_video();
    void place_video();
    bool do_overlay_action(const std::vector<std::string>& p);
    void mark_active_panel();              // the frame the player is in, and where the right stick scrolls
    UiAction osk_hold_ = UiAction::None;   // the erase / space button is held
    double osk_hold_in_ = 0;
    std::set<std::string> pictures_asked_;
    bool media_dirty_ = false;
    std::unique_ptr<IVideoPlayer> player_;
    int video_turn_ = 0;                   // events of a player that is gone are ignored
    // input glue
    void handle_ui_action(UiAction a);
    void move_focus(Dir d);
    bool change_panel(Dir d);
    void ask_clash(const std::string& mod, const std::string& other);
    void check_clashes();
    std::set<std::string> clash_asked_;   // pairs already asked about while both were on
    bool subs_check_ = false;             // the movie subtitles are being looked at
    double play_hold_ = -1;               // seconds the button of hold_btn_ has been held (-1 = not held)
    PadButton hold_btn_ = PadButton::Start;   // Start: a tap is the quick menu, a hold is Play. Back: a tap is its usual job, a hold updates Soulbrandt
    bool hold_allowed() const;
    void tick_play_hold(double dt);
    void show_play_hold();
    void refresh_nav_rects();              // where every focusable thing is now (scrolling moves them without a rebuild)
    Rml::Element* scroller_of(Rml::Element* e) const;   // the scrolling box e is in, or null
    Rml::Element* stick_scroller() const;  // what the right stick scrolls: the dialog, the side panel or the list
    bool refocus_visible();                // the focused thing was scrolled away: the ring goes to one that shows. True if it moved
    void scroll_by_stick(double dt);
    void toggle_filters();                 // L3 on Explore: to the filters, and back to the mods
    void tab_focus(bool forward);   // Tab / Shift+Tab: the next / previous focusable thing in document order
    void click_focused();
    void focus_node(const std::string& id);
    void scroll_to_edges(Rml::Element* el);
    void load_thumb_index();
    void note_thumb(const std::string& id, const std::string& file);
    void clear_kb_focus();
    /// The line under the header band: what the focused (or hovered) thing does, or the screen's own sentence.
    void refresh_ctx(Rml::Element* hover = nullptr);
    std::string hint_for(Rml::Element* e) const;
    void sync_prompt_style();
    void drag_update(int x, int y);
    void drag_finish(int x, int y);
    void drag_cancel();
    Rml::Element* element(const char* id) const;

    // --- files Nexus refuses: the queue and the Nexus window (app_nexus_window.cpp) ---
    bool begin_manual(std::vector<NexusInstallUi> requests, const std::string& name, const std::string& collection_text = {});
    NexusFlow* nexus_flow();
    void nexus_flow_ended(NexusFlowEnd end, const QueueState& state);
    void tick_nexus_flow(double dt);

    // --- what mods need, and the queue's dialogs (app_requirements.cpp) ---
    struct PendingInstall {
        std::string id;                    // the catalog row asked about
        NexusInstallUi request;
        std::string name;
        std::function<void(bool)> run;     // the plain install; true: "only this mod"
    };
    PendingInstall req_pending_;
    double queue_tick_ = 0;
    bool do_requirement_action(const std::vector<std::string>& p);
    void req_fetch_selected();
    void install_with_requirements(const std::string& id, const NexusInstallUi& rq, const std::string& name, std::function<void(bool)> run);
    void open_queue_dialog(const ReqPlanUi* plan);
    void tick_queue_dialog(double dt);
    void queue_job_done(const OpResult& res);

    // --- newer versions (app_updates.cpp) ---
    UpdateService* updates_ = nullptr;
    bool hold_self_update_ = false;
    bool offer_update_ = false, offer_due_ = false;
    void check_releases_async();
    void say_checked();                    // the answer to "check for updates" in the quick menu
    std::string check_asked_;              // "game" | "mm": what the player asked to check; "" = nobody asked
    bool offer_nexus_ = false, nexus_known_ = false;
    void offer_nexus_login();
    void sign_in_on_website();
    void stop_website_sign_in();
    void nexus_signed_in(const NexusAccount& account);
    bool do_update_action(const std::vector<std::string>& p);
    void offer_self_update();
    void open_self_update();
    void start_self_update();
    void fit_ctx();
    void fit_height();   // #win.short: notices fold to one line in a short window
    void load_report_mods();
    std::string report_code_text() const;
    void open_report_issue();
    Backend& be_;
    Localizer& loc_;
    AppSettings settings_;
    Platform plat_;
    AppState state_;
    MainQueue main_;
    std::shared_ptr<std::atomic<bool>> abort_ = std::make_shared<std::atomic<bool>>(false);
    std::unique_ptr<NexusFlow> flow_;   // before worker_: the worker stops first
    double flow_tick_ = 0;
    Worker worker_;                   // the mods folder: one thing at a time
    Worker net_;                      // questions to the internet, so that the lists on this PC never wait for them
    Worker pics_;                     // pictures: many, and none is urgent
    std::shared_ptr<std::atomic<bool>> signin_cancel_;   // the sign-in that waits for the browser (null = none)
    Worker signin_;                   // that wait: minutes, so it has a thread of its own
    int busy_ = 0;                    // background tasks in flight (not jobs with progress)

    Rml::Context* ctx_ = nullptr;
    Rml::ElementDocument* doc_ = nullptr;
    std::unique_ptr<Rml::EventListener> listener_;

    // navigation
    NavGraph nav_;
    InputRouter router_;
    std::map<std::string, Rml::Element*> nav_elements_;
    std::vector<std::string> nav_order_;   // the navigation ids in document order (Tab order)
    std::string kb_focus_;            // the element with the keyboard focus ring
    bool restore_focus_ = false;             // a point was deleted: its neighbour's bin takes the focus
    std::set<std::string> github_asked_;     // GitHub pages already asked for
    std::string focus_after_refresh_;   // after an uninstall: the neighbouring row takes the focus once the list is back (never another Desinstalar)
    std::string panel_origin_;        // Explore: the card the focus was on when it moved into the side panel (B goes back to it)
    std::string top_origin_;    // the panel's thing Up left from, when that led to the header: Down goes back to it
    std::string foot_origin_;   // what had the focus when Down reached the bottom bar
    bool panel_focus_pending_ = false;   // Explore: a card was chosen with the keyboard / controller; the focus moves to the panel once its files are there
    bool kb_mode_ = false;            // the last input was keyboard / controller
    uint32_t prompt_gen_ = 0;         // the device tracker's generation the prompt glyphs were built for
    std::vector<std::string> drop_batch_;   // files of the drop in progress
    bool drop_review_due_ = false;
    std::string ctx_text_;            // what the context line shows now
    std::string ctx_lang_;            // and in which language

    // timers
    double poll_in_ = 2.5;            // seconds until the next "is the game running" check
    bool poll_inflight_ = false;
    float scroll_v_ = 0;              // right stick, -1..1 after the dead zone
    bool dirty_ = false;
    void fit_header();
    void fit_description();
    bool header_fits() const;
    void fit_footer();
    bool footer_fits() const;
    int footer_level_ = 0;
    int header_level_ = 0;
    bool window_active_ = true;
    int fog_interval_ms_ = 100;
    bool snapshot_mode_ = false;
    double toast_left_ = 0;
    std::string assets_dir_;              // the folder holding ui/, lang/, licenses/ (the parent of the ui folder)
    std::string pending_catalog_id_;      // a catalog install waiting for the player's answer about a missing SHA-256
    std::set<std::string> library_thumbs_tried_;   // installed Nexus mods whose picture was asked for
    std::set<std::string> thumbs_tried_;  // Nexus rows whose picture was asked for (one try each)
    std::set<std::string> detail_pending_;   // Nexus rows whose page is being fetched
    std::string pending_nxm_;                // a download link that arrived before the player was signed in (kept in memory only, used once)
    bool pending_nxm_approved_ = false;      // ...and whether it was one that needs no (further) question
    std::deque<std::string> nxm_queue_;      // links nobody asked for, waiting their turn to be asked about
    bool nxm_previewing_ = false;

    // drag-to-reorder
    std::string drag_name_;
    int drag_x0_ = 0, drag_y0_ = 0;
    bool dragging_ = false;
    bool suppress_click_ = false;
    int drag_target_ = -1;
    bool drag_mouse_down_ = false;
};

}  // namespace desmm::ui
