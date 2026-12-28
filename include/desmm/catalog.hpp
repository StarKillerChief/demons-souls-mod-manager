// SPDX-License-Identifier: MIT
// The catalog: what the Explore tab lists. It is a static index.json fetched over HTTPS (or read from a local file),
// one entry per mod. The catalog only POINTS at the authors' pages and files, and never carries a file: every
// download comes from the author's own GitHub release (or, later, Nexus) and is checked with SHA-256.
//
// Index format (schema 1), see docs/catalog-index.md for the full description:
//   {"schema":1,"name":"...","mods":[{ "id","name","author","description":{"pt-BR","en"},"category","homepage",
//      "thumbnail","version","size","downloads","updated","online":"look|gameplay|unknown","badge":{...},
//      "requires":["other-id"],"soon":false,"hidden":false,
//      "source":{"kind":"github","repo":"owner/name","asset":"pattern*.zip"}
//               | {"kind":"nexus","game":"demonssouls","mod_id":123,"file_ids":[1,2]}
//               | {"kind":"generated","generator":"ptbr","repo":"owner/name","asset":"pack.zip"},
//      "variants":[{"id","label","description","asset","file_id","size","recommended","optional"}] }],
//    "collections":[{"id","name","author","description","items":[{"id","version","variant","on"}]}]}
//
// An entry that does not validate is skipped with a warning; one bad entry never hides the rest.
#pragma once

#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "desmm/collection.hpp"
#include "desmm/error.hpp"
#include "desmm/http.hpp"
#include "desmm/progress.hpp"

namespace desmm {

struct CatalogVariant {
    std::string id;
    LText label;
    LText description;
    std::string asset;            // github: the release asset (a pattern with * and ? is allowed)
    int64_t file_id = 0;          // nexus: the file
    uint64_t size = 0;
    bool recommended = false;     // the author's pick
    std::string sha256;           // github: the only file accepted for this choice (see CatalogSource::sha256)
    bool optional = false;        // an extra: any number may be ticked, each is its own folder in the mods list
};

struct CatalogSource {
    std::string kind = "none";    // github | nexus | generated | none (a listing that only links to the author's page)
    std::string repo;             // github, generated: owner/name
    std::string asset;            // github, generated: the release asset (a pattern is allowed)
    std::string generator;        // generated: "ptbr"
    std::string game = "demonssouls";   // nexus
    int64_t mod_id = 0;           // nexus
    std::vector<int64_t> file_ids;      // nexus
    // An approved version: only this release and only a file with this SHA-256 is installed or offered as an update.
    std::string tag;              // github: the release
    std::string sha256;           // github: of the asset, 64 hex digits, lower case (each variant has its own)
};

struct CatalogEntry {
    bool certified = false;   // from the built-in list, our own list or one of its authors; never set by a file's contents
    std::string id;
    std::string name;
    std::string author;
    LText description;
    LText changelog;
    LText badge;                  // a small label on the card ("Optional")
    std::string category;         // language | visual | fixes | gameplay | other (anything else is shown as given)
    std::string homepage;         // the author's page (https)
    std::string thumbnail;        // https image
    std::string version;          // the latest version, for display
    uint64_t size = 0;            // bytes, 0 = unknown
    uint64_t downloads = 0;       // 0 = unknown
    std::string updated;          // ISO date or timestamp, for sorting ("Updated")
    std::string created;          // ISO date or timestamp, for sorting ("Newest"); "" = use `updated`
    std::string online = "unknown";   // look | gameplay | unknown: what the author says; the real answer is computed after install
    bool hidden = false;          // a part other mods need: not listed on its own
    bool soon = false;            // announced, not available
    std::vector<std::string> requires_;
    std::vector<std::string> conflicts;   // ids of mods that get in the way of this one (incompatible.hpp)
    std::vector<std::string> contains;    // ids of mods this one already has inside: warned like a conflict, and this one goes higher
    int64_t same_as_nexus = 0;    // the number of this same mod's Nexus page (0 = none): installing it there uses this entry instead
    CatalogSource source;
    std::vector<CatalogVariant> variants;
    std::string origin;           // the index it came from

    /// The mod's folder name.
    std::string folder_name() const;
    bool installable() const { return !soon && (source.kind == "github" || source.kind == "generated" || (source.kind == "nexus" && source.mod_id > 0)); }
    /// The only SHA-256 accepted for a choice ("" and "" = the entry's own file); "" = not locked to a version.
    std::string locked_sha256(const std::string& variant_id, const std::string& extra_id) const;
    /// Every file of the entry names the release and the SHA-256 it was approved with.
    bool fully_locked() const;
    size_t main_variants() const;
    size_t extra_variants() const;
};

/// What a mod's GitHub page says (Manager::github_page).
struct GithubPage {
    std::string version, updated;
    uint64_t size = 0, downloads = 0;
    LText text;
};

struct CatalogSourceCfg {
    std::string url;              // https URL, or a path to a local index.json
    bool enabled = true;
};

struct CatalogSourceStatus {
    std::string url;              // "(built in)" for the index the program carries
    bool ok = false;
    bool stale = false;           // the network failed and the last good copy was used
    size_t entries = 0;
    std::string error;            // plain language
};

struct CatalogData {
    std::vector<CatalogEntry> entries;
    std::vector<Collection> collections;
    std::vector<CatalogSourceStatus> sources;
    std::vector<std::string> authors;     // GitHub accounts whose mods are listed by themselves (official and built-in lists only)
    std::vector<std::string> warnings;
    const CatalogEntry* find(const std::string& id) const;
};

/// Parses one index. Entries that do not validate are left out and named in `warnings`.
Result<CatalogData> parse_catalog_index(const std::string& json, const std::string& origin);

/// The index the program carries (only the PT-BR translation: it is ours and works with no catalog online).
const char* builtin_catalog_json();

struct CatalogLoadOptions {
    IHttpClient* http = nullptr;               // null = no network
    bool network = true;                       // false = cache and local files only
    bool builtin = true;
    std::string official;                      // our own list (https); it goes before the built-in one, so it can correct it. "" = off
    std::vector<CatalogSourceCfg> sources;
    std::filesystem::path cache_dir;           // <manager>/cache/catalog
    UrlPolicy url_policy;
    int timeout_ms = 20000;
    std::string app_version = "0.1.3";
};

/// The topic an author puts on a repository to have it listed. Only accounts named in `authors` count: anybody can use a topic, and
/// fake copies of this port already use "soulbrandt".
inline constexpr const char* kModTopic = "soulbrandt-mod";
/// GitHub's repository search, as catalog entries. Forks, archived ones and accounts outside `authors` are left out.
std::vector<CatalogEntry> parse_github_search(const std::string& json, const std::vector<std::string>& authors);
/// A repository of a mod says so itself, in this file at its root: the fields of a list's entry, all optional (docs/catalog-index.md).
inline constexpr const char* kModCard = "soulbrandt-mod.json";
Result<CatalogEntry> parse_mod_card(const std::string& json, const CatalogEntry& found);

/// Loads every enabled source in order (the built-in one first), merges them (the first entry with an id wins) and
/// remembers each good index in the cache so the catalog still opens offline.
CatalogData load_catalogs(const CatalogLoadOptions& options, const OpContext& ctx = {});

// --- searching ------------------------------------------------------------------------------------------------------

struct CatalogQuery {
    std::string text;              // words; every word must appear in the name, author, description or category
    std::string category;          // "" = all
    std::string source;            // "" | github | nexus (generated counts as github)
    std::string sort = "popular";  // popular | recent | updated | name
    std::string lang = "en";
    bool include_hidden = false;
};

/// Indexes into data.entries, filtered and sorted.
std::vector<size_t> query_catalog(const CatalogData& data, const CatalogQuery& q);

/// Lower case with the Latin-1 accents removed (UTF-8 in and out), for searching "traducao" and finding "Tradução".
std::string fold_text(const std::string& s);

// --- what a "generated" source can be -------------------------------------------------------------------------------
// The program decides what is run, never the index: a catalog may only name a generator that is built in, and the
// generator only accepts its own repository.

struct GeneratorOption {
    std::string id;                          // "fonts"
    std::vector<std::string> choices;        // "original", "novas"
    std::string default_choice;
};

struct GeneratorDef {
    std::string id;                          // "ptbr"
    std::string repo;                        // the only repository its pack may come from
    std::vector<GeneratorOption> options;
};

const GeneratorDef* find_generator(const std::string& id);

/// "fonts=novas;x=y" <-> map. Unknown keys and values outside the generator's choices are dropped.
std::map<std::string, std::string> parse_options(const std::string& text);
std::string format_options(const std::map<std::string, std::string>& options);

}  // namespace desmm
