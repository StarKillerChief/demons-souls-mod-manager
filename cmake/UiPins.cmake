# SPDX-License-Identifier: MIT
# Exact upstream tags and commits of the UI dependencies. Their source trees live OUTSIDE this repository
# (DESMM_UI_DEPS_DIR); configure refuses a tree whose HEAD is not the pinned commit.
#
#   git clone --depth 1 --branch 6.3               https://github.com/mikke89/RmlUi.git       RmlUi-6.3
#   git clone --depth 1 --branch VER-2-14-3        https://github.com/freetype/freetype.git   freetype-VER-2-14-3
#   git clone --depth 1 --branch release-3.4.18    https://github.com/libsdl-org/SDL.git      SDL3-3.4.18
set(DESMM_PIN_RMLUI_DIR     "RmlUi-6.3")
set(DESMM_PIN_RMLUI_COMMIT  "ba95ffe8bfb6370efb2cdcca927eaad4710c5413")
set(DESMM_PIN_FREETYPE_DIR     "freetype-VER-2-14-3")
set(DESMM_PIN_FREETYPE_COMMIT  "0a0221a1347e2f1e07c395263540026e9a0aa7c7")
set(DESMM_PIN_SDL_DIR     "SDL3-3.4.18")
set(DESMM_PIN_SDL_COMMIT  "829a65d769d935c4852f8159e964312c0957260a")
