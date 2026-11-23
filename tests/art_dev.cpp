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
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>

#include "desmm/art.hpp"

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
    } else if (cmd == "extract" && argc == 4) {
        OpContext ctx;
        ctx.on_progress = [](const Progress& p) { std::printf("  %3.0f%%  %s\n", p.percent, p.item.c_str()); };
        auto r = extract_header_art(path_from_utf8(argv[2]), path_from_utf8(argv[3]), ctx);
        if (!r.ok()) {
            std::fprintf(stderr, "error: %s\n", r.error().message.c_str());
            return 4;
        }
        std::printf("made %d, kept %d, cleaned %d, plain %d, missing %d\n", r->made, r->kept, r->cleaned, r->plain, r->missing);
    } else {
        return 2;
    }
    return 0;
}
