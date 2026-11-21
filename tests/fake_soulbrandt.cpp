// SPDX-License-Identifier: MIT
// A stand-in for Soulbrandt.exe used only by tools/ui_e2e.py: when the manager's Play button starts it, it records where
// it was started (its working directory) in launched.txt next to itself and exits. It is not the game and does nothing else.
#include <cstdio>
#include <filesystem>
#include <fstream>

#ifdef _WIN32
#  define WIN32_LEAN_AND_MEAN
#  include <windows.h>
#endif

int main() {
    namespace fs = std::filesystem;
#ifdef _WIN32
    wchar_t buf[1024];
    const DWORD n = GetModuleFileNameW(nullptr, buf, 1024);
    const fs::path here = fs::path(std::wstring(buf, n)).parent_path();
#else
    const fs::path here = fs::current_path();
#endif
    std::ofstream(here / "launched.txt") << fs::current_path().string() << "\n";
    return 0;
}
