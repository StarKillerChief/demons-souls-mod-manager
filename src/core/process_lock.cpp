// SPDX-License-Identifier: MIT
#include "desmm/process_lock.hpp"

#include <chrono>
#include <system_error>
#include <thread>

#ifdef _WIN32
#  define WIN32_LEAN_AND_MEAN
#  define NOMINMAX
#  include <windows.h>
#else
#  include <fcntl.h>
#  include <sys/file.h>
#  include <unistd.h>
#endif

namespace desmm {

bool ProcessLock::acquire(const std::filesystem::path& file, int wait_ms) {
    if (handle_) return true;
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(wait_ms);
    for (;;) {
#ifdef _WIN32
        // Share mode 0: a second open fails with a sharing violation while this handle lives.
        HANDLE h = CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            handle_ = h;
            return true;
        }
#else
        int fd = ::open(file.c_str(), O_RDWR | O_CREAT, 0644);
        if (fd >= 0) {
            if (::flock(fd, LOCK_EX | LOCK_NB) == 0) {
                handle_ = reinterpret_cast<void*>(static_cast<intptr_t>(fd) + 1);
                return true;
            }
            ::close(fd);
        }
#endif
        if (std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(40));
    }
}

void ProcessLock::release() {
    if (!handle_) return;
#ifdef _WIN32
    CloseHandle(static_cast<HANDLE>(handle_));
#else
    const int fd = static_cast<int>(reinterpret_cast<intptr_t>(handle_) - 1);
    ::flock(fd, LOCK_UN);
    ::close(fd);
#endif
    handle_ = nullptr;
}

}  // namespace desmm
