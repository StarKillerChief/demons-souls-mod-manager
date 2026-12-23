**English** | [Português (Brasil)](mod-compatibility.pt-BR.md)

# Demon's Souls mods on Soulbrandt: compatibility list

All 151 mods listed on the [Demon's Souls page on Nexus Mods](https://www.nexusmods.com/demonssouls) on 2026-12-23, sorted by whether they should work with [Soulbrandt](https://github.com/JonathanDC64/Soulbrandt), the native PC port.

> [!IMPORTANT]
> **Most of this comes from reading each mod's page, not from playing.** We ran 15 of the 151 mods in the game (see [what we tested](#should-work), with what was not proven). "Should work" is an estimate based on [Soulbrandt's mod rules](soulbrandt-contract.md) and on what the page says the mod changes. It is not a promise.

**Found a mistake, or tested a mod?** [Tell us here](https://github.com/StarKillerChief/demons-souls-mod-manager/issues/new?title=Mod%20compatibility%3A%20). Mod authors are very welcome. Please include the mod's name, your Soulbrandt version and what happened.

## Summary

| Result | Mods | Meaning |
|---|--:|---|
| [Should work](#should-work) | 112 | Replaces game files, which is what Soulbrandt loads |
| [Needs an extra step](#needs-an-extra-step) | 4 | Should be usable, but not by simply installing it. The note says what to do |
| [Not yet](#not-yet) | 2 | Does not work as it comes. It would have to be adapted first |
| [Made for another game version](#made-for-another-game-version) | 8 | May not work on the US version (BLUS30443), which is the one the manager is made for |
| [Not known](#not-known) | 4 | The page does not give enough to tell |
| [Not a Soulbrandt mod](#not-a-soulbrandt-mod) | 21 | Tools, saves, ReShade presets, cheat tables and mods for the PS5 remake |

## Playing online with mods

**Every mod that works in Soulbrandt can also be used online with friends, in Seamless co-op.** The condition is that everyone in the party uses the same mods.

| Way to play | Mods that only change looks, sound or text | Mods that change gameplay |
|---|---|---|
| **Seamless co-op**, with your friends | Yes | **Yes, if everyone has the same ones** |
| **Default server**, with everyone on the server | Yes | No. Soulbrandt turns the default server off while one is on |

**The easy way to match: a collection.** In the Mod Manager, open **Collections** and copy your code. Your friends paste it into their Mod Manager, which gets the same mods, in the same file versions, and puts them in the same load order.

- **Nexus Premium accounts** download everything at once. **Free accounts** confirm each download on the Nexus website, then open the code again to apply the order.
- The code does not turn off other mods your friend already has. Before playing, turn off any gameplay mod that is not in the collection.
- If a friend already has another version of a mod, the screen shows it. Update it so that both match.
- A mod you installed from a file, with no link to Nexus, goes only as a link or a name.

Soulbrandt itself warns that co-op with mods can have problems, such as missing enemies or crashes. If something goes wrong, turn the mods off and try again before reporting it. We have not tested these mods in co-op yet.

## How to read the tables

**Default server:** what Soulbrandt is expected to do with the public server while the mod is on. Seamless co-op is not affected.

- **Stays on:** the mod only changes looks, sound or text.
- **Turns off:** the mod changes gameplay. You can still play with friends in Seamless co-op.
- **?:** the page does not make it clear.

**Checked:** how we know.

- **Tested in game:** we turned it on in Soulbrandt and looked at what changed. The details, and what was not proven, are under the first table.
- **Loaded in game:** we turned it on in Soulbrandt and it loaded.
- **Files:** we downloaded it and looked at the files, but have not run it in the game.
- **Author:** the mod's own page says it is for Soulbrandt or was tested with it.
- **Page only:** we read the page and nothing else.

Two mods that change the same file can clash even if each one works alone. Soulbrandt merges parameters, text and equipment files by itself. For other files, the mod higher in the list wins.

## Should work

| Mod | Author | Default server | Checked | Notes |
|---|---|---|---|---|
| [Boletaria Reborn Graphics Pack](https://www.nexusmods.com/demonssouls/mods/11) | Vahellis | Stays on | Page only |  |
| [Gray outline removal](https://www.nexusmods.com/demonssouls/mods/8) | SonofUgly | Stays on | Tested in game | No visible difference was seen on Soulbrandt 0.2.2 in the screens we compared |
| [Lens Flare Fix for RPCS3 and Depth of Field disabled](https://www.nexusmods.com/demonssouls/mods/3) | Vahellis | Stays on | Page only |  |
| [Hi-Res Font Update with Button Glyphs](https://www.nexusmods.com/demonssouls/mods/53) | SJalltheway5 - SonofUgly | Stays on | Tested in game | Tested with the PS3 button glyphs |
| [High Resolution Font](https://www.nexusmods.com/demonssouls/mods/7) | SonofUgly | Stays on | Page only | Separate steps for NA and EU |
| [HD Equipment Textures](https://www.nexusmods.com/demonssouls/mods/141) | Boczekek | Stays on | Page only |  |
| [Royal HUD](https://www.nexusmods.com/demonssouls/mods/57) | Bazelard | Stays on | Tested in game | Replaces the whole menu texture file |
| [Demon's Souls PC Remaster](https://www.nexusmods.com/demonssouls/mods/106) | fromsoftserve | Turns off | Loaded in game | Also changes map layout files, so Soulbrandt plays offline. Optional ReShade preset is separate |
| [Demon's Souls Remake icons port](https://www.nexusmods.com/demonssouls/mods/27) | EddyHg80 - Alexandriel | Stays on | Page only | Replaces the whole menu texture file |
| [Unofficial Patches](https://www.nexusmods.com/demonssouls/mods/19) | Vahellis | Turns off | Page only |  |
| [Xbox Controller GUI Prompts](https://www.nexusmods.com/demonssouls/mods/25) | RockNRyder | Stays on | Page only |  |
| [Enhanced Face Textures](https://www.nexusmods.com/demonssouls/mods/112) | Boczekek | Stays on | Page only |  |
| [Remove Depth of Field - PS3](https://www.nexusmods.com/demonssouls/mods/1) | Vahellis | Stays on | Page only |  |
| [Xbox UI prompts and HD font (EU ver included)](https://www.nexusmods.com/demonssouls/mods/30) | EddyHg80 - SonofUgly | Stays on | Page only | NA and EU versions |
| [Cheat Starting Class](https://www.nexusmods.com/demonssouls/mods/2) | Vahellis | Turns off | Page only | Needs a new save |
| [Fortnite Dance Gesture](https://www.nexusmods.com/demonssouls/mods/16) | Dropoff | Turns off | Page only |  |
| [Open Nexus Pantheon](https://www.nexusmods.com/demonssouls/mods/18) | Vahellis | Turns off | Page only |  |
| [Soul Value Icons](https://www.nexusmods.com/demonssouls/mods/51) | ZeusOfTheCrows | Stays on | Tested in game |  |
| [The Nexus Reimagined](https://www.nexusmods.com/demonssouls/mods/136) | Boczekek | ? | Page only | New models, lighting and music. Load above other lighting mods |
| [Forgiving Crystal Lizard Respawn](https://www.nexusmods.com/demonssouls/mods/110) | ottstein | Turns off | Page only |  |
| [Level for free](https://www.nexusmods.com/demonssouls/mods/100) | Jonnno | Turns off | Page only |  |
| [Demon's Souls Multiplayer Overhaul](https://www.nexusmods.com/demonssouls/mods/120) | Team Sleepy | Turns off | Tested in game | Tested with fog walls, in single player only. Its author only tested online on RPCS3 with RPCN |
| [XBOX Controller GUI Prompts from Dark Souls Remastered and Graphics Fixes](https://www.nexusmods.com/demonssouls/mods/45) | TequilaSunset41 | Stays on | Page only | NA version only (BLUS30443). Its RPCS3 icons do nothing here |
| [Removed Armor Restrictions](https://www.nexusmods.com/demonssouls/mods/77) | Valer8DeS | Turns off | Page only |  |
| [Damage reduction mod](https://www.nexusmods.com/demonssouls/mods/93) | Nikolay97 | Turns off | Page only |  |
| [Demon's Souls Remake Opening](https://www.nexusmods.com/demonssouls/mods/23) | aAnonim01 | Stays on | Page only |  |
| [Consumables Weight Nothing](https://www.nexusmods.com/demonssouls/mods/137) | MarkusOfLondor | Turns off | Tested in game |  |
| [Modern Roll for DeS](https://www.nexusmods.com/demonssouls/mods/113) | Nikolay97 | Turns off | Tested in game | Installed with Fix it |
| [Modern Loading Screens With Tips](https://www.nexusmods.com/demonssouls/mods/71) | Boczekek | Stays on | Page only |  |
| [Demon's Souls Remake OST](https://www.nexusmods.com/demonssouls/mods/84) | Jervan13 | Stays on | Page only |  |
| [Maiden in Black Retexture](https://www.nexusmods.com/demonssouls/mods/63) | Boczekek | ? | Page only |  |
| [Subtle Soul Form Effect](https://www.nexusmods.com/demonssouls/mods/111) | Boczekek | Stays on | Page only |  |
| [Mr. Saturn's QOL Overhaul](https://www.nexusmods.com/demonssouls/mods/155) | ME | Turns off | Page only |  |
| [Dublagem Demon's Souls Oficial Para Playstation 3](https://www.nexusmods.com/demonssouls/mods/148) | Wanna Now Productions | Stays on | Page only | Portuguese voices. US or European version |
| [Seamless Skip Into Logos](https://www.nexusmods.com/demonssouls/mods/73) | HugAMuffin | Stays on | Page only |  |
| [Demon's Souls (remake) Archstone pics](https://www.nexusmods.com/demonssouls/mods/36) | LeandAquin | Stays on | Page only |  |
| [Monk's Head Wrappings from Once Royal Mistress](https://www.nexusmods.com/demonssouls/mods/15) | gideovame | Turns off | Page only |  |
| [Demon's Souls Remake Loading Screens](https://www.nexusmods.com/demonssouls/mods/85) | Jervan13 | Stays on | Page only |  |
| [Penetrator Armor Set](https://www.nexusmods.com/demonssouls/mods/98) | Boczekek | ? | Page only |  |
| [Demon's Souls - Demastered](https://www.nexusmods.com/demonssouls/mods/142) | thegreatgramcracker | Turns off | Tested in game | Also changes characters and objects, so default server turns off. Its PSX filter was not checked separately |
| [Tell All Restoration (Cut NPC)](https://www.nexusmods.com/demonssouls/mods/59) | king bore haha | Turns off | Page only |  |
| [Primeval Demon - Pantheon Door - Monk's Head Wrappings Tweaks](https://www.nexusmods.com/demonssouls/mods/134) | SkullFire58 | Turns off | Page only | Has optional files for Tell All (59) and Return to the Tutorial (68) |
| [Walk Through Walls](https://www.nexusmods.com/demonssouls/mods/12) | Vahellis | Turns off | Page only |  |
| [Restored Tutorial (Second Level)](https://www.nexusmods.com/demonssouls/mods/65) | Valer8DeS | Turns off | Page only |  |
| [Return to the Tutorial](https://www.nexusmods.com/demonssouls/mods/68) | Valer8DeS | Turns off | Page only |  |
| [Text Simplifier and Consistency Fixer](https://www.nexusmods.com/demonssouls/mods/24) | Wudchuk | Stays on | Page only |  |
| [Fluted Touchup](https://www.nexusmods.com/demonssouls/mods/72) | HugAMuffin | Stays on | Page only | Has a patch for Removed Armor Restrictions (77): keep it above that mod |
| [Boletaria Revisited Overhaul](https://www.nexusmods.com/demonssouls/mods/173) | Gerco | Turns off | Page only |  |
| [Remastered Claymore](https://www.nexusmods.com/demonssouls/mods/138) | Boczekek | Stays on | Page only |  |
| [World Tendency Gray outline Removal](https://www.nexusmods.com/demonssouls/mods/146) | Carvaforever - SJalltheway5 | Stays on | Page only | Fix for Gray outline removal (8) |
| [XBOX controller GUI](https://www.nexusmods.com/demonssouls/mods/41) | rossmoss | Stays on | Page only |  |
| [Enemy Spawn Remixed](https://www.nexusmods.com/demonssouls/mods/13) | Vahellis | Turns off | Page only |  |
| [Summer Graphics Pack](https://www.nexusmods.com/demonssouls/mods/9) | Vahellis | Stays on | Page only |  |
| [DesRUI](https://www.nexusmods.com/demonssouls/mods/55) | Xof\_SPETSNAZ | Stays on | Page only | Replaces the whole menu texture file |
| [Detailed Item Descriptions](https://www.nexusmods.com/demonssouls/mods/150) | Scholeric | Stays on | Page only |  |
| [Weightless Upgrade Materials](https://www.nexusmods.com/demonssouls/mods/153) | Scholeric | Turns off | Page only |  |
| [Lost Soul Arts](https://www.nexusmods.com/demonssouls/mods/143) | astrichthyes | Turns off | Page only | The author recommends a new save |
| [Tower Knight Armor Set](https://www.nexusmods.com/demonssouls/mods/105) | Boczekek | ? | Page only |  |
| [Quick Loot](https://www.nexusmods.com/demonssouls/mods/82) | HugAMuffin | Turns off | Page only | Changes the player animations. Can clash with other animation mods |
| [Demon's Sounds (Remake OST Mod)](https://www.nexusmods.com/demonssouls/mods/61) | Marcello | Stays on | Page only | The page warns of crashes when a song loops |
| [DeS Remake inspired Penetrator retexture](https://www.nexusmods.com/demonssouls/mods/64) | Boczekek | ? | Page only |  |
| [Rings of Magical Sharpness and Dumbness icon fix](https://www.nexusmods.com/demonssouls/mods/33) | daedrixxx2 | ? | Page only |  |
| [Clean HUD](https://www.nexusmods.com/demonssouls/mods/56) | Arcodeaus | Stays on | Page only | Replaces the whole menu texture file |
| [Red and Blue-Eye Knight Set](https://www.nexusmods.com/demonssouls/mods/99) | Boczekek | Stays on | Page only |  |
| [Burial Knight Set (DS3 cut content armor)](https://www.nexusmods.com/demonssouls/mods/95) | Boczekek | Stays on | Page only |  |
| [Ultimate UI for Demon's Souls](https://www.nexusmods.com/demonssouls/mods/156) | Majood7 aka Sharky | Stays on | Page only |  |
| [Polish Translation for Demon's Souls - Spolszczenie](https://www.nexusmods.com/demonssouls/mods/103) | Boczekek | Stays on | Page only | Polish. Replaces the English text and fonts |
| [Custom loading screen](https://www.nexusmods.com/demonssouls/mods/40) | rossmoss | Stays on | Page only |  |
| [Maneater Fail-safe](https://www.nexusmods.com/demonssouls/mods/119) | Valer8DeS | Turns off | Page only |  |
| [Fat Roll While Burdened And In Swamp](https://www.nexusmods.com/demonssouls/mods/83) | HugAMuffin | Turns off | Page only | Changes the player animations. Can clash with other animation mods |
| [Nightmare of Boletaria - Challenge Mode](https://www.nexusmods.com/demonssouls/mods/5) | Vahellis | ? | Page only | Two parts: the graphics pack is look only, the challenge mode is gameplay |
| [Cinematic intro fluted knight set](https://www.nexusmods.com/demonssouls/mods/60) | Rackknarockk | Stays on | Page only |  |
| [True Death](https://www.nexusmods.com/demonssouls/mods/109) | Valer8DeS | Turns off | Page only |  |
| [DS3 Knight Set for Demon's Souls](https://www.nexusmods.com/demonssouls/mods/69) | Boczekek | Stays on | Page only |  |
| [Demon's Souls Sound Effect Mod](https://www.nexusmods.com/demonssouls/mods/58) | Arcodeaus | Stays on | Page only |  |
| [Infinite Economic Stone of Ephemeral Eyes from Patches](https://www.nexusmods.com/demonssouls/mods/94) | Nikolay97 | Turns off | Page only |  |
| [Golden Fluted Set - Male and Female](https://www.nexusmods.com/demonssouls/mods/10) | Vahellis | Stays on | Page only |  |
| [One Punch Man Mode](https://www.nexusmods.com/demonssouls/mods/14) | Vahellis | Turns off | Page only |  |
| [Restored QuickStep](https://www.nexusmods.com/demonssouls/mods/149) | Solid Ketchup | Turns off | Page only |  |
| [Russia Localization](https://www.nexusmods.com/demonssouls/mods/180) | RockeyLol | Stays on | Page only | Russian text. The page says it starts on EU, US, JP and Asian versions |
| [Demon's Souls Remake Main menu Cinematic](https://www.nexusmods.com/demonssouls/mods/168) | Raelsh | Stays on | Page only |  |
| [Dragonslaying greatsword](https://www.nexusmods.com/demonssouls/mods/147) | GERC0 | Stays on | Page only |  |
| [Red's Rebalance](https://www.nexusmods.com/demonssouls/mods/170) | Red | Turns off | Page only |  |
| [Holy Catalyst](https://www.nexusmods.com/demonssouls/mods/101) | ottstein | Turns off | Page only |  |
| [Hoplite Shield](https://www.nexusmods.com/demonssouls/mods/97) | Boczekek | Stays on | Page only |  |
| [Nintendo Switch (SNES) Style Controller Button Prompts](https://www.nexusmods.com/demonssouls/mods/47) | ZeusOfTheCrows | Stays on | Page only | NA and EU versions |
| [Improved scalings of every weapon and Spells take one slot](https://www.nexusmods.com/demonssouls/mods/167) | Amygdalbritas | Turns off | Page only |  |
| [Demon's Souls Buffs N' Stuff](https://www.nexusmods.com/demonssouls/mods/162) | Jasler777 | Turns off | Page only | The page says it must be played on RPCS3 |
| [Peaceful Boletaria](https://www.nexusmods.com/demonssouls/mods/123) | Valer8DeS | Turns off | Page only |  |
| [SL1 Starting Classes](https://www.nexusmods.com/demonssouls/mods/152) | Scholeric | Turns off | Page only |  |
| [Demon's Souls English Retranslation](https://www.nexusmods.com/demonssouls/mods/191) | EndoftheDragonsphere | Stays on | Page only |  |
| [Vaporwave Graphics Pack](https://www.nexusmods.com/demonssouls/mods/6) | Vahellis | Stays on | Page only |  |
| [Explore Far away Boletarian City Mod](https://www.nexusmods.com/demonssouls/mods/67) | Crest | Turns off | Page only |  |
| [No Helmet Mod](https://www.nexusmods.com/demonssouls/mods/92) | Crest | Turns off | Page only |  |
| [Maximum Tier and NG Mod for Demon's Souls](https://www.nexusmods.com/demonssouls/mods/104) | Nikolay97 | Turns off | Page only |  |
| [Infinite Curse Weapon and Always-On Rat Buff](https://www.nexusmods.com/demonssouls/mods/163) | Tomaspro444 | Turns off | Page only |  |
| [Silver Heater Shield](https://www.nexusmods.com/demonssouls/mods/75) | HugAMuffin | Stays on | Page only |  |
| [PC - MKB Icons and Custom Input Config](https://www.nexusmods.com/demonssouls/mods/181) | FredMCGamer | Stays on | Page only | Its RPCS3 controls file does nothing here |
| [Latin American Spanish version of main cinematics](https://www.nexusmods.com/demonssouls/mods/169) | Raelsh | Stays on | Page only |  |
| [Infusions unlocked](https://www.nexusmods.com/demonssouls/mods/185) | Gerco | Turns off | Page only |  |
| [Old Dragon Slayer Ornstein](https://www.nexusmods.com/demonssouls/mods/96) | Boczekek | ? | Page only |  |
| [Memeish Sound Mod](https://www.nexusmods.com/demonssouls/mods/144) | FunnyBones777 | Stays on | Page only |  |
| [1 HP Challenge Mode - Vanilla](https://www.nexusmods.com/demonssouls/mods/4) | Vahellis | Turns off | Page only | Needs a new save |
| [Demos's Souls Consumed by Despair](https://www.nexusmods.com/demonssouls/mods/190) | GGshlepa | Turns off | Page only |  |
| [Magic Scaling Moonlight Sword](https://www.nexusmods.com/demonssouls/mods/199) | Serbagz | Turns off | Author | Made for Soulbrandt |
| [Dark Silver Purple Edition](https://www.nexusmods.com/demonssouls/mods/66) | rbkabe | Stays on | Page only |  |
| [Restored 6th Archstone (Model Only)](https://www.nexusmods.com/demonssouls/mods/201) | Krayfaus | Turns off | Tested in game | Tested version: golden-bright. The package also has original-textures-dim |
| [Better Archstones](https://www.nexusmods.com/demonssouls/mods/32) | colorsolid | Turns off | Tested in game | Made for the DeSPatcher program; Install builds it from your own game files. Tested version: warpmod_nocheat |
| [Unisex Armor Simplified](https://www.nexusmods.com/demonssouls/mods/114) | ottstein | Turns off | Tested in game | Install builds it from your own armour files. Only one armour was tried (see below) |
| [Demon's Souls Rusted Embers unfinished Edition](https://www.nexusmods.com/demonssouls/mods/122) | ZikSkullfall | Turns off | Tested in game | Install leaves out its two files locked for the PS3, so the new area behind the sixth Archstone stays closed. See below |
| [Storm Ruler Anywhere](https://www.nexusmods.com/demonssouls/mods/44) | colorsolid | Turns off | Tested in game | Made for the DeSPatcher program; Install builds it. Tested only together with Better Archstones and Unisex Armor |
| [Customizable Keyboard and Mouse Icons for Demon's Souls](https://www.nexusmods.com/demonssouls/mods/179) | NecroDiablo | Stays on | Tested in game | Install builds the alternative lock-on reticle from your own game. Only the reticle was tried |

**What we tested** (Soulbrandt 0.2.2, US disc BLUS30443 01.00, 23 December 2026; one save, male character, level 27; offline, windowed)

| Mod | What was seen in the game |
|---|---|
| Customizable Keyboard and Mouse Icons (179), reticle | The lock-on mark is a small white dot |
| Royal HUD (57) | Other HUD ornaments, soul icon, status icons and its own lock mark |
| Soul Value Icons (51) | Soul items show their value (200, 400, 800, 1,000) |
| Hi-Res Font with Button Glyphs (53) | Thinner, sharper letters |
| Gray outline removal (8) | No visible difference from the game without it (menus, HUD and inventory) |
| Better Archstones (32), warpmod_nocheat | The 1-1 Archstone offers the five worlds; travel 1-1 to 2-2 to 5-1; cancel works |
| Storm Ruler Anywhere (44), combined with Better Archstones | The sword is given on entering 1-1 and its wind blade turns on and off; travel still works |
| Unisex Armor Simplified (114) | The male character could wear the Dull Gold Armor |
| Consumables Weight Nothing (137) | Consumables weigh 0.0 (burden 91.0 to 71.4) |
| Multiplayer Overhaul (120), with fog walls | The four bosses of world 1 have four times the health (1-1: 1035 to 4140) |
| Demon's Souls - Demastered (142) | Low-resolution textures, fonts and menus everywhere |
| Restored 6th Archstone (201), golden-bright | The broken stone is whole, with its wings and light |
| Modern Roll for DeS (113) | The heavy roll repeats every 0.82 s (never faster than 1.25 s without it) |
| Rusted Embers (122) | With its two locked files taken out by hand: the game runs, the Nexus and area names change, 1-1, 2-1, 3-1 and 5-1 are changed and all six areas load. The manager's own install, which also keeps the sixth Archstone closed, has not been run in the game yet |
| Demon's Souls PC Remaster (106) | Loads and shows in the Nexus (21 December 2026) |

Turning gameplay mods off on the same save worked: the save loads and the Archstone is as before (the Storm Ruler stays in the bag and the armour stays worn).

Royal HUD and the reticle of 179 are in the same menu file. With the reticle higher in the list, combining them shows both (Royal HUD's look and the small white mark). With Royal HUD higher, only Royal HUD shows: both change the lock mark, so combining cannot keep the reticle.

A mod that has only `menu\menu.tpf` (not `menu.tpf.dcx`) changes nothing: the game never opens that file. The manager now says so and offers Fix it.

**Not proven**

- Modern Roll's longer untouchable time.
- Multiplayer Overhaul online, and its fog walls.
- Better Archstones in worlds 3 and 4, on a save without that unlock, and the cheat version.
- Storm Ruler Anywhere on its own.
- Unisex Armor beyond the Dull Gold Armor, which was put in the bag by editing the test save.
- Rusted Embers' new area, and anything past the arrival points.
- Any mod on another save, another disc region or in co-op.

## Needs an extra step

| Mod | Author | Default server | Checked | Notes |
|---|---|---|---|---|
| [Demon's Souls Multiplayer Overhaul (Adjusted)](https://www.nexusmods.com/demonssouls/mods/184) | xTheSymPhoNic | Turns off | Page only | Adjusted version of Multiplayer Overhaul (120). The page may ask you to install that one first. Its folder path is for another version of the game |
| [FreeCam Teleport (RPCS3 patch)](https://www.nexusmods.com/demonssouls/mods/187) | Vergervan | Turns off | Page only | RPCS3 patch file. Soulbrandt reads these, but not every patch applies |
| [Luck and Drop Rate Fixes](https://www.nexusmods.com/demonssouls/mods/197) | EURONOMOS | Turns off | Page only | RPCS3 patch file, which Soulbrandt reads (not every patch applies). The optional drop table change needs the Smithbox editor |
| [Offline Monks Head Collar and Head Wrappings (Soulbrandt)](https://www.nexusmods.com/demonssouls/mods/200) | RaptorMelonMods | Turns off | Author | Comes as an xdelta patch you apply to your own parameter file first (steps on the page). The page says it was tested with Soulbrandt 0.2.1 |

## Not yet

| Mod | Author | Default server | Checked | Notes |
|---|---|---|---|---|
| [DemonsSouls Item Randomiser](https://www.nexusmods.com/demonssouls/mods/22) | Keeko | Turns off | Files | A Windows program that shuffles your parameter file. Installing the download as it is does nothing |
| [Demon's Souls Omni-Directional Rolling Mod](https://www.nexusmods.com/demonssouls/mods/192) | hamzafallahi | Turns off | Files | RPCS3 patch file. It adds new code to the game program, and Soulbrandt says it does not build that kind of patch yet |

## Made for another game version

| Mod | Author | Default server | Checked | Notes |
|---|---|---|---|---|
| [Demon's Souls (remake) icons port](https://www.nexusmods.com/demonssouls/mods/35) | LeandAquin | Stays on | Page only | Page written for BLES00932. Replaces the whole menu texture file |
| [HD Spanish Fonts and Xbox buttons on menu](https://www.nexusmods.com/demonssouls/mods/46) | Mora2403 - Vahellis - SJalltheway5 - SonofUgly - EddyHg80 - NakuNeko | Stays on | Page only | Made for BLES00932 (Spanish) |
| [Archstone Mod and Other changes REAMAKE](https://www.nexusmods.com/demonssouls/mods/37) | LeandAquin | Stays on | Page only | Page written for BLES00932. Replaces the whole menu texture file |
| [Demon's Souls - Nova Traducao PT-BR](https://www.nexusmods.com/demonssouls/mods/182) | AudaxTenebra e IvoryMage | Stays on | Page only | The page recommends the European version |
| [RUS Xbox buttons for rus version](https://www.nexusmods.com/demonssouls/mods/54) | Zinerka | Stays on | Page only | For a Russian version of the game |
| [Improved French texts](https://www.nexusmods.com/demonssouls/mods/52) | McJ0hns0n | Stays on | Page only | Made for BLES00932 (French) |
| [Ascended Demon's Souls](https://www.nexusmods.com/demonssouls/mods/188) | vanbuinen | Turns off | Page only | Whole-game overhaul for BLES00932 |
| [Demons Souls en catala - PS3](https://www.nexusmods.com/demonssouls/mods/186) | jagerjulia | Stays on | Page only | Replaces the Spanish text folders |

## Not known

| Mod | Author | Default server | Checked | Notes |
|---|---|---|---|---|
| [HemEnv Lighting mod](https://www.nexusmods.com/demonssouls/mods/70) | Crest | ? | Page only | The page does not say which files it changes |
| [More Transparent Spirit Form Glow](https://www.nexusmods.com/demonssouls/mods/157) | Arthandas | Stays on | Page only | Changes a shader made for the PS3. Not known if Soulbrandt uses it |
| [Demon's Souls Italian Translation Remake](https://www.nexusmods.com/demonssouls/mods/140) | Steniichi | Stays on | Page only | Italian text. The page does not say which game version it is for |
| [Kuwahara Filter (PS3) (NO-RESHADE)](https://www.nexusmods.com/demonssouls/mods/161) | NPO | Stays on | Page only | Shader written for the PS3. Not known if Soulbrandt uses it |

## Not a Soulbrandt mod

| Mod | Author | Why |
|---|---|---|
| [(OBSOLETE) Missing Geometry Fix (RPCS3)](https://www.nexusmods.com/demonssouls/mods/39) | SJalltheway5 | RPCS3 fix. The author marks it obsolete |
| [Ultimate ReShade Pack by Boczekek](https://www.nexusmods.com/demonssouls/mods/172) | Boczekek | ReShade preset. ReShade is a separate program you install yourself |
| [Boletaria Embers - ReShade](https://www.nexusmods.com/demonssouls/mods/28) | TheMightyOreo | ReShade preset. ReShade is a separate program you install yourself |
| [Demon's Souls Remastered ReShade](https://www.nexusmods.com/demonssouls/mods/42) | DarknessRadio | ReShade preset. ReShade is a separate program you install yourself |
| [SL1 Savegame for PvP - all items and magic](https://www.nexusmods.com/demonssouls/mods/108) | ottstein | A saved game, not a mod |
| [Dark-Themed icons and backgrounds for RPCS3 and Steam](https://www.nexusmods.com/demonssouls/mods/102) | Boczekek | Icons for the RPCS3 and Steam libraries |
| [Demon's Souls Remake (PS5) Cheat Table for KytyPS5](https://www.nexusmods.com/demonssouls/mods/198) | awesome5mc | For the PS5 remake, not the PS3 game |
| [Demon's Souls cheat table](https://www.nexusmods.com/demonssouls/mods/196) | Raysikk | Cheat Engine table made for Soulbrandt. Used from outside the game, so there is nothing to install as a mod |
| [How to Mod Demon's Souls](https://www.nexusmods.com/demonssouls/mods/21) | Vahellis | A modding tutorial, not a mod |
| [Demon's Souls Seamless Co-op](https://www.nexusmods.com/demonssouls/mods/189) | himingal | Its installer patches RPCS3 |
| [Move camera with mouse and change FOV for rpcs3 Demon's Souls](https://www.nexusmods.com/demonssouls/mods/175) | imedved | Cheat Engine script for RPCS3 |
| [Save Editor for Demon's Souls](https://www.nexusmods.com/demonssouls/mods/195) | TheDVMN | Save editor for RPCS3 saves, not a mod |
| [Demon's Souls Mod Manager](https://www.nexusmods.com/demonssouls/mods/174) | Gerco | Another mod manager, not a mod |
| [UI Mask for Reshade](https://www.nexusmods.com/demonssouls/mods/145) | RaketiTRB | Mask file for ReShade, a separate program |
| [ReShade](https://www.nexusmods.com/demonssouls/mods/117) | Mint | ReShade preset. ReShade is a separate program you install yourself |
| [Demon's Souls saves begining of first NG RPCS3](https://www.nexusmods.com/demonssouls/mods/159) | Yugi939 | A saved game, not a mod |
| [UI Mask for Royal HUD](https://www.nexusmods.com/demonssouls/mods/178) | KingOfWormsDFU | Mask file for ReShade, a separate program |
| [ReShadePreset](https://www.nexusmods.com/demonssouls/mods/158) | ReShade | ReShade preset. ReShade is a separate program you install yourself |
| [Vanilla like ReShade](https://www.nexusmods.com/demonssouls/mods/160) | Rioga | ReShade preset. ReShade is a separate program you install yourself |
| [(OBSELETE) Lacari's Notebook - Ray-Traced preset](https://www.nexusmods.com/demonssouls/mods/171) | Federal Bureau of Investigation | ReShade preset. ReShade is a separate program you install yourself |
| [MR NOOP](https://www.nexusmods.com/demonssouls/mods/194) | ALAJMImods | For the PS5 remake, not the PS3 game |

## About this list

- Each page was read once, on 2026-12-23. Mods change, so check the mod's page before you install.
- No mod files are hosted here. The names link to Nexus Mods, and all credit goes to the authors.
- Being on this list, or under "Not a Soulbrandt mod", says nothing about a mod's quality.
