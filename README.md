# Demon's Souls Mod Manager

An external mod manager for **Soulbrandt 0.2.0 and later** (JonathanDC64's native PC port of Demon's Souls). It
installs, updates, removes, orders and turns mods on or off by changing Soulbrandt's mods folder, which is the whole
contract between a manager and the game.

**Status: milestone 2.** This repository holds the UI-less core, a C ABI, a command line tool and the desktop window
(`desmm-ui.exe`, RmlUi + SDL3). The catalog (GitHub and Nexus) is milestone 3. The same core is meant to be loadable
inside the game.

> **AI-assisted.** This project is built with AI assistance (Claude), directed and reviewed by its owner. No game data,
> fonts or extracted assets are in this repository; the tests use synthetic files only.

## What it does today

* Finds Soulbrandt and reads its version without running it; refuses to pretend a pre-0.2.0 build has mods.
* Lists mods in load order and tells which keep online play on (look only) and which make the game play offline
  (gameplay), using the same rules as the game, plus the "needs attention" cases and their plain reasons.
* Reads and writes `load_order.txt` exactly as the game does; queues changes while the game runs.
* Shows which mods change the same file and which one wins.
* Installs from a `.zip` with safe extraction, finds the content root, offers the versions of a mod that ships several,
  swaps atomically and never loses the older copy. Installs from GitHub Releases (HTTPS, SHA-256 verified).
* Uninstalls into a 7 day trash; keeps restore points before every change and can rebuild the mods folder to one.
* Everything through a stable C ABI with progress and cancel; nothing in it is global.

`.7z` and `.rar` are not supported yet (a clear error says so). Nexus Mods is an interface only: the application is
not registered, so nothing calls Nexus.

## Build

Windows, MSVC (Visual Studio 2019 or later with the C++ tools), CMake 3.25+ and Ninja (both ship with Visual Studio).

```
tools\build.bat debug test      # configure, build, run the unit tests
tools\build.bat release
```

Output is out of tree, under `C:\BoletariaWork\build\desmm` (change `binaryDir` in `CMakePresets.json`). Results:
`desmm.exe` (CLI), `desmm_abi.dll` (the C ABI), `desmm_capi.lib` and `desmm_core.lib` (static), `desmm_tests.exe`.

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
is Soulbrandt's real one: `%APPDATA%\DemonsSoulsRecomp\DemonsSouls\mods`.

## Documents

* [`docs/architecture.md`](docs/architecture.md): modules, the C ABI, the state layout, install and restore design.
* [`docs/soulbrandt-contract.md`](docs/soulbrandt-contract.md): what was checked against Soulbrandt's spec and where this
  differs from a first reading of it.
* [`include/desmm/desmm.h`](include/desmm/desmm.h): the C ABI, documented in the header.

## Licence

MIT (see `LICENSE`). Third party code and the code adapted from the BOLETARIA mod platform core are listed in
`THIRD_PARTY_NOTICES.md`. Soulbrandt's source was read to confirm the folder contract; none of it is copied here.
