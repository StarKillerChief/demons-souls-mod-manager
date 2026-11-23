// SPDX-License-Identifier: MIT
// The Backend over the real core (desmm::Manager). The window links the core directly (one process, the same facade
// the C ABI wraps); every change goes through Manager, which takes the cross-process lock.
#pragma once

#include <memory>
#include <mutex>
#include <string>

#include "desmm/manager.hpp"
#include "ui/model.hpp"

namespace desmm::ui {

struct CoreBackendOptions {
    LocateOptions locate;       // --mods / --data / --program / DESMM_* (the environment is read by the core)
    std::string app_version = "0.1.0";
    std::string log_name = "ui.log";
    // Seams for tests and the end-to-end checks (null / empty = the real thing).
    IHttpClient* http = nullptr;
    IReleaseResolver* releases = nullptr;
    IProcessRunner* runner = nullptr;
    bool builtin_catalog = true;
    std::vector<std::string> default_catalog_urls;
};

class CoreBackend final : public Backend {
public:
    explicit CoreBackend(CoreBackendOptions opt);

    SetupInfo setup_info() override;
    SetupInfo choose_program(const std::string& dir) override;
    bool game_running() override;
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
    void open_url(const std::string& url) override;
    OpResult prepare_art(const ProgressFn& progress, const std::atomic<bool>* cancel, int* made) override;
    bool art_needed() override;
    bool restore_list(std::vector<RestoreRow>& out, ErrorInfo& err) override;
    bool restore_diff(const std::string& id, std::vector<DiffRow>& out, ErrorInfo& err) override;
    OpResult restore_create(const std::string& label, const ProgressFn& progress) override;
    OpResult restore_apply(const std::string& id, const ProgressFn& progress, const std::atomic<bool>* cancel) override;
    OpResult make_report(const std::string& out_path) override;
    OpResult launch_game() override;
    void open_mods_folder() override;
    void open_mod_folder(const std::string& name) override;
    std::string art_dir() override;
    std::string program_version() override;

private:
    Manager* mgr(ErrorInfo* err);          // opens on first use; null (and `err`) when it cannot
    bool open_locked(ErrorInfo* err);
    OpResult to_result(const Status& st);
    ErrorInfo to_error(const Diagnostic& d);
    OpContext make_ctx(const ProgressFn& p, const std::atomic<bool>* cancel);
    void log(const std::string& line);
    std::filesystem::path log_path();

    CoreBackendOptions opt_;
    std::mutex mu_;
    std::unique_ptr<Manager> mgr_;
    Diagnostic open_error_;
    bool open_failed_ = false;
};

}  // namespace desmm::ui
