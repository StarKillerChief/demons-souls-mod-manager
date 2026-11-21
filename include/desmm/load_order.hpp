// SPDX-License-Identifier: MIT
// <mods>/load_order.txt exactly as Soulbrandt's docs/143 section 2a defines it:
//   - UTF-8, a byte order mark is allowed; one line per mod, the first one first: `on|off <folder name>`.
//   - `on`/`off` in any case; spaces or a tab between; spaces inside the name are kept, trailing ones are not.
//   - '#' lines, blank lines and lines starting with any other word are passed over.
//   - A name with no folder is dropped; a name listed twice counts once, at its first line.
//   - Folders the file does not name come after, A to Z, off.
//   - The higher mod wins when two mods that are on change the same file.
// The game rewrites this file keeping only on/off lines, so nothing of ours may live in it.
#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "desmm/error.hpp"

namespace desmm {

inline constexpr const char* kOrderFileName = "load_order.txt";

struct OrderEntry {
    std::string name;
    bool on = false;
    bool operator==(const OrderEntry& o) const { return name == o.name && on == o.on; }
};

struct ParsedOrder {
    std::vector<OrderEntry> entries;          // valid lines, duplicates removed (first wins), in file order
    std::vector<std::string> duplicates;      // names listed again later
    size_t ignored_lines = 0;                 // comments, blank lines and unknown lines are not counted
    size_t unknown_lines = 0;                 // non-blank, non-comment lines that are not `on|off name`
};

/// Pure: parses the file's text (a BOM is stripped).
ParsedOrder parse_load_order(std::string_view text);
/// Pure: the game's order: the parsed lines whose folder exists (exact name), then the other folders A to Z, off.
/// `folders` must already be sorted A to Z. `dropped` receives the names that had no folder.
std::vector<OrderEntry> resolve_order(const ParsedOrder& parsed, const std::vector<std::string>& folders,
                                      std::vector<std::string>* dropped = nullptr);
/// Pure: the text the manager writes (a short header of '#' lines, then one line per mod, '\n' line ends).
std::string format_load_order(const std::vector<OrderEntry>& order);

/// Reads <mods>/load_order.txt (a missing file is an empty order) and resolves it against the folders on disk.
Result<std::vector<OrderEntry>> read_order(const std::filesystem::path& mods_dir, ParsedOrder* parsed_out = nullptr,
                                           std::vector<std::string>* dropped = nullptr);
/// Writes the whole file through load_order.txt.new renamed over it, as the game does.
Status write_order(const std::filesystem::path& mods_dir, const std::vector<OrderEntry>& order);

/// Same, for text that is already formatted (restoring a saved copy of the file).
Status write_order_text(const std::filesystem::path& mods_dir, std::string_view body);

// --- pure edits (they return the new order; a name that is not in the order is an error) -----------------------------

struct MoveSpec {
    enum class Kind { Up, Down, Top, Bottom, ToIndex } kind = Kind::Up;
    size_t amount = 1;   // Up / Down: positions; ToIndex: the target index
};
Result<std::vector<OrderEntry>> order_set_enabled(std::vector<OrderEntry> order, const std::string& name, bool on);
Result<std::vector<OrderEntry>> order_move(std::vector<OrderEntry> order, const std::string& name, const MoveSpec& spec);

}  // namespace desmm
