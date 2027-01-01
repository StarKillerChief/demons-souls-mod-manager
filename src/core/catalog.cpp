// SPDX-License-Identifier: MIT
#include "desmm/catalog.hpp"

#include <algorithm>
#include <cctype>
#include <functional>
#include <optional>
#include <set>
#include <sstream>

#include "desmm/json.hpp"
#include "desmm/sha256.hpp"
#include "desmm/sources.hpp"
#include "desmm/util.hpp"

namespace fs = std::filesystem;

namespace desmm {

// --- entries --------------------------------------------------------------------------------------------------------

std::string CatalogEntry::folder_name() const { return sanitize_mod_name(name); }

std::string CatalogEntry::locked_sha256(const std::string& variant_id, const std::string& extra_id) const {
    const std::string& pick = extra_id.empty() ? variant_id : extra_id;
    if (!pick.empty())
        for (const auto& v : variants)
            if (v.id == pick) return v.asset.empty() ? source.sha256 : v.sha256;
    return source.sha256;
}

bool CatalogEntry::fully_locked() const {
    if (source.tag.empty() || (main_variants() == 0 && source.sha256.empty())) return false;
    return std::all_of(variants.begin(), variants.end(), [&](const CatalogVariant& v) { return !locked_sha256(v.optional ? "" : v.id, v.optional ? v.id : "").empty(); });
}

size_t CatalogEntry::main_variants() const {
    return size_t(std::count_if(variants.begin(), variants.end(), [](const CatalogVariant& v) { return !v.optional; }));
}
size_t CatalogEntry::extra_variants() const { return variants.size() - main_variants(); }

const CatalogEntry* CatalogData::find(const std::string& id) const {
    for (const auto& e : entries)
        if (e.id == id) return &e;
    return nullptr;
}

// --- generators -----------------------------------------------------------------------------------------------------

const GeneratorDef* find_generator(const std::string& id) {
    static const std::vector<GeneratorDef> defs = {
        {"ptbr", "StarKillerChief/demons-souls-pt-br", {{"fonts", {"novas", "original"}, "novas"}}},
    };
    for (const auto& d : defs)
        if (d.id == id) return &d;
    return nullptr;
}

std::map<std::string, std::string> parse_options(const std::string& text) {
    std::map<std::string, std::string> out;
    size_t i = 0;
    while (i <= text.size()) {
        size_t j = text.find(';', i);
        if (j == std::string::npos) j = text.size();
        const std::string kv = text.substr(i, j - i);
        const size_t eq = kv.find('=');
        if (eq != std::string::npos && eq > 0) out[kv.substr(0, eq)] = kv.substr(eq + 1);
        i = j + 1;
    }
    return out;
}

std::string format_options(const std::map<std::string, std::string>& options) {
    std::string o;
    for (const auto& [k, v] : options) o += (o.empty() ? "" : ";") + k + "=" + v;
    return o;
}

// --- parsing --------------------------------------------------------------------------------------------------------

namespace {

bool valid_id(const std::string& id) {
    if (id.empty() || id.size() > 64) return false;
    if (!std::isalnum((unsigned char)id[0])) return false;
    for (char c : id)
        if (!(std::islower((unsigned char)c) || std::isdigit((unsigned char)c) || c == '.' || c == '_' || c == '-')) return false;
    return true;
}

bool https_link(const std::string& s) { return s.size() > 8 && s.size() <= 400 && s.compare(0, 8, "https://") == 0 && s.find_first_of(" \t\r\n\"<>\\") == std::string::npos; }

std::string text_of(const std::string& s, size_t max) {
    std::string o;
    for (unsigned char c : s) {
        if (c == '\n' || c == '\t' || (c >= 0x20 && c != 0x7f)) o.push_back(char(c));
        else if (c == '\r') continue;
    }
    if (!is_valid_utf8(o)) return {};
    if (o.size() > max) {
        o.resize(max);
        while (!o.empty() && (static_cast<unsigned char>(o.back()) & 0xC0) == 0x80) o.pop_back();
    }
    return o;
}

LText ltext_of(const Json* j, size_t max) {
    LText t;
    if (!j) return t;
    if (j->is_string()) t.set("en", text_of(j->string, max));
    else if (j->is_object())
        for (const auto& [lang, v] : j->object)
            if (v.is_string() && !lang.empty() && lang.size() <= 12) t.set(lang, text_of(v.string, max));
    return t;
}

bool plain_glob(const std::string& s) {
    if (s.empty() || s.size() > 200) return false;
    for (unsigned char c : s)
        if (c < 0x20 || std::string("\\/:\"<>|").find(char(c)) != std::string::npos) return false;
    return true;
}

// A GitHub account's name: it goes into a search address.
bool valid_account(const std::string& s) {
    return !s.empty() && s.size() <= 39 && s.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-") == std::string::npos;
}

// "demons-souls-better-lava" -> "Better Lava"
std::string name_of_repo(std::string n) {
    for (const char* head : {"demons-souls-", "demonssouls-", "soulbrandt-", "des-"})
        if (const std::string h = head; n.size() > h.size() && ascii_lower(n.substr(0, h.size())) == h) n.erase(0, h.size());
    bool start = true;
    for (char& c : n) {
        if (c == '-' || c == '_') c = ' ';
        if (start) c = char(std::toupper((unsigned char)c));
        start = c == ' ';
    }
    return n;
}

// A SHA-256 as a list gives it: lower case, "" when it is not one.
std::string read_sha256(const std::string& s) {
    const std::string h = ascii_lower(s);
    return h.size() == 64 && h.find_first_not_of("0123456789abcdef") == std::string::npos ? h : std::string();
}

// Returns an error text (empty = fine).
std::string read_source(const Json* j, CatalogSource& s) {
    if (!j || !j->is_object()) return {};   // no source: a listing that only links to the author's page
    const std::string kind = j->str("kind");
    if (kind == "github" || kind == "generated") {
        s.kind = kind;
        s.repo = j->str("repo");
        s.asset = j->str("asset");
        if (!valid_github_repo(s.repo)) return "the repository \"" + s.repo + "\" is not an owner/name";
        if (!s.asset.empty() && !plain_glob(s.asset)) return "the asset name \"" + s.asset + "\" is not usable";
        if (kind == "github") {
            s.tag = text_of(j->str("tag"), 80);
            const std::string sha = j->str("sha256");
            s.sha256 = read_sha256(sha);
            if (!sha.empty() && s.sha256.empty()) return "the sha256 is not 64 hexadecimal digits";
            if (!s.sha256.empty() && s.tag.empty()) return "a sha256 needs the tag of the release it belongs to";
        }
        if (kind == "generated") {
            s.generator = j->str("generator");
            const GeneratorDef* g = find_generator(s.generator);
            if (!g) return "it needs a way of building the files (\"" + s.generator + "\") that this version of the manager does not have";
            if (ascii_lower(s.repo) != ascii_lower(g->repo)) return "a \"" + s.generator + "\" build may only come from " + g->repo;
            if (s.asset.empty()) return "a generated mod needs the name of the file to download";
        }
        return {};
    }
    if (kind == "nexus") {
        s.kind = kind;
        s.game = j->str("game", "demonssouls");
        s.mod_id = j->int_or("mod_id");
        if (s.mod_id <= 0) return "a Nexus source needs the mod_id";
        for (char c : s.game)
            if (!(std::isalnum((unsigned char)c) || c == '-' || c == '_')) return "the Nexus game name is not usable";
        if (const Json* f = j->get("file_ids"); f && f->is_array())
            for (const Json& v : f->array)
                if (v.type == Json::Type::Number && v.is_integer && v.integer > 0) s.file_ids.push_back(v.integer);
        return {};
    }
    if (kind.empty() || kind == "none") return {};
    return "its source kind \"" + kind + "\" is not known to this version";
}

}  // namespace

Result<CatalogData> parse_catalog_index(const std::string& json, const std::string& origin) {
    auto root = Json::parse(json, 8u << 20);
    if (!root.ok() || !root->is_object())
        return make_error(ErrorCode::InvalidArgument, origin, "The catalog \"" + origin + "\" could not be read: it is not a valid index file.", "Check the address, or remove it from the catalog list.");
    const int64_t schema = root->int_or("schema", 1);
    if (schema > 1)
        return make_error(ErrorCode::NeedsNewerManager, origin, "The catalog \"" + origin + "\" is newer than this version of the manager understands.", "Update the manager to use it.");
    CatalogData out;
    const Json* mods = root->get("mods");
    if (!mods || !mods->is_array())
        return make_error(ErrorCode::InvalidArgument, origin, "The catalog \"" + origin + "\" has no list of mods.", "Check the address, or remove it from the catalog list.");
    std::set<std::string> seen;
    auto warn = [&](const std::string& what) { out.warnings.push_back(origin + ": " + what); };
    if (const Json* a = root->get("authors"); a && a->is_array())
        for (const Json& v : a->array)
            if (v.is_string() && valid_account(v.string) && out.authors.size() < 100) out.authors.push_back(v.string);
    size_t index = 0;
    for (const Json& e : mods->array) {
        ++index;
        if (out.entries.size() >= 5000) {
            warn("more than 5000 mods: the rest were left out");
            break;
        }
        if (!e.is_object()) {
            warn("entry " + std::to_string(index) + " is not an object");
            continue;
        }
        CatalogEntry c;
        c.id = e.str("id");
        if (!valid_id(c.id)) {
            warn("entry " + std::to_string(index) + " has no usable id (lower case letters, digits, . _ -)");
            continue;
        }
        if (!seen.insert(c.id).second) {
            warn("\"" + c.id + "\" is listed twice; the first one is used");
            continue;
        }
        c.name = text_of(e.str("name"), 120);
        if (c.name.empty()) {
            warn("\"" + c.id + "\" has no name");
            continue;
        }
        c.author = text_of(e.str("author"), 80);
        c.description = ltext_of(e.get("description"), 4000);
        c.changelog = ltext_of(e.get("changelog"), 4000);
        c.badge = ltext_of(e.get("badge"), 30);
        c.category = ascii_lower(text_of(e.str("category"), 30));
        if (c.category.empty()) c.category = "other";
        const std::string hp = e.str("homepage"), th = e.str("thumbnail");
        if (https_link(hp)) c.homepage = hp;
        else if (!hp.empty()) warn("\"" + c.id + "\": the homepage is not an https link and was left out");
        if (https_link(th)) c.thumbnail = th;
        c.version = text_of(e.str("version"), 40);
        c.size = uint64_t(std::max<int64_t>(0, e.int_or("size")));
        c.downloads = uint64_t(std::max<int64_t>(0, e.int_or("downloads")));
        c.updated = text_of(e.str("updated"), 40);
        c.created = text_of(e.str("created"), 40);
        const std::string online = e.str("online");
        c.online = online == "look" || online == "gameplay" ? online : "unknown";
        c.hidden = e.bool_or("hidden");
        c.soon = e.bool_or("soon");
        c.origin = origin;
        if (const Json* r = e.get("requires"); r && r->is_array())
            for (const Json& v : r->array)
                if (v.is_string() && valid_id(v.string) && v.string != c.id && c.requires_.size() < 50) c.requires_.push_back(v.string);
        if (const Json* r = e.get("conflicts"); r && r->is_array())
            for (const Json& v : r->array)
                if (v.is_string() && valid_id(v.string) && v.string != c.id && c.conflicts.size() < 50) c.conflicts.push_back(v.string);
        if (const Json* r = e.get("contains"); r && r->is_array())
            for (const Json& v : r->array)
                if (v.is_string() && valid_id(v.string) && v.string != c.id && c.contains.size() < 50) c.contains.push_back(v.string);
        if (std::string bad = read_source(e.get("source"), c.source); !bad.empty()) {
            warn("\"" + c.id + "\" was left out: " + bad);
            continue;
        }
        c.same_as_nexus = std::max<int64_t>(0, e.int_or("same_as_nexus"));
        if (c.source.kind == "nexus" && c.homepage.empty()) c.homepage = "https://www.nexusmods.com/" + c.source.game + "/mods/" + std::to_string(c.source.mod_id);
        if (const Json* vs = e.get("variants"); vs && vs->is_array()) {
            std::set<std::string> vids;
            for (const Json& v : vs->array) {
                if (!v.is_object()) continue;
                CatalogVariant cv;
                cv.id = v.str("id");
                if (!valid_id(cv.id) || !vids.insert(cv.id).second) {
                    warn("\"" + c.id + "\" has a variant with a missing or repeated id; it was left out");
                    continue;
                }
                cv.label = ltext_of(v.get("label"), 80);
                if (cv.label.empty()) cv.label.set("en", cv.id);
                cv.description = ltext_of(v.get("description"), 600);
                cv.asset = v.str("asset");
                if (!cv.asset.empty() && !plain_glob(cv.asset)) {
                    warn("\"" + c.id + "\": the file name of variant \"" + cv.id + "\" is not usable; it was left out");
                    continue;
                }
                const std::string sha = v.str("sha256");
                cv.sha256 = read_sha256(sha);
                if (!sha.empty() && (cv.sha256.empty() || c.source.tag.empty())) {
                    warn("\"" + c.id + "\": the sha256 of variant \"" + cv.id + "\" is not usable (64 hexadecimal digits, and the source's tag); it was left out");
                    continue;
                }
                cv.file_id = v.int_or("file_id");
                cv.size = uint64_t(std::max<int64_t>(0, v.int_or("size")));
                cv.recommended = v.bool_or("recommended");
                cv.optional = v.bool_or("optional");
                if (c.source.kind == "github" && cv.asset.empty()) {
                    warn("\"" + c.id + "\": variant \"" + cv.id + "\" has no asset; it was left out");
                    continue;
                }
                c.variants.push_back(std::move(cv));
            }
        }
        out.entries.push_back(std::move(c));
    }
    if (const Json* cs = root->get("collections"); cs && cs->is_array()) {
        for (const Json& cj : cs->array) {
            auto col = collection_from_json(cj);
            if (!col.ok()) {
                warn("a collection was left out: " + col.error().message);
                continue;
            }
            if (col->id.empty()) col->id = sha256_hex(col->name).substr(0, 12);
            // A collection may only name entries this index (or another one) can know; checked at install time.
            out.collections.push_back(std::move(col.value()));
        }
    }
    return out;
}

std::vector<CatalogEntry> parse_github_search(const std::string& json, const std::vector<std::string>& authors) {
    std::vector<CatalogEntry> out;
    auto root = Json::parse(json, 8u << 20);
    const Json* items = root.ok() && root->is_object() ? root->get("items") : nullptr;
    if (!items || !items->is_array()) return out;
    for (const Json& e : items->array) {
        if (!e.is_object() || e.bool_or("archived") || e.bool_or("disabled")) continue;
        const std::string repo = e.str("full_name");
        if (!valid_github_repo(repo)) continue;
        const std::string owner = repo.substr(0, repo.find('/')), name = repo.substr(repo.find('/') + 1);
        if (std::none_of(authors.begin(), authors.end(), [&](const std::string& a) { return ascii_lower(a) == ascii_lower(owner); })) continue;
        std::set<std::string> topics;
        if (const Json* t = e.get("topics"); t && t->is_array())
            for (const Json& v : t->array)
                if (v.is_string()) topics.insert(v.string);
        if (!topics.count(kModTopic)) continue;
        CatalogEntry c;
        c.id = ascii_lower(name);
        if (!valid_id(c.id)) continue;
        c.name = name_of_repo(name);
        c.author = owner;
        c.description.set("en", text_of(e.str("description"), 600));
        c.category = "other";
        for (const char* k : {"language", "visual", "fixes", "gameplay"})
            if (topics.count(k)) c.category = k;
        c.online = c.category == "gameplay" ? "gameplay" : c.category == "visual" || c.category == "language" ? "look" : "unknown";
        c.homepage = "https://github.com/" + repo;
        c.updated = text_of(e.str("pushed_at"), 40);
        c.created = text_of(e.str("created_at"), 40);
        c.source.kind = "github";
        c.source.repo = repo;
        c.origin = "github search";
        out.push_back(std::move(c));
    }
    return out;
}

Result<CatalogEntry> parse_mod_card(const std::string& json, const CatalogEntry& found) {
    auto card = Json::parse(json, 1u << 20);
    if (!card.ok() || !card->is_object()) return make_error(ErrorCode::InvalidArgument, found.source.repo, std::string(kModCard) + " is not a valid file.", "");
    // read by the same rules as an entry of a list; where the mod is downloaded from is this repository, whatever the file says
    Json source = Json::object_();
    source.set("kind", Json::string_("github"));
    source.set("repo", Json::string_(found.source.repo));
    if (const std::string asset = card->str("asset"); !asset.empty()) source.set("asset", Json::string_(asset));
    card->set("source", std::move(source));
    card->set("id", Json::string_(found.id));
    if (card->str("name").empty()) card->set("name", Json::string_(found.name));
    Json mods = Json::array_(), root = Json::object_();
    mods.push(std::move(card.value()));
    root.set("schema", Json::integer_(1));
    root.set("mods", std::move(mods));
    auto d = parse_catalog_index(root.dump(), found.source.repo);
    if (!d.ok()) return d.error();
    if (d->entries.empty()) return make_error(ErrorCode::InvalidArgument, found.source.repo, d->warnings.empty() ? "The file names no mod." : d->warnings.front(), "");
    CatalogEntry c = std::move(d->entries.front());
    if (c.author.empty()) c.author = found.author;
    if (c.description.empty()) c.description = found.description;
    if (c.category == "other") c.category = found.category;
    if (c.online == "unknown") c.online = found.online;
    if (c.homepage.empty()) c.homepage = found.homepage;
    c.updated = found.updated;
    c.created = found.created;
    c.origin = found.origin;
    return c;
}

// --- loading --------------------------------------------------------------------------------------------------------

namespace {

Result<std::string> http_get_text(IHttpClient& http, const std::string& url, const UrlPolicy& policy, int timeout_ms, const std::string& etag_in, std::string* etag_out, bool* not_modified) {
    if (auto st = validate_url(url, policy); !st.ok()) return st.error();
    HttpRequest rq;
    rq.url = url;
    rq.timeout_ms = timeout_ms;
    rq.if_none_match = etag_in;
    rq.headers = {{"Accept", "application/json"}};
    std::string body;
    int status = 0;
    bool too_big = false;
    HttpCallbacks cb;
    cb.on_head = [&](const HttpHead& h) {
        status = h.status;
        if (etag_out) *etag_out = h.etag;
        return h.status == 200;
    };
    cb.on_data = [&](const void* d, size_t n) {
        body.append(static_cast<const char*>(d), n);
        if (body.size() > (8u << 20)) {
            too_big = true;
            return false;
        }
        return true;
    };
    Status st = http.get(rq, cb);
    if (!st.ok()) return st.error();
    if (not_modified) *not_modified = status == 304;
    if (status == 304) return std::string();
    if (too_big) return make_error(ErrorCode::NetworkError, url, "The catalog is far bigger than a catalog should be, so it was not read.", "Remove it from the catalog list.");
    if (status != 200) return make_error(ErrorCode::HttpStatus, url, "The catalog's server answered with error " + std::to_string(status) + ".", "Try again later.");
    return body;
}

bool is_url(const std::string& s) { return s.find("://") != std::string::npos; }

}  // namespace

CatalogData load_catalogs(const CatalogLoadOptions& opt, const OpContext& ctx) {
    CatalogData all;
    std::set<std::string> ids;
    auto merge = [&](CatalogData&& d, CatalogSourceStatus st) {
        st.entries = d.entries.size();
        for (auto& e : d.entries) {
            if (ids.insert(e.id).second) all.entries.push_back(std::move(e));
            else all.warnings.push_back("\"" + e.id + "\" from " + st.url + " is ignored: an earlier catalog already lists it");
        }
        std::set<std::string> cids;
        for (const auto& c : all.collections) cids.insert(c.id);
        for (auto& c : d.collections)
            if (cids.insert(c.id).second) all.collections.push_back(std::move(c));
        for (auto& w : d.warnings) all.warnings.push_back(std::move(w));
        all.sources.push_back(std::move(st));
    };
    std::error_code ec;
    // An address, answered from the network or from the last good copy. `good` says whether an answer is worth keeping.
    auto fetch = [&](const std::string& url, const std::function<bool(const std::string&)>& good, std::string& error, bool& stale) -> std::optional<std::string> {
        const std::string key = sha256_hex(url).substr(0, 16);
        const fs::path cached = opt.cache_dir / (key + ".json"), etag_file = opt.cache_dir / (key + ".etag");
        std::optional<std::string> copy;
        if (auto c = read_text_file(cached, 8u << 20); c.ok()) copy = std::move(c.value());
        if (opt.network && opt.http) {
            std::string etag_in, etag_out;
            if (copy)
                if (auto e = read_text_file(etag_file, 1024); e.ok()) etag_in = e.value();
            bool not_modified = false;
            auto body = http_get_text(*opt.http, url, opt.url_policy, opt.timeout_ms, etag_in, &etag_out, &not_modified);
            if (body.ok()) {
                if (not_modified && copy) return copy;
                if (!not_modified) {
                    fs::create_directories(opt.cache_dir, ec);
                    // the copy is kept only if it parses, so a bad answer never replaces a good one
                    if (good(body.value())) {
                        (void)write_file_atomic(cached, body.value());
                        if (!etag_out.empty()) (void)write_file_atomic(etag_file, etag_out);
                    }
                    return std::move(body.value());
                }
            } else {
                error = body.error().message;
            }
        } else if (!opt.network) {
            error = "Offline: the saved copy of the catalog is shown.";
        }
        stale = copy.has_value();
        return copy;
    };
    auto is_index = [](const std::string& t) { return parse_catalog_index(t, "").ok(); };
    // a "generated" entry ends in a program being run: only the list this program carries may name one
    auto drop_generated = [](CatalogData& d, const std::string& url) {
        auto& entries = d.entries;
        for (size_t i = entries.size(); i-- > 0;)
            if (entries[i].source.kind == "generated") {
                d.warnings.push_back("\"" + entries[i].id + "\" from " + url + " is ignored: only the built-in catalog may list a generated mod");
                entries.erase(entries.begin() + std::ptrdiff_t(i));
            }
    };
    // Our own list first: it may correct what this version carries. When it cannot be read the built-in one is enough, so it is a line
    // in the log and not a notice on the page.
    if (!opt.official.empty()) {
        CatalogSourceStatus st;
        st.url = opt.official;
        std::string error;
        if (auto text = fetch(opt.official, is_index, error, st.stale)) {
            if (auto d = parse_catalog_index(*text, opt.official); d.ok()) {
                st.ok = true;
                st.error = error;
                drop_generated(d.value(), opt.official);
                for (CatalogEntry& e : d->entries) e.certified = true;
                all.authors = d->authors;
                merge(std::move(d.value()), st);
            } else {
                error = d.error().message;
            }
        }
        if (!st.ok) all.warnings.push_back(opt.official + ": " + error);
    }
    if (opt.builtin) {
        CatalogSourceStatus st;
        st.url = "(built in)";
        auto d = parse_catalog_index(builtin_catalog_json(), "built in");
        if (d.ok()) {
            st.ok = true;
            // the official list corrects these on purpose: that is not worth a warning
            for (size_t i = d->entries.size(); i-- > 0;)
                if (ids.count(d->entries[i].id)) d->entries.erase(d->entries.begin() + std::ptrdiff_t(i));
            for (CatalogEntry& e : d->entries) e.certified = true;
            for (const std::string& who : d->authors)
                if (std::none_of(all.authors.begin(), all.authors.end(), [&](const std::string& a) { return ascii_lower(a) == ascii_lower(who); })) all.authors.push_back(who);
            merge(std::move(d.value()), st);
        } else {
            st.error = d.error().message;
            all.sources.push_back(st);
        }
    }
    // What we list from anybody else is one approved version: the release and the SHA-256 of each file, or it is not listed. The id stays
    // taken, so that a list the player added cannot answer for it.
    for (size_t i = all.entries.size(); i-- > 0;) {
        const CatalogEntry& e = all.entries[i];
        if (!e.certified || e.source.kind != "github" || e.fully_locked()) continue;
        const std::string owner = ascii_lower(e.source.repo.substr(0, e.source.repo.find('/')));
        if (std::any_of(all.authors.begin(), all.authors.end(), [&](const std::string& a) { return ascii_lower(a) == owner; })) continue;
        all.warnings.push_back("\"" + e.id + "\" is not listed: it is not locked to an approved version (tag and sha256)");
        all.entries.erase(all.entries.begin() + std::ptrdiff_t(i));
    }
    // The accounts we trust: a repository of theirs with the topic is listed by itself, with nothing for us to do.
    if (!opt.official.empty())
        for (size_t i = 0; i < all.authors.size() && !ctx.cancelled(); i += 5) {
            std::string url = std::string("https://api.github.com/search/repositories?per_page=100&q=fork%3Atrue+topic%3A") + kModTopic;
            for (size_t k = i; k < std::min(i + 5, all.authors.size()); ++k) url += "+user%3A" + all.authors[k];
            std::string error;
            bool stale = false;
            auto text = fetch(url, [](const std::string& t) { auto j = Json::parse(t, 8u << 20); return j.ok() && j->is_object() && j->get("items"); }, error, stale);
            if (!text) {
                all.warnings.push_back("GitHub's search: " + error);
                continue;
            }
            for (CatalogEntry& e : parse_github_search(*text, all.authors)) {
                const bool listed = ids.count(e.id) || std::any_of(all.entries.begin(), all.entries.end(), [&](const CatalogEntry& x) { return ascii_lower(x.source.repo) == ascii_lower(e.source.repo); });
                if (listed) continue;
                // the topic says "look here", the file says "this repository is a mod": a copy of the game's port or a tool has no such file
                std::string why;
                bool old = false;
                auto card = fetch("https://raw.githubusercontent.com/" + e.source.repo + "/HEAD/" + kModCard, [](const std::string& t) { auto j = Json::parse(t, 1u << 20); return j.ok() && j->is_object(); }, why, old);
                auto mod = card ? parse_mod_card(*card, e) : Result<CatalogEntry>(make_error(ErrorCode::NotFound, e.source.repo, why, ""));
                if (!mod.ok()) {
                    all.warnings.push_back(e.source.repo + " is not listed: " + mod.error().message);
                    continue;
                }
                mod->certified = true;
                if (ids.insert(mod->id).second) all.entries.push_back(std::move(mod.value()));
            }
        }
    size_t n = 0;
    for (const CatalogSourceCfg& cfg : opt.sources) {
        ++n;
        if (!cfg.enabled || cfg.url.empty()) continue;
        if (ctx.cancelled()) break;
        ctx.report_step("resolve", 0, 100, n - 1, opt.sources.size(), cfg.url);
        CatalogSourceStatus st;
        st.url = cfg.url;
        std::string text;
        if (!is_url(cfg.url)) {   // a file on this PC
            auto t = read_text_file(path_from_utf8(cfg.url), 8u << 20);
            if (!t.ok()) {
                st.error = "The catalog file \"" + cfg.url + "\" could not be read.";
                all.sources.push_back(st);
                continue;
            }
            text = std::move(t.value());
        } else {
            auto t = fetch(cfg.url, is_index, st.error, st.stale);
            if (!t) {
                if (st.error.empty()) st.error = "The catalog could not be loaded.";
                all.sources.push_back(st);
                continue;
            }
            text = std::move(*t);
        }
        auto d = parse_catalog_index(text, cfg.url);
        if (!d.ok()) {
            st.error = d.error().message;
            all.sources.push_back(st);
            continue;
        }
        st.ok = true;
        drop_generated(d.value(), cfg.url);
        d->authors.clear();   // only our own list may trust somebody
        for (size_t i = d->entries.size(); i-- > 0;) {   // ... or stand in for a Nexus page, by a link to it or by the id its row has in the program
            CatalogEntry& e = d->entries[i];
            e.same_as_nexus = 0;
            if (ascii_lower(e.id).rfind("nexus-", 0) != 0) continue;
            d->warnings.push_back("\"" + e.id + "\" from " + cfg.url + " is ignored: ids that start with nexus- belong to the program's own Nexus rows");
            d->entries.erase(d->entries.begin() + std::ptrdiff_t(i));
        }
        merge(std::move(d.value()), st);
    }
    return all;
}

// --- searching ------------------------------------------------------------------------------------------------------

std::string fold_text(const std::string& s) {
    std::string o;
    for (size_t i = 0; i < s.size(); ++i) {
        const unsigned char c = (unsigned char)s[i];
        if (c < 0x80) {
            o.push_back(char(std::tolower(c)));
        } else if ((c == 0xC3 || c == 0xC2) && i + 1 < s.size()) {
            const unsigned char d = (unsigned char)s[++i];
            if (c == 0xC2) continue;   // a Latin-1 symbol: drop it
            const unsigned cp = 0xC0u + (d - 0x80u);   // U+00C0..U+00FF
            const char* base = "AAAAAAACEEEEIIIIDNOOOOO*OUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
            o.push_back(char(std::tolower((unsigned char)base[cp - 0xC0])));
        } else if ((c & 0xC0) != 0x80) {
            o.push_back(char(c));   // another letter: kept as it is
            while (i + 1 < s.size() && ((unsigned char)s[i + 1] & 0xC0) == 0x80) o.push_back(s[++i]);
        }
    }
    return o;
}

std::vector<size_t> query_catalog(const CatalogData& data, const CatalogQuery& q) {
    std::vector<std::string> words;
    {
        std::istringstream in(fold_text(q.text));
        std::string w;
        while (in >> w) words.push_back(w);
    }
    std::vector<size_t> out;
    for (size_t i = 0; i < data.entries.size(); ++i) {
        const CatalogEntry& e = data.entries[i];
        if (e.hidden && !q.include_hidden) continue;
        if (!q.category.empty() && e.category != q.category) continue;
        if (!q.source.empty()) {
            const std::string kind = e.source.kind == "generated" ? "github" : e.source.kind;
            if (kind != q.source) continue;
        }
        if (!words.empty()) {
            const std::string hay = fold_text(e.name + " " + e.author + " " + e.id + " " + e.category + " " + e.description.get(q.lang) + " " + e.description.get("en"));
            bool all = true;
            for (const auto& w : words)
                if (hay.find(w) == std::string::npos) all = false;
            if (!all) continue;
        }
        out.push_back(i);
    }
    auto& E = data.entries;
    auto by_name = [&](size_t a, size_t b) { return fold_text(E[a].name) < fold_text(E[b].name); };
    if (q.sort == "name") {
        std::stable_sort(out.begin(), out.end(), by_name);
    } else if (q.sort == "recent" || q.sort == "updated") {
        const bool recent = q.sort == "recent";
        std::stable_sort(out.begin(), out.end(), [&](size_t a, size_t b) {
            const std::string& x = recent && !E[a].created.empty() ? E[a].created : E[a].updated;
            const std::string& y = recent && !E[b].created.empty() ? E[b].created : E[b].updated;
            if (x != y) return x > y;
            return by_name(a, b);
        });
    } else {
        std::stable_sort(out.begin(), out.end(), [&](size_t a, size_t b) {
            if (E[a].downloads != E[b].downloads) return E[a].downloads > E[b].downloads;
            return by_name(a, b);
        });
    }
    return out;
}

}  // namespace desmm
