# SPDX-License-Identifier: MIT
# Config shim: tells RmlUi's find_package(Freetype) that the Freetype::Freetype target already exists
# (built from the pinned source tree by src/frontend/CMakeLists.txt).
set(Freetype_FOUND TRUE)
set(FREETYPE_FOUND TRUE)
set(FREETYPE_VERSION_STRING "2.14.3")
