// SPDX-License-Identifier: MIT
// The window's state: which screen, what is selected, running jobs, the open modal. Plain data; views.cpp turns it into
// RML and app.cpp changes it in response to actions.
#pragma once

#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include "ui/model.hpp"

namespace desmm::ui {

enum class Screen { Setup, Library, Explore, Restore };

enum class ModalKind {
    None,
    Uninstall,        // arg = mod
    InstallVariants,  // the archive holds several versions: pick one (install_path, variants, pick)
    RestoreNew,       // name the point
    RestoreApply,     // arg = id: what changes, then go
    Report,
    Error,            // error + the buttons that fix it
    NewGroup,
    About,
};

struct Job {
    int id = 0;
    std::string kind;        // install | update | switch | uninstall | fix | restore
    std::string mod;         // the mod it is about (may be the suggested name before the install lands)
    double percent = 0;
    std::string step;
    bool finishing = false;
    std::shared_ptr<std::atomic<bool>> cancel = std::make_shared<std::atomic<bool>>(false);
};

struct Modal {
    ModalKind kind = ModalKind::None;
    std::string arg;
    int pick = 0;                       // InstallVariants: the chosen variant
    std::string install_path;           // InstallVariants: the archive
    std::string install_name;
    std::vector<VariantChoice> variants;
    ErrorInfo error;                    // Error
    std::string error_title_key;        // optional: a more specific title than the generic one
    std::string error_mod;              // the mod the error is about, when there is one
    std::string error_problem;          // Error: the problem code of an installed-but-unusable mod ("program", ...)
    std::string input;                  // RestoreNew / NewGroup: the typed text
};

struct AppState {
    Screen screen = Screen::Library;
    bool show_stepper = false;          // first run: "1 Find the game / 2 Your mods"
    bool found_notice = false;          // "I found N mods that were already in the folder"
    bool first_done = false;            // "your first mod is installed"
    bool game_notice_dismissed = false;
    bool dragging = false;              // a file is being dragged over the window
    std::string sel;                    // selected mod
    std::string stab = "det";           // det | files | img | notes
    int rsel = 0;                       // selected restore point
    int next_job = 1;

    std::string lang = "pt-BR";
    SetupInfo setup;
    bool setup_checked = false;
    std::string program_version;        // for the pill

    LibraryView lib;
    bool lib_loaded = false;
    std::vector<RestoreRow> restore;
    std::vector<DiffRow> diff;          // for restore[rsel]
    std::vector<Job> jobs;
    Modal modal;
    bool art_present = false;           // the header paintings loaded
    std::string toast;                  // a short message in the footer (e.g. "Report saved")
};

}  // namespace desmm::ui
