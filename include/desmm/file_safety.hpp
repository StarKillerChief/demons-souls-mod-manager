// SPDX-License-Identifier: MIT
// What a mod brings is examined on disk before it enters the mods folder: a program under another name is refused, and the antivirus of this
// PC is asked about every file through Windows' own interface (AMSI). Nothing is sent anywhere by this program and nothing is run.
// It lowers the risk; it does not prove a file harmless.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>

#include "desmm/error.hpp"
#include "desmm/progress.hpp"

namespace desmm {

enum class ScanVerdict {
    Clean,
    Threat,        // reported, or blocked by the rules of this PC
    Unavailable,   // there is no antivirus to ask
    Failed         // there is one, and it did not answer this time
};

/// Asks about one piece of a file. `name` is shown by some antivirus programs.
using VirusScan = std::function<ScanVerdict(const std::string& name, const void* data, size_t size)>;

/// The antivirus of this PC, through AMSI. Null when Windows offers no such interface.
VirusScan system_virus_scan();

/// The first bytes are those of a Windows program or library (or a Linux one).
bool is_program_image(const std::filesystem::path& file);

struct SafetyReport {
    size_t files = 0, scanned = 0;   // scanned: the antivirus answered for all of the file
    bool antivirus = false;          // there was one to ask
};

/// Examines every file under `folder`. ErrorCode::ModUnsafe names the file. `scan` null = only the check for hidden programs.
/// The antivirus is first asked about a harmless word: no answer to that means there is none. After an answer, a file it gives none for is refused.
Result<SafetyReport> check_mod_files(const std::filesystem::path& folder, const VirusScan& scan, const OpContext& ctx = {});

}  // namespace desmm
