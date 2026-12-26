# Safety of mods and of the manager

What is checked, where, and what no check can do.

## What a mod may write

Every install, update, collection item, conversion, combined-texture build, "Fix it" and restore goes through one check
(`check_mod_write`, `include/desmm/write_plan.hpp`), whatever the source (Nexus, GitHub, a file):

* the folder name is an ordinary Windows name (no device name, trailing dot or space, or 8.3 short form);
* the folder in the mods folder is not a link or junction, and does not take the place of the manager's data, Soulbrandt,
  the game or the saves;
* what was unpacked or built is read again on disk before anything changes: plain files and folders only, ordinary names,
  no links, no `:` (alternate data streams).

Archives are also refused while they are read (`zip_reader.hpp`): absolute, drive and network paths, `..`, backslashes,
links, bombs and size limits. Nothing a mod brings is ever run.

## What a mod's files are

After unpacking and before anything enters the mods folder (and, for a mod built on the PC, before the build tool of its pack runs), `check_mod_files` (`include/desmm/file_safety.hpp`) reads every file:

* a Windows (PE) or PC Linux (ELF) program under another name, such as a "texture" that is an `.exe`, is refused;
* every file is shown whole to the antivirus of the PC through Windows' own interface (AMSI: Defender, Kaspersky, ...). A reported file means
  nothing is installed and the manager's copy of the download is deleted. This program sends nothing anywhere; what the antivirus itself does
  is up to its own settings. With no antivirus on the PC, the mod is installed without this check and the window says so; with one that does not answer about a file, it is not.

It lowers the risk and does not prove a file harmless. Mods from GitHub are also limited to our own list
(`catalog/README.md`), where somebody else's mod is one version we examined: its release and the SHA-256 of its file are written there, and any other
file is refused, also when putting an installed mod back. Only our own account's new releases enter without that.

## The one thing that is run: the translation builder

The built-in PT-BR entry is different from every other mod. It downloads a pack from one repository fixed in the code
(`StarKillerChief/demons-souls-pt-br`), and **runs a program from that pack**: its own `python\python.exe` with
`install_ptbr.py`, with the player's rights. It reads the player's game folder, builds the mod folder, and, when the
Soulbrandt folder is known, writes the movie subtitles there, outside the mods folder.

So whoever can publish a release in that repository is trusted like whoever publishes the Mod Manager itself. What is
checked:

* only the catalog built into the program may list such an entry; one in any other catalog is ignored;
* the pack is used only if it matches the SHA-256 GitHub reports for that release file (there is no "install anyway"),
  and it is unpacked afresh from that verified file before every run.

That checksum comes from the same release as the file: it catches damage and changes on this PC or on the way, **not** a
hijacked account or release. No hash per version is pinned in the program, on purpose: the translation is released on its
own schedule, and a pin would stop every new translation release until a new Mod Manager was published. Signing the pack
with a key the program carries would give that protection without the pin; it is not done yet.

## Downloads

A catalogue or GitHub file without a SHA-256 is installed only after the player confirms it. A file whose SHA-256 differs is
refused. Nexus gives no SHA-256: the size is checked. Every download is cut while it streams when it passes the announced
size, or 8 GiB when no size is announced. The GitHub checksum is the one GitHub reports for the release's file
now; catalogue entries do not pin their own.

## Links from the browser

Any web page can ask Windows to open an `nxm://` link, so the program treats it as outside text:

* a start that carries a link takes nothing else from its command line (no option can ride along), and a link with a quote
  or a control character is dropped;
* a link installs without a question only when it is the file the program is waiting for (the player pressed Install and
  the Nexus page answered). Any other link shows the mod's name and file, says when it replaces an installed mod, and
  starts on "Cancel".

The updater (`--apply-update`) runs only as `<program>\.update\updater.exe` and only on that program folder, never on a
network path (a program installed on a network path is told it cannot update itself).

## The programs themselves

DLLs come from System32 and the program's own folder only (`restrict_dll_search`); static imports from System32 only
(`/DEPENDENTLOADFLAG:0x800`). A test fails when the sources name a new network host.

## Malformed input

`tests/test_fuzz.cpp` feeds mutated and oversized input to the archive listing, DCX, TPF, script archive, patch, JSON,
collection code, copy list, `nxm` link, Nexus reply and compatibility-text readers, with a fixed seed.

## Limits

No check proves a file harmless: a game data file made to attack the game's own loader is not something the manager can see.
Plugins (.dll) run with the player's rights. Malware already running as the same Windows user can read and change what the
player can. Open source lets others build changed copies: only the project's own GitHub page is official.
