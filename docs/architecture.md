# Architecture

Demon's Souls Mod Manager is an external mod manager for **Soulbrandt 0.2.0 and later**, the native PC port of
Demon's Souls by JonathanDC64. This repository holds the **core** (no UI, no global state), a **C ABI** over it, and a
**CLI** (`desmm.exe`). The desktop window (RmlUi + SDL3, `src/ui`, milestone 2) sits on the same facade, and the same core is meant to be
loadable inside the game itself.

```
 desmm-ui.exe      CLI desmm.exe            in-game window (later)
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
| Mods folder | `<data>\mods`. `data` = `data\` beside the program when `portable.txt` is there; else `%APPDATA%\DemonsSoulsRecomp\DemonsSouls` when an earlier version left anything there; else `%LOCALAPPDATA%\Soulbrandt` (0.2.1). `DES_MODS_DIR` or `--mods` overrides it. |
| One mod | one folder, named as the mod, laid out as below the disc's `PS3_GAME\USRDIR` (wrapper folders are found by the game and by us). |
| Order and on/off | `mods\load_order.txt`: `on|off <folder name>` lines, the first one first, the higher mod wins a file. Unlisted folders come after, A to Z, off. |
| When | The game reads the file at start. The manager changes it only while Soulbrandt is not running; otherwise the change is **queued** in `state.json` and applied the next time any call sees the game closed. |
| Online or offline | Decided from the files (`classify`), never from anything a mod says about itself. |
| Not ours | Nothing else may live in `mods\`. The game rewrites `load_order.txt` keeping only on/off lines. |

`desmm::classify_mod` implements the same rules as the game (look-only folders, textures anywhere, `param/drawparam`,
map `.flver`; notes and file-manager leftovers ignored; files the game never opens ignored; the content-root search
five folders deep with backup folders skipped; the "needs attention" cases Fix it, No game files, Two versions,
Fix it (changes the program), Changed program file, Locked files, Empty, Too many files, Rename its folder). `docs/soulbrandt-contract.md` lists, point
by point, what was checked against the spec and the game's behaviour.

## Modules (`src/core`, headers in `include/desmm`)

| Module | What it does |
|---|---|
| `locator` | Finds the program folder (option, `DESMM_PROGRAM`, a running `Soulbrandt.exe`, near this executable), its version without running it (`setup/release-info.txt`, else the exe's version resource), the data folder, the mods folder, the manager's own folder and the disc's `USRDIR` (via `setup/ready.txt`, read only). |
| `load_order` | Pure parse / resolve / format of `load_order.txt`, atomic write through `.new` plus rename, pure edits (enable, move). |
| `classify` | The classifier, the `GameIndex` (the disc's file list), "Fix it" planning and application; Soulbrandt 0.2.2's program / patch / plugin files and content features (`docs/soulbrandt-contract.md`). |
| `compat`, `despatcher` | What Soulbrandt cannot load in a package (DeSPatcher mods, installers, ReShade, saves, other regions, PS5), why, the PT-BR message and Convert / Block / Warn; and building a DeSPatcher mod from the player's own game files. `docs/compatibility.md`. |
| `profile` | Reads the me3 mod profile `mods\soulbrandt.me3` (a small TOML reader), works out its order, lists its natives with their status from the player's `plugins_allowed.txt` (read only). Never writes a profile or the allow list. While a profile is usable the manager refuses order / on-off changes (`ErrorCode::ProfileActive`). |
| `roots` | The content-root search over an abstract folder tree: used on disk and on a zip's listing (variants). |
| `conflicts` | File to providers to winner from the current order; per mod, files won and lost. |
| `zip_reader`, `archive_la` | Safe archive reading and extraction for `.zip` (miniz), `.7z` and `.rar` (libarchive) behind one class (see "Archive formats"). |
| `restore` | `HashCache`, restore points, trash. |
| `state` | `state.json`: per-mod records and the queued order. |
| `download`, `sources`, `http` | Resumable HTTPS download into the cache, SHA-256 verification, GitHub Releases resolver, the `IHttpClient` abstraction (WinHTTP implementation; GET and POST, response headers). |
| `nexus`, `nexus_platform`, `websocket_winhttp`, `manager_nexus` | Milestone 4 (below and `docs/nexus.md`): the Nexus API client, the DPAPI key store, nxm links, the nxm protocol registration and mailbox, the browser sign-in, the manager's Nexus calls. |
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

## Archive formats

`ZipArchive` (the name stayed; it is the manager's one archive reader) opens `.zip`, `.7z` and `.rar` by their first bytes, not by
their names, and everything above it (`analyze`, `install_archive`, variants, Nexus, collections, the generated translation pack)
is format blind. `.bmod` is a renamed zip.

* **Readers.** Zip stays on miniz (small, already vendored, fast, and its central directory gives exact per-entry sizes).
  `.7z` (LZMA, LZMA2, PPMd, BZip2, Deflate, Copy, BCJ/ARM/PPC/SPARC/IA64/RISC-V/Delta filters, solid) and `.rar` (RAR 4 and RAR 5)
  go through **libarchive 3.8.12** (BSD-2-Clause) built static from a pinned tree outside the repository, with zlib 1.3.2, liblzma
  (xz 5.8.4) and bzip2 1.0.8 for its codecs (`cmake/ArchivePins.cmake`, `cmake/ArchiveDeps.cmake`, our own reduced
  `cmake/archive/config.h`). Only the 7-Zip and RAR readers and the plumbing are compiled; libarchive's write-to-disk, tar, zip,
  cpio, iso and the other readers are not, and **libarchive never writes a file**: every file is written by our own code, below a
  folder we created, after its path was checked. The UnRAR library is not used (its licence forbids re-creating RAR). Without the
  pinned trees `DESMM_HAVE_LIBARCHIVE` is off and `.7z` / `.rar` are refused as "unsupported".
* **Same rules for every format** (`check_archive_path` and `NameAudit` are shared; `archive_la.cpp` applies them to libarchive's
  entries): no `..`, absolute, drive, UNC or backslash paths; no control characters or `: < > " | ? *`; no Windows device names, no
  trailing dot or space, name and path length caps; no names that differ only by case; no name used as both file and folder; no
  symbolic or hard links and no devices (a RAR or 7z link entry is refused by its type); entry count, archive size, per-entry and
  total size caps checked on the declared sizes **and** on the bytes actually written (an entry that holds more than it declares
  aborts); extraction never writes through or over an existing file; a name that does not decode to UTF-8 is refused.
* **Compression ratio.** A zip entry has its own compressed size, so the ratio is checked per entry. A solid `.7z` / `.rar` has no
  per-file compressed size, so the ratio is checked on the archive as a whole (declared total over the file's size, from 64 MB up)
  and again while extracting (bytes written over bytes read from the file).
* **Encrypted archives** (data or headers, zip, 7z, RAR 4, RAR 5) are refused with `archive.encrypted` ("O arquivo tem senha" in the
  window). **Multi-volume sets** are refused with `archive.multi_volume` (code 33): by name (`x.part1.rar`, `x.r00`, `x.7z.001`) and,
  for RAR, by the volume flag in the first header, so a renamed part is caught too. Nexus files with such names are marked
  "ainda não abre aqui" and cannot be ticked.
* **A RAR has no central directory**, so a download cut short would list fewer files and look fine. Every RAR writer ends the file
  with the end-of-archive block, so a RAR that lacks it in its last 512 bytes is refused as incomplete. A cut `.7z` fails by itself
  (the start header points at the end).
* **Table of contents first.** Opening reads only the headers (for a `.7z` nothing is decoded; for a solid RAR the reader decodes
  only as far as it must to reach the next header). The content-root search and the variants work on that listing exactly as for a
  zip; extraction reopens the file and writes only the chosen variant, stopping as soon as the last wanted file is out. The cached
  copy under `cache\archives\<sha256>.zip` keeps its odd `.zip` name for every format (the cache is by hash; the format is sniffed).
* **Memory.** One file is streamed through a 64 KB buffer to disk, but the decoders allocate what the author asked for: the LZMA /
  LZMA2 dictionary or PPMd model of a `.7z` (typically 8 to 64 MB; "ultra" can ask for 1.5 GB or more), the window of a RAR.
  `ZipLimits::max_decoder_memory` (default `min(512 MB, 25% of the physical RAM)`, `default_decoder_memory_cap()`) caps it: while
  listing, `archive_la.cpp` asks `desmm_7z_decoder_memory` (the largest folder: sum of its LZMA / LZMA2 / PPMd coders, read from the
  coder properties) and, for RAR 5, `desmm_rar5_window_memory`; above the cap the archive is refused before any data is decoded, with
  `archive.needs_memory` (code 34; the megabytes travel in `Diagnostic::subject`, the file name in `related`). libarchive does not
  expose coder properties, so `src/core/archive_probe_7z.c` and `archive_probe_rar5.c` `#include` libarchive's own reader sources
  unchanged (they replace those two files in the build) and append one read-only accessor each; they are written against the pinned
  3.8.12 tree, so a libarchive bump must re-check the struct names. RAR 5 windows are capped at 64 MB by libarchive itself, RAR 4
  windows are at most 4 MB; the RAR 3 PPMd model (up to 256 MB, announced only inside the data) is not covered by the cap.
* **Test archives.** No archive made by a proprietary tool is committed. `.7z` test archives are built at test time with libarchive's
  own writer (linked only into the tests and `desmm_art_dev`). libarchive cannot write RAR, so `tests/archive_fixtures.hpp` holds
  about 6 KB of tiny RAR and 7-Zip samples from **libarchive's own test suite** (BSD-2-Clause, `libarchive/test/*.uu`; the file
  names are in the header), generated reproducibly by `tools/gen_archive_fixtures.py` from the pinned tree.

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
SHA-256. The Nexus side is `NexusClient` (milestone 4, below): it publishes a size, not a checksum, so a Nexus download is
checked by size and its SHA-256 is recorded locally. Every Nexus request carries `Application-Name: Demons Souls Mod Manager`
and `Application-Version` (`nexus_headers()`).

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

Every public `Manager` call takes one mutex (threads of one process). Every call that **changes** something also takes
the cross-process lock `<manager>/manager.lock` (`ProcessLock`: an exclusive file handle on Windows, `flock` elsewhere;
released by the OS if the holder crashes) and re-reads `state.json` if another process changed it. A change waits up to
`ManagerOptions::lock_wait_ms` (30 s) for the other process, then fails with a plain message. Reads never wait; a read
that finds a queued order change to apply tries the lock once and leaves it for the next call if it is busy.

## The window (`src/ui`, `assets/`)

`desmm-ui.exe` is the desktop window: RmlUi 6.3 for layout and text, FreeType 2.14.3 for glyphs, SDL3 3.4.18 for the
window, input (keyboard, mouse, gamepads), file dialogs and the renderer. All three are built from pinned source trees
that live **outside** the repository (`DESMM_UI_DEPS_DIR`, default `C:\BoletariaWork\deps\ui`, pins in
`cmake/UiPins.cmake`, notices in `THIRD_PARTY_NOTICES.md`). Without them the core, CLI and tests still build.

```
 main.cpp        window, event loop, snapshot mode, settings file, dialogs, hit test
   |
 App (app.cpp)   state machine: actions, jobs, modals, focus, drag, timers      <- views.cpp builds RML from AppState
   |                \
   |                 MainQueue (UI thread)  <----  Worker (one thread, tasks in order)
   |
 Backend (model.hpp)   plain structs in, plain structs out; ONE interface, two implementations
   |-- CoreBackend  (backend_core.cpp)    desmm::Manager, linked directly (one process, one facade)
   |-- FixtureBackend (backend_fixture.cpp)  made-up example mods, for snapshots and tests
```

* **No RmlUi types in the views.** `views.cpp` turns `AppState` into RML strings (the same approach as the approved
  mockup, which renders each screen from a state object), so it is unit tested without a renderer. The window sets each
  string as the inner RML of a container (`#screen`, `#tray`, `#foot`, `#modal`...). Every visible text goes through the
  `Localizer` (`assets/lang/pt-BR.json`, `en.json`; PT-BR is the default); a test keeps both files in step and checks that
  every key used by the code exists.
* **The UI never blocks.** Anything that touches the disk or the network runs on the `Worker`; results come back through
  the `MainQueue` and are applied on the UI thread. Long operations (install, uninstall, variant switch, fix, restore,
  update) report `Progress` (one bar per operation, never going down) and take a cancel flag; the tray at the bottom and
  the row of the mod show them. A toggle or a reorder is applied to the list at once and confirmed by a refresh.
* **Idle costs nothing.** The loop waits in `SDL_WaitEvent` and repaints only after an event, a finished task, a toast
  timer, the 2.5 s "is the game running" check, the header cross-fade or the pulsing Play button.
* **Rendering.** `render_sdl.cpp` is an RmlUi render interface over any `SDL_Renderer` (Direct3D 11 on a normal PC, the
  software renderer as a fallback). It draws flat colours, borders, rounded corners and images, so the stylesheet
  (`assets/theme/mm.rcss`) has no gradients or shadows. The header art (`hero.cpp`, `hero_painter.cpp`) is drawn by SDL
  under the RmlUi layer.
* **Header art.** The 8 loading-screen paintings are the player's own and are never shipped. The window looks in
  `<data>\mods-manager\art` for `NN.png` and `logo.png`, bakes each painting on a background thread with the mockup's
  `bake()` math (dim, desaturate, stretch a blurred strip to the right edge, fade in from the left and out at the bottom)
  and cross-fades every 6 s. No art: the plain dark header with the text title. Extracting the paintings from the
  player's own game in C++ is a later task (no code for it exists yet; M2 only reads PNGs that are already there).
* **Navigation.** `nav.cpp` / `input.cpp` / `loc.cpp` come from the BOLETARIA front end (a spatial focus graph with modal
  traps, an input router with held-direction repeat and device tracking, string tables). Every clickable element carries
  `data-nav="<group>"`; after each rebuild the App collects their rectangles into the graph. Arrows / stick / D-pad move
  focus, Enter / A clicks, Esc / B closes a modal or goes back, PgUp / PgDn / LB / RB switch the tabs, R / Y toggles the
  focused mod, Home / End / LT / RT move it up or down. The focus ring is a class (`kb`) that appears with keyboard or
  controller input and disappears with the mouse.
* **Single instance.** A named mutex per user; a second launch brings the first window forward and exits. The UI and the
  CLI share one lock **file** (`<manager>\manager.lock`, `ProcessLock`, taken by every `Manager` call that changes
  something and dropped by the OS if the holder dies); a call waits up to 30 s for the other process, and `state.json` is
  re-read when another process changed it, so two copies never overwrite each other's records.
* **What the app remembers** (`%APPDATA%\DemonsSoulsModManager\settings.txt`, or `--settings` / `DESMM_SETTINGS`): the UI
  language, the Soulbrandt folder the player picked, and whether the first-run steps were done. Mod notes, colours and
  groups live in the core's `state.json`.

### Test hooks

```
desmm-ui.exe --snapshot out.png --screen <name> [--lang en] [--art DIR] [--size WxH] [--hero N] [--crop x,y,w,h --zoom N]
```

renders one screen from fixture data to a PNG and exits (a hidden window with the same SDL renderer, drawn to an
off-screen texture and read back; `DESMM_SNAPSHOT_RENDERER=software` forces the CPU renderer). Nothing real is read or
written and nothing is shown on screen. Screens: `setup`, `empty`, `found`, `firstdone`, `library`, `files`, `variants`,
`restore`, `install-progress`, `error`, `modal-uninstall`, `noart`, plus `open`, `modal-variants`, `modal-restore-new`,
`modal-restore-apply`, `report`, `notes`, `explore`, `setup-notfound`, `setup-old`, `drop`, `about`, `error-generic`.
`tools\snapshots.bat` renders them all into `C:\BoletariaWork\build\desmm\snapshots\`.

`--real --program DIR --data DIR` runs the same snapshot over the real core on test folders, and `--do act,act,...` runs
actions (the same strings a click sends, plus `testinstall|<zip>`, `key|<Key>`, `type|<text>`, `focus|<id>`, `dropat|<mod>|<index>`
and `testreport|<zip>`) before drawing. `tools\ui_e2e.py` uses this to check, on throw-away folders, that toggling,
reordering, installing (with a version choice), switching a version, uninstalling, restoring, notes, the report and the
"game is open, changes wait" rule do what they say on disk.

```
desmm-ui.exe --snapshot <dir>\x.png --screen <name> --input-script FILE [--shots DIR] [--shot-prefix P] [--pad xbox|ps5|ps4|ps3|generic] [--size WxH]
```

drives the screen with scripted input instead of drawing it once (the script language is described above
`run_input_script` in `src/ui/main.cpp`). Keyboard and mouse input are built as SDL events and go through `route_input`,
the same function the real window's event loop uses; controller input comes from an SDL virtual gamepad
(`SDL_AttachVirtualJoystick`) through SDL's own event queue, and controller events from any real pad are ignored. After
every line the frame is drawn off screen to a PNG and one JSON line records the focused element (id, label, rectangle,
whether it is inside the window, not clipped by a scrolling parent and not covered by anything drawn over it), the RmlUi
focus, the active device and prompt glyphs, and any dialog / clipboard request. In this mode a file or folder dialog is
only recorded (and answered by the script), the clipboard is never touched. `edges` records where each d-pad direction
leads from every focusable element; `targets` lists clickable elements smaller than 24x24 px. `tools\nav_e2e.py` turns
the UX coordinator's navigation test requests (T-01..T-10) into checks over these logs at several window sizes; known
bugs are expected failures with the bug's id. CTest runs it at the default size with the look-alike art
(`desmm_nav_e2e`).

## Updates (`desmm/updates.hpp`, `src/core/updates.cpp`, `src/ui/update_service.*`)

Two different things, told apart in the window: a newer **Soulbrandt** (we only say so; it updates itself when opened) and a
newer **Mod Manager** (which replaces itself). Both are looked for at start, in the background, and with the "Updates"
button. Offline, or any odd answer, is silence.

* Soulbrandt: the newest stable release tagged `v*` of `JonathanDC64/Soulbrandt`; other tags and pre-releases are ignored.
  `kSoulbrandtTested` is the one constant to raise after testing a newer version.
* Mod Manager: the newest stable release of `StarKillerChief/demons-souls-mod-manager` that carries `desmm-update.json`
  (`schema` 1, `version`, `file`, `size`, `sha256`, `notes.en`, `notes.pt-BR`) and is newer than the running one. Never a
  downgrade. HTTPS, GitHub hosts only (redirects included), the repository fixed in the build.
* **What the hash does and does not do.** The SHA-256 comes from the same release as the file: it catches a damaged or cut
  download. It does **not** protect against a hijacked account or release. Signing the program would.

Replacing the program: the package is downloaded, checked and unpacked under `<program>\.update`; a copy of the running
program (`updater.exe`, which works only from `<program>\.update` on that folder, never on a network path) waits for the window to close, copies the old files aside, renames the new ones over them (the
program's own `.exe` last), starts the new program and waits for it to say its window is up; if it does not within a minute,
the old files are put back and the old program is opened again. An interrupted swap is finished or undone at the next start.
Only files that are in the package are touched, and a package holding settings, the Nexus key, mods, `load_order.txt` or
`state.json` is refused. A folder that cannot be written is said so, with the release page; administrator rights are never
asked for. One known gap: if the power is lost while the updater waits for a new version that then cannot start at all,
nothing runs to undo it.

To make a release: `python tools/package_release.py --build <build>/Release --version 0.2 --notes notes.json --out <dir>`,
then publish both files as assets of the stable tag `v0.2` (and raise the version in `CMakeLists.txt` and `kAppVersion`
first). Checks: `tools/update_e2e.py` drives the real program on sandbox copies against a server on 127.0.0.1
(`--update-test-server`, accepted for loopback only); `tests/test_updates.cpp` covers the rest.

## Problem reports

The report carries the code of the current mod set (`desmm/report_set.hpp`): the name and code of a collection the player
installed or saved to a file while it still matches what is on (kept in `recent-collections.json` of the manager's folder,
not shown in Collections), else a code made for the report. It goes into the `.zip` and the prefilled issue unless the
player unticks it. The address is capped at 2000 characters; a longer list travels on the clipboard and in the `.zip`.
Nothing is sent by itself, and no local path or user name goes into the address.

## Tests

`tools\build.bat debug test` configures, builds and runs `desmm_tests` (about 260 tests, synthetic files only, in
`<build>\test-tmp`). They cover every load-order rule, the classifier cases, conflicts, malicious zips built byte by
byte, variants, the staged swap and swap failure (with a fault-injection seam in `ManagerOptions`), restore round
trips, queued changes while the game "runs", downloads against a mock HTTP client, the GitHub resolver and the C ABI.

## Milestone 3: catalog, updates, collections, header art

* `catalog` (index parsing and validation, accent-blind search, sources saved in `catalogs.json`, built-in PT-BR entry,
  last-good-copy cache), `version` (lenient comparison), `collection` (file and short code), `runner` (runs one thing: the PT-BR build tool,
  a program downloaded from a repository fixed in code; who is trusted and what is checked: `docs/safety.md`), `art` (DCX/TPF/DXT1/PNG and the lettering cleaner, pixel-identical to
  the launcher's Python; `tests/art_dev.cpp` + `tools/art_compare.py` compare every Pillow operation on synthetic images).
  Format: `docs/catalog-index.md`.
* `Manager`: `catalog_refresh`, `install_catalog` (requirements first, variants, extras, generated mods, one bar),
  `check_updates` (one request per repo), `update_mod`, `export_collection`, `plan_collection`, `install_collection`.
  `ModSource` gained `catalog`, `variant_id`, `extra`, `asset_pattern`, `options`. A release with no SHA-256 returns
  `HashRequired`; the UI asks, then repeats with `allow_unverified`. The C ABI got the matching calls (additions only).
* Generated mods: listed only by the built-in catalog; the pack must match GitHub's SHA-256 for the release file (never
  accepted unverified), is unpacked afresh under `mods-manager\generated` before every run, its Python builds a folder in the staging area, and that folder is swapped in like an extracted archive.
* UI: `views_catalog.cpp` / `app_catalog.cpp`; `Backend` gained the catalog calls; `FixtureBackend` reads the fixture index
  through the real parser. The first-run art extraction runs on the worker with a footer progress line.
  `--fake-net DIR --catalog FILE --game DIR` (with `--real`) serve releases and a stand-in build tool from a folder for
  `tools/ui_e2e.py`. Test and CLI programs never open modal dialogs (`desmm/no_dialogs.hpp`).

## Milestone 4: Nexus Mods

Facts, sources and what is unverified are in `docs/nexus.md`. The shape of the code:

```
 UI (app_nexus.cpp, views_catalog.cpp)        Backend::nexus_*  /  install_nexus  /  install_nexus_link
        |
 CoreBackend (backend_core_nexus.cpp)         maps the core's types to rows; never logs a key or a signed link
        |
 Manager (manager_nexus.cpp)                  nexus_status / sign_in / sign_out / search / mod / files / thumbnail
        |                                     install_nexus  install_nexus_link  link_nexus  check_updates(include_nexus)
 INexusSource -> NexusClient (nexus.cpp)      headers, rate limits, disk cache, v3 browsing, v1 files + download links
        |                \
 IKeyStore (DpapiKeyStore)  IHttpClient (WinHTTP; the tests' mock; the end-to-end check's folder-backed fake Nexus)
```

* **Browsing** uses v3 (`POST /v3/mods/search`, `GET /v3/games/demonssouls/mods/<id>`), which needs no key; **files, download
  links and the key check** use v1, which does. Game domain `demonssouls`.
* **Cache** `<manager>\cache\nexus\api\<hash>.json` (30 minutes) and `...\thumbs\<hash>.jpg|png` (30 days). A dead connection
  serves the saved copy and the window says so. The key is not part of any cache name or content.
* **Key** `<manager>\nexus.key`: the personal key, DPAPI-encrypted for the Windows user, written only after Nexus accepted it
  (`GET /v1/users/validate.json`). Signing out deletes it and the cache. `ManagerOptions::nexus_keys` swaps the store (tests).
* **Install** (`install_nexus`): the files list (sizes, update chain) -> refuse a file the manager cannot open (only the parts of
  split archives now) or a folder in the way before any download -> per file `download_link.json` -> `download_to_cache` with the announced size as the check (no checksum exists) ->
  the normal `install_unlocked` (restore point, staging, atomic swap). The main file lands in a folder named after the page,
  each optional file in `<mod> - <file title>` just above it. `ModSource` records `kind nexus`, the mod and file ids, the page
  (never the signed link), `catalog = "nexus-<mod id>"`, `variant_id` (main) or `extra` (optional) as the file id.
* **Free accounts**: the API answers 403 and the call returns `NexusNeedsWebsite`; the window offers the page. When the page has
  the "Mod Manager Download" button the program can be the `nxm://` handler (HKCU, only when the player asks, reversible;
  `NxmProtocol`), a second copy hands the link to the first through `NxmInbox` (files in `<settings folder>\nxm-inbox` plus a named
  event), and `install_nexus_link` installs that one file with the link's `key` and `expires`. A link the window is not
  waiting for is only installed after the player agrees (`preview_nexus_link`, `ModalKind::NxmConfirm`). The handler is
  registered as `"<exe>" --nxm-link "%1"`; a start with a link ignores every option (`ui/cmdline.cpp`), with the older
  registration too.
* **Updates**: `check_updates(include_nexus)` asks `files.json` once per installed Nexus mod and follows the author's update chain
  (`file_updates`), else takes a newer main file; the check at startup never asks Nexus, the "Check for updates" button does.
  `update_mod` reinstalls the newer file into the same folder (a restore point first).
* **Link by hand**: a mod installed from a downloaded file can be tied to its page (`link_nexus`, found by file name, then version,
  then main file) so it joins the update check. The file name `<name>-<mod id>-<version>-<time>.zip` pre-fills the page.
* **Collections** carry a Nexus mod as `nexus-<mod id>` with the file ids of its choice (the code also carries the name); the plan
  says `install` when signed in and `page` (with the mod's address) when not; a free-account mod in a collection is skipped with
  a note and the rest installs.
* **C ABI** additions: `desmm_nexus_status`, `desmm_nexus_sign_in`, `desmm_nexus_sign_out`, `desmm_nexus_install_link`,
  `desmm_check_updates_nexus`; error codes 49 to 52.
* **Window**: the Explore tab lists Nexus mods (cards with pictures, "Load more"), the side panel shows the files grouped as main
  (a choice) and optional (extras), the version, the size and what is checked; "Entrar no Nexus" (the key box and the nxm switch);
  GitHub catalogs are marked "Em breve" (the filter and the catalog list) but their code is intact. Pictures: the card's
  style names a cached file (`decorator: image(nxthumb-<file> cover)`) that `SdlRenderInterface::LoadTexture` finds in the thumbnail
  folder and decodes with `stb_image` (JPEG and PNG; SDL's own reader does PNG only).
* **Test hooks** (snapshot mode): `testnxm|nxm://...` hands the window a link; `--nxm-root` and `--inbox` / `--inbox-event` keep the
  registry and the mailbox away from the real ones (in a snapshot run the registry root defaults to a throw-away path).
