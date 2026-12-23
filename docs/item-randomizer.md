# Item Randomizer

The manager's own replacement for the Nexus mod "Demon's Souls Item Randomiser" (mod 22, by Keeko). The original was used
only to learn what a player expects it to do. None of its code, database or paramdef files is in this repository.

Code: `include/desmm/randomizer.hpp`, `src/core/randomizer*.cpp`, `src/core/manager_randomizer.cpp`, `src/ui/*random*`.
Tests: `tests/test_randomizer.cpp` on a made-up game (`tests/rando_fixture.hpp`).

Everything below about the game comes from reading the files of one copy (BLUS30443, game version 01.00). **The game has
not been run with a randomized file.** See "Not proven" and "In-game test plan".

## What it does

| Option | What moves |
|---|---|
| Map treasure | items of the lots that map treasure events hand out, among themselves |
| Enemies | items of the drop lots named by `NpcParam`, among themselves (weights and one-time flags stay) |
| Bosses | the 16 boss reward lots, among themselves |
| Shops | the wares of the item merchants, among themselves (price goes with the ware) |
| Key items | the four keys that lie in the levels |
| Starting equipment | the gear of the ten classes |

Light = map, enemies, bosses, shops. Full = all six. Custom = any non-empty set.

Never touched: keys that do not lie in a level, boss souls outside the boss option, the eye stones (ids 9995 and up),
Nexial Binding (1033), Crest (37) and Jade (38), the weapons handed out by lots 10104, 10217, 10234 and 10730 (quest and
boss weapons), the spell and miracle vendors, trades that ask for a material, gifts that scripts hand out, NPC host-only
drops (they are fields of `NpcParam` that are never written), the tutorial.

## The code

8 characters of Crockford base32, `XXXX-XXXX`: 4 bits format version (1), 6 bits options, 20 bits seed, 10 bits CRC
(polynomial 0x233). Every single-character typo is rejected (tested exhaustively for one code). O reads as 0, I and L as 1.

Random numbers are our own (SplitMix64, rejection sampling, our own Fisher-Yates), with one stream per option, so ticking
one option does not reshuffle another. Everything is walked in id order. Same code + same game files = byte-identical file
(tested across two managers, and on the real game: code `3Z0C-1S2X` gives SHA-256 `fc97ee6f...e32aa7` on every run).
The GitHub collection code carries only `code=XXXX-XXXX` in the item's existing `options` field with id
`item-randomizer`; older builds of the manager show it as a mod that is not in any catalog.

## Evidence

### Files

* `param/gameparam/gameparamna.parambnd.dcx`: DCX (EDGE) around a BND3 of 33 parameter tables. Layouts were read from
  `paramdef/paramdef.paramdefbnd.dcx`. Offsets used (big endian):

| Table (row size) | Fields |
|---|---|
| ItemLotParam (192) | 8 slots of 20 bytes from 4: category +0, id +4, count u16 +8, weight u16 +10, tendency flag u16 +14; event flag s32 at 176. Category 0 weapon, 0x10000000 armour, 0x20000000 ring, 0x40000000 goods |
| ShopLineupParam (32) | shop type u8 0, equip type u8 1, id 4, price 8, material 12, stock flag 16 |
| CharaInitParam (288) | stats s32 12..24, eight equipment ids from 60; rows 1000..1009 are the starting classes |
| NpcParam (304) | six item lot ids from 64 |
| EquipParamWeapon (176) | category u8 6, requirements u8 108..111 |
| EquipParamProtector (144) | model id u16 2 (0 = the "No Equipment" entries) |
| EquipParamGoods (64) | goods type u8 2: 1 = key, 3 = boss soul |

* `map/mapstudio/mNN_PP_00_00.msb` for worlds 1 to 6: event type 4 is a treasure (part index, five lot ids); part type 2 is
  an enemy (its `NpcParam` id); a part's entity data starts with its entity id.
* `script/mNN.luabnd.dcx`: Lua source.
* `msg/na_english/item.msgbnd.dcx`: item names, read at run time for the spoiler list only.
* Real files, local run: unpacked parameter archive with an empty layout equals the original; DCX re-encode round trips.
  1466 lots, 165 shop rows, 1838 weapons, 477 treasure spots, 366 drop lots.

### How one-time pickups are remembered

Read from the disassembly of the decrypted program (addresses are for BLUS30443 01.00):

* **Treasure**: the routine at `0x25CAE8` takes the entity id of the treasure's object (`0x242C08`) and asks the event
  flag of that number (`0x5087C8`, call at `0x25CC34`). Set: the corpse gets no items. Picking up sets the same flag
  (`0x25C5EC` calls `0x5086F8`). So "taken" belongs to **the corpse, not to the item or the lot**.
* **Enemy drops**: the routine at `0x2B2900` reads the lot row's event flag (offset 0xB0) and skips the lot when it is set.
  So it belongs to **the lot row**; the randomizer leaves that field where it is.
* **Shops**: the stock flag is a field of the shop row, which also stays.

Consequence: switching the mod on or off, or changing the code, in a game already started changes what the *not yet taken*
places hold. A player can then get an item twice or never. Collected items are not removed.

* **Without key items** no key ever changes place, so no door can be lost by switching.
* **With key items** an already looted corpse may be where a key now is. Access can be lost. This cannot be made safe from
  the manager (it does not read saves), so the manager says it: in the options, when the switch is flipped, in the mod's
  panel and in the uninstall question. Safe use: one code for a character, from its creation.

### Keys and why the game can be finished

* Doors that ask for a key are script checks `IsInventoryEquip(TYPE_GOODS, id)`: key 35 (m02_00), 8 (m02_01),
  36 (m02_02), 9 (m03_01), 10, 12, 13, 14 and a variable key id (m04_00). The m05 and m06 scripts have no key check.
* Keys that are the content of a treasure with a real object flag: 9 (lot 10200, flag 10752), 14 (10504, 10243),
  40 (10554, 10798), 43 (16591, 10308). The other keys come from NPCs, enemy drops or script gifts and are not moved.
* The randomizer moves only those four, and only onto corpses of the first stages of worlds 2 and 5 (`m06_00`, `m05_00`)
  that: hand out exactly one lot, with one item always, not tracked by a lot flag, not switched by any
  `EnableObjTreasure` / `TreasureDispModeChange(2)` call, in a world whose scripts check no key. 68 such places on the
  real files. The item that was there goes to the key's old spot.
* Why this is enough: each moved key is now obtainable **without any key**, and everything else needed stays where it was.
  Whatever chain of doors worked before still works.
* `rando_verify` checks every generated layout independently: nothing lost or doubled, no kept item replaced, every moved
  key on such a corpse, no other key moved. A layout that fails is rolled again with the next attempt number, the same way
  on every PC. Tests run 5000 codes on the made-up game; the real-game run made 3000 codes with no rejection.

### Other mods on the same tables

Soulbrandt 0.2.2 merges parameter files row by row and value by value against the disc (its docs/143 4d). The randomizer
therefore builds from the **disc** file and leaves other mods' files alone. After building, the manager compares the
enabled mods that carry a gameparam archive and names those that change item, shop or starting-equipment rows. Where both
change one value, the mod higher in the order wins. A new Item Randomizer is therefore added at the **top** of the order,
since the completability check only holds while its rows win; a re-roll or new options keep the position the player chose.
When an enabled mod above it changes any of those rows, the done dialog and the side panel say so. On an older Soulbrandt without
merging, only one of the two files would be read; the manager targets 0.2.2 and does not check for this.

## Not proven

* **Nothing was tested in the game.** That the game accepts the rebuilt file, and every effect in play, is unverified.
* That worlds 2 and 5 open after the Phalanx Demon (1-1) with no other condition is game knowledge, not read from files.
* A corpse can be out of reach for reasons the files were not analysed for: world tendency, a lift, a destructible floor,
  a ledge that needs a fall. Only script switches and tendency chances are excluded.
* That the eight keys not moved are unaffected assumes their givers (NPCs, enemy drops, scripts) do not depend on a moved
  item. No such dependency was found.
* Shop rows: that shop type 0 is exactly "the item merchants" is inferred from the rows' contents.
* Armour from the class pool may look wrong or be refused for a character of the other sex.
* Whether a boss reward other than its own soul has any side effect (spells are unlocked by holding a soul, by any route:
  `IsInventoryEquip` in m01).
* Other releases (BLES00932, Japanese, Asian, PSN) are refused: their files have not been examined.

## Command line (for in-game tests)

`desmm.exe` has a `randomizer` command that calls the core directly (the C ABI has no entry for it). The usual `--game`,
`--mods`, `--data`, `--program` and `--no-env` options apply; `--game` takes the disc folder.

    desmm randomizer options
    desmm randomizer code --parts full --seed 12345
    desmm randomizer code XXXX-XXXX
    desmm --game <disc> --mods <mods> randomizer install --parts map,enemies --seed 7 [--off]
    desmm --game <disc> --mods <mods> randomizer install XXXX-XXXX
    desmm --game <disc> --mods <mods> randomizer spoiler spoiler.tsv [XXXX-XXXX]
    desmm --game <disc> --mods <mods> randomizer status
    desmm --mods <mods> uninstall "Item Randomizer"

The spoiler file is UTF-8, tab separated (`kind`, `where`, `item`, `instead of`, `merchant`). With a code it needs no
installed mod; without one it lists the installed one.

## In-game test plan (later)

1. Light code, new character: finish the tutorial, open the first item merchant and compare three wares with the
   spoiler list; pick up five corpses in 1-1 and compare.
2. Kill common enemies in 1-1 until something drops; compare with the list.
3. Defeat the Phalanx Demon; check the reward.
4. Full code, new character of two classes (a warrior and a mage): equipment matches the list, can be used, nothing looks
   broken. Then collect the four keys where the list says and open their doors (4-1, 3-1, 3-2).
5. Turn the mod off in that save: corpses already looted stay empty; the rest hold the original items.
6. Two PCs, same code over Seamless co-op: both see the same items.
7. With Consumables Weight Nothing enabled together: weights are zero and the items are still randomized.
