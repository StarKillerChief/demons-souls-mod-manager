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

## Downloads

A catalogue or GitHub file without a SHA-256 is installed only after the player confirms it. A file whose SHA-256 differs is
refused. Nexus gives no SHA-256: the size is checked. The GitHub checksum is the one GitHub reports for the release's file
now; catalogue entries do not pin their own.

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
