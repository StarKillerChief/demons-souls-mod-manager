// SPDX-License-Identifier: MIT
// The Backend over the real core (desmm::Manager). The window links the core directly (one process, the same facade
// the C ABI wraps); every change goes through Manager, which takes the cross-process lock.
#pragma once

#include <memory>
#include <mutex>
#include <set>
#include <string>

#include "desmm/manager.hpp"
#include "desmm/requirement_queue.hpp"
#include "ui/model.hpp"

namespace desmm::ui {

/// Our own list of mods: a file of the program's repository, so a new mod reaches everybody without a new version.
inline constexpr const char* kOfficialCatalog = "https://raw.githubusercontent.com/StarKillerChief/demons-souls-mod-manager/HEAD/catalog/index.json";

struct CoreBackendOptions {
    LocateOptions locate;       // --mods / --data / --program / DESMM_* (the environment is read by the core)
    std::string app_version = DESMM_VERSION;
    std::string log_name = "ui.log";
    // Seams for tests and the end-to-end checks (null / empty = the real thing).
    IHttpClient* http = nullptr;
    std::shared_ptr<const PairRecipe> pair_recipe;   // null = the built-in one (pair.hpp)
    IReleaseResolver* releases = nullptr;
    IProcessRunner* runner = nullptr;
    bool builtin_catalog = true;
    std::string official_catalog;   // where our own list of mods is read from; "" = off (tests)
    std::vector<std::string> default_catalog_urls;
    // Nexus (docs/nexus.md)
    IKeyStore* nexus_keys = nullptr;              // null = the key encrypted with DPAPI in the manager's folder
    std::function<void(const std::string&)> open_url;   // tests; null = the real browser
    NexusOAuthConfig nexus_oauth;                 // signing in through the website; off while there is no client id
    IKeyStore* nexus_sessions = nullptr;          // tests; null = encrypted with DPAPI in the manager's folder
    std::string signin_page_ok, signin_page_denied;   // what the browser shows at the end, in the player's language
    std::string nxm_root = "Software\\Classes";   // below HKCU: tests and the end-to-end check use a throw-away path
    std::filesystem::path exe_path;               // this program (what the nxm:// handler runs)
    NxmInbox* inbox = nullptr;                    // links handed over by a second copy of the program
    std::filesystem::path downloads;              // where the browser saves; empty = the user's Downloads folder
};

/// A Nexus request of the core as the screens carry it.
NexusInstallUi nexus_ui_request(const NexusInstallRequest& request);

class CoreBackend final : public Backend {
public:
    explicit CoreBackend(CoreBackendOptions opt);

    SetupInfo setup_info() override;
    SetupInfo choose_program(const std::string& dir) override;
    bool game_running() override;
    bool load_library(LibraryView& out, ErrorInfo& err) override;
    std::string library_stamp() override;
    void forget_missing() override;
    bool failed_file_kept() override;
    void discard_failed_file() override;
    std::string keep_failed_file(const std::string& mod_name) override;
    bool complete_movie_subtitles() override;
    OpResult set_enabled(const std::string& name, bool on) override;
    OpResult move(const std::string& name, int how, unsigned amount) override;
    OpResult set_meta(const std::string& name, const MetaChange& change) override;
    AnalysisResult analyze(const std::string& archive_path) override;
    OpResult install(const std::string& archive_path, const std::string& name, int variant, bool replace, const ProgressFn& progress,
                     const std::atomic<bool>* cancel) override;
    OpResult switch_variant(const std::string& name, int variant, const ProgressFn& progress, const std::atomic<bool>* cancel) override;
    OpResult uninstall(const std::string& name, const ProgressFn& progress, const std::atomic<bool>* cancel) override;
    RandoInfo randomizer_info() override;
    OpResult randomizer_apply(const std::string& code, const ProgressFn& progress, const std::atomic<bool>* cancel) override;
    bool randomizer_spoiler(std::vector<RandoRow>& out, ErrorInfo& err) override;
    OpResult fix(const std::string& name, const ProgressFn& progress, const std::atomic<bool>* cancel) override;
    OpResult reinstall(const std::string& name, const ProgressFn& progress, const std::atomic<bool>* cancel) override;
    OpResult update(const std::string& name, bool allow_unverified, const ProgressFn& progress, const std::atomic<bool>* cancel) override;
    bool catalog_load(bool network, CatalogView& out, ErrorInfo& err) override;
    OpResult install_catalog(const CatalogRequest& request, const ProgressFn& progress, const std::atomic<bool>* cancel) override;
    bool requirement_plan(int64_t mod_id, ReqPlanUi& out) override;
    bool collection_requirements(const std::string& text, ReqPlanUi& out) override;
    bool queue_ui(QueueUi& out) override;
    bool check_updates(std::vector<UpdateRow>& out, ErrorInfo& err, bool include_nexus) override;
    bool catalog_sources(std::vector<SourceCfgRow>& out, ErrorInfo& err) override;
    OpResult set_catalog_sources(const std::vector<SourceCfgRow>& sources) override;
    OpResult collection_export(const std::string& name, const std::string& author, ShareResult& out) override;
    bool collection_plan(const std::string& text, PlanView& out, ErrorInfo& err) override;
    OpResult collection_install(const std::string& text, bool allow_unverified, bool defer_nexus, const ProgressFn& progress, const std::atomic<bool>* cancel) override;
    OpResult read_text_file(const std::string& path, std::string& out) override;
    OpResult write_text_file(const std::string& path, const std::string& text) override;
    void open_url(const std::string& url) override;
    OpResult prepare_art(const ProgressFn& progress, const std::atomic<bool>* cancel, int* made) override;
    bool art_needed() override;
    bool restore_list(std::vector<RestoreRow>& out, ErrorInfo& err) override;
    bool restore_diff(const std::string& id, std::vector<DiffRow>& out, ErrorInfo& err) override;
    OpResult restore_create(const std::string& label, const ProgressFn& progress) override;
    OpResult restore_delete(const std::vector<std::string>& ids) override;
    OpResult restore_apply(const std::string& id, const ProgressFn& progress, const std::atomic<bool>* cancel) override;
    OpResult make_report(const std::string& out_path, const std::string& mods_in_use = {}) override;
    bool report_set(ReportSet& out) override;
    void remember_collection(const std::string& file_text) override;
    OpResult launch_game() override;
    void open_mods_folder() override;
    std::vector<LocalFile> list_downloads(int days) override;
    std::string downloads_dir() override;
    FolderListing list_folder(const std::string& path) override;
    void reveal_in_folder(const std::string& path) override;
    void open_mod_folder(const std::string& name) override;
    NexusAccount nexus_account() override;
    OpResult nexus_refresh_account(NexusAccount& out) override;
    OpResult nexus_sign_in(const std::string& key, NexusAccount& out) override;
    OpResult nexus_sign_in_sso(const std::atomic<bool>* cancel, NexusAccount& out) override;
    OpResult nexus_sign_out(NexusAccount& out) override;
    OpResult nexus_set_handler(bool on, NexusAccount& out) override;
    bool nexus_search(const NexusQuery& query, NexusPage& out, ErrorInfo& err) override;
    bool nexus_detail(int64_t mod_id, NexusDetail& out, ErrorInfo& err) override;
    std::string nexus_thumb(const std::string& url) override;
    std::string thumb_dir() override;
    bool github_page(const std::string& catalog_id, CatalogRow& row) override;
    bool mod_media(int64_t nexus_id, const std::string& github_repo, std::vector<MediaRow>& out) override;
    OpResult install_nexus(const NexusInstallUi& request, const ProgressFn& progress, const std::atomic<bool>* cancel) override;
    OpResult install_nexus_link(const std::string& link, const ProgressFn& progress, const std::atomic<bool>* cancel) override;
    bool discard_download() override;
    OpResult install_choice(int variant, const ProgressFn& progress, const std::atomic<bool>* cancel) override;
    OpResult nexus_link_preview(const std::string& link, NxmPreview& out) override;
    OpResult nexus_link_mod(const std::string& name, const std::string& page) override;
    int64_t nexus_guess(const std::string& name) override;
    std::vector<std::string> take_nxm_links() override;
    RequirementQueue* manual_queue() override;
    std::string manual_dir() override;
    OpResult queue_manual(const std::vector<NexusInstallUi>& requests, const std::string& collection, const ProgressFn& progress, const std::atomic<bool>* cancel) override;
    void log_line(const std::string& line) override { log(line); }
    std::string art_dir() override;
    std::string program_version() override;
    OpResult settle_order(const std::atomic<bool>* cancel) override;

private:
    Manager* mgr(ErrorInfo* err);          // opens on first use; null (and `err`) when it cannot
    bool open_locked(ErrorInfo* err);
    OpResult to_result(const Status& st);
    ErrorInfo to_error(const Diagnostic& d);
    OpContext make_ctx(const ProgressFn& p, const std::atomic<bool>* cancel);
    void log(const std::string& line);
    std::string scrub(std::string text);   // the key, the account name and address queries, before a log or a report
    bool auto_merge(Manager* m, const std::atomic<bool>* cancel = nullptr);   // after every change to the mods: build, refresh or remove the combined texture pack (no question asked)
    NexusAccount account_of(Manager* m);
    std::filesystem::path log_path();

    CoreBackendOptions opt_;
    std::mutex mu_;
    std::mutex secret_mu_;
    std::mutex log_mu_;
    std::set<std::string> account_names_;
    std::vector<std::unique_ptr<Manager>> retired_;   // of folders chosen before, kept until the end
    std::unique_ptr<Manager> mgr_;
    std::unique_ptr<RequirementQueue> queue_;   // after mgr_: destroyed first
    Diagnostic open_error_;
    bool open_failed_ = false;
    std::filesystem::path waiting_archive_;  // the downloaded file of an install that waits for a version (worker thread only)
    std::optional<InstallRequest> choice_;   // the install that waits for a version (worker thread only)
    bool combine_later_ = false, combine_failed_ = false;   // worker thread only
    int hidden_at_ = -1;   // where the unlisted compatibility patch sits in the load order (-1 = none)
};

}  // namespace desmm::ui
