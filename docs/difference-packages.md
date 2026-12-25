# Difference packages

A way to share a change to game files without the game files: the package carries what the author changed, and the manager
builds the mod from the player's own copy. Nothing is published with it yet and the catalogue has no such entry.
Code: `include/desmm/delta.hpp`, `src/core/delta.cpp`.

## The package

A `.zip` with, at its root:

* `desmm-difference.json`
* `delta/NNN.bin`, one per file

```json
{
  "format": "desmm-difference",
  "format_version": 1,
  "name": "Mod name", "author": "Who made the change", "version": "1.0",
  "link": "https://www.nexusmods.com/demonssouls/mods/0",
  "credit": "Free text",
  "files": [
    { "path": "menu/menu.tpf.dcx", "source_sha256": "...", "result_sha256": "...", "result_size": 9881184,
      "wrap": "dcx", "patch": "delta/000.bin" }
  ]
}
```

* `path`: below USRDIR and below the mod's folder. Only game folders, ordinary names.
* `source_sha256`: of the player's file as it is on disk. Any other file is refused; nothing is guessed.
* `result_sha256`, `result_size`: of the result before it is packed.
* `wrap`: `dcx` packs the result as DCX EDGE; `none` writes it as it is.

`delta/NNN.bin` is the bytes `DSD1`, then operations; numbers are 32 bit big endian:

* `0`, offset, length: copy from the player's file (unpacked, if it is DCX).
* `1`, length, bytes: the author's data.

Every copy is checked against the source and the output may not pass `result_size`. At most 2000 files, 512 MB per file.

## Why results are packed again

The game opens a `.dcx` file by its name and unpacks it with its own code, and Soulbrandt does not convert files for it. The
disc's `.dcx` files that mods replace are DCX EDGE, as are the ones in mods 51, 137 and 113. So a `.dcx` result is written as
DCX EDGE; an unpacked file (`.tpf`, `.parambnd`) is written unpacked. The bytes differ from the author's file (another
compressor); the content after unpacking is the same. Not yet confirmed in game.

## Making one

    desmm make-difference <mod folder> <out.zip> --game <game folder> --name "Name" --author "..." --link "..."

The mod folder is laid out like USRDIR. A file the game does not have is refused. Files equal to the game's and files at the
folder's root (readme, preview) are left out.

The tool reports how many of the carried bytes also stand in the game's file (runs of 16 bytes at any position). Read it
before sharing: a high share means the package carries game content. A low one does not prove the opposite (re-drawn or
re-compressed game art shares no bytes), and it does not settle whether the author allows sharing.

| Mod | Files | Built | Package | Carried bytes also in the game's file |
|---|---|---|---|---|
| 51 (soul values) | 2 | 19.8 MB | 476 KB | 0.95% |
| 137 | 4 | 7.8 MB | 256 KB | 0.08% |
| 113 (roll) | 1 | 2.1 MB | 477 KB | 7.67% |

All 7 files built from these packages have the same content, after unpacking, as the mods' own.

## Installing

The normal Install path recognises the package (`compat` finding `difference`). The folder gets `BUILT-LOCALLY.txt` with the
author, version, link and credit, and counts as built on this PC.

## Protected files (`.sdat`)

The disc holds each script twice: `script/m02.luabnd.dcx.sdat` in the console's protected form and `script/m02.luabnd.dcx`
open, with the same content. The manager never opens the protected one. A package that changes the `.sdat` reads the open
copy beside it and writes the result under the `.sdat` name, which is the one the game loads. A copy of the game without
the open files cannot build the mod: the install stops with "made for another copy of the game" and changes nothing.
