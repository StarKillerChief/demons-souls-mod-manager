// SPDX-License-Identifier: MIT
// The interface kit: the pictures the window is drawn with (frames, stone cells, the red focus band, button glyphs, orbs,
// the header stone and a smoke background). Two sources, one layout:
//   * the player's own game: pieces are cut out of menu/menu.tpf(.dcx) (textures Menu00, Menu03, Menu04, Menu19) at run
//     time and written as PNGs into <data>\mods-manager\ui-kit\. Nothing of it is shipped or committed;
//   * a look-alike drawn by this program (no game file involved) for every piece the game copy cannot give.
// Both fill the same files with the same geometry, so the stylesheet never knows which one it is showing.
// Which texture and which rectangle each piece comes from is documented in docs/ui-kit.md (names and coordinates only).
#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "desmm/art.hpp"
#include "desmm/error.hpp"

namespace desmm::art {

/// A named rectangle of sheet.png (the stylesheet's @spritesheet repeats these numbers).
struct KitSprite {
    const char* name;
    int x, y, w, h;
};
const std::vector<KitSprite>& kit_sprites();
inline constexpr int kKitSheetW = 512;
inline constexpr int kKitSheetH = 344;
/// sheet.png, band.png and redband.png are written this many times larger than the sprite numbers (the stylesheet says `resolution: 2x`).
inline constexpr int kKitSheetScale = 2;

/// Files written into the kit folder: sheet.png, band.png, redband.png, smoke.png, kit.txt (what it was built from) and, from a game copy, logo.png.
struct KitStats {
    bool game_found = false;                 ///< the game's menu texture pack was read
    bool logo = false;                       ///< logo.png was made (only from the game; the look-alike kit has none)
    int from_game = 0;                       ///< pieces cut from the game
    int fallback = 0;                        ///< pieces drawn by us
    std::vector<std::string> fell_back;      ///< their names
};

/// True when `kit_dir` already holds a complete kit built from the same source (the game's menu pack size, or "fallback").
bool ui_kit_current(const std::filesystem::path& kit_dir, const std::filesystem::path& usrdir, bool force_fallback = false);

/// Builds (or rebuilds) the kit. `usrdir` is the game's PS3_GAME/USRDIR, only read; "" or an unreadable folder gives the
/// look-alike kit. `force_fallback` ignores the game on purpose (snapshots of the fallback look).
Result<KitStats> build_ui_kit(const std::filesystem::path& usrdir, const std::filesystem::path& kit_dir, bool force_fallback = false);

// --- pieces of the work that the unit tests reach ---

/// The smoke background: seamless-looking dark smoke, `w` x `h` RGB, from a fixed seed.
Image make_smoke(int w, int h, unsigned seed = 7);
/// Dark red from a stone texture: the focus band's colour (keeps the stone's grain).
Image tint_red(const Image& rgba);

}  // namespace desmm::art
