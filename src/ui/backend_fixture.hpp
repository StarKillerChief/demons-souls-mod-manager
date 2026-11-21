// SPDX-License-Identifier: MIT
// A Backend with made-up data for the snapshot screens and the UI tests. It reads and writes nothing on disk. The mods
// are examples (their names say so), modelled on the approved mockup's list.
#pragma once

#include <string>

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
    OpResult update(const std::string& name, const ProgressFn& progress, const std::atomic<bool>* cancel) override;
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

private:
    void recompute_conflicts();
    LibraryView lib_;
    std::vector<RestoreRow> restore_;
    SetupInfo setup_;
    std::string art_dir_;
    bool running_ = false;
};

}  // namespace desmm::ui
