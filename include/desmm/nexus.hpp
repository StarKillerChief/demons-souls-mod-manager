// SPDX-License-Identifier: MIT
// Nexus Mods. See docs/nexus.md for what each endpoint is and where it is documented.
//
//   - NexusClient talks to the public API: v3 (POST /mods/search, GET /games/{game}/mods/{id}) for browsing, which
//     works without a key, and v1 (files.json, download_link.json, users/validate.json) for everything that needs the
//     player's key. Every request carries Application-Name and Application-Version; the rate-limit headers are read
//     and respected; responses are cached on disk. The key is read from an IKeyStore (Windows DPAPI in the program) and
//     is only ever put into the `apikey` request header: it is not logged, not cached, not in any snapshot.
//   - NxmLink is the parsed nxm:// link of the website's "Mod Manager Download" button.
//   - Signing in through the website is in desmm/nexus_oauth.hpp; the session it gives takes the place of the key.
//
// All network access is through IHttpClient, so tests use a mock and never touch the network.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "desmm/error.hpp"
#include "desmm/http.hpp"
#include "desmm/sources.hpp"

namespace desmm {

/// The Nexus "game domain" of Demon's Souls (PS3): nexusmods.com/demonssouls (checked in docs/nexus.md).
inline constexpr const char* kNexusGameDomain = "demonssouls";

// --- what the API gives back -----------------------------------------------------------------------------------------------

struct NexusUser {
    int64_t id = 0;
    std::string name;
    bool premium = false;
    bool supporter = false;
};

struct NexusModSummary {
    int64_t mod_id = 0;               // the game-scoped id: the number in nexusmods.com/demonssouls/mods/<id>
    std::string name, summary, version, author, category, thumbnail_url;
    uint64_t endorsements = 0, downloads = 0, size_kb = 0;
    std::string created_at, updated_at;   // ISO 8601
    bool adult = false;
    bool supports_manager = false;    // the author lets a mod manager install it ("Mod Manager Download" on the page)
};

struct NexusSearchQuery {
    std::string text;                 // at least 2 characters, or empty for no text filter
    std::string sort = "downloads";   // downloads | new | updated | endorsements
    int page = 1;                     // 1..100
    int page_size = 20;               // 1..100
};

struct NexusSearchPage {
    std::vector<NexusModSummary> mods;
    int page = 1, page_size = 20;
    int64_t total = 0;
    bool from_cache = false;
    bool stale = false;               // Nexus could not be reached and a saved answer was used
};

struct NexusPicture {
    std::string thumb_url, large_url, title;
};

struct NexusModDetail {
    NexusModSummary info;
    std::string description;          // plain text made from the page's BBCode
    std::string raw_description;      // as Nexus sent it (keeps the link addresses; see requirements.hpp)
    std::string page_url;
    std::vector<NexusPicture> gallery;   // the page's pictures, in its order
    bool from_cache = false;
};

struct NexusFile {
    int64_t file_id = 0;
    std::string name;                 // the file's title on the page
    std::string file_name;            // the archive's name (its extension tells whether we can open it)
    std::string version;
    std::string category;             // main | update | optional | old_version | miscellaneous | archived | deleted
    std::string description;
    bool primary = false;
    uint64_t size_bytes = 0;
    uint64_t size_slack = 0;   // 1024 when Nexus gave only a rounded size in KB; 0 when the byte count is exact
    int64_t uploaded = 0;             // unix seconds
    bool can_open = true;             // false only for a part of a split archive (.part1.rar, .7z.001)
    /// "main" (the choices: main files and their updates) or "extra" (optional files and the rest worth showing).
    bool is_main() const { return category == "main" || category == "update"; }
};

struct NexusFileList {
    std::vector<NexusFile> files;                           // newest first, as Nexus lists them
    std::vector<std::pair<int64_t, int64_t>> updates;       // (old file id, new file id): the update chain
    bool from_cache = false;
    /// Follows the update chain from `file_id` to the newest file that replaced it (itself when none did).
    int64_t latest_of(int64_t file_id) const;
    const NexusFile* find(int64_t file_id) const;
};

/// What Nexus told us about its limits in the last answer.
struct NexusRate {
    int hourly_limit = -1, hourly_remaining = -1, daily_limit = -1, daily_remaining = -1;   // -1 = not seen yet
    int64_t hourly_reset = 0;         // unix seconds the hourly counter starts again (0 = not seen)
    int64_t blocked_until = 0;        // unix seconds; 0 = not blocked
};

/// What a download needs to name: the file, and (for a free account) the key and expiry from the nxm link.
struct NexusRequest {
    int64_t mod_id = 0;
    int64_t file_id = 0;
    std::string key;
    int64_t expires = 0;
};

class INexusSource {
public:
    virtual ~INexusSource() = default;
    /// Signed in (a key is stored). The calls below that need it fail with NexusSignInRequired when it is not.
    virtual bool available() const = 0;
    virtual Result<NexusUser> validate() { return unavailable(); }
    virtual Result<NexusSearchPage> search(const NexusSearchQuery&) { return unavailable(); }
    virtual Result<NexusModDetail> mod(int64_t) { return unavailable(); }
    virtual Result<NexusFileList> files(int64_t) { return unavailable(); }
    virtual Result<std::filesystem::path> thumbnail(const std::string&) { return unavailable(); }
    /// The download for a Nexus file (a free account's links need a website confirmation: NexusNeedsWebsite).
    virtual Result<ReleaseAsset> resolve(const NexusRequest&) { return unavailable(); }

protected:
    static Diagnostic unavailable() {
        return make_error(ErrorCode::NexusNotAvailable, "nexus", "Nexus Mods is not connected in this version.",
                          "Download the mod's file from the Nexus website and use Install from file.");
    }
};

/// The stand-in when no client is wanted: always "not available", never calls out.
class NexusUnavailable final : public INexusSource {
public:
    bool available() const override { return false; }
};

// --- the key ----------------------------------------------------------------------------------------------------------------

class IKeyStore {
public:
    virtual ~IKeyStore() = default;
    /// "" when there is no key. An unreadable store is an error (not the same as "no key").
    virtual Result<std::string> load() = 0;
    virtual Status save(const std::string& key) = 0;
    virtual Status clear() = 0;
};

class MemoryKeyStore final : public IKeyStore {
public:
    Result<std::string> load() override { return key_; }
    Status save(const std::string& key) override {
        key_ = key;
        return ok_status();
    }
    Status clear() override {
        key_.clear();
        return ok_status();
    }

private:
    std::string key_;
};

/// The key encrypted for the current Windows user (CryptProtectData) in a file. Other users, other PCs and other programs
/// reading the file get nothing. On other systems every call fails with "unsupported" (no plain-text fallback).
class DpapiKeyStore final : public IKeyStore {
public:
    explicit DpapiKeyStore(std::filesystem::path file) : file_(std::move(file)) {}
    Result<std::string> load() override;
    Status save(const std::string& key) override;
    Status clear() override;

private:
    std::filesystem::path file_;
};

/// A personal key must look like one before it is sent anywhere: printable ASCII with no spaces, 8..512 characters.
bool plausible_nexus_key(const std::string& key);

// --- nxm links --------------------------------------------------------------------------------------------------------------

struct NxmLink {
    std::string game;                 // "demonssouls"
    int64_t mod_id = 0, file_id = 0;
    std::string key;                  // the free account's download key (a secret for a few minutes: not logged)
    int64_t expires = 0;              // unix seconds
    int64_t user_id = 0;
    bool has_key() const { return !key.empty() && expires > 0; }
};

/// nxm://demonssouls/mods/91/files/1234?key=...&expires=...&user_id=...  Anything else is refused with a plain message
/// (collection and oauth links included: this program does not handle them).
Result<NxmLink> parse_nxm_link(const std::string& text);

/// The page of a mod or of one of its files on the website.
std::string nexus_mod_page(int64_t mod_id, int64_t file_id = 0);
/// "https://www.nexusmods.com/demonssouls/mods/91" (also with a "?tab=files" tail or a "/" or "#"), or just "91", to the id.
std::optional<int64_t> parse_nexus_mod_url(const std::string& text);
/// Nexus names a hand-downloaded file "<name>-<mod id>-<version>-<timestamp>.zip": the mod id, or 0 when the name does not
/// follow that pattern.
int64_t guess_mod_id_from_file_name(const std::string& file_name);

/// BBCode / HTML to plain text (tags dropped, lists and line breaks kept, entities decoded).
std::string markup_to_text(const std::string& markup);

/// Parsers, exposed for tests.
Result<NexusSearchPage> parse_nexus_search(const std::string& json);
Result<NexusModDetail> parse_nexus_mod(const std::string& json);
Result<NexusFileList> parse_nexus_files(const std::string& json);
Result<NexusUser> parse_nexus_user(const std::string& json);

// --- the client -------------------------------------------------------------------------------------------------------------

/// Signing in through the website (desmm/nexus_oauth.hpp). Off while `client_id` is empty.
struct NexusOAuthConfig {
    std::string client_id;                                 // issued by Nexus: public, not a secret
    std::string base = "https://users.nexusmods.com";
    uint16_t port = 47823;                                 // of the listener on this computer; part of the address registered with Nexus
    UrlPolicy url_policy;
    bool usable() const;
    std::string redirect_uri() const;                      // http://127.0.0.1:<port>/callback
};
/// What a sign-in through the website gives: a short-lived access token and the token that renews it. Both are secrets.
struct NexusSession {
    std::string access, refresh;
    int64_t expires_at = 0;              // unix seconds
    bool empty() const { return access.empty() && refresh.empty(); }
    /// For the encrypted store only.
    std::string to_json() const;
    static Result<NexusSession> from_json(const std::string& text);
};

struct NexusClientOptions {
    IHttpClient* http = nullptr;
    IKeyStore* keys = nullptr;                       // the personal key
    IKeyStore* sessions = nullptr;                   // the session of a sign-in through the website (encrypted like the key)
    NexusOAuthConfig oauth;
    std::filesystem::path cache_dir;                 // <manager>/cache/nexus ("" = no disk cache)
    std::string app_version = "0.4.0";
    UrlPolicy url_policy;
    std::string v1_base = "https://api.nexusmods.com/v1";
    std::string v3_base = "https://api.nexusmods.com/v3";
    std::string game = kNexusGameDomain;
    std::string v2_url = "https://api.nexusmods.com/v2/graphql";
    std::function<int64_t()> clock;                  // unix seconds; null = the system clock
    std::function<void(int ms)> sleep;               // null = really sleep; tests pass a recorder
    int timeout_ms = 20000;
    int min_gap_ms = 120;                            // between two requests (Nexus's front end refuses over 30 a second)
    int max_wait_seconds = 5;                        // a 429 whose wait is this short is waited out once; longer is reported
    int64_t ttl_search = 30 * 60, ttl_mod = 30 * 60, ttl_files = 30 * 60, ttl_thumb = 30LL * 24 * 3600;
};

class NexusClient final : public INexusSource {
public:
    explicit NexusClient(NexusClientOptions options);

    /// Signed in = a key or a session is stored.
    bool available() const override;
    Result<NexusUser> validate() override;
    /// Checks `key` with Nexus and, only if it is good, stores it. The key is never echoed in an error.
    Result<NexusUser> sign_in(const std::string& key);
    /// Keeps a session that Nexus just gave (nexus_oauth_login); the personal key is forgotten.
    Result<NexusUser> sign_in_session(const NexusSession& session);
    /// Forgets the key and the session, and tells Nexus that the session is over.
    Status sign_out();
    /// Signed in through the website, not with a personal key.
    bool through_website() const;
    /// The last user Nexus confirmed (empty before the first validate).
    std::optional<NexusUser> user() const;

    Result<NexusSearchPage> search(const NexusSearchQuery& query) override;
    Result<NexusModDetail> mod(int64_t mod_id) override;
    Result<NexusFileList> files(int64_t mod_id) override;
    /// Downloads (once; cached 30 days) a picture of a mod's page and returns the local file. Only the servers of
    /// picture_host_allowed (desmm/media.hpp) are accepted; JPEG, PNG and WebP only (what the window can show).
    Result<std::filesystem::path> thumbnail(const std::string& url) override;
    /// The download link of one file. Without `key`/`expires` this only works for Premium accounts and for files the
    /// author opened for direct download; otherwise NexusNeedsWebsite.
    Result<ReleaseAsset> resolve(const NexusRequest& request) override;
    /// One GraphQL v2 query, sent without the key; headers and rate limits as for every other call.
    Result<std::string> graphql(const std::string& query);

    NexusRate rate() const;
    /// Forgets saved answers (after signing out, or when the player asks).
    void clear_cache();

private:
    struct Reply {
        int status = 0;
        std::string body;
        bool from_cache = false, stale = false;
    };
    struct Call {
        std::string url, method = "GET", body;
        bool send_key = false;       // the session or the apikey header (v1 always; v3 when signed in)
        bool key_only = false;       // the personal key, even while a session is there (a key that is being tried)
        bool need_key = false;       // refuse before sending when there is no key
        bool essential = false;      // still allowed when the daily / hourly budget is nearly gone
        int64_t ttl = 0;             // 0 = not cached
        bool cache_non200 = false;
    };
    Result<Reply> call(const Call& c);
    Result<NexusUser> validate_with(bool key_only);
    Result<std::string> key();
    NexusSession session() const;
    /// The access token, renewed when it ran out or when it is the one Nexus just refused. "" = no session.
    Result<std::string> bearer(const std::string& refused = {});
    void end_session(const NexusSession* next = nullptr);
    void note_headers(const HttpHead& head);
    int64_t now() const;
    std::filesystem::path cache_file(const Call& c) const;
    bool read_cache(const Call& c, int64_t max_age, Reply* out) const;
    void write_cache(const Call& c, const Reply& r) const;
    Diagnostic rate_error(int64_t wait_seconds) const;

    NexusClientOptions o_;
    mutable std::mutex mu_;
    NexusRate rate_;
    std::optional<NexusUser> user_;
    std::optional<std::string> key_cache_;
    mutable std::optional<NexusSession> session_;    // read from the store on first use
    std::mutex renew_mu_;
    int64_t last_request_ms_ = 0;
};

// --- the nxm:// protocol handler (HKCU only, no administrator rights) -------------------------------------------------------------

struct NxmRegistration {
    bool registered = false;          // the nxm key exists and points at some program
    bool ours = false;                // ... and it is this program
    std::string command;              // what Windows will run
};

/// `root` is the registry path below HKEY_CURRENT_USER that holds the protocol keys: "Software\\Classes" for real use; tests
/// pass their own throw-away path, so the real nxm handler is never touched.
/// What another program (Mod Organizer 2, Vortex, ...) had in the nxm key before this program took the links over, so turning
/// the switch off can give them back exactly. Strings are the registry values as they were; `has_*` says the value existed.
struct NxmPrevious {
    bool existed = false;             // there was a handler (a command) at all
    bool has_default = false, has_url_protocol = false, has_icon = false;
    std::string default_value, url_protocol, command, icon;
    std::string to_json() const;
    static Result<NxmPrevious> from_json(const std::string& text);
};

class NxmProtocol {
public:
    explicit NxmProtocol(std::string root = "Software\\Classes") : root_(std::move(root)) {}
    NxmRegistration query(const std::filesystem::path& exe) const;
    /// What is in the key now (existed = false when there is no handler).
    NxmPrevious snapshot() const;
    /// Takes the links over. When another program's handler is there, its full contents go to `previous` (if given) BEFORE
    /// anything is written; when the key is already ours, `previous` is left untouched.
    Status register_for(const std::filesystem::path& exe, NxmPrevious* previous = nullptr);
    /// Removes the key, but only when it is ours (another manager's handler is left alone).
    Status unregister(const std::filesystem::path& exe);
    /// Gives the links back: writes `previous` exactly as it was (value by value). Only when the handler is still ours: when
    /// someone else took over meanwhile nothing is changed (AlreadyExists). `previous.existed == false` removes our key.
    Status restore(const std::filesystem::path& exe, const NxmPrevious& previous);

private:
    std::string root_;
};

/// A mailbox for nxm links: a second copy of the program (started by the browser) writes the link and signals the first.
/// `dir` holds one small file per link; `event_name` is a named event on Windows (the first copy's worker waits on it).
class NxmInbox {
public:
    NxmInbox(std::filesystem::path dir, std::string event_name);
    ~NxmInbox();
    NxmInbox(const NxmInbox&) = delete;
    NxmInbox& operator=(const NxmInbox&) = delete;
    /// Second copy: drop a link into the first copy's mailbox and signal it.
    Status post(const std::string& link);
    /// First copy: start a thread that calls `on_ready` (from that thread) when a link arrives. No-op elsewhere.
    void listen(std::function<void()> on_ready);
    /// Takes every waiting link (oldest first) out of the mailbox.
    std::vector<std::string> drain();
    void stop();

private:
    std::filesystem::path dir_;
    std::string event_name_;
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace desmm
