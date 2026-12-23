# What was checked against Soulbrandt (docs/143, section 2a; 0.2.2 in the last part)

Sources read for this: `docs/143-mods.md` of JonathanDC64/Soulbrandt (via `gh api`), and the behaviour of the game's
mods loading code (read only, nothing copied: its licence is not ours). The tests in `tests/` encode each rule.
The sections up to "A deliberate difference" are 0.2.1; **"Soulbrandt 0.2.2" below replaces the old EBOOT rule and the
"Not in 0.2.1" note**. Section numbers ("docs/143 4g") are those of the Soulbrandt document that covers 0.2.2.

## Confirmed as summarised

* Location `<data>\mods`; data = `data\` beside the program with `portable.txt`; else
  `%APPDATA%\DemonsSoulsRecomp\DemonsSouls` when an earlier version left anything there; else the one data folder
  `%LOCALAPPDATA%\Soulbrandt` (0.2.1, Soulbrandt docs/164 and `port/ui/src/setup_folder.hpp`'s `settings_folder`).
  `DES_MODS_DIR` overrides.
* `load_order.txt`: UTF-8 with an optional BOM; `on|off <name>` in any case, spaces or a tab between; spaces inside a
  name kept, trailing spaces and tabs (and CR) dropped; `#` lines, blank lines and lines starting with any other word
  passed over; a name listed twice counts once at its first line; a name with no folder is passed over; unlisted
  folders after, A to Z, off; the higher line wins.
* The game rewrites the file through `.new` plus a rename and keeps only on/off lines (so none of our data lives there).
* The game reads mods only at start; its Mods window writes the order at every change.
* Look-only: `facegen font item menu movie msg mtd parts remo sfx shader sound`, textures, `param/drawparam/`, map
  `.flver`; everything else (including loose files beside the game's folders, `mod.toml`, `.json`, `.ini`) is gameplay.
* Skipped folders: names starting with Original, Backup, Vanilla, Uninstall, Unmodded.
* Needs attention: Fix it, No game files, Two versions, Fix it (changes the program) and Changed program file (0.2.2,
  below), Locked files, Empty, Too many files (200,000).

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
* ~~**EBOOT.BIN** counts only at the top of the content root.~~ Replaced in 0.2.2: see "Changed programs" below.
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
* **Setup's folder** (`ready.txt`, the game cache), as `setup_shared_folder` and `find_folders` find it: the earlier
  versions' `%LOCALAPPDATA%\DemonsSoulsRecomp` when setup's work (`setup/ready.txt`, `setup/journal.json`) or
  `setup-folder.txt` is in it, else `%LOCALAPPDATA%\Soulbrandt\setup-data`; `data\setup-data` when portable (a
  portable install that chose nothing and was built in the shared folder keeps using it); then the folder that
  `setup-folder.txt` names. It is read only, and only to find the disc.
* **0.2.2** added a mod profile, native plugins, changed programs and the open formats: the section below.

## A deliberate difference from the brief

The brief said to extract into `<mods>\<name>.new` and swap. Because the game lists every folder of `mods\` as a mod
(including `.new`), a staging folder there is visible to a player pressing Refresh, and a crash would leave a phantom
mod. Extraction goes to `<manager>\staging\` (same volume, so the swap is still an atomic rename) and nothing but mod
folders and `load_order.txt` is ever written in `mods\`.

# Soulbrandt 0.2.2 (docs/143 sections 2c, 3, 4a-4g, 8)

Each rule says where it comes from. "(inferred)" marks what the document does not say and the manager decided.

## Changed programs and program patches (4c, 4g)

* **What counts** (4g): `EBOOT.BIN`, `EBOOT.ELF`, `EBOOT.SELF`, or a name ending in `.xdelta`, `.xdelta3`, `.vcdiff`,
  `.bsdiff`, `.bsdiff4`, `.bsdiff40`, `.bsdiff43`, **at the top of the mod's folder or one folder down**. One per mod; if
  there are several the shallowest (then the first by name) is shown (inferred). A file with such a name inside one of the
  game's own folders (`menu/EBOOT.BIN`) is just a file there (inferred: setup would not look there).
* **An EBOOT.BIN deeper than that** (for instance `PS3_GAME\USRDIR\EBOOT.BIN` in a mod that ships the disc's layout) is
  not read by setup (4g says top or one folder down). It is not a problem: it is an unused file beside the game's folders
  (still counted, as gameplay, by 4's rule for loose files) and the card says "program_unread" (inferred reading of 4g).
* **Patch files** (4c): `patch.yml` or a name ending `_patch.yml`, at the top of the mod's folder or beside its game folders
  (the top of the content root). They are not the game's files: not counted, not in the conflict view. A mod of only a patch
  file is valid (4c: "A mod can be only a patch file"); a mod of loose files with a patch file still gets Fix it.
* **Online:** a mod with a patch file, or a changed program, is **gameplay** (4c: "counts as a gameplay mod ... even when none
  of its patches turns out to apply"; 4g). The one exception in 4g, a patch file left with no rows, is not detected: the
  format of `soulbrandt_eboot_patch.yml` is the game's and is not parsed here, so the manager stays on the safe side
  (gameplay) (inferred).
* **Fix it for a program is the game's**, not the manager's (4g: "pressing it runs setup's eboot-mods step"; setup is the game's
  own tool, which the manager never runs). So the card says "Fix it (changes the program)" (code `program`) with advice to
  press Fix it in Soulbrandt's Mods window; the manager has no Fix it button for it (`can_fix` stays loose-files only).
  It is unusable until then, as in the game's table (Needs attention).
* **After Fix it** the game writes `soulbrandt_eboot_patch.yml` (usable: "Has patches for the game's program") or
  `soulbrandt_eboot_problem.txt` (card "Changed program file", code `program_failed`, with the game's reason, the first
  lines of that file, shown to the player). Both are at the top of the mod's folder. If both exist the patch file wins
  (inferred: a stale problem file after a later successful Fix it must not hide a working mod).
* **Derived files and updates (decision).** `soulbrandt_eboot_patch.yml` and `soulbrandt_eboot_problem.txt` are the game's,
  derived from the mod's program file (4g: "A new version of the file makes the card show Fix it again": its first lines
  name the mod's file and checksum). The manager therefore never copies them from the old folder into a new one: an update
  or reinstall replaces the whole folder (as always), the derived files go with the old version, and the new version shows
  "Fix it (changes the program)" until the game reads it. A rollback or restore point puts the old folder back, derived
  files included, which is consistent with the old program. The manager never writes either file. (Carrying the patch over
  when the program file's bytes did not change would save one click but needs the checksum format, which is not documented.)
* **Archives:** an archive of only a patch file, a changed program or a plugin is analysed as a mod (not "loose files");
  these files count as gameplay for the variant's online label and are not counted among its game files.

## The mod profile (2c)

* **File:** `<mods>\soulbrandt.me3`, or the file `DES_MODS_PROFILE` names (read only when the manager's environment has it and
  the file exists; the manager does not set it).
* **When usable it replaces `load_order.txt`** (2c: "load_order.txt is not read (and not changed)"). The manager reads the
  profile with a small TOML reader (comments; bare, quoted and dotted keys; basic and literal strings; booleans; integers;
  arrays over several lines; inline tables; `[table]`, `[[array of tables]]`; not multi-line strings, floats, dates), checks
  the same "not used" reasons as the game (not UTF-8, not TOML, another `profileVersion`, only other games in `[[supports]]`,
  a package without a path, a non-optional `load_after`/`load_before` naming a package that is not there, a circle), drops
  packages whose folder is missing before the order is worked out, and accepts `[[package]]`, `[[native]]` and `source`.
* **Order:** me3's file order moved by `load_after`/`load_before`; the manager does it as a stable topological sort, taking
  the earliest package in file order that is free (inferred from 2c's description: "the same steps as its code" were not
  read). The later package gives a file; the Mods window lists them the other way round and so does the manager, with the
  mods folder's other folders after, off.
* **What the manager does with a usable profile:** shows the profile's mods, their on/off and order (`OrderView.profile_effective`,
  `ModView.from_profile`), a note in the window, and **refuses** `set_enabled`, `move` and `set_order` with
  `ErrorCode::ProfileActive` (14, "profile_active"): the change would silently do nothing. The window greys the switches and
  arrows. Installs and updates still work: they keep `load_order.txt` in step (it is what the game reads again when the
  profile is removed) but report `profile_active` and `enabled` as the profile has it, so a newly installed mod is not
  claimed to be on. The manager does **not write profiles** (no clean design: the format has natives, other games' keys and
  the player's own ordering; a half-owned file would fight the player's tools).
* **An unusable profile** is reported (`check`: `profile.unused`, with the reason; the window shows a warning) and
  `load_order.txt` works as before (2c: "the order file is used as before").
* **Packages outside the mods folder** are shown (read only; named by their `id`, else the folder's name, "(2)" for repeats, as
  in 2c) and cannot be installed over or removed through the manager (they are not in the mods folder).
* Not done: `DES_MODS`, `PS3_VFS_MODS` and `DES_MODS_PROFILE` set on the game's own environment are test tools (section 6) and
  cannot be seen from outside the game.

## Native plugins (8)

* A native plugin is a `.dll` (`.so` on Linux) in the mod's folder **outside the game's folders** (a `.dll` inside `movie\`
  is not one: the PT-BR subtitle stand-in `avcodec-62.dll` is such a file) (inferred: the game's folders hold the game's files).
  The mod is labelled "Native plugin", counts as gameplay (8: a loaded plugin keeps the session offline; conservative: the
  plugin only loads if a profile lists it and the player allows it), and a plugin-only mod is valid.
* The profile's `[[natives]]` are listed with a status read from the player's `<data folder>\plugins_allowed.txt`
  (`<SHA-256> <file name>`, `#` comments): `allowed` (same name, same SHA-256), `changed` (same name, other SHA-256),
  `not_allowed`, `not_there`. "Running" cannot be known from outside the game.
* **The manager never writes `plugins_allowed.txt`, and never allows a plugin** (8: the player's file; "Selecting one that isn't
  allowed asks first, with a warning"). Tests check the file is byte-identical after every manager call.
* Installing a plugin does not list it in a profile (no profile writing), so a plugin-only mod installed by the manager does
  nothing until the player's profile lists it. The card says so.

## Online (3)

* Look only / gameplay are the 0.2.1 rules (kept), plus: program changes, patch files and plugins are gameplay (above).
* **Seamless co-op works with any mod** (3; docs/146): the window's text says so beside every "Online: no" and in the offline
  summary.
* **Files the game never opens do not count** (3) was already implemented (`GameIndex::game_opens`); `soulbrandt/areas.toml`
  (4f) is the one file in a folder the game does not have that it does read, so it is counted (gameplay: a new world).

## Content kinds recognised (4a, 4b, 4e, 4f, 4f new worlds)

* **Open-format music and voices** (4a, 4f): `sound/<bank>/<entry or cue>.wav|flac|ogg|opus` and `.loop`: look only, valid
  ("open_audio"). **Movies** (4b): `movie/<name>.webm`: look only ("open_movie"). Both are under look-only folders already.
* **Bigger textures** (4e): ordinary `.tpf` files; nothing to detect (the game splits them at start).
* **New worlds and blocks** (4f): `map/mWW_*` with WW 9 to 97, and `soulbrandt/areas.toml`: gameplay, "new_world".
* **Merged shared files** (4d): param archives (`param/.../*.parambnd[.dcx]`, `*.param`) and text archives
  (`msg/.../*.msgbnd[.dcx]`) that several mods that are on have are combined by the game. The conflict view marks them
  `merged` and they no longer count as "lost" for the lower mod. Equipment pieces (`parts/`) merge only when safe (4d), so
  they stay ordinary conflicts here (conservative). When two mods change the same value the higher mod's is used (4d), which
  the manager cannot see.
* **Memory limits, the old NPC param check, the load list line check** (4): the game checks these when it starts; the
  manager does not.

## Texture packs are not merged (checked against docs/143 4d/4e and a clone run, December 2026)

Soulbrandt 0.2.2 merges params, texts and equipment pieces; a `.tpf` / `.tpf.dcx` shared by two mods is given whole by the
higher one, and there is no per-texture override input (`mod_textures` is only its cache of cut-down big textures). The
manager combines texture packs itself: docs/compatibility.md section 7.
