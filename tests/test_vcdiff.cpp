// SPDX-License-Identifier: MIT
// The VCDIFF decoder on made-up patches. The last test reads real files named by environment variables and is skipped
// without them: DESMM_TEST_DELTA_SOURCE, DESMM_TEST_DELTA (a .xdelta), DESMM_TEST_DELTA_OUT (where the result goes).
#include <cstdlib>

#ifdef DESMM_HAVE_LZMA
#include <lzma.h>
#endif

#include "desmm/vcdiff.hpp"
#include "desmm/sha256.hpp"
#include "helpers.hpp"
#include "vcdiff_fixtures.hpp"

using namespace desmm;

namespace {
std::string apply_ok(const std::string& src, const std::string& patch) {
    auto r = vcdiff_apply(src, patch);
    CHECK_OK(r);
    return r.ok() ? r.value() : std::string();
}
}  // namespace

TEST(vcdiff_copy_add_run_and_names) {
    const std::string src = "the quick brown fox jumps over the lazy dog";
    const std::string dst = "the quick red fox jumps over the lazy dog";
    const std::string patch = th::make_xdelta(src, dst, "params.bin", "params.bin");
    CHECK(is_vcdiff(patch));
    CHECK_EQ(apply_ok(src, patch), dst);
    auto info = vcdiff_inspect(patch);
    CHECK_OK(info);
    CHECK_EQ(info->source_name, std::string("params.bin"));
    CHECK_EQ(info->target_name, std::string("params.bin"));
    CHECK(info->uses_source && info->checksummed);
    CHECK_EQ(info->target_size, uint64_t(dst.size()));

    // RUN, a double instruction (ADD 1 + COPY 4 in mode 0: code 163) and a copy that overlaps what it writes
    th::VcWindow w;
    w.seg_len = 4;
    w.target = "zzzzz" "Qabcd" "abababab";
    w.inst += char(0);
    w.inst += th::vint(5);
    w.data += "z";
    w.inst += char(163);
    w.data += "Q";
    w.addr += th::vint(0);
    w.inst += char(1);
    w.inst += th::vint(2);
    w.data += "ab";
    w.inst += char(19);
    w.inst += th::vint(6);
    w.addr += th::vint(4 + 10);   // "ab" just written, in the target part of the address space
    CHECK_EQ(apply_ok("abcd", th::vc_header("") + th::vc_window(w)), w.target);
}

TEST(vcdiff_several_windows_and_address_modes) {
    const std::string src = "0123456789ABCDEF";
    th::VcWindow a = th::vc_diff_window(src, "0123456789ABCDEF");
    th::VcWindow b;
    b.seg_len = src.size();
    b.target = "4567" "4567" "89AB";
    b.inst += char(20);   // COPY 4, mode 0
    b.addr += th::vint(4);
    b.inst += char(36);   // COPY 4, mode 1 (here - address): 16+4-4 = 16 -> address 4
    b.addr += th::vint(16);
    b.inst += char(52);   // COPY 4, mode 2 (near[0] = 4) + 4 = 8
    b.addr += th::vint(4);
    CHECK_EQ(apply_ok(src, th::vc_header("") + th::vc_window(a) + th::vc_window(b)), src + b.target);
}

TEST(vcdiff_refuses_the_wrong_file_and_bad_patches) {
    const std::string src = "AAAAAAAABBBBBBBBCCCCCCCC", dst = "AAAAAAAAXXCCCCCCCC";
    const std::string patch = th::make_xdelta(src, dst);
    std::string other = src;
    other[2] = 'a';   // a part the patch copies
    CHECK_ERR(vcdiff_apply(other, patch), ErrorCode::ConvertMismatch);
    CHECK_ERR(vcdiff_apply(src.substr(0, 10), patch), ErrorCode::ConvertMismatch);
    CHECK_ERR(vcdiff_apply(src, "not a patch at all"), ErrorCode::ConvertDamaged);
    for (size_t cut = 0; cut < patch.size(); ++cut) CHECK(!vcdiff_apply(src, patch.substr(0, cut)).ok());
    // any single byte changed: never a wrong result, only a refusal or the same one
    for (size_t i = 0; i < patch.size(); ++i)
        for (const unsigned flip : {0x01u, 0x80u, 0xFFu}) {
            std::string bad = patch;
            bad[i] = char(uint8_t(bad[i]) ^ flip);
            auto r = vcdiff_apply(src, bad);
            if (r.ok()) CHECK_EQ(r.value(), dst);
        }
    // without checksums the file cannot be verified
    th::VcWindow w = th::vc_diff_window(src, dst);
    w.indicator = 0x01;
    CHECK_ERR(vcdiff_apply(src, th::vc_header("") + th::vc_window(w)), ErrorCode::ConvertDamaged);
    // a huge result is refused before anything is built
    CHECK_ERR(vcdiff_apply(src, patch, 4), ErrorCode::ConvertDamaged);
    // DJW secondary compression (id 1) with a packed section is refused by name
    th::VcWindow z = th::vc_diff_window(src, dst);
    z.delta_indicator = 1;
    CHECK_ERR(vcdiff_apply(src, th::vc_header("", 1) + th::vc_window(z)), ErrorCode::ConvertDamaged);
}

#ifdef DESMM_HAVE_LZMA
TEST(vcdiff_lzma_secondary_compression) {
    const std::string src = "0123456789";
    // two windows sharing one .xz stream, flushed after each, as xdelta3 does
    lzma_stream enc = LZMA_STREAM_INIT;
    CHECK(lzma_easy_encoder(&enc, 6, LZMA_CHECK_CRC32) == LZMA_OK);
    auto pack = [&](const std::string& plain) {
        std::string out(plain.size() + 512, '\0');
        enc.next_in = reinterpret_cast<const uint8_t*>(plain.data());
        enc.avail_in = plain.size();
        enc.next_out = reinterpret_cast<uint8_t*>(out.data());
        enc.avail_out = out.size();
        CHECK(lzma_code(&enc, LZMA_SYNC_FLUSH) == LZMA_STREAM_END);
        out.resize(out.size() - enc.avail_out);
        return th::vint(plain.size()) + out;
    };
    std::string patch = th::vc_header("", 2), expected;
    for (const std::string& add : {std::string(400, 'k'), std::string("second window ") + std::string(200, 'm')}) {
        th::VcWindow w = th::vc_diff_window(src, src + add);
        w.data = pack(w.data);
        w.delta_indicator = 1;
        patch += th::vc_window(w);
        expected += src + add;
    }
    lzma_end(&enc);
    CHECK_EQ(apply_ok(src, patch), expected);
}
#endif

TEST(vcdiff_real_files_when_named) {
    const char* src = std::getenv("DESMM_TEST_DELTA_SOURCE");
    const char* patch = std::getenv("DESMM_TEST_DELTA");
    const char* out = std::getenv("DESMM_TEST_DELTA_OUT");
    if (!src || !patch || !out) return;
    const std::string s = th::read_file(path_from_utf8(src)), p = th::read_file(path_from_utf8(patch));
    auto info = vcdiff_inspect(p);
    CHECK_OK(info);
    if (info.ok())
        std::printf("    target %s (%llu bytes), source %s (needs %llu), checksums %d\n", info->target_name.c_str(), (unsigned long long)info->target_size, info->source_name.c_str(),
                    (unsigned long long)info->source_needed, int(info->checksummed));
    auto r = vcdiff_apply(s, p);
    CHECK_OK(r);
    if (r.ok()) {
        th::write_file(path_from_utf8(out), r.value());
        std::printf("    result %zu bytes sha256 %s\n", r->size(), sha256_hex(r.value()).c_str());
    }
}
