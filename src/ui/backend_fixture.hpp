// SPDX-License-Identifier: MIT
// A Backend with made-up data for the snapshot screens and the UI tests. It reads and writes nothing on disk. The mods
// are examples (their names say so), modelled on the approved mockup's list.
#pragma once

#include <string>

#include "desmm/catalog.hpp"
#include "ui/model.hpp"

namespace desmm::ui {

enum class Fixture { Library, Found, Empty, FirstDone, Open };

class FixtureBackend final : public Backend {
public:
    explicit FixtureBackend(Fixture f = Fixture::Library);

    SetupInfo setup_info() override { return setup_; }
    SetupInfo choose_program(const std::string&) override { return setup_; }
    bool game_running() override { return running_; }
    bool load_library(LibraryView& out, ErrorInfo& err) override;
    OpResult set_enabled(const std::string& name, bool on) override;
    OpResult move(const std::string& name, int how, unsigned amount) override;
    OpResult set_meta(const std::string& name, const MetaChange& change) override;
    AnalysisResult analyze(const std::string& archive_path) override;
    OpResult install(const std::string& archive_path, const std::string& name, int variant, bool replace, const ProgressFn& progress,
                     const std::atomic<bool>* cancel) override;
    OpResult switch_variant(const std::string& name, int variant, const ProgressFn& progress, const std::atomic<bool>* cancel) override;
    OpResult uninstall(const std::string& name, const ProgressFn& progress, const std::atomic<bool>* cancel) override;
    OpResult fix(const std::string& name, const ProgressFn& progress, const std::atomic<bool>* cancel) override;
    OpResult update(const std::string& name, bool allow_unverified, const ProgressFn& progress, const std::atomic<bool>* cancel) override;
    bool catalog_load(bool network, CatalogView& out, ErrorInfo& err) override;
    OpResult install_catalog(const CatalogRequest& request, const ProgressFn& progress, const std::atomic<bool>* cancel) override;
    bool check_updates(std::vector<UpdateRow>& out, ErrorInfo& err) override;
    bool catalog_sources(std::vector<SourceCfgRow>& out, ErrorInfo& err) override;
    OpResult set_catalog_sources(const std::vector<SourceCfgRow>& sources) override;
    OpResult collection_export(const std::string& name, const std::string& author, ShareResult& out) override;
    bool collection_plan(const std::string& text, PlanView& out, ErrorInfo& err) override;
    OpResult collection_install(const std::string& text, bool allow_unverified, const ProgressFn& progress, const std::atomic<bool>* cancel) override;
    OpResult read_text_file(const std::string& path, std::string& out) override;
    OpResult write_text_file(const std::string& path, const std::string& text) override;
    void open_url(const std::string& url) override { last_url = url; }
    OpResult prepare_art(const ProgressFn& progress, const std::atomic<bool>* cancel, int* made) override;
    bool art_needed() override { return art_needed_; }
    bool restore_list(std::vector<RestoreRow>& out, ErrorInfo& err) override;
    bool restore_diff(const std::string& id, std::vector<DiffRow>& out, ErrorInfo& err) override;
    OpResult restore_create(const std::string& label, const ProgressFn& progress) override;
    OpResult restore_apply(const std::string& id, const ProgressFn& progress, const std::atomic<bool>* cancel) override;
    OpResult make_report(const std::string&) override { return {}; }
    OpResult launch_game() override { return {}; }
    void open_mods_folder() override {}
    void open_mod_folder(const std::string&) override {}
    std::string art_dir() override { return art_dir_; }
    std::string program_version() override { return setup_.version; }

    void set_art_dir(std::string d) { art_dir_ = std::move(d); }
    void set_running(bool r) { running_ = r; }
    void set_setup_override(const SetupInfo& si) { setup_ = si; }
    /// The fixture catalog: tests/fixtures/catalog/index.json (made-up example mods). Without a path the file is looked
    /// for next to the program, then through DESMM_FIXTURE_INDEX.
    void set_catalog_index(std::string path) { index_path_ = std::move(path); }
    void remove_mod(const std::string& name);
    void set_art_needed(bool v) { art_needed_ = v; }
    std::string last_url;                       // what open_url was asked to open

private:
    void recompute_conflicts();
    const CatalogData& catalog_data();
    LibraryView lib_;
    CatalogData catalog_;
    bool catalog_loaded_ = false;
    std::string index_path_;
    std::vector<SourceCfgRow> sources_;
    bool art_needed_ = false;
    std::vector<RestoreRow> restore_;
    SetupInfo setup_;
    std::string art_dir_;
    bool running_ = false;
};

}  // namespace desmm::ui
