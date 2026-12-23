// SPDX-License-Identifier: MIT
// The window's command line. Outside text reaches it (a browser starts the program with a link), so it is its own unit,
// with tests.
#pragma once

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace desmm::ui {

struct Args {
    std::map<std::string, std::string> opt;
    bool has(const std::string& k) const { return opt.count(k) != 0; }
    std::string get(const std::string& k, const std::string& d = {}) const {
        auto it = opt.find(k);
        return it == opt.end() ? d : it->second;
    }
};

/// `v` is the command line without the program's own name (argv[1] onwards, UTF-8).
Args parse_args(const std::vector<std::string>& v);

/// The arguments the program is started with again after updating: what it had, without the one-time ones.
std::vector<std::string> relaunch_args(const std::vector<std::string>& v);

/// For "--apply-update <argument>": the program folder the updater may work on, given the file it is running from.
std::optional<std::filesystem::path> updater_program_dir(const std::filesystem::path& self_exe, const std::string& argument);

}  // namespace desmm::ui
