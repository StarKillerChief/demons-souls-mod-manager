# Architecture

Demon's Souls Mod Manager is an external mod manager for **Soulbrandt 0.2.0 and later**, the native PC port of
Demon's Souls by JonathanDC64. This repository holds the **core** (no UI, no global state), a **C ABI** over it, and a
**CLI** (`desmm.exe`). A RmlUi + SDL3 UI is built later on top of the ABI, and the same core is meant to be loadable
inside the game itself.

```
 UI (later)      CLI desmm.exe            in-game window (later)
      \               |                          /
       +-------- C ABI  include/desmm/desmm.h ---+       opaque handles, UTF-8, JSON results, progress callbacks
                       |
                desmm::Manager  (src/core/manager*.cpp)    one object, one lock, no globals
        ______________|_______________________________________________
       |          |            |          |          |         |      |
   locator   load_order    classify   conflicts   zip_reader  restore  download + sources
  (find       (the order   (online /   (who wins   (safe       (points,  (HTTPS, SHA-256,
   Soulbrandt) file)        offline,    which      extraction) trash)    GitHub; Nexus
                            problems)   file)                            interface only)
```

## The contract with Soulbrandt: the mods folder

Soulbrandt's `docs/143-mods.md` section 2a says the mods folder is the whole contract. The game does the overriding
itself (every file it opens is looked up in each enabled mod's folder, in order, before the original). The manager
therefore only changes folders and one text file:

| | |
|---|---|
| Mods folder | `<data>\mods`. `data` = `%APPDATA%\DemonsSoulsRecomp\DemonsSouls`, or `data\` beside the program when `portable.txt` is there. `DES_MODS_DIR` or `--mods` overrides it. |
| One mod | one folder, named as the mod, laid out as below the disc's `PS3_GAME\USRDIR` (wrapper folders are found by the game and by us). |
| Order and on/off | `mods\load_order.txt`: `on|off <folder name>` lines, the first one first, the higher mod wins a file. Unlisted folders come after, A to Z, off. |
| When | The game reads the file at start. The manager changes it only while Soulbrandt is not running; otherwise the change is **queued** in `state.json` and applied the next time any call sees the game closed. |
| Online or offline | Decided from the files (`classify`), never from anything a mod says about itself. |
| Not ours | Nothing else may live in `mods\`. The game rewrites `load_order.txt` keeping only on/off lines. |

`desmm::classify_mod` implements the same rules as the game (look-only folders, textures anywhere, `param/drawparam`,
map `.flver`; notes and file-manager leftovers ignored; files the game never opens ignored; the content-root search
five folders deep with backup folders skipped; the "needs attention" cases Fix it, No game files, Two versions,
Changes the program, Locked files, Empty, Too many files, Rename its folder). `docs/soulbrandt-contract.md` lists, point
by point, what was checked against the spec and the game's behaviour.

## Modules (`src/core`, headers in `include/desmm`)

| Module | What it does |
|---|---|
| `locator` | Finds the program folder (option, `DESMM_PROGRAM`, a running `Soulbrandt.exe`, near this executable), its version without running it (`setup/release-info.txt`, else the exe's version resource), the data folder, the mods folder, the manager's own folder and the disc's `USRDIR` (via `setup/ready.txt`, read only). |
| `load_order` | Pure parse / resolve / format of `load_order.txt`, atomic write through `.new` plus rename, pure edits (enable, move). |
| `classify` | The classifier, the `GameIndex` (the disc's file list), "Fix it" planning and application. |
| `roots` | The content-root search over an abstract folder tree: used on disk and on a zip's listing (variants). |
| `conflicts` | File to providers to winner from the current order; per mod, files won and lost. |
| `zip_reader` | Safe zip reading and extraction (below). `.7z` / `.rar` are recognised and refused with a clear "unsupported" error. |
| `restore` | `HashCache`, restore points, trash. |
| `state` | `state.json`: per-mod records and the queued order. |
| `download`, `sources`, `http` | Resumable HTTPS download into the cache, SHA-256 verification, GitHub Releases resolver, the Nexus interface stub, the `IHttpClient` abstraction (WinHTTP implementation). |
| `manager` | The facade tying all of it together; every change goes through here. |
| `manager_json` | JSON for every result (the ABI's output). |

Adapted from the BOLETARIA mod platform core (MIT, same author): `sha256`, the JSON reader, `http` / WinHTTP, the
safe-zip rules, the diagnostics model. Not brought over: the VFS overlay, plugin host and content-addressed store, since
Soulbrandt does the overriding itself.

## Install, update, variants, uninstall

```
install_archive(zip)
  1. read the zip's table of contents; find content root(s)         (nothing extracted yet)
       several roots at the same depth = "Two versions"  ->  return the variants to the caller; stop
  2. keep the archive in  <manager>\cache\archives\<sha256>.zip     (so variants can be switched offline)
  3. restore point of the mods folder as it is
  4. extract the chosen root into  <manager>\staging\<name>-<n>     (same volume as mods; NOT inside mods\)
       limits, no links, Windows name hazards, streaming size enforcement
  5. swap: old folder -> restore point (moved) ; staging -> mods\<name>   a failure puts the old folder back
  6. records (state.json) and the order (on for a catalog install, off for a file)
```

A failure at any step leaves the older copy untouched, removes the staging folder and drops the restore point if
nothing was moved. Staging lives beside the mods folder rather than inside it because the game lists every sub folder of
`mods\` as a mod (including `.new` and `.old` names), so a half-written folder there would show up in the player's list.
`check` warns about such leftovers a user or another tool made.

**Variants.** A zip holding the game's folders in several places at the same depth (`Option A\menu`, `Option B\menu`) is
the "Two versions" case. `analyze` / `install_archive` return the choices (label, file count, size, online or offline).
The caller installs one with `variant = N`; the archive stays in the cache and `switch_variant` re-extracts another
version later with no download. Loose archives (no game folders) lose single wrapper folders and then show up under
Needs attention ("Fix it" when the disc's files say where each file goes).

**Uninstall** moves the folder to `<manager>\trash\<name>-<YYYYMMDD-HHMMSS>`; trash older than 7 days is purged by
housekeeping (run after every change).

## Restore points

`<manager>\restore\<id>\` holds `meta.json` (label, reason, the folder list with tree hashes, the folders that
operation displaced), `load_order.txt` and `state.json` as they were, and `folders\<name>\` with the mod folders the
operation replaced, *moved* there rather than deleted (an uninstalled mod's folder is in the trash and the point
references it). Points are made automatically before install, update, uninstall, variant switch, fix and bisection, and
on demand with a name.

A point describes the mods folder *before* its operation. **Apply** finds every folder of the point by
`(name, tree hash)`: in the mods folder as it is, in the displaced folders of this or any later point, or in the trash.
That is what lets a chain of operations be walked back. Nothing is touched unless every folder is found. Restoring
first creates a point of the current state (returned as `undo_id`), so a restore can be undone.

Caps: 25 points and 30 days by default (oldest first; the newest is always kept). Pruning the oldest never hurts a
newer point, because a point only ever needs points that are as new or newer than itself.

**Limit:** only folders the manager moved are kept. A file the player edits by hand inside a mod folder, behind the
manager's back, is not stored anywhere; a restore that needs the old contents says so, names the mod and changes
nothing (`restore.source_missing`).

The tree hash is `SHA-256` over the sorted `(path, size, file hash)` list, independent of timestamps. A `HashCache`
(`hashcache.json`) remembers results by a signature of paths, sizes and modification times, so a folder that did not
change is not read again.

## Manager state: `<data>\mods-manager`

```
mods-manager\
  state.json          our records (written through state.json.tmp + rename)
  hashcache.json      tree hashes by folder signature (safe to delete)
  cache\archives\     <sha256>.zip   verified downloads and archives of file installs
  cache\partial\      <sha256(url)>.part   unfinished downloads (resumed with Range)
  restore\<id>\       restore points (see above)
  trash\              uninstalled mods, 7 days
  staging\            extraction in progress; emptied after every operation
```

When the mods folder is overridden (`--mods`, `DES_MODS_DIR`) and no `--data` is given, the manager's folder is
`<mods folder>\..\mods-manager`, so test folders never touch the real `%APPDATA%`.

`state.json` (schema 1): per mod name: `source {kind: file|github|nexus|unknown, url, repo, tag, asset, nexus_*}`,
`version`, `variant` and `variants`, `archive_sha256`, `note`, `color`, `group`, `ignored_update_version`,
`installed_at`; plus `pending_order` (a queued order change). A hand-placed mod has no record and is shown as source
`unknown` ("adopted"); a record appears when the manager first changes something about it. A damaged `state.json` is
never overwritten: `open` fails with `state_corrupt` and the file stays as it was.

## Downloads and sources

HTTPS only (`validate_url` rejects everything else, including credentials in the URL), SHA-256 verified before anything
is installed, resumable, cached by content. A source with no digest is refused unless the caller says
`allow_unverified`. The GitHub resolver (`IReleaseResolver`) uses the Releases API: the asset's `digest` field is the
SHA-256. The Nexus side (`INexusSource`) is an interface with a stand-in that always answers "not available"; no Nexus
call exists anywhere in the code. When the application is registered, every request must carry
`Application-Name: Demons Souls Mod Manager` and `Application-Version` (`nexus_headers()`).

All network access is through `IHttpClient`; the tests use a mock and never touch the network.

## The C ABI (`include/desmm/desmm.h`)

* Opaque `desmm_manager*` and `desmm_cancel*`; no globals, several managers may coexist.
* Strings are UTF-8. Every data-returning call takes `char** out_json`, always fills it, and the caller frees it with
  `desmm_free`.
* The return value is `0` or the error's `code_number` (stable, in `desmm.h`). Errors are
  `{"error":{"code","code_number","subject","message","hint","related"}}`: `message` is plain language, `hint` names the
  fix to offer as a button. `9` (`DESMM_NEEDS_VARIANT`) is returned by the install calls when the archive holds several
  versions; the JSON is then the normal install result with `"status":"needs_variant"`.
* Long calls (`install`, `install_github`, `switch_variant`, `uninstall`, `fix`, `restore_*`) take a progress callback
  `(step, percent 0..100, done, total, item, user)` and a cancel token. Steps: `resolve`, `download`, `verify`,
  `snapshot`, `extract`, `swap`, `restore`, `finish`. The percent is one bar for the whole operation and never goes
  down. A call blocks; run it on a worker thread; `desmm_cancel_request` is safe from any thread.
* No exception crosses the boundary. JSON field names are stable: fields are only ever added.
* `DESMM_ABI_VERSION` changes only on an incompatible change. `desmm_abi.dll` (shared) and `desmm_capi.lib` (static) are
  both built from the same source.

## CLI

`desmm [--mods DIR] [--data DIR] [--program DIR] [--game DIR] [--json] [--no-env] <command>`; commands: `where`, `list`,
`order`, `enable`, `disable`, `move`, `analyze`, `install`, `install-github`, `switch`, `uninstall`, `fix`,
`conflicts`, `restore list|create|apply`, `check`, `apply-pending`, `meta`, `housekeeping`. Each is one ABI call; `--json`
prints that call's JSON. Exit code: 0, the ABI code on failure (9 when a variant must be chosen), 1 when `check` finds
an error, 2 for a usage error.

## Threading and processes

Every public `Manager` call takes one mutex. Two *processes* (say the UI and the CLI) are not coordinated yet; see
the open questions in the milestone report.

## Tests

`tools\build.bat debug test` configures, builds and runs `desmm_tests` (about 130 tests, synthetic files only, in
`<build>\test-tmp`). They cover every load-order rule, the classifier cases, conflicts, malicious zips built byte by
byte, variants, the staged swap and swap failure (with a fault-injection seam in `ManagerOptions`), restore round
trips, queued changes while the game "runs", downloads against a mock HTTP client, the GitHub resolver and the C ABI.
