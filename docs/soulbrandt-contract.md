# What was checked against Soulbrandt (docs/143, section 2a)

Sources read for this: `docs/143-mods.md` of JonathanDC64/Soulbrandt (via `gh api`), and the behaviour of the game's
mods loading code (read only, nothing copied: its licence is not ours). The tests in `tests/` encode each rule.

## Confirmed as summarised

* Location `<data>\mods`; data = `%APPDATA%\DemonsSoulsRecomp\DemonsSouls`, `data\` beside the program with
  `portable.txt`, `DES_MODS_DIR` overrides.
* `load_order.txt`: UTF-8 with an optional BOM; `on|off <name>` in any case, spaces or a tab between; spaces inside a
  name kept, trailing spaces and tabs (and CR) dropped; `#` lines, blank lines and lines starting with any other word
  passed over; a name listed twice counts once at its first line; a name with no folder is passed over; unlisted
  folders after, A to Z, off; the higher line wins.
* The game rewrites the file through `.new` plus a rename and keeps only on/off lines (so none of our data lives there).
* The game reads mods only at start; its Mods window writes the order at every change.
* Look-only: `facegen font item menu movie msg mtd parts remo sfx shader sound`, textures, `param/drawparam/`, map
  `.flver`; everything else (including loose files beside the game's folders, `mod.toml`, `.json`, `.ini`) is gameplay.
* Skipped folders: names starting with Original, Backup, Vanilla, Uninstall, Unmodded.
* Needs attention: Fix it, No game files, Two versions, Changes the program (EBOOT.BIN), Locked files, Empty, Too many
  files (200,000).

## Details the summary did not have, now implemented

* **Textures are `.tpf`, `.tpf.dcx`, `.dds`, `.png`, anywhere**, and make a file look-only even in `chr` or `obj`.
* **Map files:** `map/mapstudio/*` is gameplay; any other `map/` file is gameplay unless its name contains `.flver`.
* **Note files are ignored anywhere**, also inside the game's folders, and so are `desktop.ini`, `Thumbs.db`,
  `.DS_Store` and `__MACOSX/`.
* **Files the game never opens are ignored** (they neither make a mod gameplay nor count): a file in a top folder the
  game does not have (`backup/...`, `Untouched/...`), and, when the disc's file list is known, a file at a path the game
  does not have whose name ends in a way none of the game's files does (`x.parambnd.dcx.bak`). A new file named as the
  game's files are still counts. A mod with nothing else is "No game files". The disc's file list comes from
  `setup/ready.txt` (read only) or `--game`; without it only the top-folder rule applies.
* **Content root search:** up to five folders deep; a `USRDIR` (below the top) wins at its depth, else the shallowest
  folder holding one of the game's folders; backup folders are not entered. Several candidates at the same depth is
  "Two versions". Where the game says Two versions the manager returns them as **variants**.
* **Locked** means an `.sdat` or `.edat` whose first four bytes are `NPD\0`.
* **EBOOT.BIN** counts only at the top of the content root.
* **"Fix it"** (the game's "Not in place"): loose files are matched to the disc's files by name, and by the folders they
  are in when two disc files share the name; a file the disc does not have, or one that fits two places, or two files
  for one place stop it and the card names the file. Moves stay inside the mod's folder.
* **"Rename its folder"** (a `|` in the name) is checked on every OS, though Windows cannot make such a folder.
* **The game lists every sub folder of `mods\`** as a mod, including `X.new` and `X.old`. (The earlier Python reference
  skipped those names; this core follows the game.)
* **Folder order:** the game sorts unlisted folders by path comparison; the manager sorts A to Z case-insensitively
  (ASCII), ties by bytes. Non-ASCII names may order differently from the game for unlisted folders only; once the manager
  writes the order, every folder is listed, so the game follows the file.
* **Version:** the latest release is v0.1.2, which has no mods support. `master` says `VERSION` 0.2.0. A build
  `0.2.0-...` counts as supporting mods (only the numeric core is compared). The version is read from
  `setup/release-info.txt` (`version=`) or the executable's version resource; `check` makes an older Soulbrandt an
  error.
* **Two data folders:** mods live under `%APPDATA%` (roaming) as above; Soulbrandt's setup folder (`ready.txt`, the
  game cache) is under `%LOCALAPPDATA%\DemonsSoulsRecomp` (or `setup-folder.txt`'s folder, or `data\setup-data` when
  portable). Only the second is read, and only to find the disc.

## A deliberate difference from the brief

The brief said to extract into `<mods>\<name>.new` and swap. Because the game lists every folder of `mods\` as a mod
(including `.new`), a staging folder there is visible to a player pressing Refresh, and a crash would leave a phantom
mod. Extraction goes to `<manager>\staging\` (same volume, so the swap is still an atomic rename) and nothing but mod
folders and `load_order.txt` is ever written in `mods\`.
