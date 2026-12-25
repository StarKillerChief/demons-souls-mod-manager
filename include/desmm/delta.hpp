// SPDX-License-Identifier: MIT
// Difference packages: an author's changes to game files, without the game files (docs/difference-packages.md). The package
// holds, per file, which bytes to take from the player's own copy and the bytes that are the author's, plus the SHA-256 of
// the source it needs and of the result. Building it gives an ordinary mod folder. Every number in a package is untrusted.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "desmm/error.hpp"
#include "desmm/progress.hpp"

namespace desmm {

constexpr const char* kDeltaManifest = "desmm-difference.json";
constexpr uint64_t kDeltaMaxFile = 512ull << 20;   // a plain (unpacked) game file
constexpr size_t kDeltaMaxFiles = 2000;

struct DeltaFile {
    std::string path;            // below the mod's folder and below USRDIR
    std::string source_sha256;   // of the player's file as it is on disk
    std::string result_sha256;   // of the result before it is packed
    uint64_t result_size = 0;    // the same
    bool dcx = false;            // the result is packed the game's way (DCX EDGE) before it is written
    std::string patch;           // the entry of the package with the operations
};

struct DeltaManifest {
    std::string name, author, version, link, credit;
    std::vector<DeltaFile> files;
};

/// The player's copy of `rel` that a package reads. The disc holds the scripts twice: "x.dcx.sdat" in the console's protected
/// form, which is never opened here, and "x.dcx" with the same content. For a protected file this is the open copy beside
/// it; when there is none, the path of the protected file comes back and its checksum will not match any package.
std::filesystem::path delta_source_path(const std::filesystem::path& game_usrdir, const std::string& rel);

Result<DeltaManifest> parse_delta_manifest(const std::string& json);
std::string delta_manifest_json(const DeltaManifest& m);

/// The operations that turn `source` into `result`. `literal` (optional) receives the bytes taken from neither.
std::string make_delta(const std::string& source, const std::string& result, std::string* literal = nullptr);
/// Every copy is checked against the source and the output may not pass `result_size`.
Result<std::string> apply_delta(const std::string& source, const std::string& ops, uint64_t result_size);

/// How many of `literal`'s bytes are inside a run of 16 that also stands somewhere in `source`, at any position (runs of one
/// repeated byte are not counted). A number to look at before a package is shared; a low one does not prove there is no game
/// content, since re-drawn or re-compressed art shares no bytes.
uint64_t bytes_also_in_source(const std::string& literal, const std::string& source);

struct DeltaBuildStats {
    std::string path;
    uint64_t result = 0, literal = 0, shared = 0;
};
struct DeltaBuild {
    std::vector<DeltaBuildStats> files;
    std::vector<std::string> skipped;   // unchanged files and notes (.txt) left out
};
/// Writes a package for the mod folder `mod` (laid out like the game's USRDIR). Refuses a file the game does not have:
/// a package only carries changes. `info` gives the name, author, version, link and credit; its files are ignored.
Result<DeltaBuild> write_delta_package(const std::filesystem::path& mod, const std::filesystem::path& game_usrdir, const std::filesystem::path& out_zip,
                                       const DeltaManifest& info);

/// Is `rel` a place a difference package may name: inside a game folder, ordinary names only.
bool delta_path_ok(const std::string& rel);

}  // namespace desmm
