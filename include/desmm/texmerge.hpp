// SPDX-License-Identifier: MIT
// Reading and writing the game's texture packs (.tpf, and .tpf.dcx = a TPF in the game's DCX wrapper), and combining the
// changes several mods make to the SAME pack, texture by texture. Soulbrandt 0.2.2 takes one whole file from the higher
// mod (it merges only params, texts and equipment pieces: docs/143 4d), so two mods that each change a few textures of
// menu/menu.tpf.dcx hide each other's. This module is what lets the manager build one file with both mods' textures.
// Pure functions over bytes; the formats were checked against the game's own files (see docs/compatibility.md).
#pragma once

#include <string>
#include <vector>

#include "desmm/error.hpp"

namespace desmm {

struct TpfTexture {
    std::string name;       // the entry's name ("Title", "Menu14")
    std::string entry;      // the entry's 32 bytes as the file had them (offset, size and name offset are rewritten on write)
    std::string data;       // the texture's bytes (a DDS-like payload)
};

struct TpfFile {
    std::string header;                 // the first 16 bytes ("TPF\0", total size, count, flags)
    std::vector<TpfTexture> textures;   // in file order
    const TpfTexture* find(const std::string& name) const;
};

/// A DCX file (DFLT or EDGE, the two kinds the game and its mods use) to its plain bytes; plain bytes pass through when
/// they are not DCX at all.
Result<std::string> dcx_decode(const std::string& file);
/// Plain bytes to the PS3 game's own DCX flavour (EDGE, 64 KB chunks), which the game reads.
std::string dcx_encode_edge(const std::string& plain);

Result<TpfFile> tpf_parse(const std::string& plain);
std::string tpf_write(const TpfFile& tpf);

/// A texture pack from a whole file (DCX or not).
Result<TpfFile> tpf_read_file(const std::string& file_bytes);

/// Textures in `mod` that differ from `base` (changed or new), by name. Changed means different bytes or a different
/// size / format entry.
std::vector<std::string> tpf_changed(const TpfFile& base, const TpfFile& mod);

/// Copies only the lock-on reticle of a 512x512 DXT5 Menu00 (the black strip at the bottom left) from `from` into `into`.
/// False (and `into` unchanged) when either is not that picture: another size, or art around the strip's edge.
bool copy_reticle(std::string& into, const std::string& from);

/// How much of a mod's change to one texture is in `result`: all of it, all but the lock-on mark (a 512x512 Menu00 whose
/// reticle corner another mod owns), or none. `game` is the disc's texture (null when the mod adds it).
enum class Survives { All, AllButReticle, None };
Survives change_survives(const TpfTexture* game, const TpfTexture& mine, const TpfTexture& result);
/// The mod changes the lock-on mark in this Menu00 (its reticle corner differs from the game's).
bool changes_reticle(const TpfTexture* game, const TpfTexture& mine);

struct TpfLayer {
    std::string label;     // the mod's name
    const TpfFile* file = nullptr;
};

struct TpfMerge {
    TpfFile merged;
    /// per layer (same order as the input): the textures it gives to the result
    std::vector<std::vector<std::string>> given;
    /// textures that two or more layers change: name, winner (the highest layer's label)
    std::vector<std::pair<std::string, std::string>> clashes;
};

/// `layers` from the LOWEST mod to the HIGHEST. Starts from `base` (the game's own pack), then lays each mod's changed
/// textures over it; where two mods change the same texture the higher one's is used. A texture a mod only adds goes
/// after the texture that came before it in that mod's file.
/// One exception: a higher mod whose Menu00 differs from the game's only in the reticle corner gives just that corner, so
/// the lower mod's other art in Menu00 stays.
TpfMerge tpf_merge(const TpfFile& base, const std::vector<TpfLayer>& layers);

}  // namespace desmm
