# Compatibility: mods Soulbrandt cannot load as they are

Code: `include/desmm/compat.hpp`, `src/core/compat.cpp` (analysis), `include/desmm/despatcher.hpp`, `src/core/despatcher.cpp`
(DeSPatcher conversion), `Manager::compat` / `Manager::convert_mod` (`manager_install.cpp`), CLI `desmm compat` and `desmm convert`.
Tests: `tests/test_compat.cpp` (synthetic fixtures only).

## 1. What "compatible" means

Soulbrandt loads one thing from a mod: **files laid out like the game's own `PS3_GAME\USRDIR`** (plus, since 0.2.2, a program
patch file, a changed program and native plugins; see `docs/soulbrandt-contract.md`). A package is incompatible when what it
holds is meant for something else: another program that edits files for you, another emulator, another game version, another
game. Compatibility is therefore decided from **what is in the package**, never from what the page says; the page text
(Nexus name, summary, description, file names) only gives hints before the download and never blocks by itself unless the file
name itself shows the problem (an `.exe` download).

Three actions, in this order of strength (`CompatAction`):

| Action | Meaning | The manager |
|---|---|---|
| **Info** | works, the player should know (RPCS3 `patch.yml`) | installs |
| **Warn** | installs, but part of it does nothing or may not fit | installs, shows the note |
| **Convert** | useless as it is, but the manager can build a normal mod from the player's own files | refuses a plain install; Install builds it (section 11) |
| **Block** | nothing in it would load | refuses a plain install (`ErrorCode::ModIncompatible`); `allow_incompatible` / CLI `--force` overrides |

Confidence (`Confidence`): **High** = the structure is unmistakable (several independent files agree, or a header parses),
**Medium** = one strong signal, **Low** = text only. High and Medium findings may Block; Low findings never go above Warn.

## 2. Taxonomy

"Verified" means seen in real files on this PC (Better Archstones in the player's mods folder, the "Demon's Souls PC Remaster"
preset, the RPCS3 game copy, read only). "From knowledge" means not checked against a real sample here: the rule is written but the
confidence is capped at Medium and the doc says what would confirm it.

| Kind (`code`) | Evidence in the package | Detection rule | Conf. | Action | Needs external program |
|---|---|---|---|---|---|
| `despatcher` | `DeSPatcher.exe` (+ Python runtime), `mods/<variant>/data.json` with `"hashes"`, `mods/<variant>/mNN.patch` (verified, section 3) | a folder holds `mNN.patch` **and** a `data.json` whose `hashes` is `{ "N": 64-hex }` (read as evidence); the program file raises High | High (Medium without the exe) | **Convert** (Block when `data.json` is not in that layout) | yes, until converted |
| `copy_list` | `.bat`, `filelist*.txt`, `.mod` files (Unisex Armor Simplified) | the list passes the rules of section 11 and every `X.mod` it names is there | High | **Convert** | until converted |
| `external_program` | `.exe .bat .cmd .msi .ps1 .vbs .jar .py .com .scr` anywhere | any such file, except DeSPatcher's own and ReShade's | High when nothing in the package is laid out like the game or the name says setup/install/patch/loader/inject/launcher/unpack/tool; Medium otherwise | **Block** when there are no game-shaped files, **Warn** beside game files (the files install, the program is never run) | yes |
| `reshade_preset` | `.ini` with `Techniques=` and `[X.fx]` sections (verified on the PC Remaster preset), `.fx/.fxh` files, a `reshade-shaders` folder | the `.ini` is read (up to 128 KB); `Techniques=`+`.fx` section = High, one of them or `EffectSearchPaths=` = Medium | High / Medium | Block alone, Warn beside game files | yes (ReShade) |
| `dll_injector` | ReShade's own DLL, or a DLL named like a Windows library: `dxgi d3d9 d3d10 d3d11 d3d12 opengl32 dinput8 dinput version winmm xinput1_3 xinput1_4 xinput9_1_0 dsound wininet d3dcompiler_47` | by file name only (from knowledge: these are the usual proxy names) | Medium | Block | yes |
| `cheat_table` | `.ct`, `.cetrainer` | by extension | Medium | Block | yes |
| `unpacked_source` | `*-yabber-*.xml` / `*_yabber-*.xml` left by the Yabber unpacker (from knowledge of the tool's naming; no sample here) | by file name | Medium | Block | yes (the editing tool, to repack) |
| `save_data` | `PARAM.SFO` whose `CATEGORY` is `SD` (the SFO is parsed), or `PARAM.PFD` | SFO header and keys read from the first 128 KB | High (SFO) / Medium (PFD only) | Block | no |
| `ps3_package` | `.pkg`, `.rap`, `.rif` | by extension | Medium | Block | yes (console or emulator) |
| `rpcs3_config` | `config.yml`, `config_*.yml`, `games.yml`, `gui_settings.ini`, `custom_configs/`, `input_configs/`, `rpcs3.exe` | by name; from the page: the description names RPCS3 and never Soulbrandt (Low, Info) | Medium | Warn | no |
| `rpcs3_patch` | `patch.yml`, `*_patch.yml` | by name (the same rule the classifier uses) | High | **Info**: Soulbrandt 0.2.2 reads it at start and applies it (docs/143 4c); **Warn** when the file shows a code cave, which Soulbrandt leaves out (section 16) | no |
| `other_region` | `PARAM.SFO` with another `TITLE_ID`; a `patch.yml` naming only other serials; a folder named with another title id; a `msg/<xx>_<lang>/` folder whose prefix is not `na` | title ids matched as `B[LC]xx#####` and compared with the player's (`BLUS30443`) | High (SFO) / Medium (patch, `msg` folder) / Low (folder name, page text) | Warn | no |
| `ps5_remake` | page text: hidden by the filter (High) only when the page says so (a cheat table, trainer or cheats for the remake, a PS5 emulator, "only for the PS5") and never names the PS3, RPCS3 or Soulbrandt. A name with "PS5", "for the PS5", or a file with "remake" in its name beside one without it, is a Low hint. "Remake" by itself says nothing: most of those mods bring something from it to the PS3 game. The page only warns, it never stops an install. The files decide: `sce_sys/`, a `PPSA` id, `.ffpkg` or "PS5" in a path, with no PS3 game folder beside them, is a Block | a package id or a phrase of the page |
| (handled by the classifier) | loose files, extra wrapper folder, two versions, `Locked` `.sdat/.edat` with an NPD header, `EBOOT`/xdelta that the game must read, empty | `classify_mod` (`Problem`) | n/a | Fix it / choose / etc. | no |
| (handled by the archive reader) | encrypted archive, split archive (`.part1.rar`, `.7z.001`), unsupported compression, a download that is a self-extracting `.exe` | `ArchiveEncrypted`, `ArchiveMultiVolume`, ... ; an `.exe` download is `external_program` from the page | n/a | error with plain message | no |

Rules that keep the list honest:

* One finding per kind, the strongest action first. A DeSPatcher package does not also report its own `.exe`.
* `needs_external_program` is true when a finding that is Warn or stronger has the flag. `ps5` is true only for Medium or High;
  a Low hint sets `ps5_maybe` (the filter "Só mods para PS3 / Soulbrandt" should hide `ps5`, not `ps5_maybe`).
* "Remaster" is not "remake": the "Demon's Souls PC Remaster" ReShade preset (a PS3-look mod) is correctly not `ps5` (tested).
* Several kinds can hold at once (a ReShade package with a `dxgi.dll` and a preset).

### What the player reads (PT-BR, short) and the button

| Kind | Message | Button |
|---|---|---|
| `despatcher` (Convert) | Este mod foi feito para o programa DeSPatcher, que o Soulbrandt não usa. O Mod Manager faz a adaptação na instalação, sem rodar o programa. | |
| `despatcher` (Block) | Este mod foi feito para o programa DeSPatcher, que o Soulbrandt não usa, e não dá para montá-lo aqui. | Abrir página do mod |
| `external_program` (Block) | Este mod vem como programa (instalador ou ferramenta) que roda fora do jogo. O gerenciador não executa programas de mods. | Abrir página do mod |
| `external_program` (Warn) | Este mod traz um programa junto dos arquivos. O gerenciador instala só os arquivos e nunca executa o programa. | |
| `reshade_preset` | Isto é um preset do ReShade. O ReShade é um programa separado que você instala por conta própria; o Soulbrandt não lê esse arquivo. | Como usar o ReShade |
| `dll_injector` | Este mod traz o ReShade ou outra DLL que se injeta no jogo. O Soulbrandt não carrega isso como mod, e o gerenciador não instala programas de terceiros. | Abrir página do mod |
| `cheat_table` | Isto é uma tabela do Cheat Engine, que mexe no jogo por fora. Não é um mod do Soulbrandt. | Abrir página do mod |
| `unpacked_source` | Os arquivos deste mod estão desempacotados (saída de uma ferramenta de edição). O Soulbrandt precisa deles empacotados como no jogo. | Abrir página do mod |
| `save_data` | Isto é um save de PS3, não um mod. O gerenciador não instala saves. | Abrir página do mod |
| `ps3_package` | Este arquivo é um pacote de PS3 (.pkg/.rap), instalado pelo console ou pelo emulador. Não serve para o Soulbrandt. | Abrir página do mod |
| `rpcs3_config` | Há arquivos de configuração do emulador RPCS3. Eles não fazem nada no Soulbrandt. | |
| `rpcs3_patch` | Traz um patch de programa (patch.yml). O Soulbrandt aplica sozinho ao abrir o jogo; o mod fica só para jogo offline. | |
| `other_region` | Este mod parece ser para outra versão do jogo (BLES00932). Pode não funcionar na sua (BLUS30443). | |
| `ps5_remake` | A página diz que este mod é para o remake de PS5 e não cita o PS3. O Soulbrandt roda o jogo de PS3. (Low: A página fala do remake de PS5. Confira se o mod é para o jogo de PS3. Files: Os arquivos deste mod são do jogo de PS5: nenhum deles serve no jogo de PS3, que é o que o Soulbrandt roda.) |

Before the download (`analyze_compat_meta`) the same kinds appear with softer words ("parece ser...") and Warn instead of Block,
except an `.exe`/`.msi` file name.

## 3. DeSPatcher mods (Better Archstones): the evidence

Everything here was read from the copy in the player's mods folder (read only; `DeSPatcher.exe` was never run, only its bytes
were read) and from the RPCS3 game copy (read only). Numbers are the real ones.

**The package.** `DeSPatcher.exe` (68,608 bytes; py2exe, Python 3.7, Tk), `library.zip` (the Python library: it includes
`diff_match_patch`), the Python/Tcl/Tk DLLs, `DeSPatcher.log`, and `mods/` with 5 variants: `warpmod_a`, `warpmod_b_cheat`,
`warpmod_b_nocheat`, `warpmod_b+_cheat`, `warpmod_b+_nocheat`. Each variant folder has `data.json` and one `mNN.patch` per map
(`m01`..`m08`, never `m07`). Nothing is laid out like the game's folders.

**`data.json`**: `{"hashes": {"2": "<sha256>", ...}, "description": "..."}`. Verified: each hash is the SHA-256 of the
**patched** file (not of the original): the result bytes of `m02.patch` hash to `hashes["2"]` for every one of the 25
(variant, map) pairs.

**`mNN.patch`** is a [diff-match-patch](https://github.com/google/diff-match-patch) `patch_toText` file (header
`@@ -1,428702 +1,438174 @@`, lines starting with space, `-`, `+`, `%XX` escapes, CRLF because it was written in text mode). It is a
patch over the **hex text** of the file (two lowercase hex characters per byte), not over bytes. In all 25 patches there is exactly
one hunk that covers the whole file except its last byte: the "deleted" text is the original file's hex, the "inserted" text is the
new file's hex. So **the patch carries the complete new file**; nothing has to be computed from the player's file except checking
that it is the right one, and the final byte (the hunk stops 2 hex characters before the end, so the player's last byte is kept:
for these files `0x00`, and the author's checksum includes it).

**The target.** From the program's own strings (its bytecode was read as bytes): `"m0"`, `".luabnd.dcx.sdat"`, `".bak"`, `".patch"`,
`"data.json"`, `"hashes"`, the hint "Browse to the game's script directory (PS3_GAME/USRDIR/script), and then apply patches", a
`diff_match_patch` import, and a table of 7 SHA-256 values. Those 7 are the hashes of the **original**
`script/m01 m02 m03 m04 m05 m06 m08 .luabnd.dcx.sdat` and **all 7 equal the files in the RPCS3 copy** (BLUS30443); this is how the
target file name and the supported game version were confirmed. The program therefore: checks the original hash, makes a `.bak`,
turns the file to hex, applies the patch (approximate matching allowed), writes the result back **over the `.sdat`**, and checks
`data.json`'s hash.

**The files involved (formats):**

| File | What it is | Evidence |
|---|---|---|
| `script/mNN.luabnd.dcx.sdat` (the original, 214,352 bytes for m02) | an SDATA/NPD container: starts `NPD\0`, encrypted | first bytes `4e 50 44 00 00 00 00 02` |
| `script/mNN.luabnd.dcx` (213,856) | the same file decrypted; identical to RPCS3's `.sdat.unedat` (same SHA-256) | hashes compared |
| the DCX inside | `DCX\0` header, `DCS` (unpacked 1,208,359 / packed 213,440), `DCP` method **`EDGE`** (the PS3's chunked compression: an `EgdT` chunk table of 19 chunks of 64 KB), not zlib | header bytes read |
| `script/mNN.luabnd` (1,208,359) | a **BND3** archive (`BND307D7R6`) of compiled Lua scripts | magic and entry names |
| the mod's result (219,088 bytes for variant a, m02) | starts `DCX\0`: a plain, **un-encrypted DCX**, i.e. what the `.unedat` is | first bytes |

**What the manager can already do with these:** nothing with DCX, EDGE, BND3 or SDATA/NPD: `src/core` has no reader or writer for any
of them (it only names `.dcx` files, and recognises an `NPD\0` header to report "Locked files"; `art.cpp` does not use them). **It is not
missing for this task**, because the patch holds the whole result: no unpack, no repack. What would be needed for patches that are
real deltas, or to say *which scripts a mod changes*: an EDGE decompressor (chunk table + raw deflate; not verified here), a BND3
reader, and the same two writers. Not built; no mod seen needs them.

**Why the earlier assumption was wrong.** The Jarvis audit (UX-004) and spec 08 say the patches are over "unpacked map files". They are over
**script archives** (`script/`, Lua), not maps, and nothing is unpacked.

### The conversion (what `desmm convert` does)

Inputs: the package (archive or folder), the player's game folder (`Locations::game_usrdir`, found from Soulbrandt's setup or `--game`),
an optional variant. Never run: any program in the package. Never written: the player's game folder, the package, the mods folder
except through the normal install.

1. `read_despatcher_package`: find `mods/<variant>/data.json` (up to 3 folders deep), read variants, their map numbers and checksums.
   Notes for oddities (a checksum with no patch file is skipped with a note).
2. For each map of the chosen variant: read `USRDIR/script/mNN.luabnd.dcx.sdat` (read only, limit 256 MB) and parse the patch.
3. **Verify the player's file** by applying the patch **strictly**: the hunk's expected text must be found exactly at its position. The
   original program allows approximate matches; this does not: a different file is refused instead of producing a half-patched
   script. That check is equivalent to checking the original hash (the hunk contains the original's whole hex).
4. Decode the hex, compute SHA-256, **compare with `data.json`**. A mismatch refuses everything (no partial mod).
5. Write `script/mNN.luabnd.dcx.sdat` into a new folder (staging; the same name the game opens, as the program wrote it), plus
   `BUILT-LOCALLY.txt` (a `.txt`, which the game ignores): says it was built on this PC from the player's own files, "do not share this
   folder", source, version, per-file SHA-256, the author's description.
6. Install the folder through the normal path (`InstallRequest.staged_folder`): restore point, swap, load order (off unless asked). The mod is named
   `<Mod> - <variant>`; each variant is its own mod (they are alternatives: the UI should offer one, not all five).
7. Failure at any step removes the folder; nothing is left in staging or in `mods\`.

Game data: the output contains the mod author's edited scripts and the player's last byte. It exists only on the player's PC, is
marked, and is never uploaded or cached for sharing. The repo has no mod contents: the tests use made-up bytes.

**Not verified (needs Fábio's test, see section 6):** that Soulbrandt opens a plain DCX placed under the `.sdat` name in a mod. Reasons to
expect yes: the contract's "Locked files" rule only flags `.sdat` files that still have the `NPD\0` header, and Soulbrandt resolves
a protected file to its plain twin before decrypting. Not proven by anything run.

### Dry run on the real package (local only)

`desmm --no-env --data C:\BoletariaWork\desmm-compat\data --game "<RPCS3 game folder>" convert "<Better Archstones folder>" --name "Better Archstones" --out C:\BoletariaWork\desmm-compat\dry`
built all five variants (25 files) in about 1 second; **every result matched the author's SHA-256** (as did the independent Python check),
the files start with `DCX\0`, and the RPCS3 folder and the player's mods folder were not changed. Outputs are in
`C:\BoletariaWork\desmm-compat\dry` only.

## 4. Other classes: what was and was not found

* **PS5 remake mods.** No mod for the remake's own files was found to look at, so its file formats are not known here. What is used is
  the PS5's package layout (table above) and the plain fact that a package has nothing for the PS3 game.
* **Other regions (BLES vs BLUS).** The US disc has `msg/na_english`; the EU tree is not on this PC. Hence the `msg/<xx>_*` rule is
  Medium and capped at Warn. Paths are not region-specific for most folders (nothing here shows otherwise), so a mod for EU
  usually shows up as `Needs attention: No game files` (unused files) or silently does nothing; the title id in an SFO or `patch.yml` is
  the reliable signal. DeSPatcher-style mods are tied to a region by checksums: a wrong game file gives `convert.mismatch`.
* **RPCS3 `patch.yml`.** Soulbrandt 0.2.2 reads it, so it is supported (Info); only the serial check can warn.
* **Memory patches / cheat engines**: `cheat_table`.
* **Installers `.exe/.bat`**: `external_program`. A Nexus file whose name ends `.exe`/`.msi` is detected before download.
* **ReShade**: the preset in the player's folder (a lone `.ini`) is a preset for a program Soulbrandt does not run; Soulbrandt would
  show it as `Needs attention` or a gameplay mod with no game files. The ReShade program itself is external: the manager neither
  installs nor configures it. The "PC Remaster" page publishes ReShade and the preset as two main files (Jarvis audit item 16), so the
  preset must be installable per file with a clear "needs ReShade" note, not silently dropped: see the open question on the
  Block/Warn choice.
* **Loose files in the wrong place / extra top folder**: already the classifier's job (`Fix it`, content-root search).
* **Archives that cannot be opened**: see the architecture doc; messages exist.

## 5. API for the UI (nothing in `src/ui` was touched)

C++ (core) and C ABI, all JSON in the shape below.

| Call | Use |
|---|---|
| `Manager::analyze(archive)` / `desmm_analyze` | the result now has `compat` (below): show the block "Este mod não instala sozinho" after the download and before installing |
| `Manager::compat(path)` / `desmm_compat(path)` | an archive file or an installed mod's folder (the Library's "Needs attention" explanation) |
| `analyze_compat_meta(CompatMeta)` (C++, pure, no network) | badge a card or panel from Nexus text before download: `needs_external_program`, `ps5`, `ps5_maybe` |
| `Manager::install_archive` / `desmm_install` | refuses with `mod.incompatible` when `compat.blocks_install`; `"allow_incompatible": true` overrides |
| `Manager::convert_mod` / `desmm_convert` | builds a DeSPatcher mod already in a folder (CLI `convert`; `out_dir` is a dry run). The window has no button: Install does it (section 11) |
| `Manager::check` / `desmm check` | each mod that is under Needs attention gets `compat.<kind>` warnings |

```json
"compat": {
  "needs_external_program": true, "ps5": false, "ps5_maybe": false, "convertible": true,
  "blocks_install": true, "has_game_files": false, "worst": "convert",
  "headline_pt": "Este mod foi feito para o programa DeSPatcher ...",
  "findings": [{ "kind": "despatcher", "action": "convert", "confidence": "high",
                 "reason": "...", "message_pt": "...", "button_pt": "Montar a partir do seu jogo",
                 "needs_external_program": true, "evidence": ["DeSPatcher.exe", "mods/warpmod_a/data.json"] }]
}
```

Filters: **"Só mods para PS3 / Soulbrandt"** hides `ps5`. **"Esconder mods que precisam de programa externo"** hides
`needs_external_program` (including `despatcher`, even though it can be converted: the button lives in the panel). For a Nexus
card use `analyze_compat_meta(...)`; after a download use `analyze`.

CLI: `desmm compat <archive|folder>` (exit 1 when a plain install is refused), `desmm check <path>` (same), `desmm convert <package>
[--variant V] [--name N] [--on] [--replace] [--out DIR]`, `desmm install ... --force`.

## 6. Open questions

1. **Does Soulbrandt load the converted file?** Answered in game (Soulbrandt 0.2.2, sandbox, 2026-12-21; evidence in `C:\BoletariaWork\desmm-compat\ingame\NOTES.txt`, local only):
   **yes.** A plain DCX saved under the original name `script/mNN.luabnd.dcx.sdat` inside a mod is read and its bytes are used. With
   `warpmod_b+_nocheat` on, the log shows `[mods] PS3_GAME/USRDIR/script/m01.luabnd.dcx.sdat: <mods>/Better Archstones - warpmod_b+_nocheat/...`, then
   `SdataOpen ... (magic DCX?)`, and the Nexus loads; the Mods window lists the mod as usable (gameplay), not Locked or Needs attention. A control copy
   truncated to 4096 bytes makes the load screen hang, which proves the game uses the mod's bytes and does not fall back to the disc file. Still open:
   the visible change of the warp list at an archstone in a level needs a check by the owner. The converter's target name stays as it is.
2. Block or Warn for a ReShade preset when it is the only content? Written as Block (matches the decision "bloquear mods que precisam de
   programa externo"), but the PC Remaster case shows the player wants to keep the preset file. A middle way: install the preset into
   `<mods>\<name>\` as a note-only mod and tell the player where to copy it for ReShade. The manager does not write next to the game's
   program, so it cannot place it in ReShade's folder.
3. The 5 DeSPatcher variants are alternatives; the UI should ask which one (the `data.json` description is the text to show), and
   remove the other if the player changes their mind (they overwrite the same files, so two on at once is a conflict).
4. Other DeSPatcher mods may exist; the target name was confirmed only from this program. The strict apply makes a wrong guess harmless
   (it refuses), but the page text hint cannot say which mods are DeSPatcher until they are seen.
5. The PS5 rule was checked against the 115 pages of the section read so far (2026-12-28): it hides 3, all for the remake. Real EU pages are still needed. After an install, a mod with no PS3 game file in it is said in a dialog, whatever its page says.
6. When Soulbrandt's game files change (an update of the disc files), the author's checksums stop matching and the player sees "your
   file is not the version this mod was made for": correct, but then only the author can fix it.

## 7. Two mods in the same file (found with "Demon's Souls PC Remaster" + "Tradução PT-BR")

Evidence: `C:\BoletariaWork\desmm-compat\pcremaster` (logs and shots), the clone runs in `C:\BoletariaWork\desmm-compat\conflict`
(deleted at the end of the task; the numbers are kept here).

### What Soulbrandt 0.2.2 does, read from its own docs (docs/143, sections 4d and 4e) and its logs

* It merges only **param archives and loose params, text archives (`msg/*.msgbnd[.dcx]`) and equipment pieces
  (`parts/*.partsbnd[.dcx]`)**. A texture pack (`.tpf`, `.tpf.dcx`) is **given whole by the higher mod**. Maps and scripts
  likewise.
* `mod_textures` (4e) is only a cache of "textures bigger than the disc's, cut to the disc's size"; `mod_merged` holds the
  merged params and texts. Neither is an input: there is **no way to ship one texture** (a folder of DDS files named by
  texture, a per-texture override) in 0.2.2. `menu/menu.tpf.dcx` is therefore all-or-nothing.
* So with the translation first, `menu/menu.tpf.dcx` comes from the translation; the other mod's `Title`, `Logo_03`
  (changed) and `Logo_04` (added) never reach the game. `desmm check` used to say nothing because both mods are "look
  only" and only the conflict view lists whole-file overlaps.

Measured on the real files (disc, translation, PC Remaster; 39 / 39 / 40 textures): the translation changes `Menu14`..`Menu18`,
PC Remaster changes `Title`, `Logo_03` and adds `Logo_04`. No texture is changed by both.

### What the manager does now

1. **`check` / `merge --plan`** (`Manager::merge_plan`): for every whole-file overlap between mods that are on, it compares
   the lower mod's file with the winner's and with the disc's own file. A lower mod that is a copy of the disc's file loses
   nothing (as Soulbrandt counts it). Otherwise it is reported as *hidden content*, grouped per pair of mods, with a plain
   PT-BR sentence beside the English one (`message_pt`): `"A" esconde mudanças de "B" no menu (texturas: Logo_03, Logo_04,
   Title). O gerenciador pode combinar os dois mods para manter as mudanças de ambos.` Non-texture files give
   `"A" esconde N arquivos de "B" (...)`. Issue codes: `conflict.hidden_textures`, `conflict.hidden_files` (warnings),
   `merge.stale` (warning).
2. **`merge` / `desmm_merge_apply` / `Manager::merge_apply`** (the combined mod is now "Combined mods (made by the
   manager)"; a folder under the old name "Merged textures" is renamed at the next start or merge, keeping its place
   and on/off, never while the game runs): for texture packs it reads the disc's pack and each mod's
   pack (DCX EDGE or DFLT, then TPF), finds each mod's changed or added textures, and writes **one more mod**, "Merged
   textures (made by the manager)", with a pack that has all of them (the higher mod wins a texture both change; added
   textures keep their place). The pack is written in the PS3 game's own DCX flavour (EDGE, 64 KB chunks), a format the
   game reads. The merged mod is placed above the mods it combines and turned on; it is built on this PC from the mods'
   own files, is never shared, and holds a marker `desmm-merged.json` with what it was built from.
3. When a source mod changes or the order changes, the plan says `up_to_date = false` (and `check` warns `merge.stale`);
   `merge_apply` rebuilds it, or removes the merged mod when no pack needs it. **The caller must run `merge_apply` after any
   install, update, uninstall, enable, disable or reorder** (the UI engineer: one call, no arguments, a no-op when nothing
   changed; progress events as for installs). The core does not run it by itself, to keep every operation's side effects
   explicit.
4. The conflict view (`ConflictIndex`) counts a file whose winner is the merged mod as `merged` (nobody loses it).
5. Proof: Soulbrandt clone, same frames (title screen after the autosave notice, auto-continue on), three runs: translation
   first (baseline), the merged mod on top, PC Remaster alone. The merged run differs from the baseline in 8.9 % of the
   frame (PC Remaster's title backdrop) and from "PC Remaster alone" in 0.3 % (only the text, which is Portuguese in the
   merged run); the menus and the loading screens stay translated.

**What a mod "changes"**, texture by texture: the texture's bytes or format entry differ from the disc's file of the same
path (mods ship full copies of the menu pack, so whole files say nothing). Where two mods change the *same texture*, the
higher one's is used and the lower one's is lost, combined or not: the plan says so with both names and the order that
would show the other one. A combined pack is built only when it brings something back. The single finer case is the
lock-on mark, a corner of `Menu00`: a mod that changes only that corner, placed higher, keeps the lower mod's art in the
rest of the page. Real files (Royal HUD 57 over the reticle of 179): Royal HUD's `Menu00` differs from the disc in 13,524
blocks, 841 of them inside the reticle's corner, so with Royal HUD higher there is nothing of the reticle left to keep;
region merging beyond the above is not done.

Limits: only texture packs are combined. A pack the manager cannot read (another DCX kind, not a TPF) falls back to the plain overlap
report. It needs the disc's own file (to know what each mod changed); without the game folder only whole-file overlaps are
reported.

## 8. Mod root files and files the game does not use

* A `.json` or `.png` **beside the game's folders** (the PT-BR pack's `ptbr.json`, a preview picture) is the mod's own
  description: it no longer makes the mod a gameplay mod and does not count as one of its files. Soulbrandt shows the
  translation as "look, 25 files". Inside the game's folders nothing changed (a `.png` is a texture there, a `.json` is
  still an unknown file). `mod.toml`, `.ini` and `.dll` beside the folders are still gameplay.
* **Not used by the game** (`ModInfo::unread`, `check` code `mod.unread_files`, info only; the files still count as the
  mod's files and still decide its kind): backup copies (`*.prev`, `*.bak`, `*.old`, `*.orig`, `*.backup`, `*.bkp`, `*~`)
  at a name the disc does not have; an uncompressed `*.parambnd` whose `.parambnd.dcx` twin the disc has; a loose
  `param/drawparam/*.param`. Evidence: a run of the game with PC Remaster opened `param/drawparam/*.parambnd.dcx` and never the
  plain `.parambnd` or the `*bank.param` files although the disc has them. PC Remaster: 149 such files (10 uncompressed
  `.parambnd`, 20 backup copies, 119 loose `.param`), and the old "never opens" count stays at 1.

## 9. Proposal for the owner: "MSB that only adds static objects"

Today any `map/mapstudio/*.msb` makes a mod **gameplay (offline)**. PC Remaster changes 42 of them to add props, so online
play is off although the visible change is decoration. The rule is unchanged. What it would take to recognise "adds only
static objects" safely:

* Read the MSB (a big-endian binary of model, event, point, region and part tables) of the mod and of the disc, and
  compare the **part table**: every part in the disc's file must be byte-identical in the mod's file (same model, position,
  entity IDs, flags), and every added part must be of a static kind (map piece / object with no event or behaviour: not an
  enemy, not an NPC, not an item pickup, not a region, not an event, no collision change), and the other tables must be
  identical.
* The risks: (1) a "prop" with collision changes where a player can stand and others cannot (a wall in a fight, a ledge):
  that is gameplay in a co-op session, and an invader can be blocked; (2) object flags (breakable, lootable, a bonfire or
  a treasure, a fog gate) hide inside "objects"; (3) entity IDs: a new part with an ID a script uses changes script
  behaviour; (4) the loading memory: many props can push a world over the game's limits, which is a crash risk rather than
  a fairness one; (5) the parser must be exact: a false "safe" lets a gameplay mod into vanilla matchmaking, which is the
  failure this rule exists to avoid. Hence: default to gameplay when anything is unrecognised, do it as a **catalog-side
  label** (a reviewed `network_class = "client-fix"` in the registry for a specific file hash) before any generic parser,
  and keep a visible "this mod adds objects; the manager checked the map files" line so the player sees why online stays on.
* Suggested order: first the reviewed-hash label for PC Remaster (cheap, fully reversible), the generic parser only if more
  mods need it.

## 10. Gaps found on real downloads (checked on this PC, read only)

| Download | What was wrong | What the analysis says now |
|---|---|---|
| Unisex Armor Simplified (`.mod` files + `.bat`) | the renamed `.mod` originals looked like game files, so the script package was only a warning | `.mod` files are not game files: Block (converted since section 11) |
| DeS Randomiser (a program with its own param data) | the tool's param files looked like a mod | a program with `.paramdef`/`.tdf` beside it: Block |
| DeSPatcher 44 (`data.json` with `files`, `<dir>---<file>.patch`) | the second DeSPatcher layout was not recognised | DeSPatcher finding (converted since section 11) |
| DeS OmniRoll (`patches/<name>_<TITLEID>.yml`, code caves) | the patch was not seen and its build scripts blocked it | RPCS3 patch note that says code caves are left out |
| Rusted Embers (`chr/m07.chresdbnd.dcx.sdat`, NPD locked, not a disc file) | checked only | installs; Library and `check` show "Locked files" (seen with the real 1 GB zip in a sandbox) |

A collection install now records the folder each install really made, so order and on/off also apply to a Nexus mod whose
name had characters a folder cannot have.

## 11. Conversions done inside Install

Clicking Install by any route (file, Explore, `nxm://` link, collection, update, reinstall, version switch) goes through
`install_unlocked`. When the analysis says **Convert**, the manager builds the mod itself (`include/desmm/convert.hpp`): there
is no separate button and no question except which version, when there are several. Everything is built and checked in the
staging folder first; on any failure nothing is installed. `--force` / `allow_incompatible` still installs a package as it is.
A converted mod is recorded with `adapted: true` and `adapted_for: "0.2.2"` (state.json, `ModView`, JSON, the UI row), and the
window labels it "Adaptado pelo Mod Manager" (Nexus 32, 44, 114, 122 and 179 already before the download).

| Kind | What is read from the package | What is written |
|---|---|---|
| `despatcher`, layout 1 (`hashes`, `mNN.patch`) | the chosen version's `data.json` and patches | `script/mNN.luabnd.dcx.sdat`, result checked against the author's SHA-256 |
| `despatcher`, layout 2 (`files`, `<dir>---<file>.patch`) | the same | each listed file; the player's file must have the "before" SHA-256 and the result the "after" one |
| `copy_list` (Unisex Armor Simplified) | `filelist-*.txt` and the `*.mod` files | copies of the player's files under new names, plus the package's param and text files |

Rules of the copy list (`parse_copy_list`): a line with a backslash changes folder relative to the one before; only `parts/`,
`param/` and `msg/` can be written; only the game's archive kinds are named; no absolute path, drive letter, `..` out of the
game folders, or target twice; at most 32 KB and 600 lines, 32 MB per copied file and 512 MB in all. A package is recognised
only when its list passes and every `X.mod` it names is there. Other script packages stay blocked. No program of a package is
ever written to disk, let alone run: only the data files are read out of the archive.

Real downloads on this PC (sandbox, game folder read only):

* DeSPatcher 44 (Storm Ruler Anywhere): the 8 "before" hashes equal the disc's files, the same diff-match-patch text, and all
  8 results match the author's "after" hashes. They are EDGE DCX, the form of the disc's `sfx` file, and for the scripts the
  form section 6 showed Soulbrandt reading under the `.sdat` name.
* Unisex Armor Simplified: 153 files. The plain `gameparam*.parambnd` beside the `.dcx` are listed by `check` as not used by
  the game (section 8), and Soulbrandt's param merge (docs/143 4d) compares each path with the disc's own file on its own, so
  the pair is harmless. Seen from the docs and our classifier, not in game.
* Better Archstones, both real downloads (2026-12-23):
  * **0.3 "Warpmod (bug fixes)"** (the main file, the one to offer): `warpmod_nocheat`, `warpmod_cheat`, `warpmod+_nocheat`,
    `warpmod+_cheat`. The checksums in its `data.json` match no file, neither the disc's nor its own. Each version also ships its
    results ready made in `script/`, and the patches give exactly those bytes, so the manager accepts a result that is identical
    to the author's copy. All 4 versions install (5, 6, 7 and 7 files).
  * **0.2b "extra" (DeSPatcher bundle)**: 5 versions; all identical to the earlier rebuilt outputs; checksums match.
  * 0.3 against 0.2b, by script text: the cheat version now also changes `m01`, and a typo in the `m02` code is fixed. In the
    cheat `m01` the 8030 checks of the statue events are commented out, which 0.2b did not do.

The first version offered is the one without unlocks and without the extra two-hand move.

### Menu texture templates: Customizable Keyboard and Mouse Icons (mod 179, v1.2)

The package is a `.bat` with ImageMagick, texconv and WitchyBND. It is never run. Three versions, made from the player's own
`menu/menu.tpf.dcx` and `menu/menu.tpf` (both, as the script writes both):

| Version | What it contains |
|---|---|
| `reticle` (selected, recommended) | only the lock-on reticle: the bottom left strip of `Menu00` (x 0-160, y 400-512). Every other byte of the pack is the game's |
| `reticle_greyfix` | the reticle and the "GREY FIX" textures (`Title`, `Icon50`, `Menu04_2`, `Menu08`, `Menu19`, `Logo_01`, `Logo_02`) |
| `greyfix` | the "GREY FIX" textures only, with the game's own reticle |

* Checked against the script for each version: the textures are byte for byte the templates it copies, and the reticle corner
  is the one of its "modern" choice. Left out on purpose: the key icons it draws one by one into `Menu00` and the font, and the
  keyboard picture it puts in `Menu08` (Soulbrandt 0.2.2 picks icons by device).
* `Logo_03` (another size than the disc's) and `Logo_04` (not on the US disc) stay the game's.
* Mod 8 (gray outline removal), which the page asks for, is **not needed on Soulbrandt 0.2.2**: the package carries its
  textures, the reticle worked alone in game, and mod 8 by itself showed no visible difference (it is not blocked). The
  requirement rule is in [requirements.md](requirements.md), "Soulbrandt already has it".
* Look only (the classifier's answer for these file names).
* Combining: with Soul Value Icons no texture is shared. With Royal HUD the grey fix textures and `Menu00` are
  shared and load order decides. Royal HUD draws its own reticle: above this mod, its reticle is the one seen. Below it, the
  combined `Menu00` is Royal HUD's picture with only the modern reticle corner on top (`tpf_merge`).

## 12. Better Archstones together with Storm Ruler Anywhere

Built in (`include/desmm/pair.hpp`, `src/core/pair.cpp`): with both on, the manager puts one combined mod on top (the folder the
combined textures already use) and shows the note "Better Archstones and Storm Ruler
Anywhere change the same files. The Mod Manager made them work together." on both mods.

What the files are (decompressed and compared): the scripts are Lua source. Storm Ruler Anywhere's one version,
`warpmod_b_cheat_ruler`, is Better Archstones `warpmod_b_cheat` plus the ruler lines (only `global_event.lua`,
`m01_00_00_00.lua` and `m02_00_00_00.lua` differ).

| Better Archstones version | What happens |
|---|---|
| 0.2b `warpmod_b_cheat` | the ruler mod's own files, byte for byte |
| 0.3 `warpmod_cheat` | that version plus only the lines the ruler mod **adds** (its `8030` line included: the version unlocks already) |
| 0.3 `warpmod_nocheat`; 0.2b `warpmod_b_nocheat`, `warpmod_a` | that version plus only the added lines, without the unlock |
| every `+` version (0.3 and 0.2b) | not combined: they use the same action button (49999) as the ruler. The ordinary conflict display |

A player without the cheat never gets its unlocks: replaced lines are not carried (the only one is a typo fix inside the cheat
code), and the line `proxy:SetEventFlag( 8030 , true );` the ruler mod adds to `m01` (flag 8030 opens the archstones) is
dropped. For the same reason `m01` and `m08`, which Better Archstones does not ship, are combined too. An added block whose
neighbours are not in the player's version cannot be placed, and nothing is built.

Only known releases are combined: every file is matched by SHA-256, so an edited or newer mod is an ordinary conflict until the
table is updated. The cheat version of the same download, against which the ruler lines are read, is rebuilt from the kept Better Archstones download; if that
is gone before the patch was first made, there is no patch. The combined mod follows on/off, update, uninstall, order, version
and restore points (it is rebuilt, never restored from a copy). A third mod above both keeps its file and shows as a conflict.
The window does not list or count that folder while it holds only this patch: the player sees the note and nothing else to
manage. A patch that no longer matches is redone when the list is read. With combined textures in the same folder, the
textures row shows as before. A collection carries the chosen version, so the receiver gets the same files. In the window this happens by itself; in the CLI,
run `merge` (and `check` says so).

Tested with the real downloads of both releases and of Storm Ruler Anywhere in a sandbox (game folder read only): all 9
versions, 5 combined and 4 left as conflicts.
**Not yet seen in game.**

## 13. xdelta / VCDIFF patches of game files

`src/core/vcdiff.cpp` (own decoder of RFC 3284, plus xdelta3's application header, window Adler-32 and LZMA secondary
compression through liblzma) and `src/core/adapt.cpp`. A patch is applied to **the player's own file**; every window must
carry xdelta's checksum, so a wrong source file is refused, never silently mixed. DJW/FGK compression, custom code tables and
patches without checksums are refused.

* Patches of the program (`EBOOT*`, `.elf`, `.self`, `.sprx`) are left to Soulbrandt (docs/143 4g, **Fix it**).
* The target is found by the source name the patch records; a patch with no name is tried on `param/gameparam/*.parambnd.dcx`.
* Identical results are one mod; different results for the same file are versions (the existing variant window).
* Patches that fit nothing are reported: "only part applies", or a Warn when nothing fits.

**What the player reads:** "Este mod traz um patch (xdelta) para um arquivo do jogo. O gerenciador aplica na sua cópia do
jogo e instala o resultado."

Checked on a real file: `NortherRealms_EBoot.xdelta` (mod 122's page) applied to the disc's `EBOOT.BIN` gives a result that
passes the patch's checksums (28,224,712 bytes, SHA-256 `9a466bb4...`). The same patch against `EBOOT.elf` is refused. Mod
200's parameter patch is **not on this PC**, so it has not been run; if it uses DJW compression it will be refused with a clear
message.

## 14. Files locked for the PS3 (`.sdat` with an NPD header)

Nothing is decrypted or unlocked. A locked file is only compared and left out.

* A locked file identical to the disc's own file is left out: nothing is lost.
* A file of a **known release** (matched by SHA-256, together with the file that has to change) is left out and the change that
  asks for it is taken back. Anything else locked: nothing is built, the mod stays as it was.

### Rusted Embers (122), release 0.6.8

| Locked file | What it is | What is done |
|---|---|---|
| `chr/c0000/c0000.esd.dcx.sdat` (33,568 bytes) | byte-identical to the disc's file | left out, nothing lost |
| `chr/m07.chresdbnd.dcx.sdat` (3,264 bytes) | new; the disc has no `m07.chresdbnd` | left out |

The mod's own `script/m01.luabnd.dcx.sdat` (a plain DCX despite the name) is what opens the sixth archstone: it un-comments the
`OnDistanceAction( 5, 10000, 1005, ...)` line that the disc has commented out, and sends the player to world 7. No EBOOT patch
is needed for that. The manager comments the line out again (two bytes, same length), so the archstone behaves as on the disc.

**Lost:** the new area behind the sixth archstone and whatever can only be found there. Everything else of the mod is kept
(2,854 files built in a dry run from the real download). **Not proven:** that world 7 would fail to load without the locked
file (it is closed to be safe); that no other part of the mod needs something from that area; anything in game.

**About its separate "Northern Realm EBOOT patch":** it changes six instructions, all `lis` with larger constants
(`0x20` to `0x80`, `0xc4` to `0xe4`). They look like memory sizes (inference). Soulbrandt already gives mods more memory
(docs/143), so the patch is probably not needed; with the area closed there is no reason to use it.

**In game:** start a new or existing save with only this mod on; the title and the Nexus load; the sixth archstone shows no
prompt; 1-1 and one other world load and play.

## 15. The manager's own small mods (recipes)

`desmm recipes`, `desmm make <id> [--on] [--replace] [--out DIR]`; C ABI `desmm_recipes`, `desmm_make_recipe`. Built from the
player's own `gameparam*.parambnd.dcx` with the game's own definitions (`src/core/param.cpp`, `recipes.cpp`). Only the listed
values change. A recipe whose preconditions do not hold (another game version) builds nothing. **No screen yet** (needs a
mockup approved by the owner); the texts below are unconnected apart from the CLI and ABI.

| id | Exact change | Idea (credit) | In game |
|---|---|---|---|
| `old_monk_drop` | `NpcParam` 99 `dropType` 0 to 1, `itemLotId_1` -1 to 16581 (the game's own lot: protector 180000, Monk's Head Wrappings) | mod 200, RaptorMelonMods (also 15, 134) | offline, fight the Old Monk (3-3) with the black phantom: it drops the head armour |
| `primeval_demon_soul` | `ItemLotParam` 10950 `lotItemBasePoint01` 100 to 0 (nothing 100 against soul 1000) | mod 134, SkullFire58 | every Primeval Demon killed drops a Colorless Demon's Soul |
| `weightless_consumables` | `EquipParamGoods` `weight` 0 where `goodsType` 0 (24 rows) | mod 137, MarkusOfLondor | herbs and other consumables show weight 0.0 |
| `weightless_materials` | `EquipParamGoods` `weight` 0 where `goodsType` 2 (45 rows) | mod 153, Scholeric | upgrade materials show weight 0.0 |
| `weightless_ammo` | `EquipParamWeapon` `weight` 0 where `weaponCategory` 13 or 14 (14 rows) | none | arrows and bolts show weight 0.0 |

Every recipe was built from the real US disc in a dry run. Soulbrandt merges parameter files by rows (docs/143 4d), so two
recipes can be on together. All are gameplay mods (offline). **Not yet seen in game.**

Not shipped: "luck" and drop-rate fixes (mod 197). Their bug fixes are changes to the program, and a formula for how luck
affects loot is not grounded in the game's tables. Crystal lizard respawn (mod 110): Soulbrandt has "Escaped crystal lizards
come back" (Settings > Game, off by default).

PT-BR texts, for a future screen (also returned by the ABI):

| EN | PT-BR |
|---|---|
| Made for you from your own game | Feito para você a partir do seu jogo |
| Old Monk drop offline | Item do Velho Monge offline |
| Primeval Demon always drops its soul | Demônio Primordial sempre solta a alma |
| Weightless consumables / upgrade materials / arrows and bolts | Consumíveis / materiais de melhoria / flechas e virotes sem peso |
| Changes gameplay: online play is off while it is on | Muda a jogabilidade: o jogo online fica desligado enquanto estiver ativo |

## 16. RPCS3 patch files, and Omni-Directional Rolling (192)

Soulbrandt reads `patch.yml` and `*_patch.yml` itself at start: data rows apply at once, code rows rebuild the game, a patch
needing a **code cave** is left out whole (docs/143 4c). `src/core/rpcs3_patch.cpp` reads the text and marks a patch as left out
when it uses `alloc`, `calloc`, `jump`, `jumpl`, `jumpf`, or a branch of more than 64 KB into its own writes. Branches to a
non-function start nearer than that, and writes where the port hooks the program, cannot be seen from the file, so "not marked"
is not a promise; the game's log is the answer.

**Omni-Directional Rolling: Soulbrandt already does this.** Setting: **Settings > Controls > "Roll toward the stick"**
(`DES_ROLLDIR`, on by default, applies live).

| The mod says | Soulbrandt 0.2.2 |
|---|---|
| Locked-on rolls follow the stick at any angle | the same; its doc (docs/47 section 3.7) reports diagonals within 7.3 degrees of the stick at 30 and 138 fps |
| Unlocked rolls, backstep, stamina, i-frames, timing as vanilla | unlocked rolls and backstep unchanged |
| (also normalises unlocked diagonal keyboard input) | `DES_ROLLTIE`, on by default (docs/47 section 3.8) |

Differences not tested by either side: heavy and overweight move sets, rolls inside input windows, how a remote player sees it.
The mod's own patch is a code cave, and its files are not named `patch.yml` / `_patch.yml`, so Soulbrandt would not apply it.
Data alone cannot add it, and there is no need to.

**In game:** lock on to an enemy, roll with the stick at about 30 and 60 degrees; the character rolls that way, not only in the
four directions.

## 17. Mods made for the European disc (BLES00932)

From Soulbrandt's full file lists of both discs (`tools/setup/des_setup/disc/BLUS30443.txt.gz`, `BLES00932.txt.gz`, names and
sizes) and docs/132: the European disc has every US path but the US trophy folder, and adds 210 paths: `msg/` and `menu/` for
French, German, Italian, Spanish, more `font/` folders, Korean, Chinese, Asian and UK English, and trophies. Of the shared
paths, ten differ in size: `EBOOT.BIN`, two ending movies, `menu/menu.drb`, `menu/menu.tpf(.dcx)`, `msg/menu.msgbnd(.dcx)`,
`msg/na_english/menu.msgbnd(.dcx)`. (docs/132 reports the rest identical byte for byte; only sizes were compared here.)

* A mod that changes **shared files** (params, maps, most textures) applies to the US disc unchanged.
* A mod that replaces one of the ten differing files applies, but brings the European disc's version of that file.
* A **language folder** the US disc lacks is never read. The manager now says so on the mod ("pasta de um idioma que o seu
  disco não tem"). Moving such text onto `na_english` is **not** done: no proof that the text ids match or that the US fonts
  have the accents, and no such mod on this PC to check.

## 18. The mods of the public list that did not work, one by one

"Page" = only the saved Nexus page text was seen; the files are not on this PC.

| Mod | Outcome | Evidence | Check in game / what is missing |
|---|---|---|---|
| 122 Rusted Embers | converted, sixth archstone area left closed | real download, dry run | section 14 |
| 192 Omni-Directional Rolling | Soulbrandt already does it | real download; docs/47 | section 16 |
| 142 Demastered | installs as it is; the PSX filter should take effect | it replaces `DS_Fil_Dof.fpo` and `DS_Fil_Bloom.fpo` in `shader/ds_filter.shaderbnd.dcx`; Soulbrandt translates any shader the game uploads (docs/93). Not proven in game | compare dithering in the Nexus with the `shader` folder present and removed; a short stall on first use is possible |
| 200 Monk's Head Wrappings offline | xdelta patches are now applied; also our own recipe | page; section 13 and 15 | the mod's file is needed to confirm its compression |
| 184 Multiplayer Overhaul (Adjusted) | existing support should be enough | page: loose USRDIR files under another title id's path; needs the file | install and check it goes under `mods` with its game folders |
| 187 (FreeCam teleport patch) | cannot be done with data; Soulbrandt has a Free camera (without teleport) | page: RPCS3 code cave | Settings > Controls > Camera |
| 197 Luck / drop fixes | not done: needs program changes | page | nothing shipped |
| 157 (shader value) | existing support likely | page | needs the file |
| 161 Kuwahara filter | existing support likely (same case as 142); conflicts with 142 (same file, the higher wins) | page | needs the file |
| 70 (lighting) | needs the file | page | |
| 140 Italian | needs the file (to know its folders; a `msg/italian` folder is not read on the US disc) | page; section 17 | |
| 35, 37 (EU menu textures) | existing support should be enough: `menu.tpf.dcx` / `mapshot.tpf.dcx` are shared paths (menu.tpf differs between discs) | page; section 17 | needs the file; check menus and the loading pictures |
| 188 (EU overhaul) | existing support should be enough for shared paths | page; section 17 | needs the file |
| 46 Spanish HD fonts, 52 French, 182 PT-BR (EU), 186 Spanish | files in European language folders are not read on the US disc; on a European disc existing support applies | page; section 17 | needs the file; a US player needs an `na_english` version from the author |
| 54 Russian buttons | needs the file (to know the folders) | page | |

Item Randomiser (22) is handled on another branch.

## 19. Found by the runs in the real game (Soulbrandt 0.2.2, 2026-12-23)

* **The game opens only the `.dcx` form.** The disc has many files both plain and as `.dcx`. In the runs, about 1,200
  overridden paths were logged as opened and none was the plain twin of such a pair. This was seen for `anibnd ccm chrbnd
  ffxbnd flver hkxfilebnd msgbnd mtdbnd objbnd parambnd paramdefbnd partsbnd shaderbnd tpf`; for the other kinds nothing
  was seen and nothing is claimed. A mod with such a plain file, different from the disc's, and no `.dcx` beside it is told
  so (install, `check` code `mod.uncompressed_only`, or "Fix it" when that is all the mod has), and `fix` writes the `.dcx`
  (EDGE, as every `.dcx` of these kinds on the disc) from the mod's own file. The plain file stays. Only the `tpf` route
  has been loaded by the game (the combined textures); the fix itself has not been run in the game. Twins are no longer
  reported as conflicts.
* **Backup folders.** A folder is a backup only when its name says that and nothing else ("Original", "Original Files",
  "Vanilla copy"). `original-textures-dim` (Restored 6th Archstone) is a version. Every folder with game files that is not
  installed is listed (`analyze`: `left_out`; install: notes `left_out_backup`, `left_out_other`). In the Demon's Souls
  downloads on the test PC, the only folders the old rule passed over were the `Original` folders of Royal HUD (six files)
  and of the button glyph packs (five files), which are real backups, and `original-textures-dim`.
* **Rusted Embers** installs without `chr/m07.chresdbnd.dcx.sdat` and `chr/c0000/c0000.esd.dcx.sdat` and names both.
  The second is byte-identical to the disc's file (checked again), so only the new area is lost.
* **Gray outline removal (8):** no visible difference was seen on Soulbrandt 0.2.2 in the menus, HUD and inventory. It is
  installed as usual, with that note.
* **While the game runs.** Only the game that reads the managed folders queues changes: the program in the managed
  program folder, or a copy without `portable.txt` when the managed data is the user's own folder. A copy whose path cannot
  be read counts as ours. The queue is written when the manager's window sees the game close, at the manager's next command
  or start. **Limit:** if the manager is closed when the game closes, and the game is started again without opening the
  manager, the old order is used. A copy started with `DES_MODS_DIR` pointing at the managed folder from elsewhere is not
  recognised.
