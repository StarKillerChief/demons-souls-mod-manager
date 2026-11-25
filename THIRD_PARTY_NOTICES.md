# Third party notices

## Vendored libraries

| Component | Where | Licence | Notes |
|---|---|---|---|
| **miniz** 11.0.2 (Rich Geldreich, RAD Game Tools, Valve Software) | `third_party/miniz/` (`miniz.c`, `miniz.h`, licence in `third_party/miniz/LICENSE`) | MIT | zip reading and writing (the problem report) and the raw deflate used by the tests |

Only miniz is vendored. The UI's libraries (next section) are **not** in this repository: their source trees are cloned
outside it and compiled in statically.

## UI dependencies (pinned source trees, not committed)

Cloned from the official upstream repositories at exact tags into `C:\BoletariaWork\deps\ui\` (`DESMM_UI_DEPS_DIR`).
`cmake/UiPins.cmake` records the folder names and the exact commits; configure refuses a tree whose `HEAD` differs.

| Component | Tag | Commit | Licence | Upstream |
|---|---|---|---|---|
| **RmlUi** 6.3 | `6.3` | `ba95ffe8bfb6370efb2cdcca927eaad4710c5413` | MIT | github.com/mikke89/RmlUi |
| **FreeType** 2.14.3 | `VER-2-14-3` | `0a0221a1347e2f1e07c395263540026e9a0aa7c7` | FreeType License (FTL), used under the FTL (it is also offered under GPL-2.0) | github.com/freetype/freetype |
| **SDL3** 3.4.18 | `release-3.4.18` | `829a65d769d935c4852f8159e964312c0957260a` | zlib | github.com/libsdl-org/SDL |

FreeType is built without zlib, bzip2, PNG, HarfBuzz and Brotli (outline fonts only). The FTL asks for the
acknowledgement "Portions of this software are copyright (c) The FreeType Project (www.freetype.org). All rights
reserved.", which the About box carries.

`src/ui/render_sdl.cpp` is derived from RmlUi's `RmlUi_Renderer_SDL.cpp` (MIT, Michael R. P. Ragazzon and contributors):
PNG textures load through SDL's built-in reader instead of SDL_image, and colours are converted to straight alpha for
SDL's plain blend mode. RmlUi's own `Backends/RmlUi_Platform_SDL.cpp` is compiled unchanged for the cursor, clipboard and
input translation.

## Font

**TeX Gyre Schola** (regular and bold, OTF): copyright B. Jackowski, J. M. Nowacki and the GUST e-foundry, under the
**GUST Font License** (LPPL-based, redistribution allowed). Files and licence text: `assets/fonts/`
(`GUST-FONT-LICENSE.txt`). No other font is shipped.

## Icons

`assets/icons/*.png` are drawn by `tools/gen_icons.py` in this repository (the shapes follow the approved mockup's line
icons). They are original work, MIT like the code.

## Art that is never here

The header paintings and the Demon's Souls logo are read at run time from the player's own game data
(`<data>\mods-manager\art`) and are never part of this repository, a build or a release.

## Code adapted from our own earlier work

These files started as copies of the BOLETARIA mod platform core (`C:\Projetos\boletaria\src\mods`, MIT, same author,
see its ADR 0008) and were adapted (namespace, error codes, smaller surface). Their licence is this repository's MIT.

| Here | From |
|---|---|
| `src/core/sha256.cpp`, `include/desmm/sha256.hpp` | `sha256` |
| `src/core/json.cpp` (reader), `include/desmm/json.hpp` | `json` |
| `src/core/http.cpp`, `src/core/http_winhttp.cpp`, `include/desmm/http.hpp` | `http`, `http_winhttp` |
| `src/core/zip_reader.cpp` | `package.cpp` (the hazard checks, streaming size enforcement; manifest handling removed) |
| `include/desmm/error.hpp` | `error` |
| `src/ui/nav.*`, `src/ui/loc.*`, `src/ui/input.*` | `src/frontend` of BOLETARIA (navigation graph, string tables, input routing); namespace renamed |
| path checks in `zip_reader.cpp` | `paths` |

The "date from days" helpers in `src/core/util.cpp` follow Howard Hinnant's public domain date algorithms.

## Read, not copied

Soulbrandt (JonathanDC64/Soulbrandt) documents the mods folder contract and its source was read to confirm behaviour.
Its licence is not ours and **no code from it is used**; the rules in `src/core/classify.cpp` and
`src/core/load_order.cpp` were written from the documented behaviour. Soulbrandt's mod documentation is the reference
for the contract (`docs/soulbrandt-contract.md`).

## stb (vendored, milestone 4)

| Component | Where | Licence | Notes |
|---|---|---|---|
| **stb_image** 2.34 and **stb_image_write** (Sean Barrett and contributors) | `third_party/stb/` | MIT or public domain (the choice is stated at the end of each header) | stb_image reads the JPEG and PNG pictures of Nexus mods that the window shows on the cards (JPEG is not covered by SDL's reader); stb_image_write is used by the tests only, to make a synthetic JPEG |
