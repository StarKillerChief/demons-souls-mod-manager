# Third party notices

## Vendored libraries

| Component | Where | Licence | Notes |
|---|---|---|---|
| **miniz** 11.0.2 (Rich Geldreich, RAD Game Tools, Valve Software) | `third_party/miniz/` (`miniz.c`, `miniz.h`, licence in `third_party/miniz/LICENSE`) | MIT | zip reading and the raw deflate used by the tests |

Only miniz is vendored. No other third party header or library is included, so there is nothing else to list. (A UI
milestone will add RmlUi, SDL3 and their dependencies here when they are pinned.)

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
| path checks in `zip_reader.cpp` | `paths` |

The "date from days" helpers in `src/core/util.cpp` follow Howard Hinnant's public domain date algorithms.

## Read, not copied

Soulbrandt (JonathanDC64/Soulbrandt) documents the mods folder contract and its source was read to confirm behaviour.
Its licence is not ours and **no code from it is used**; the rules in `src/core/classify.cpp` and
`src/core/load_order.cpp` were written from the documented behaviour. Soulbrandt's mod documentation is the reference
for the contract (`docs/soulbrandt-contract.md`).
