// SPDX-License-Identifier: MIT
// What Soulbrandt 0.2.2 can do with an RPCS3 patch file (docs/143 4c), as far as the file itself shows. It applies data
// patches at start and builds code patches into the game, but leaves out, whole, any patch that needs new code of its own
// (a code cave). This reads only the text: what a patch writes and where it branches. Where the port's own code sits, and
// where the program's functions start, are not in the file, so "applies" here is never a promise.
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace desmm {

struct PatchSummary {
    std::string name;
    bool for_this_disc = false;   // its Games: names the title ID
    bool cave = false;            // left out by Soulbrandt
    size_t writes = 0;
};

/// The patches of a patch.yml (the parts of RPCS3's format that patch files use: anchors, PPU blocks, load).
std::vector<PatchSummary> summarize_rpcs3_patch(std::string_view text, const std::string& title_id);

}  // namespace desmm
