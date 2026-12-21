# Demon's Souls Mod Manager

An external mod manager for **Soulbrandt 0.2.0 and later** (the rules of 0.2.2 are followed) (JonathanDC64's native PC port of Demon's Souls). It
installs, updates, removes, orders and turns mods on or off by changing Soulbrandt's mods folder, which is the whole
contract between a manager and the game.

**Status: milestone 4.** This repository holds the UI-less core, a C ABI, a command line tool and the desktop window
(`desmm-ui.exe`, RmlUi + SDL3). The catalog, updates, collections and the header art from the player's own game are in (milestone 3). Nexus Mods is in
as a **testing build** (milestone 4): Explore lists Demon's Souls mods from Nexus, the player signs in with a personal key, Premium
accounts install with one click and free accounts use the website's download link (see `docs/nexus.md`). GitHub catalogs are
kept in the code but shown as "Em breve". The same core is meant to be loadable inside the game.

> **AI-assisted.** This project is built with AI assistance (Claude), directed and reviewed by its owner. No game data,
> fonts or extracted assets are in this repository; the tests use synthetic files only.

## What it does today

* Finds Soulbrandt and reads its version without running it; refuses to pretend a pre-0.2.0 build has mods.
* Lists mods in load order and tells which keep online play on (look only) and which make the game play offline
  (gameplay), using the same rules as the game, plus the "needs attention" cases and their plain reasons.
* Reads and writes `load_order.txt` exactly as the game does; queues changes while the game runs.
* Follows Soulbrandt 0.2.2's mods: changed programs and patch files (the game's own Fix it reads them), native plugins
  (labelled; the manager never allows one), open-format music, voices and movies, new worlds, shared param and text files
  that the game combines, and the me3 mod profile `mods\soulbrandt.me3` (when the game uses it, the manager shows it and
  refuses changes that would do nothing). See `docs/soulbrandt-contract.md`.
* Shows which mods change the same file and which one wins.
* Installs from a `.zip`, `.7z` or `.rar` (RAR 4 and 5) with the same safe extraction for every format, finds the content root,
  offers the versions of a mod that ships several, swaps atomically and never loses the older copy. Installs from GitHub
  Releases (HTTPS, SHA-256 verified). Password-protected archives and the parts of split archives (`.part1.rar`, `.7z.001`) are
  refused with a plain message.
* Uninstalls into a 7 day trash; keeps restore points before every change and can rebuild the mods folder to one.
* Everything through a stable C ABI with progress and cancel; nothing in it is global.

* Nexus Mods (testing build): browse and search with pictures, a mod's files grouped as main and optional, one-click install for
  Premium, the `nxm://` link for free accounts (the handler is registered only when the player asks, for this Windows user
  only), updates through the author's update chain, linking a hand-downloaded mod to its page. The key is the player's own
  personal key, kept DPAPI-encrypted; the application is **not registered with Nexus yet**, which is why this is a testing build.

Every place that takes a zip takes a `.7z` or `.rar` too: Install from file, drag and drop, Nexus Premium installs, `nxm://` links,
the "download on the page, then install from file" path and collections. Only the parts of split archives are marked as not
openable yet (see `docs/architecture.md`, "Archive formats").

## Build

Windows, MSVC (Visual Studio 2019 or later with the C++ tools), CMake 3.25+ and Ninja (both ship with Visual Studio).

```
tools\build.bat debug test      # configure, build, run the unit tests
tools\build.bat release
```

Output is out of tree, under `C:\BoletariaWork\build\desmm` (change `binaryDir` in `CMakePresets.json`). Results:
`desmm-ui.exe` (the window), `desmm.exe` (CLI), `desmm_abi.dll` (the C ABI), `desmm_capi.lib` and `desmm_core.lib`
(static), `desmm_tests.exe`.

`.7z` / `.rar` reading needs four more pinned source trees (libarchive 3.8.11, zlib 1.3.2, xz 5.8.4, bzip2 1.0.8), cloned outside the
repository into `C:\BoletariaWork\deps\archive` (`DESMM_ARCHIVE_DEPS_DIR`; exact tags and commits in `cmake/ArchivePins.cmake`).
Without them the build still works and refuses `.7z` / `.rar` with a clear message (CMake warns).

The window needs the pinned UI sources (RmlUi 6.3, FreeType 2.14.3, SDL3 3.4.18), cloned **outside** the repository into
`C:\BoletariaWork\deps\ui` (`DESMM_UI_DEPS_DIR`; exact tags and commits in `cmake/UiPins.cmake`). Without them
everything else still builds. To look at every screen without the game or any data:

```
tools\snapshots.bat release          # PNGs of every screen (add "en" for English) in ...\build\desmm\snapshots
python tools\ui_e2e.py release       # drives the window over the real core on throw-away folders, checks the disk
python tools\nav_e2e.py              # controller / keyboard / mouse navigation checks (scripted input, a picture per step), at 100/125/150 % Windows scale too (sizes like 1920x1080@1.5)
python tools\crop_sheet.py <exe> <outdir>   # how mod pictures of other shapes (16:9, 4:3, tall, tiny ...) are cropped (own test pictures)
```

The header paintings are the player's own and are never in this repository: put test copies in a folder of your own and
set `DESMM_SNAPSHOT_ART` to see them in the snapshots.

## Try it (on a scratch folder, never on a real install)

```
desmm --mods D:\scratch\mods where
desmm --mods D:\scratch\mods install "HD Menu.zip"
desmm --mods D:\scratch\mods enable "HD Menu"
desmm --mods D:\scratch\mods list
desmm --mods D:\scratch\mods conflicts
desmm --mods D:\scratch\mods restore list
desmm --help
```

With `--mods` (or `DES_MODS_DIR`) the manager's own files go in `D:\scratch\mods-manager`. Without it, the mods folder
is Soulbrandt's real one: `%LOCALAPPDATA%\Soulbrandt\mods` (0.2.1), or
`%APPDATA%\DemonsSoulsRecomp\DemonsSouls\mods` when an earlier version left its settings there.

## Documents

* [`docs/architecture.md`](docs/architecture.md): modules, the C ABI, the state layout, install and restore design.
* [`docs/soulbrandt-contract.md`](docs/soulbrandt-contract.md): what was checked against Soulbrandt's spec and where this
  differs from a first reading of it.
* [`include/desmm/desmm.h`](include/desmm/desmm.h): the C ABI, documented in the header.

## Licence

MIT (see `LICENSE`). Third party code and the code adapted from the BOLETARIA mod platform core are listed in
`THIRD_PARTY_NOTICES.md`. Soulbrandt's source was read to confirm the folder contract; none of it is copied here.

The window's font is **Old Standard TT** (SIL Open Font License 1.1), taken from the google/fonts repository; its source and
checksums are in `assets/fonts/SOURCE.txt`, and the licence text sits next to the files in `assets/fonts/`.
