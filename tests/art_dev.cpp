// SPDX-License-Identifier: MIT
// A command line harness for tools/art_compare.py: runs the C++ image operations of desmm/art.hpp on raw files so
// they can be compared with Pillow on synthetic images, and runs the whole extraction on a folder you give it.
// It reads and writes only the paths on its command line.
//   art_dev blur RADIUS IN W H CH OUT
//   art_dev median SIZE IN W H OUT             (grey)
//   art_dev max3 IN W H OUT                    (grey)
//   art_dev gray IN W H OUT                    (RGB in, grey out)
//   art_dev dxt1 IN W H OUT                    (DXT1 blocks in, RGB out)
//   art_dev extract USRDIR ARTDIR              (the first-run job; USRDIR is only read)
//   art_dev make7z OUT.7z FOLDER [codec [level]]  (packs FOLDER with libarchive's 7-Zip writer: for tools/ui_e2e.py; codec = lzma2, ppmd, ...)
//   art_dev unpack ARCHIVE DEST                (opens a .zip / .7z / .rar the way the manager does, extracts it, prints time and peak memory)
//   art_dev fixture NAME OUT                   (writes one of the tiny RAR samples of tests/archive_fixtures.hpp)
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>

#include "archive_fixtures.hpp"
#include "desmm/art.hpp"
#include "desmm/ui_kit.hpp"
#include "desmm/zip_reader.hpp"

#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#endif
#include <chrono>

#ifdef DESMM_HAVE_LIBARCHIVE
#include <algorithm>
#include <archive.h>
#include <archive_entry.h>
#include <filesystem>
#include <vector>
#endif

using namespace desmm;
using namespace desmm::art;

namespace {

Bytes slurp(const char* path) {
    std::ifstream f(path, std::ios::binary);
    return Bytes(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}
void spit(const char* path, const Bytes& b) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(b.data()), std::streamsize(b.size()));
}
Image raw_image(const char* path, int w, int h, int ch) {
    Image im;
    im.w = w;
    im.h = h;
    im.ch = ch;
    im.px = slurp(path);
    return im;
}

#ifdef DESMM_HAVE_LIBARCHIVE
int make_7z(const char* out_path, const char* folder, const char* codec, const char* level) {
    namespace fs = std::filesystem;
    std::vector<fs::path> files;
    for (auto it = fs::recursive_directory_iterator(path_from_utf8(folder)); it != fs::recursive_directory_iterator(); ++it)
        if (it->is_regular_file()) files.push_back(it->path());
    std::sort(files.begin(), files.end());
    struct archive* a = archive_write_new();
    archive_write_set_format_7zip(a);
    archive_write_set_options(a, (std::string("7zip:compression=") + codec).c_str());
    if (level && *level) archive_write_set_options(a, (std::string("7zip:compression-level=") + level).c_str());
    if (archive_write_open_filename_w(a, path_from_utf8(out_path).c_str()) != ARCHIVE_OK) {
        std::fprintf(stderr, "error: %s\n", archive_error_string(a));
        return 4;
    }
    for (const fs::path& f : files) {
        std::ifstream in(f, std::ios::binary);
        const std::string data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        struct archive_entry* e = archive_entry_new();
        archive_entry_copy_pathname_w(e, fs::relative(f, path_from_utf8(folder)).generic_wstring().c_str());
        archive_entry_set_filetype(e, AE_IFREG);
        archive_entry_set_perm(e, 0644);
        archive_entry_set_size(e, int64_t(data.size()));
        archive_write_header(a, e);
        if (!data.empty()) archive_write_data(a, data.data(), data.size());
        archive_entry_free(e);
    }
    archive_write_close(a);
    archive_write_free(a);
    return 0;
}
#endif

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    const std::string cmd = argv[1];
    if (cmd == "blur" && argc == 8) {
        spit(argv[7], gaussian_blur(raw_image(argv[3], std::atoi(argv[4]), std::atoi(argv[5]), std::atoi(argv[6])), std::atof(argv[2])).px);
    } else if (cmd == "median" && argc == 7) {
        spit(argv[6], median_filter(raw_image(argv[3], std::atoi(argv[4]), std::atoi(argv[5]), 1), std::atoi(argv[2])).px);
    } else if (cmd == "max3" && argc == 6) {
        spit(argv[5], max_filter3(raw_image(argv[2], std::atoi(argv[3]), std::atoi(argv[4]), 1)).px);
    } else if (cmd == "gray" && argc == 6) {
        spit(argv[5], to_gray(raw_image(argv[2], std::atoi(argv[3]), std::atoi(argv[4]), 3)).px);
    } else if (cmd == "dxt1" && argc == 6) {
        const Bytes in = slurp(argv[2]);
        auto r = dxt1_decode(in.data(), in.size(), std::atoi(argv[3]), std::atoi(argv[4]));
        if (!r.ok()) return 3;
        spit(argv[5], r->px);
    } else if (cmd == "kit" && (argc == 4 || argc == 5)) {   // kit <USRDIR|-> <out dir> [fallback]: build the interface kit by hand
        auto r = desmm::art::build_ui_kit(std::string(argv[2]) == "-" ? std::filesystem::path() : path_from_utf8(argv[2]), path_from_utf8(argv[3]), argc == 5);
        if (!r.ok()) return std::fprintf(stderr, "kit failed: %s\n", r.error().message.c_str()), 1;
        std::printf("kit: game %d, from game %d, drawn %d\n", int(r->game_found), r->from_game, r->fallback);
        for (const auto& n : r->fell_back) std::printf("  drawn: %s\n", n.c_str());
    } else if (cmd == "dumptpf" && argc == 4) {   // dumptpf <file.tpf|.tpf.dcx> <out dir>: every DXT1/DXT5 texture of a pack as RGBA PNG (to look at the game's UI art)
        Bytes tpf = slurp(argv[2]);
        if (std::string(argv[2]).size() > 4 && std::string(argv[2]).substr(std::string(argv[2]).size() - 4) == ".dcx") {
            auto d = desmm::art::dcx_decode(tpf);
            if (!d.ok()) return std::fprintf(stderr, "dcx failed\n"), 1;
            tpf = std::move(d.value());
        }
        auto es = desmm::art::tpf_entries(tpf);
        if (!es.ok()) return std::fprintf(stderr, "tpf failed\n"), 1;
        std::filesystem::create_directories(path_from_utf8(argv[3]));
        for (const auto& e : es.value()) {
            std::printf("%s fmt %d %dx%d\n", e.name.c_str(), int(e.format), e.w, e.h);
            if (e.format != 0 && e.format != 5) continue;
            auto im = desmm::art::dxt_decode_rgba(tpf.data() + e.offset, e.size, e.w, e.h, e.format == 5);
            if (!im.ok()) continue;
            Bytes png = desmm::art::png_encode(im.value());
            spit((std::string(argv[3]) + "/" + e.name + ".png").c_str(), png);
        }
    } else if (cmd == "extract" && argc == 4) {
        OpContext ctx;
        ctx.on_progress = [](const Progress& p) { std::printf("  %3.0f%%  %s\n", p.percent, p.item.c_str()); };
        auto r = extract_header_art(path_from_utf8(argv[2]), path_from_utf8(argv[3]), ctx);
        if (!r.ok()) {
            std::fprintf(stderr, "error: %s\n", r.error().message.c_str());
            return 4;
        }
        std::printf("made %d, kept %d, cleaned %d, plain %d, missing %d\n", r->made, r->kept, r->cleaned, r->plain, r->missing);
#ifdef DESMM_HAVE_LIBARCHIVE
    } else if (cmd == "make7z" && argc >= 4 && argc <= 6) {
        return make_7z(argv[2], argv[3], argc >= 5 ? argv[4] : "lzma2", argc == 6 ? argv[5] : "");
#endif
    } else if (cmd == "unpack" && argc == 4) {
        const auto t0 = std::chrono::steady_clock::now();
        auto z = ZipArchive::open(path_from_utf8(argv[2]));
        if (!z.ok()) {
            std::fprintf(stderr, "error: %s\n", z.error().message.c_str());
            return 4;
        }
        const auto t1 = std::chrono::steady_clock::now();
        auto st = z->extract(path_from_utf8(argv[3]), "");
        if (!st.ok()) {
            std::fprintf(stderr, "error: %s\n", st.error().message.c_str());
            return 4;
        }
        const auto t2 = std::chrono::steady_clock::now();
        std::size_t peak = 0, private_peak = 0;
#ifdef _WIN32
        PROCESS_MEMORY_COUNTERS_EX pmc{};
        pmc.cb = sizeof pmc;
        if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof pmc)) {
            peak = pmc.PeakWorkingSetSize;
            private_peak = pmc.PeakPagefileUsage;
        }
#endif
        auto ms = [](auto a, auto b) { return (long long)std::chrono::duration_cast<std::chrono::milliseconds>(b - a).count(); };
        std::printf("files %zu, %.1f MB written; list %lld ms, extract %lld ms; peak working set %.1f MB, peak commit %.1f MB\n", st->files, double(st->bytes) / 1048576.0, ms(t0, t1), ms(t1, t2),
                    double(peak) / 1048576.0, double(private_peak) / 1048576.0);
    } else if (cmd == "fixture" && argc == 4) {
        struct Item { const char* name; const unsigned char* data; size_t size; };
        const Item items[] = {{"rar5_compressed", fixtures::rar5_compressed, sizeof fixtures::rar5_compressed},
                              {"rar5_solid", fixtures::rar5_solid, sizeof fixtures::rar5_solid},
                              {"rar4_compressed", fixtures::rar4_compressed, sizeof fixtures::rar4_compressed},
                              {"rar4_symlink", fixtures::rar4_symlink, sizeof fixtures::rar4_symlink},
                              {"rar5_encrypted", fixtures::rar5_encrypted, sizeof fixtures::rar5_encrypted}};
        for (const Item& it : items)
            if (cmd == "fixture" && std::string(it.name) == argv[2]) {
                spit(argv[3], Bytes(it.data, it.data + it.size));
                return 0;
            }
        return 2;
    } else {
        return 2;
    }
    return 0;
}
