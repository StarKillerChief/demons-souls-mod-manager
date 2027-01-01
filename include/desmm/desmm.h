/* SPDX-License-Identifier: MIT
 *
 * Demon's Souls Mod Manager core: the C ABI.
 *
 * Rules of this interface (it is what the UI and a future in-game window call):
 *   - Opaque handles, no globals: every call takes a desmm_manager*. Several managers may exist at once.
 *   - All strings are UTF-8, NUL terminated.
 *   - Every function that returns data takes `char** out_json` and ALWAYS fills it (when non-NULL) with a JSON
 *     document owned by the caller, to be released with desmm_free(). On success it is the result; on failure it is
 *     {"error": {"code": "...", "code_number": N, "subject": "...", "message": "...", "hint": "...", "related": []}}
 *     where `message` is plain language fit to show a player and `hint` names the fix to offer as a button.
 *   - The return value is 0 (DESMM_OK) or the error's code_number. DESMM_NEEDS_VARIANT (9) is returned by install
 *     calls when the archive holds several versions: out_json is then the normal install result with
 *     "status":"needs_variant" and the choices in "analysis.variants"; call again with "variant" set.
 *   - No exceptions cross this boundary.
 *   - Long operations take a progress callback (step name, overall percent 0..100, bytes done / total, current
 *     item) and a cancel token. The callback runs on the calling thread. A call blocks until it finishes: run it on a
 *     worker thread; desmm_cancel_request() may be called from any thread.
 *   - Field names in the JSON are stable: fields are only ever added. See docs/architecture.md.
 *
 * ABI versioning: DESMM_ABI_VERSION changes only on an incompatible change.
 */
#ifndef DESMM_DESMM_H
#define DESMM_DESMM_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DESMM_ABI_VERSION 1

#if defined(_WIN32) && !defined(DESMM_STATIC)
#  ifdef DESMM_BUILDING_DLL
#    define DESMM_API __declspec(dllexport)
#  else
#    define DESMM_API __declspec(dllimport)
#  endif
#else
#  define DESMM_API
#endif

typedef struct desmm_manager desmm_manager;
typedef struct desmm_cancel desmm_cancel;

/* The numbers are those of the JSON "code_number"; they never change. */
enum {
    DESMM_OK = 0,
    DESMM_ERR_INVALID_ARGUMENT = 1,
    DESMM_ERR_IO = 2,
    DESMM_ERR_NOT_FOUND = 3,
    DESMM_ERR_ALREADY_EXISTS = 4,
    DESMM_ERR_GAME_RUNNING = 5,
    DESMM_ERR_CANCELLED = 6,
    DESMM_ERR_UNSUPPORTED = 7,        /* e.g. a feature this version lacks */
    DESMM_ERR_INVALID_MOD_NAME = 8,
    DESMM_NEEDS_VARIANT = 9,
    DESMM_ERR_VARIANT_INVALID = 10,
    DESMM_ERR_STATE_CORRUPT = 11,
    DESMM_ERR_SOULBRANDT_NOT_FOUND = 12,
    DESMM_ERR_INTERNAL = 13,
    DESMM_ERR_PROFILE_ACTIVE = 14,
    DESMM_ERR_NOTHING_TO_INSTALL = 15,    /* the mod's page has no file that can be installed from here */
    DESMM_ERR_NEEDS_NEWER_MANAGER = 16,   /* made for a newer version of this program */
    DESMM_ERR_ARCHIVE_UNREADABLE = 20,
    DESMM_ERR_ARCHIVE_NOT_ZIP = 21,
    DESMM_ERR_ARCHIVE_CORRUPT = 22,
    DESMM_ERR_ARCHIVE_UNSAFE = 27,    /* unsafe path; 23..32 are the other archive hazards */
    DESMM_ERR_INSECURE_URL = 40,
    DESMM_ERR_NETWORK = 41,
    DESMM_ERR_HTTP_STATUS = 42,
    DESMM_ERR_HASH_MISMATCH = 43,
    DESMM_ERR_HASH_REQUIRED = 44,
    DESMM_ERR_NEXUS_NOT_AVAILABLE = 48,
    DESMM_ERR_NEXUS_SIGN_IN = 49,         /* needs the player's Nexus key (or Nexus refused it) */
    DESMM_ERR_NEXUS_NEEDS_WEBSITE = 50,   /* a free account: start the download from the mod's page (nxm link) */
    DESMM_ERR_NEXUS_RATE_LIMITED = 51,    /* Nexus asked for a pause; error.related[0] = seconds to wait */
    DESMM_ERR_NEXUS_LINK_EXPIRED = 52,    /* the nxm link's key expired */
    DESMM_ERR_NEXUS_BAD_ANSWER = 53,      /* Nexus answered with something unreadable (not a connection problem) */
    DESMM_ERR_NEXUS_PORT_BUSY = 54,       /* the sign-in through the website could not listen: another program uses the port */
    DESMM_ERR_RESTORE_NOT_FOUND = 60,
    DESMM_ERR_RESTORE_SOURCE_MISSING = 61,
    DESMM_ERR_GENERATOR_FAILED = 70,      /* a mod built on this PC (the PT-BR translation) failed to build */
    DESMM_ERR_GAME_FILES_MISSING = 71     /* the player's own game folder is not known yet */
};

/* Progress of a long operation. `step` is one of: resolve, download, verify, snapshot, extract, swap, restore, finish. */
typedef void (*desmm_progress_fn)(const char* step, double percent, uint64_t done, uint64_t total, const char* item, void* user);

DESMM_API int desmm_abi_version(void);
DESMM_API const char* desmm_version(void);          /* static string, do not free */
DESMM_API void desmm_free(char* s);                 /* releases any string returned through out_json */

DESMM_API desmm_cancel* desmm_cancel_create(void);
DESMM_API void desmm_cancel_request(desmm_cancel* token);
DESMM_API void desmm_cancel_destroy(desmm_cancel* token);

/* options_json (all optional): {"program_dir","mods_dir","data_dir","manager_dir","game_dir",
 *   "use_environment":true,"probe_running_process":true,"search_near_executable":true,"app_version":"0.1.0"}
 * A NULL or "" options string means all defaults. Nothing is created on disk by opening. */
DESMM_API int desmm_open(const char* options_json, desmm_manager** out_manager, char** out_json);
DESMM_API void desmm_close(desmm_manager* manager);

/* Where Soulbrandt, its data folder and the mods folder are; its version; whether it is running. */
DESMM_API int desmm_where(desmm_manager* m, char** out_json);

/* The mods in load order (effective: a queued change is included, "queued":true marks the cards it touches). */
DESMM_API int desmm_list(desmm_manager* m, int collect_files, char** out_json);
DESMM_API int desmm_order(desmm_manager* m, char** out_json);
DESMM_API int desmm_set_enabled(desmm_manager* m, const char* name, int on, char** out_json);
/* how: 0 up, 1 down, 2 to top, 3 to bottom, 4 to index `amount`; for up/down `amount` is the number of places. */
DESMM_API int desmm_move(desmm_manager* m, const char* name, int how, unsigned amount, char** out_json);
/* order_json: [{"name":"HD Textures","on":true}, ...] */
DESMM_API int desmm_set_order(desmm_manager* m, const char* order_json, char** out_json);
/* Applies a change queued while the game was running, if the game has closed since. */
DESMM_API int desmm_apply_pending(desmm_manager* m, char** out_json);
DESMM_API int desmm_conflicts(desmm_manager* m, int only_enabled, char** out_json);
/* Whole-file overlaps that hide a lower mod's changes, and what the manager can combine (texture packs). Reads only. */
DESMM_API int desmm_merge_plan(desmm_manager* m, char** out_json);
/* Builds, updates or removes the manager's "Combined mods" mod (what two mods change apart). Call after any change to the mods. */
DESMM_API int desmm_merge_apply(desmm_manager* m, desmm_progress_fn cb, void* user, const desmm_cancel* cancel, char** out_json);

/* Reads an archive's table of contents: its versions (variants), suggested folder name, kind. Extracts nothing. */
DESMM_API int desmm_analyze(desmm_manager* m, const char* archive_path, char** out_json);
/* Compatibility of an archive (file) or a mod folder: what Soulbrandt cannot load in it, why, the PT-BR message and the action
 * ("info" | "warn" | "convert" | "block"). See docs/compatibility.md. The same object is in desmm_analyze's "compat" member. */
DESMM_API int desmm_compat(desmm_manager* m, const char* archive_or_folder, char** out_json);
/* Builds the versions of a DeSPatcher package from the player's own game files and installs them as ordinary mods.
 * request_json: {"package":"C:\\x.zip","variant":"","name":"","enable":false,"replace":false,"game_usrdir":"","out_dir":""}
 * with "out_dir" it only builds there (a dry run) and installs nothing. */
DESMM_API int desmm_convert(desmm_manager* m, const char* request_json, desmm_progress_fn progress, void* user,
                            const desmm_cancel* cancel, char** out_json);

/* The manager's own small mods, made from the player's game files (docs/compatibility.md section 15).
 * desmm_recipes: [{"id","name","name_pt","summary","summary_pt","credit","credit_mod"}].
 * desmm_make_recipe request: {"id","enable","replace","out_dir"}; the result is an install outcome. */
DESMM_API int desmm_recipes(desmm_manager* m, char** out);
DESMM_API int desmm_make_recipe(desmm_manager* m, const char* request_json, desmm_progress_fn progress, void* user, const desmm_cancel* cancel, char** out);
/* request_json: {"archive":"C:\\x.zip","name":"","variant":0,"enable":false,"replace":false,
 *   "source":{"kind":"file"},"version":"","allow_incompatible":false}   ("variant" only when the archive has several) */
DESMM_API int desmm_install(desmm_manager* m, const char* request_json, desmm_progress_fn progress, void* user,
                            const desmm_cancel* cancel, char** out_json);
/* request_json: {"repo":"owner/name","tag":"","asset":"","name":"","variant":0,"enable":true,"replace":false,
 *   "allow_unverified":false}. HTTPS only; the asset's SHA-256 digest is verified. */
DESMM_API int desmm_install_github(desmm_manager* m, const char* request_json, desmm_progress_fn progress, void* user,
                                   const desmm_cancel* cancel, char** out_json);
DESMM_API int desmm_switch_variant(desmm_manager* m, const char* name, int variant, desmm_progress_fn progress, void* user,
                                   const desmm_cancel* cancel, char** out_json);
/* "Reinstall": the same version again, from the archive the manager kept, else from the same GitHub release. */
DESMM_API int desmm_reinstall(desmm_manager* m, const char* name, desmm_progress_fn progress, void* user,
                              const desmm_cancel* cancel, char** out_json);
DESMM_API int desmm_uninstall(desmm_manager* m, const char* name, desmm_progress_fn progress, void* user,
                              const desmm_cancel* cancel, char** out_json);
/* "Fix it": move a loose mod's files into the right folders. */
DESMM_API int desmm_fix(desmm_manager* m, const char* name, desmm_progress_fn progress, void* user,
                        const desmm_cancel* cancel, char** out_json);

DESMM_API int desmm_restore_list(desmm_manager* m, char** out_json);
DESMM_API int desmm_restore_create(desmm_manager* m, const char* label, desmm_progress_fn progress, void* user,
                                   const desmm_cancel* cancel, char** out_json);
DESMM_API int desmm_restore_apply(desmm_manager* m, const char* id, desmm_progress_fn progress, void* user,
                                  const desmm_cancel* cancel, char** out_json);
DESMM_API int desmm_begin_bisection(desmm_manager* m, desmm_progress_fn progress, void* user,
                                    const desmm_cancel* cancel, char** out_json);

/* patch_json: {"note":"","color":"","group":"","ignored_update_version":""} (only the given fields change) */
DESMM_API int desmm_set_meta(desmm_manager* m, const char* name, const char* patch_json, char** out_json);
DESMM_API int desmm_state(desmm_manager* m, char** out_json);
DESMM_API int desmm_check(desmm_manager* m, char** out_json);
DESMM_API int desmm_housekeeping(desmm_manager* m, char** out_json);

/* ---- The catalog, updates and collections (added in milestone 3; nothing above changed) ---------------------------------
 * The catalog only points at the authors' pages and files; downloads are HTTPS and checked with SHA-256. */

/* {"sources":[{"url":"https://...","enabled":true}]}; a url may also be a path to an index.json on this PC. */
DESMM_API int desmm_catalog_sources(desmm_manager* m, char** out_json);
/* sources_json: [{"url":"...","enabled":true}, ...]. http:// addresses are refused. */
DESMM_API int desmm_catalog_set_sources(desmm_manager* m, const char* sources_json, char** out_json);
/* Reads every catalog (the network when `network` is not 0, else the saved copies) and returns
 * {"entries":[...],"collections":[...],"sources":[{"url","ok","stale","entries","error"}],"warnings":[...]}. */
DESMM_API int desmm_catalog_refresh(desmm_manager* m, int network, desmm_progress_fn progress, void* user,
                                    const desmm_cancel* cancel, char** out_json);
/* request_json: {"id":"fog","variant":"","extras":["sky"],"options":{"fonts":"novas"},"tag":"","archive_variant":0,
 *   "enable":true,"replace":false,"allow_unverified":false,"with_requirements":true}. What the entry needs is installed
 * first, in the same operation and the same progress bar. A release the author published with no SHA-256 returns
 * DESMM_ERR_HASH_REQUIRED: ask the player, then call again with "allow_unverified":true. */
DESMM_API int desmm_install_catalog(desmm_manager* m, const char* request_json, desmm_progress_fn progress, void* user,
                                    const desmm_cancel* cancel, char** out_json);
/* {"updates":[{"name","source_kind","repo","installed_version","latest_version","update_available","ignored",
 *   "digest_missing","release_url","notes","error"}]}: one request per repository. */
DESMM_API int desmm_check_updates(desmm_manager* m, desmm_progress_fn progress, void* user, const desmm_cancel* cancel,
                                  char** out_json);
DESMM_API int desmm_update(desmm_manager* m, const char* name, int allow_unverified, desmm_progress_fn progress, void* user,
                           const desmm_cancel* cancel, char** out_json);
/* {"collection":{...},"file":"<text of the share file>","code":"DES-..." or "" when it does not fit} */
DESMM_API int desmm_collection_export(desmm_manager* m, const char* name, const char* author, char** out_json);
/* `text` is a share file's contents or a code. Returns what would be installed: per item
 * "install" | "present" | "differs" | "unknown" (no catalog entry: "homepage" tells where to look) | "unavailable". */
DESMM_API int desmm_collection_plan(desmm_manager* m, const char* text, char** out_json);
DESMM_API int desmm_collection_install(desmm_manager* m, const char* text, int allow_unverified, desmm_progress_fn progress,
                                       void* user, const desmm_cancel* cancel, char** out_json);

/* ---- Nexus Mods (milestone 4; nothing above changed) ----------------------------------------------------------------------
 * See docs/nexus.md. A personal key is checked with Nexus before it is kept, and is kept encrypted for the current Windows
 * user; it is never returned, logged or put in any JSON this API produces. */

/* {"signed_in":bool,"user_known":bool,"name":"","premium":bool,"supporter":bool,"sso_available":bool,
 *  "rate":{"hourly_limit":-1,"hourly_remaining":-1,"daily_limit":-1,"daily_remaining":-1}}. No network call. */
DESMM_API int desmm_nexus_status(desmm_manager* m, char** out_json);
/* Checks `key` with Nexus and, only if it is accepted, keeps it. DESMM_ERR_NEXUS_SIGN_IN when it is not. Returns the status. */
DESMM_API int desmm_nexus_sign_in(desmm_manager* m, const char* key, char** out_json);
/* Forgets the key and the saved answers. Returns the status. */
DESMM_API int desmm_nexus_sign_out(desmm_manager* m, char** out_json);
/* The nxm:// link of the website's "Mod Manager Download" button: installs that file (the same JSON as desmm_install_catalog).
 * DESMM_ERR_NEXUS_LINK_EXPIRED / DESMM_ERR_NEXUS_SIGN_IN with a hint when it cannot. */
DESMM_API int desmm_nexus_install_link(desmm_manager* m, const char* nxm_link, desmm_progress_fn progress, void* user,
                                       const desmm_cancel* cancel, char** out_json);
/* Like desmm_check_updates, and also asks Nexus about the mods installed from it (one request each, only when signed in). */
DESMM_API int desmm_check_updates_nexus(desmm_manager* m, desmm_progress_fn progress, void* user, const desmm_cancel* cancel,
                                        char** out_json);

/* What a Nexus mod needs, in install order (docs/requirements.md). `target` is a mod number, a mod page address or an
 * installed mod's folder name: {"mod_id":N,"steps":[...],"others":[...],"complete":bool,"cycle":bool}. NULL or "" checks
 * the installed mods instead, from stored data with no network call: {"mods":[{"folder","mod_id","missing":[...]}]}. */
DESMM_API int desmm_requirements(desmm_manager* m, const char* target, char** out_json);

#ifdef __cplusplus
}
#endif
#endif /* DESMM_DESMM_H */
