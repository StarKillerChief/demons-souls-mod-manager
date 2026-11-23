// SPDX-License-Identifier: MIT
// Running a helper program (only the PT-BR build tool that comes inside the PT-BR release pack). The manager never
// runs anything a catalog names: the program, its arguments and the repository the pack comes from are fixed in the
// built-in generator definitions. The runner has no stdin, no console window and reports one line at a time.
#pragma once

#include <atomic>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "desmm/error.hpp"

namespace desmm {

struct ProcessSpec {
    std::filesystem::path exe;
    std::vector<std::string> args;                 // UTF-8
    std::filesystem::path cwd;
    std::map<std::string, std::string> env;        // added to the environment
};

struct ProcessResult {
    int exit_code = 0;
    std::vector<std::string> tail;                 // the last lines it printed (for an error message)
};

class IProcessRunner {
public:
    virtual ~IProcessRunner() = default;
    /// Runs to the end. `on_line` is called for each output line (stdout and stderr merged), on the calling thread.
    /// When `cancel` becomes true the process is stopped and the result is the error Cancelled.
    virtual Result<ProcessResult> run(const ProcessSpec& spec, const std::function<void(const std::string& line)>& on_line,
                                      const std::atomic<bool>* cancel) = 0;
};

/// The real runner (Windows: CreateProcess). nullptr on platforms without an implementation.
std::unique_ptr<IProcessRunner> make_default_process_runner();

}  // namespace desmm
