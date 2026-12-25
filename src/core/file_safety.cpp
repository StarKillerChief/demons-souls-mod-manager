// SPDX-License-Identifier: MIT
#include "desmm/file_safety.hpp"

#include <algorithm>
#include <fstream>
#include <vector>

#include "desmm/util.hpp"

#ifdef _WIN32
#include <windows.h>
#include <objbase.h>
#endif

namespace fs = std::filesystem;

namespace desmm {
namespace {

constexpr size_t kPiece = 16u << 20;   // an antivirus is asked about 16 MB at a time ...
constexpr size_t kOverlap = 64u << 10; // ... that overlap, so nothing hides on the border

#ifdef _WIN32
// amsi.dll by hand: it is missing before Windows 10, and a mod manager must start there too
class Amsi {
public:
    Amsi() {
        dll_ = LoadLibraryExW(L"amsi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!dll_) return;
        init_ = reinterpret_cast<Init>(reinterpret_cast<void*>(GetProcAddress(dll_, "AmsiInitialize")));
        close_ = reinterpret_cast<Close>(reinterpret_cast<void*>(GetProcAddress(dll_, "AmsiUninitialize")));
        scan_ = reinterpret_cast<Scan>(reinterpret_cast<void*>(GetProcAddress(dll_, "AmsiScanBuffer")));
        co_ = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
        if (init_ && close_ && scan_ && FAILED(init_(L"Demon's Souls Mod Manager", &context_))) context_ = nullptr;
    }
    ~Amsi() {
        if (context_) close_(context_);
        if (co_) CoUninitialize();
        if (dll_) FreeLibrary(dll_);
    }
    Amsi(const Amsi&) = delete;
    Amsi& operator=(const Amsi&) = delete;
    ScanVerdict ask(const std::string& name, const void* data, size_t size) {
        if (!context_) return ScanVerdict::Unavailable;
        if (size > 0x7fffffffu) return ScanVerdict::Failed;
        int result = 0;
        const std::wstring wide = path_from_utf8(name).wstring();
        if (FAILED(scan_(context_, const_cast<void*>(data), ULONG(size), wide.c_str(), nullptr, &result))) return ScanVerdict::Failed;
        const bool detected = result >= 0x8000, blocked = result >= 0x4000 && result <= 0x4fff;   // AMSI_RESULT_DETECTED, AMSI_RESULT_BLOCKED_BY_ADMIN_*
        return detected || blocked ? ScanVerdict::Threat : ScanVerdict::Clean;
    }

private:
    using Init = HRESULT(WINAPI*)(LPCWSTR, void**);
    using Close = void(WINAPI*)(void*);
    using Scan = HRESULT(WINAPI*)(void*, PVOID, ULONG, LPCWSTR, void*, int*);
    HMODULE dll_ = nullptr;
    Init init_ = nullptr;
    Close close_ = nullptr;
    Scan scan_ = nullptr;
    void* context_ = nullptr;
    bool co_ = false;
};
#endif

uint32_t le32(const unsigned char* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }

bool named_as_program(const fs::path& p) {
    const std::string e = ascii_lower(path_to_utf8(p.extension()));
    for (const char* x : {".exe", ".dll", ".com", ".scr", ".sys", ".ocx", ".cpl", ".pyd", ".so"})
        if (e == x) return true;
    return false;
}

}  // namespace

VirusScan system_virus_scan() {
#ifdef _WIN32
    // opened with the first question and closed with the last copy of the function: one operation on one thread
    auto amsi = std::make_shared<std::unique_ptr<Amsi>>();
    return [amsi](const std::string& name, const void* data, size_t size) {
        if (!*amsi) *amsi = std::make_unique<Amsi>();
        return (*amsi)->ask(name, data, size);
    };
#else
    return {};
#endif
}

bool is_program_image(const fs::path& file) {
    std::ifstream f(file, std::ios::binary);
    unsigned char h[64] = {};
    f.read(reinterpret_cast<char*>(h), sizeof h);
    const std::streamsize n = f.gcount();
    if (n >= 4 && h[0] == 0x7f && h[1] == 'E' && h[2] == 'L' && h[3] == 'F') return n < 6 || h[5] == 1;   // the PS3's own programs are big-endian ELF: not for a PC
    if (n < 64 || h[0] != 'M' || h[1] != 'Z') return false;
    const uint32_t at = le32(h + 60);
    f.clear();
    f.seekg(std::streamoff(at));
    char sig[4] = {};
    f.read(sig, 4);
    return f.gcount() == 4 && sig[0] == 'P' && sig[1] == 'E' && sig[2] == 0 && sig[3] == 0;
}

Result<SafetyReport> check_mod_files(const fs::path& folder, const VirusScan& scan, const OpContext& ctx) {
    SafetyReport out;
    std::vector<fs::path> files;
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(folder, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
        if (it->is_regular_file(ec)) files.push_back(it->path());
    if (ec) return make_error(ErrorCode::IoError, path_to_utf8(folder), "The mod's files could not be examined.", "Try again.");
    std::vector<char> buf;
    // an answer that did not come is asked for once more
    auto answer = [&](const std::string& name, const void* data, size_t size) {
        ScanVerdict v = scan(name, data, size);
        return v == ScanVerdict::Failed ? scan(name, data, size) : v;
    };
    bool ask = false;
    if (scan && !files.empty()) {
        const ScanVerdict first = answer("desmm.txt", "hello", 5);
        ask = first == ScanVerdict::Clean || first == ScanVerdict::Threat;   // no mod can change this answer: the word is ours
        out.antivirus = ask;
    }
    for (const fs::path& p : files) {
        if (ctx.cancelled()) return make_error(ErrorCode::Cancelled, "", "Cancelled.", "");
        std::string rel = path_to_utf8(p.lexically_relative(folder));
        std::replace(rel.begin(), rel.end(), '\\', '/');
        ctx.report_step("scan", 0, 100, out.files, files.size(), rel);
        ++out.files;
        // a file that cannot be read was not examined; an antivirus that already acted takes it away or locks it
        const uint64_t size = fs::file_size(p, ec);
        if (!ec && size == 0) continue;
        std::ifstream f(p, std::ios::binary);
        if (ec || !f || f.peek() == std::ifstream::traits_type::eof())
            return make_error(ErrorCode::ModUnsafe, rel, "\"" + rel + "\" could not be read: an antivirus may have blocked it. Nothing was installed.", "Look at the antivirus of this PC.", {"O arquivo \"" + rel + "\" não pôde ser lido: o antivírus do seu PC pode ter bloqueado. Nada foi instalado."});
        if (!named_as_program(p) && is_program_image(p))
            return make_error(ErrorCode::ModUnsafe, rel, "\"" + rel + "\" is a program under another name. Nothing was installed.", "Do not use this file. Tell the mod's page about it.", {"O arquivo \"" + rel + "\" é um programa disfarçado com outro nome. Nada foi instalado, e a cópia baixada foi apagada."});
        if (!ask) continue;
        for (uint64_t at = 0;;) {
            if (ctx.cancelled()) return make_error(ErrorCode::Cancelled, "", "Cancelled.", "");
            const size_t n = size_t(std::min<uint64_t>(kPiece, size - at));
            buf.resize(n);
            f.seekg(std::streamoff(at));
            f.read(buf.data(), std::streamsize(n));
            if (size_t(f.gcount()) != n) return make_error(ErrorCode::ModUnsafe, rel, "\"" + rel + "\" could not be read: an antivirus may have blocked it. Nothing was installed.", "Look at the antivirus of this PC.", {"O arquivo \"" + rel + "\" não pôde ser lido: o antivírus do seu PC pode ter bloqueado. Nada foi instalado."});
            const ScanVerdict v = answer(rel, buf.data(), n);
            if (v == ScanVerdict::Threat)
                return make_error(ErrorCode::ModUnsafe, rel, "The antivirus of this PC found a threat in \"" + rel + "\". Nothing was installed.", "Do not use this file. Tell the mod's page about it.", {"O antivírus do seu PC achou uma ameaça no arquivo \"" + rel + "\". Nada foi instalado, e a cópia baixada foi apagada."});
            if (v != ScanVerdict::Clean)
                return make_error(ErrorCode::ModUnsafe, rel, "The antivirus of this PC did not answer about \"" + rel + "\". Nothing was installed.", "Try again.", {"O antivírus do seu PC não respondeu sobre o arquivo \"" + rel + "\". Nada foi instalado. Tente de novo."});
            if (at + n >= size) break;
            at += n - kOverlap;
        }
        ++out.scanned;
    }
    return out;
}

}  // namespace desmm
