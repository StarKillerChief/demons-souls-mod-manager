// SPDX-License-Identifier: MIT
// Collections: a list of mods with the versions, variants, on/off state and order they were tested in.
// A collection lives in two forms and needs no server:
//   * a JSON file ("Share my game" writes it; "Open a collection" reads it), complete (names, homepage links);
//   * a short code, DES-XXXX-XXXX-..., a compact base32 encoding of the same list (deflated text plus a checksum),
//     made only when it fits in `kMaxCodeLength` characters. Mods that came from a file, not the catalog, travel by
//     name only and show up on the other side with whatever link is known.
#pragma once

#include <string>
#include <utility>
#include <vector>

#include "desmm/error.hpp"
#include "desmm/json.hpp"

namespace desmm {

/// A text in several languages ({"pt-BR": "...", "en": "..."}).
struct LText {
    std::vector<std::pair<std::string, std::string>> by_lang;
    bool empty() const { return by_lang.empty(); }
    void set(const std::string& lang, const std::string& text);
    /// `lang` exactly, then its base language ("pt-BR" -> "pt"), then English, then the first one there is.
    std::string get(const std::string& lang) const;
};

struct CollectionItem {
    std::string id;                    // the catalog id; empty = a mod with no catalog entry
    std::string name;                  // the folder name (shown when there is no catalog entry)
    std::string version;               // the version it was tested with ("" = whatever is current)
    std::string variant;               // the catalog variant id ("" = the entry has none)
    std::vector<std::string> extras;   // optional extras that were on
    std::string options;               // generated mods: "fonts=novas"
    bool on = true;
    std::string homepage;              // https link to the author's page, when known
};

struct Collection {
    std::string id;
    std::string name;
    std::string author;
    LText description;
    std::vector<CollectionItem> items;   // in load order, the first one wins
};

inline constexpr size_t kMaxCodeLength = 520;   // characters, dashes included

Json collection_to_json(const Collection& c);
/// Reads the JSON object of one collection (a file made by "Share my game", or an entry of a catalog's "collections").
Result<Collection> collection_from_json(const Json& j);

std::string collection_to_file_text(const Collection& c);
/// A file made by collection_to_file_text, or a bare collection object.
Result<Collection> collection_from_file_text(const std::string& text);

/// The short code, or "" when the collection does not fit (then only the file works).
std::string collection_to_code(const Collection& c);
/// Forgiving: any letter case, dashes and spaces anywhere, O for 0 and I / L for 1.
Result<Collection> collection_from_code(const std::string& code);
/// Either of the two, told apart by the first character.
Result<Collection> collection_from_any(const std::string& text);

/// Rejects a collection with no mods or with too many.
Status validate_collection(const Collection& c);

}  // namespace desmm
