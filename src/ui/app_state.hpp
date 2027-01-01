// SPDX-License-Identifier: MIT
// The window's state: which screen, what is selected, running jobs, the open modal. Plain data; views.cpp turns it into
// RML and app.cpp changes it in response to actions.
#pragma once

#include <atomic>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "ui/model.hpp"
#include "ui/osk.hpp"
#include "ui/update_service.hpp"

namespace desmm::ui {

enum class Screen { Setup, Library, Explore, Collections, Restore };

enum class ModalKind {
    None,
    Uninstall,        // arg = mod
    Play,             // "Play now?": how many mods are on
    Reinstall,        // arg = mod
    Clash,            // two mods that cannot be on together (arg, install_name; input = the reason): which one stays?
    Gone,             // mods whose folder was deleted outside the manager (LibraryView::gone); pick = 1 when they are being put back
    OwnRandomizer,    // somebody else's item randomizer is about to be downloaded: arg = the click that waits, install_name = the mod's id
    WrongGame,        // arg = mod just installed with nothing in it for the PS3 game; pick = 1 when its page speaks of the PS5
    InstallVariants,  // the archive holds several versions: pick one (install_path, variants, pick)
    RestoreNew,       // name the point
    RestoreDelete,    // arg = the row's point: gone for good
    RestoreApply,     // arg = id: what changes, then go
    Report,           // arg = the saved file once the report was written (to Downloads, without a dialog)
    FolderPick,       // the in-app folder picker (arg = current folder, names = its sub-folders); "Use this folder" picks it
    Language,         // the languages of the program
    Quick,            // Options / Start: the actions of the bottom bar, each with its own button
    PcPick,           // "Install from this computer": recent downloads (drops, arg = the folder shown) to tick, then the usual review
    Error,            // error + the buttons that fix it
    NewGroup,
    About,
    Licenses,         // the third-party licence texts (arg = the text), scrollable
    CatalogOptions,   // arg = catalog id: pick the variation and extras, then install
    Requirements,     // arg = catalog id: it needs other mods; install them together
    Unverified,       // the author published no SHA-256: arg = "catalog" | "update" | "collection", install_name = what
    CatalogSources,   // the list of catalog addresses
    NexusLogin,       // sign in with the personal key, the nxm:// handler switch
    NexusSite,        // a free account: the file has to be started from the mod's page (arg = row id, input = page address, pick = 1 when the page has the button)
    NexusLink,        // link a hand-installed mod to its Nexus page (arg = mod folder)
    DropReview,       // files dropped on the window: "Install these mods?" with a status for each (drops)
    UpdateCentre,     // every update found: per-mod changelog, Update all, what cannot be updated and why
    SoulbrandtUpdate, // a newer Soulbrandt is published: what that means, and "open Soulbrandt" (it updates itself)
    SelfUpdate,       // a newer version of this program: confirm
    SelfUpdating,     // downloading and checking it
    SelfUpdateFailed, // why not; nothing was changed
    CollectionNeeds,  // "this collection needs other mods" (AppState::req.collection)
    Needs,            // "this mod needs others": arg = catalog row id (AppState::req holds the plan)
    Queue,            // "installing N mods": the download queue's progress
    QueueManual,      // the queue waits for a file from the website (only when the Nexus window cannot be used)
    Randomizer,       // the Item Randomizer's options
    RandoDone,        // arg = the code just applied
    RandoSpoiler,     // where each item is (arg = the kind shown)
    Help,             // "problems and requests": who is this for? (this program, a mod's author, a request)
    HelpMods,         // which mod the problem is in: each line leads to its author's page
    NxmConfirm,       // a download link nobody asked for: install it? (arg = the link, install_name = mod, input = file, parent = what it replaces)
};

/// One file of the drop review.
struct DropItem {
    std::string path;      // the file
    std::string name;      // what it would be installed as
    std::string status;    // new | update | newer | same | replace | invalid | choice
    std::string detail;    // the installed version (update / newer / same), or the plain reason (invalid)
    std::string version;   // the version the file name suggests ("" when it has none)
    int variants = 0;      // choice: how many versions the archive holds
    bool checked = true;
    bool replace = false;  // a folder with this name exists
};

struct Job {
    int id = 0;
    std::string kind;        // install | catalog | collection | update | switch | uninstall | fix | restore
    std::string mod;         // what the tray shows (the mod's name; may be the suggested name before the install lands)
    std::string key;         // catalog jobs: the catalog entry's id (the card and the side panel find their job by it)
    double percent = 0;
    std::string step;
    bool finishing = false;
    bool generated = false;  // the last step builds files on this PC ("Building on your PC")
    std::shared_ptr<std::atomic<bool>> cancel = std::make_shared<std::atomic<bool>>(false);
};

struct Modal {
    ModalKind kind = ModalKind::None;
    std::string arg;
    int pick = 0;                       // InstallVariants: the chosen variant
    bool giving_up = false;             // InstallVariants: the player asked to cancel and is told what is deleted
    std::string install_path;           // InstallVariants: the archive
    std::string install_name;
    std::vector<VariantChoice> variants;
    ErrorInfo error;                    // Error
    std::string error_title_key;        // optional: a more specific title than the generic one
    std::string error_mod;              // the mod the error is about, when there is one
    std::string error_problem;          // Error: the problem code of an installed-but-unusable mod ("program", ...)
    std::vector<std::string> error_related;   // Error: links / names the core attached
    std::string error_row;              // Error: the catalog entry it is about ("" = none): "open the page" buttons point at it
    std::string error_file;             // Error: the download that failed: "kept" (a button deletes it) | "deleted" | "" = none to speak of
    std::string error_retry;            // Error: the action that tries the same thing again ("" = nothing to retry)
    std::string input;                  // RestoreNew / NewGroup / CatalogSources: the typed text
    std::string note;                   // what went wrong with the last attempt (a one-line dialog)
    std::vector<std::string> names;     // FolderPick: the sub-folders
    std::string parent;                 // FolderPick: the folder above ("" = the drives)
    std::vector<DropItem> drops;        // DropReview
};

/// What the Explore tab remembers: the search, the filters, the selection and the choices made on each card.
struct ExploreState {
    std::string q;                      // search words
    std::string category;               // "" = all
    std::string sort = "popular";       // popular | recent | updated | name; "" = none chosen, listed as popular
    std::string source;                 // "" | github | nexus
    std::string sel;                    // selected catalog id
    std::map<std::string, std::string> pick;                 // entry id -> chosen main variation id
    std::map<std::string, std::set<std::string>> extras;     // entry id -> ticked optional extras
    std::map<std::string, std::map<std::string, std::string>> options;   // entry id -> {"fonts": "novas"}
    bool ps3_only = true;               // "Only mods for PS3 / Soulbrandt": hides the 2020 PS5 remake's mods (on by default)
    bool hide_programs = false;         // "Hide mods that need an external program"
    std::set<std::string> desc_open;    // entry ids whose long description is unfolded ("Read more")
    std::map<std::string, std::vector<std::string>> rec_queue;   // entry id -> file ids still to install after "Install the recommended"
    std::map<std::string, std::string> file_failed;              // "entry|file" -> why that file's install failed (plain words)
    std::set<std::string> only_this;                         // entry ids installed without what they need ("only this mod")
    std::set<std::string> confirmed_requirements;            // entry ids whose "needs other mods" question was answered
    std::map<std::string, std::string> failed;               // entry id -> why the last install failed (plain words): the button becomes "Try again"
    bool loaded = false;
    bool loading = false;
    bool offline_copy = false;          // the network failed and a saved copy is shown
    // Nexus Mods: what the last search returned (one page at a time; "Load more" asks for the next)
    std::vector<CatalogRow> nexus_rows;
    std::set<std::string> random_anyway;   // item randomizers the player wants all the same
    std::vector<CatalogRow> fav_rows;   // the player's favorites, newest first: what the card needs is kept, so they show without a search
    std::vector<CatalogRow> page_rows;  // Nexus pages opened from the Library's "Mod page" tab (kept out of the Explore grid)
    bool nexus_loaded = false;
    bool nexus_loading = false;
    bool nexus_stale = false;           // Nexus could not be reached: saved answers
    std::string nexus_error;            // plain language, "" when the last search worked
    int nexus_pages = 0;                // pages loaded so far
    int64_t nexus_total = 0;
    std::string nexus_q, nexus_sort;    // what the rows on screen were searched with
    int nexus_gen = 0;                  // bumped by every new search; late answers for an old search are dropped
    std::set<std::string> waiting;      // row ids whose file the player is downloading on the website (an nxm link will come)
    CatalogView view;
    std::vector<SourceCfgRow> sources;  // the list in the sources modal (edited, saved with a button)
};

struct CollectionsState {
    std::string share_code;
    std::string share_text;
    int share_mods = 0;
    int again = 0;                      // "Generate again" answered: 1 = the same code (the same mods), 2 = a new one
    std::string q;                      // the search over the player's own mods
    double copied_left = 0;             // "Copied" is shown on the Copy button while this runs (seconds)
    PlanView plan;
    std::string plan_source;            // "code" | "file" | "catalog"
    bool plan_loading = false;
    std::string tab = "share";          // "share" | "install": the two tabs of the page
    std::string paste;                  // the pasted code, whole (the field shows only its start)
    std::string error;                  // why the pasted code or file was refused, in plain words ("" = nothing wrong)
    bool review = false;                // the plan of the pasted collection is on the page, waiting for Install
    bool done = false;                  // the collection was installed (the rows show the new state)
};

/// Newer versions of Soulbrandt and of this program.
struct UpdatesState {
    ReleaseCheck rel;                   // the last answer
    std::string current;                // this program's version
    bool checking = false;
    bool busy = false;                  // this program's update is running: nothing else may start
    std::string phase;                  // download | verify | extract
    uint64_t done = 0, total = 0;
    updates::Fail fail = updates::Fail::None;
    std::shared_ptr<std::atomic<bool>> cancel;
};

/// The mod set a problem report carries.
struct ReportState {
    ReportSet mods;
    bool loaded = false;
    bool include = true;                // the player may leave it out of the issue
};

/// What mods need: the answers already asked for, and the queue's dialogs.
struct ReqState {
    std::map<std::string, ReqPlanUi> plans;   // catalog row id -> what it needs
    std::set<std::string> asked;              // row ids already asked about (also those with no answer)
    ReqPlanUi collection;                     // what the collection on the page needs (ModalKind::CollectionNeeds)
    QueueUi queue;
    std::string refused;                      // why the file the player picked was not taken
};

/// The Item Randomizer's dialogs.
struct RandoUi {
    unsigned options = 15;              // RandoOption bits
    unsigned seed = 0;
    bool custom = false;                // "Custom" was chosen (also shown when the ticks match no preset)
    std::vector<RandoRow> spoiler;
    std::vector<std::string> others;    // mods that change the same item tables (after applying)
};

/// The pictures and videos of one mod (the panel's gallery and the full window viewer share the place where the player is).
struct MediaSet {
    bool loaded = false, loading = false;
    int at = 0;
    std::vector<MediaRow> items;
};

/// The full window picture viewer.
struct ViewerState {
    bool open = false;
    std::string id, title;    // the media set shown, the mod's name
    bool playing = false;     // a video plays over the picture
    bool failed = false;      // the video cannot play here: YouTube is offered in its place
    bool refused = false;     // ... because its owner allows it only on YouTube
};

struct AppState {
    OskState osk;
    std::map<std::string, MediaSet> media;   // by catalog entry id
    ViewerState viewer;
    bool photo_focus = false;           // the ring is on the panel's picture: the prompt bar says what the buttons do there
    RandoUi rando;
    ReqState req;
    ReportState rep;
    UpdatesState upd;
    bool toast_bad = false;             // something was not done: in red
    bool toast_check = false;           // the footer message carries a check mark
    Screen screen = Screen::Library;
    bool show_stepper = false;          // first run: "1 Find the game / 2 Your mods"
    bool found_notice = false;          // "I found N mods that were already in the folder"
    bool first_done = false;            // "your first mod is installed"
    bool game_notice_dismissed = false;
    bool dragging = false;              // a file is being dragged over the window
    std::string sel;                    // selected mod
    std::string stab = "det";           // det | page | files | img | notes
    std::map<std::string, std::string> thumb_index;   // catalog id -> the cached picture of that mod (kept in the picture cache, so the Library shows it too)
    bool fog_paused = false;            // the player paused the moving fog (saved)
    bool play_ask = true;               // ask before the game opens (saved)
    bool play_noask = false;            // the tick in that question, while it is open
    bool reduce_motion = false;         // Windows "Show animations" is off: the fog is paused and cannot be started
    int rsel = 0;                       // selected restore point
    int next_job = 1;

    std::string lang = "pt-BR";
    SetupInfo setup;
    bool setup_checked = false;
    std::string program_version;        // for the pill

    NexusAccount nexus;                 // who is signed in (no key is ever kept here)
    bool nexus_checked = false;         // the saved key was checked with Nexus this session
    bool nexus_waiting = false;         // the browser is open on the sign-in page: the window says so
    LibraryView lib;
    bool lib_loaded = false;          // until then the Library says it is reading, and never looks like the first time
    bool restore_loaded = false;
    std::vector<RestoreRow> restore;
    std::vector<DiffRow> diff;          // for restore[rsel]
    std::vector<Job> jobs;
    bool settling = false;              // the combined mod is about to be made again, or is being made
    Modal modal;
    bool art_present = false;           // the header paintings loaded
    bool pad_options = false;           // a PS4 / PS5 pad: its Start is called Options
    std::string prompt = "kbm";         // which button glyphs the prompt bar shows: kbm | ps | xbox (follows the last used device)
    std::string toast;                  // a short message in the footer (e.g. "Report saved")

    ExploreState ex;
    CollectionsState coll;
    std::map<std::string, UpdateRow> updates;   // by mod folder name: what the last check found (only mods with a source)
    bool updates_checked = false;
    bool updates_checking = false;
    bool updates_failed = false;        // the last check the player asked for got no answer
    std::string updates_at;             // "22:41": when the last one they asked for ended
    std::string done_btn;               // the action whose button says "done" for a moment ("updcheck", "cshare")
    double done_left = 0;               // (seconds)
    std::set<std::string> upd_notes_open;   // the update centre: mods whose changelog is unfolded

    // first run: the header pictures are being made from the player's own game
    bool art_busy = false;
    int art_pct = 0;
    std::string art_item;
};

}  // namespace desmm::ui
