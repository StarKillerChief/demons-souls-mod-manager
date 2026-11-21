// SPDX-License-Identifier: MIT
// A lock between processes: the UI and the command line may both change the mods folder, and two changes must not
// interleave. The lock is a file in the manager's folder opened for exclusive use (Windows) or flock()ed (elsewhere).
// The system drops it when the holder exits or crashes, so there is no stale lock to clean up.
#pragma once

#include <filesystem>

namespace desmm {

class ProcessLock {
public:
    ProcessLock() = default;
    ~ProcessLock() { release(); }
    ProcessLock(const ProcessLock&) = delete;
    ProcessLock& operator=(const ProcessLock&) = delete;

    /// Tries for up to `wait_ms` (0 = one attempt). Creates the folder of `file` if needed. True when held.
    bool acquire(const std::filesystem::path& file, int wait_ms);
    void release();
    bool held() const { return handle_ != nullptr; }

private:
    void* handle_ = nullptr;   // HANDLE on Windows; the descriptor (as an intptr) elsewhere
};

}  // namespace desmm
