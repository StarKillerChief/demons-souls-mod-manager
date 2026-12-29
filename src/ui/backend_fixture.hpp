// SPDX-License-Identifier: MIT
// A Backend with made-up data for the snapshot screens and the UI tests. It reads and writes nothing on disk. The mods
// are examples (their names say so), modelled on the approved mockup's list.
#pragma once

#include <set>

#include <string>

#include "desmm/catalog.hpp"
#include "ui/model.hpp"

namespace desmm::ui {

// Program: what Soulbrandt 0.2.2 added (changed programs, patches, plugins, open formats, new worlds).
// Profile: the same, with a me3 mod profile deciding (the list is read only).
enum class Fixture { Library, Found, Empty, FirstDone, Open, Program, Profile, Merged, His, Clash };

class FixtureBackend : public Backend {
public:
    explicit FixtureBackend(Fixture f = Fixture::Library);

    SetupInfo setup_info() override { return setup_; }
    SetupInfo choose_program(const std::string& dir) override {
        if (dir == "C:\\Fixture\\Soulbrandt") {   // what the in-app picker finds in the test tree
            setup_.program_found = true;
            setup_.program_dir = dir;
            setup_.version = "0.2.0";
            setup_.mods_supported = true;
            setup_.copies = {{dir, "0.2.0", true, true}};
        }
        for (const SetupCopy& c : setup_.copies)
            if (!dir.empty() && c.dir == dir) {
                setup_.program_dir = c.dir;
                setup_.version = c.version;
                setup_.mods_supported = c.supported;
                setup_.portable = c.portable;
            }
        return setup_;
    }
    bool game_running() override { return running_; }
    bool load_library(LibraryView& out, ErrorInfo& err) override;
    std::string library_stamp() override { return std::to_string(stamp_); }
    void forget_missing() override { lib_.gone.clear(); ++forgets; }
    OpResult set_enabled(const std::string& name, bool on) override;
    OpResult move(const std::string& name, int how, unsigned amount) override;
    OpResult set_meta(const std::string& name, const MetaChange& change) override;
    AnalysisResult analyze(const std::string& archive_path) override;
    OpResult install(const std::string& archive_path, const std::string& name, int variant, bool replace, const ProgressFn& progress,
                     const std::atomic<bool>* cancel) override;
    OpResult switch_variant(const std::string& name, int variant, const ProgressFn& progress, const std::atomic<bool>* cancel) override;
    OpResult uninstall(const std::string& name, const ProgressFn& progress, const std::atomic<bool>* cancel) override;
    OpResult fix(const std::string& name, const ProgressFn& progress, const std::atomic<bool>* cancel) override;
    OpResult reinstall(const std::string& name, const ProgressFn& progress, const std::atomic<bool>* cancel) override;
    OpResult update(const std::string& name, bool allow_unverified, const ProgressFn& progress, const std::atomic<bool>* cancel) override;
    bool catalog_load(bool network, CatalogView& out, ErrorInfo& err) override;
    OpResult install_catalog(const CatalogRequest& request, const ProgressFn& progress, const std::atomic<bool>* cancel) override;
    // made-up requirements and a made-up queue (backend_fixture_requirements.cpp)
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
    void open_url(const std::string& url) override { last_url = url; }
    OpResult prepare_art(const ProgressFn& progress, const std::atomic<bool>* cancel, int* made) override;
    bool art_needed() override { return art_needed_; }
    bool restore_list(std::vector<RestoreRow>& out, ErrorInfo& err) override;
    bool restore_diff(const std::string& id, std::vector<DiffRow>& out, ErrorInfo& err) override;
    OpResult restore_create(const std::string& label, const ProgressFn& progress) override;
    OpResult restore_delete(const std::vector<std::string>& ids) override;
    OpResult restore_apply(const std::string& id, const ProgressFn& progress, const std::atomic<bool>* cancel) override;
    OpResult make_report(const std::string&, const std::string& mods_in_use) override {
        last_report_mods = mods_in_use;
        return {};
    }
    bool report_set(ReportSet& out) override;
    void remember_collection(const std::string& file_text) override;
    ReqPlanUi collection_needs;                  // what collection_requirements answers (empty: nothing to say)
    std::vector<bool> collection_deferred;       // one per collection_install: were the Nexus mods left to the queue
    std::vector<Collection> saved_collections;   // what report_set matches against (tests)
    std::string last_report_mods;                // the collection code text the last report was given
    OpResult launch_game() override { last_url = "game:started"; return {}; }   // nothing opens: the tests read this
    std::vector<LocalFile> list_downloads(int) override {
        return {{"C:\\Fixture\\Downloads\\Névoa suave de Boletaria v1.2.zip", "Névoa suave de Boletaria v1.2.zip", 4404019, 1766300000},
                {"C:\\Fixture\\Downloads\\Menu em alta resolução.7z", "Menu em alta resolução.7z", 9437184, 1766200000},
                {"C:\\Fixture\\Downloads\\Reflexo de lente (correção).rar", "Reflexo de lente (correção).rar", 1153433, 1765900000}};
    }
    std::string downloads_dir() override { return "C:\\Fixture\\Downloads"; }
    FolderListing list_folder(const std::string& path_in) override {
        std::string path = path_in;
        FolderListing f;
        while (path.size() > 3 && (path.back() == '\\' || path.back() == '/')) path.pop_back();
        f.path = path;
        if (path.empty()) f.names = {"C:\\Fixture"};
        else if (path == "C:\\Fixture") f.names = {"Downloads", "Jogos", "Soulbrandt"};
        else if (path.compare(0, 11, "C:\\Fixture\\") == 0) f.parent = "C:\\Fixture";
        if (path == "C:\\Fixture") f.parent = "";
        return f;
    }
    void reveal_in_folder(const std::string& p) override { last_revealed = p; }
    void open_mods_folder() override { last_url = "folder:mods"; }
    void open_mod_folder(const std::string&) override {}
    NexusAccount nexus_account() override { return nx_; }
    OpResult nexus_refresh_account(NexusAccount& out) override;
    OpResult nexus_sign_in(const std::string& key, NexusAccount& out) override;
    OpResult nexus_sign_in_sso(const std::atomic<bool>* cancel, NexusAccount& out) override;
    OpResult nexus_sign_out(NexusAccount& out) override;
    OpResult nexus_set_handler(bool on, NexusAccount& out) override;
    bool nexus_search(const NexusQuery& query, NexusPage& out, ErrorInfo& err) override;
    bool nexus_detail(int64_t mod_id, NexusDetail& out, ErrorInfo& err) override;
    std::string nexus_thumb(const std::string& url) override;
    std::string thumb_dir() override { return thumb_dir_; }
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
    std::string art_dir() override { return art_dir_; }
    // the randomizer, with a made-up mod and spoiler list
    RandoInfo randomizer_info() override;
    OpResult randomizer_apply(const std::string& code, const ProgressFn& progress, const std::atomic<bool>* cancel) override;
    bool randomizer_spoiler(std::vector<RandoRow>& out, ErrorInfo& err) override;
    std::string program_version() override { return setup_.version; }

    void set_art_dir(std::string d) { art_dir_ = std::move(d); }
    void set_running(bool r) { running_ = r; }
    /// Marks two sample mods as converted by the manager (as the real adapted mods are).
    void set_adapted();
    /// Adds the built-in PT-BR translation to the sample mods.
    void set_translation();
    /// A library whose rows carry every kind of label at once (the layout check and its pictures).
    void set_labels();
    /// One sample mod with a requirement that is missing (the Library's "a mod is missing" panel).
    void set_missing_requirement(const std::string& mod);
    /// The req-* snapshot screens: what to make up, and the window actions that reach them.
    void prepare_requirement_screen(const std::string& screen);
    std::vector<std::string> requirement_steps(const std::string& screen) const;
    bool outside_sample = false;                // needs two programs from outside Nexus
    bool random_sample = false;                 // somebody else's item randomizer among the mods
    bool manager_sample = false;                // another mod manager among the mods
    bool covered_sample = false;                // Nexus lists "Gray outline removal", which Soulbrandt already does
    QueueUi sample_queue;                       // what queue_ui() answers (snapshots set it; empty = none)
    void set_setup_override(const SetupInfo& si) { setup_ = si; }
    /// The fixture catalog: tests/fixtures/catalog/index.json (made-up example mods). Without a path the file is looked
    /// for next to the program, then through DESMM_FIXTURE_INDEX.
    void set_catalog_index(std::string path) { index_path_ = std::move(path); }
    /// Links an installed made-up mod to a catalog entry (the Library's "Mod page" tab shows that entry).
    void set_mod_catalog(const std::string& name, const std::string& catalog_id);
    void remove_mod(const std::string& name);
    /// As if the player deleted the mod's folder in Explorer.
    void delete_folder(const std::string& name, const std::string& how = "cache") {
        for (const ModRow& m : lib_.mods)
            if (m.name == name) {
                deleted_.push_back(m);
                break;
            }
        remove_mod(name);
        lib_.gone.push_back({name, how});
        ++stamp_;
    }
    int forgets = 0;
    void forget_my_collections() { my_collections_.clear(); }   // the code comes from somebody else
    void set_art_needed(bool v) { art_needed_ = v; }
    /// Nexus, for the snapshots: signed in or not, Premium or free; where the made-up pictures are written.
    void set_nexus_account(bool signed_in, bool premium);
    void set_nexus_handler(bool registered) { nx_.handler_registered = nx_.handler_ours = registered; }
    void set_thumb_dir(std::string d) { thumb_dir_ = std::move(d); }
    std::vector<std::string> pending_links;     // what take_nxm_links hands out (tests)
    std::string last_nexus_link;                // the last link install_nexus_link was given (tests)
    std::string last_revealed;                  // the last file reveal_in_folder was asked to show
    std::string last_url;                       // what open_url was asked to open
    std::vector<std::string> catalog_installs;  // the catalog entries install_catalog was asked for (tests)
    std::vector<int64_t> nexus_installs;        // the Nexus mods install_nexus was asked for (tests)

private:
    void recompute_conflicts();
    const CatalogData& catalog_data();
    LibraryView lib_;
    std::vector<ModRow> deleted_;
    int stamp_ = 0;
    std::set<std::string> my_collections_;
    CatalogData catalog_;
    bool catalog_loaded_ = false;
    std::string index_path_;
    std::vector<SourceCfgRow> sources_;
    bool art_needed_ = false;
    std::vector<RestoreRow> restore_;
    SetupInfo setup_;
    std::string art_dir_;
    bool running_ = false;
    NexusAccount nx_;
    std::string thumb_dir_;
    std::vector<CatalogRow> nexus_catalog();
};

}  // namespace desmm::ui
