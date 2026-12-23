// SPDX-License-Identifier: MIT
// What of a patch file Soulbrandt can use (docs/compatibility.md section 16). Made-up patches only.
#include "desmm/compat.hpp"
#include "desmm/rpcs3_patch.hpp"
#include "helpers.hpp"

using namespace desmm;

namespace {
const std::string kYml =
    "Version: 1.2\n\nAnchors:\n  A: &A\n    - [ be32, 0x00300000, 0x4bf00000 ] # b 0x200000\n    - [ be32, 0x00200000, 0x60000000 ]\n\n"
    "PPU-0000:\n  \"Omnidirectional Roll\":\n    Games:\n      \"Demon's Souls\":\n        BLUS30443: [ 01.00 ]\n    Patch:\n      - [ load, *A ]\n"
    "  Data only:\n    Games:\n      \"Demon's Souls\":\n        BLUS30443: [ 01.00 ]\n    Patch:\n      - [ bef32, 0x01800000, 2.0 ]\n"
    "  Other disc:\n    Games:\n      \"Demon's Souls\":\n        BCJS30022: [ 01.00 ]\n    Patch:\n      - [ calloc, 0x00400000, 64 ]\n";
}

TEST(rpcs3_patch_a_far_branch_into_its_own_writes_or_a_cave_type_is_left_out) {
    const auto p = summarize_rpcs3_patch(kYml, "BLUS30443");
    CHECK_EQ(p.size(), size_t(3));
    CHECK_EQ(p[0].name, std::string("Omnidirectional Roll"));
    CHECK(p[0].for_this_disc && p[0].cave);
    CHECK_EQ(p[0].writes, size_t(2));
    CHECK(p[1].for_this_disc && !p[1].cave);
    CHECK(!p[2].for_this_disc && p[2].cave);
}

TEST(rpcs3_patch_the_player_is_told_what_is_left_out_and_what_soulbrandt_already_does) {
    CompatInput in;
    in.files.push_back({"patch.yml", kYml.size()});
    in.probes["patch.yml"] = kYml;
    const CompatReport r = analyze_compat(in);
    const CompatFinding* f = r.find(CompatKind::Rpcs3Patch);
    CHECK(f != nullptr);
    if (!f) return;
    CHECK(f->action == CompatAction::Warn);
    CHECK(f->message_pt.find("Roll toward the stick") != std::string::npos);
    CHECK(f->message_pt.find("Fix it") == std::string::npos);
}

// A download that is only a code patch Soulbrandt leaves out (DeS OmniRoll) would be listed "on" and change nothing.
TEST(rpcs3_patch_a_download_that_is_only_a_code_cave_is_refused) {
    const std::string cave = kYml.substr(0, kYml.find("  Data only:"));
    CompatInput in;
    in.files.push_back({"patches/Roll_US_BLUS30443.yml", cave.size()});
    in.files.push_back({"README.md", 10});
    in.probes["patches/Roll_US_BLUS30443.yml"] = cave;
    const CompatReport r = analyze_compat(in);
    CHECK(r.blocks_install());
    const CompatFinding* f = r.find(CompatKind::Rpcs3Patch);
    CHECK(f != nullptr);
    if (f) CHECK(f->action == CompatAction::Block && f->message_pt.find("Settings > Controls") != std::string::npos);
    in.files.push_back({"param/a.parambnd", 10});   // with game files the rest still installs
    CHECK(!analyze_compat(in).blocks_install());
}
