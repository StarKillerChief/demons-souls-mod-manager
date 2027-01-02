# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.25)
project(desmm VERSION 0.1.5 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 11)

option(DESMM_BUILD_TESTS "Build the unit tests" ON)

# --- miniz (MIT), vendored ---------------------------------------------------------------------------------------
add_library(desmm_miniz STATIC third_party/miniz/miniz.c)
target_include_directories(desmm_miniz PUBLIC third_party/miniz)
if(MSVC)
    target_compile_options(desmm_miniz PRIVATE /w)
endif()

# --- .7z / .rar reading: libarchive + zlib + liblzma + bzip2, static, from pinned trees outside the repository -------------
set(DESMM_ARCHIVE_DEPS_DIR "C:/BoletariaWork/deps/archive" CACHE PATH "Folder with the pinned libarchive, zlib, xz and bzip2 source trees")
option(DESMM_BUILD_ARCHIVES "Read .7z and .rar mods (needs the pinned sources; see cmake/ArchivePins.cmake)" ON)
set(DESMM_ARCHIVE_DEPS_OK FALSE)
if(DESMM_BUILD_ARCHIVES)
    include(cmake/ArchiveDeps.cmake)
    if(NOT DESMM_ARCHIVE_DEPS_OK)
        message(WARNING "The archive sources were not found in ${DESMM_ARCHIVE_DEPS_DIR}: this build refuses .7z and .rar (see cmake/ArchivePins.cmake)")
    endif()
endif()

# --- core ---------------------------------------------------------------------------------------------------------
add_library(desmm_core STATIC
    src/core/util.cpp
    src/core/write_plan.cpp
    src/core/file_safety.cpp
    src/core/delta.cpp
    src/core/error.cpp
    src/core/json.cpp
    src/core/json_write.cpp
    src/core/sha256.cpp
    src/core/platform.cpp
    src/core/http.cpp
    src/core/http_winhttp.cpp
    src/core/browser_profile.cpp
    src/core/locator.cpp
    src/core/load_order.cpp
    src/core/profile.cpp
    src/core/classify.cpp
    src/core/compat.cpp
    src/core/despatcher.cpp
    src/core/convert.cpp
    src/core/vcdiff.cpp
    src/core/rpcs3_patch.cpp
    src/core/adapt.cpp
    src/core/param.cpp
    src/core/recipes.cpp
    src/core/randomizer.cpp
    src/core/randomizer_game.cpp
    src/core/manager_randomizer.cpp
    src/core/pair.cpp
    src/core/incompatible.cpp
    src/core/conflicts.cpp
    src/core/texmerge.cpp
    src/core/media.cpp
    src/core/merge.cpp
    src/core/zip_reader.cpp
    src/core/archive_la.cpp
    src/core/roots.cpp
    src/core/state.cpp
    src/core/process_lock.cpp
    src/core/download.cpp
    src/core/sources.cpp
    src/core/nexus.cpp
    src/core/nexus_platform.cpp
    src/core/nexus_oauth.cpp
    src/core/restore.cpp
    src/core/manager.cpp
    src/core/manager_install.cpp
    src/core/manager_json.cpp
    src/core/manager_catalog.cpp
    src/core/manager_nexus.cpp
    src/core/version.cpp
    src/core/catalog.cpp
    src/core/catalog_builtin.cpp
    src/core/collection.cpp
    src/core/runner.cpp
    src/core/updates.cpp
    src/core/report_set.cpp
    src/core/art.cpp
    src/core/ui_kit.cpp
    src/core/requirements.cpp
    src/core/manager_requirements.cpp
    src/core/requirement_queue.cpp
    "${CMAKE_BINARY_DIR}/generated/requirements_data.cpp"
)
# the two reviewed data files (data/) are compiled in
file(READ "${CMAKE_SOURCE_DIR}/data/requirements_curated.json" DESMM_CURATED_JSON)
file(READ "${CMAKE_SOURCE_DIR}/data/soulbrandt_has.json" DESMM_COVERS_JSON)
configure_file(src/core/requirements_data.cpp.in "${CMAKE_BINARY_DIR}/generated/requirements_data.cpp" @ONLY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS data/requirements_curated.json data/soulbrandt_has.json)
target_compile_definitions(desmm_core PUBLIC DESMM_VERSION="${PROJECT_VERSION}")   # the only place the number is written is project() above
target_include_directories(desmm_core PUBLIC include)
target_link_libraries(desmm_core PRIVATE desmm_miniz)
target_include_directories(desmm_core PRIVATE src/core)
if(DESMM_ARCHIVE_DEPS_OK)
    target_link_libraries(desmm_core PRIVATE desmm_archive)
    target_compile_definitions(desmm_core PUBLIC DESMM_HAVE_LIBARCHIVE)
    target_link_libraries(desmm_core PRIVATE liblzma)   # xdelta3's secondary compression (vcdiff.cpp)
    target_compile_definitions(desmm_core PRIVATE DESMM_HAVE_LZMA LZMA_API_STATIC)
    target_include_directories(desmm_core PRIVATE ${_xz_src}/src/liblzma/api)
endif()
if(WIN32)
    target_link_libraries(desmm_core PUBLIC winhttp version crypt32 advapi32 bcrypt ws2_32)
    target_compile_definitions(desmm_core PUBLIC UNICODE _UNICODE)
endif()
if(MSVC)
    target_compile_options(desmm_core PRIVATE /W4 /permissive- /utf-8)
    target_compile_definitions(desmm_core PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(desmm_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

# --- C ABI: a static library (and a DLL for loading inside the game) -----------------------------------------------
add_library(desmm_capi STATIC src/capi/desmm_capi.cpp)
target_link_libraries(desmm_capi PUBLIC desmm_core)
target_compile_definitions(desmm_capi PUBLIC DESMM_STATIC)
if(MSVC)
    target_compile_options(desmm_capi PRIVATE /W4 /permissive- /utf-8)
endif()

add_library(desmm_shared SHARED src/capi/desmm_capi.cpp)
set_target_properties(desmm_shared PROPERTIES OUTPUT_NAME desmm_abi)   # desmm.exe owns the name "desmm"
target_link_libraries(desmm_shared PRIVATE desmm_core)
target_compile_definitions(desmm_shared PRIVATE DESMM_BUILDING_DLL)
if(MSVC)
    target_compile_options(desmm_shared PRIVATE /W4 /permissive- /utf-8)
endif()

# --- CLI ----------------------------------------------------------------------------------------------------------
add_executable(desmm_cli src/cli/main.cpp)
if(MSVC)
    target_link_options(desmm_cli PRIVATE /DEPENDENTLOADFLAG:0x800)
    target_link_options(desmm_shared PRIVATE /DEPENDENTLOADFLAG:0x800)
endif()
set_target_properties(desmm_cli PROPERTIES OUTPUT_NAME desmm)
target_link_libraries(desmm_cli PRIVATE desmm_capi desmm_core)
if(WIN32)
    target_link_libraries(desmm_cli PRIVATE shell32)
endif()
if(MSVC)
    target_compile_options(desmm_cli PRIVATE /W4 /permissive- /utf-8)
    target_compile_definitions(desmm_cli PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()


# --- UI: pure-CPU support (strings, navigation, header baking, views); needs no SDL, so it is unit tested ----------------
add_library(desmm_ui_support STATIC
    src/ui/nav.cpp
    src/ui/loc.cpp
    src/ui/input.cpp
    src/ui/hero.cpp
    src/ui/views.cpp
    src/ui/views_random.cpp
    src/ui/osk.cpp
    src/ui/views_overlay.cpp
    src/ui/video_player_win32.cpp
    src/ui/views_catalog.cpp
    src/ui/views_updates.cpp
    src/ui/views_requirements.cpp
    src/ui/backend_fixture_requirements.cpp
    src/ui/catalog_rows.cpp
    src/ui/compat_ui.cpp
    src/ui/backend_fixture.cpp
    src/ui/backend_fixture_nexus.cpp
    src/ui/image_decode.cpp
    src/ui/cmdline.cpp
    src/ui/redact.cpp
    # the Nexus download window: its rules and flow (no window needed) and, on Windows, its drawing and WebView2
    src/ui/nexus_window_logic.cpp
    src/ui/nexus_window_guard.cpp
    src/ui/nexus_flow.cpp
    src/ui/nexus_chrome.cpp
    src/ui/nexus_window_win32.cpp
)
set(DESMM_WEBVIEW2_DIR "C:/BoletariaWork/deps/webview2" CACHE PATH "Folder with the pinned WebView2 SDK package (cmake/WebView2Pins.cmake)")
if(WIN32)
    include(cmake/WebView2.cmake)
endif()
# libwebp (BSD-3-Clause), decoder only: Nexus serves every picture as WebP
file(GLOB DESMM_WEBP_SRC CONFIGURE_DEPENDS third_party/libwebp/src/dec/*.c third_party/libwebp/src/dsp/*.c third_party/libwebp/src/utils/*.c)
add_library(desmm_webp STATIC ${DESMM_WEBP_SRC})
target_include_directories(desmm_webp PUBLIC third_party/libwebp)
if(MSVC)
    target_compile_options(desmm_webp PRIVATE /w)
endif()
target_include_directories(desmm_ui_support PRIVATE third_party/stb)
target_link_libraries(desmm_ui_support PUBLIC desmm_webp)
target_include_directories(desmm_ui_support PUBLIC src)
target_link_libraries(desmm_ui_support PUBLIC desmm_core)
if(WIN32)
    target_link_libraries(desmm_ui_support PUBLIC gdi32 msimg32 user32 ole32 dwmapi shell32 advapi32 wintrust crypt32)
endif()
if(DESMM_WEBVIEW2_OK)
    target_link_libraries(desmm_ui_support PRIVATE desmm_webview2)
    target_compile_definitions(desmm_ui_support PUBLIC DESMM_HAVE_WEBVIEW2)
endif()
target_compile_features(desmm_ui_support PUBLIC cxx_std_20)
if(MSVC)
    target_compile_options(desmm_ui_support PRIVATE /W4 /permissive- /utf-8)
    target_compile_definitions(desmm_ui_support PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()

# --- UI: the window (RmlUi + FreeType + SDL3, pinned sources outside the repository) -------------------------------------
set(DESMM_UI_DEPS_DIR "C:/BoletariaWork/deps/ui" CACHE PATH "Folder with the pinned RmlUi, FreeType and SDL3 source trees")
option(DESMM_BUILD_UI "Build the desktop window (needs the pinned UI sources)" ON)
if(DESMM_BUILD_UI)
    include(cmake/UiDeps.cmake)
endif()
if(DESMM_BUILD_UI AND DESMM_UI_DEPS_OK)
    set(_be "${DESMM_RMLUI_SRC}/Backends")
    add_library(desmm_ui_rml_sdl STATIC ${_be}/RmlUi_Platform_SDL.cpp)
    target_include_directories(desmm_ui_rml_sdl PUBLIC ${_be})
    target_compile_definitions(desmm_ui_rml_sdl PUBLIC RMLUI_SDL_VERSION_MAJOR=3)
    target_link_libraries(desmm_ui_rml_sdl PUBLIC RmlUi::Core SDL3::SDL3-static)
    if(MSVC)
        target_compile_options(desmm_ui_rml_sdl PRIVATE /w)
    endif()

    add_library(desmm_ui_lib STATIC
        src/ui/app.cpp
        src/ui/text_check.cpp
        src/ui/app_catalog.cpp
        src/ui/app_nexus.cpp
        src/ui/app_nexus_window.cpp
        src/ui/app_updates.cpp
        src/ui/app_requirements.cpp
        src/ui/backend_core_requirements.cpp
        src/ui/update_service.cpp
        src/ui/app_random.cpp
        src/ui/app_overlay.cpp
        src/ui/render_sdl.cpp
        src/ui/hero_painter.cpp
        src/ui/backdrop_painter.cpp
        src/ui/backend_core.cpp
        src/ui/backend_core_catalog.cpp
        src/ui/backend_core_nexus.cpp
        src/ui/fake_net.cpp
        src/ui/platform_ui.cpp
    )
    target_link_libraries(desmm_ui_lib PUBLIC desmm_ui_support desmm_core desmm_miniz desmm_ui_rml_sdl)
    if(WIN32)
        target_link_libraries(desmm_ui_lib PUBLIC psapi)
    endif()
    if(MSVC)
        target_compile_options(desmm_ui_lib PRIVATE /W4 /permissive- /utf-8)
        target_compile_definitions(desmm_ui_lib PRIVATE _CRT_SECURE_NO_WARNINGS)
    endif()

    add_executable(desmm_ui WIN32 src/ui/main.cpp)
    if(WIN32)
        enable_language(RC)
        target_sources(desmm_ui PRIVATE src/ui/desmm.rc)
    endif()
    set_target_properties(desmm_ui PROPERTIES OUTPUT_NAME desmm-ui)
    target_link_libraries(desmm_ui PRIVATE desmm_ui_lib)
    if(MSVC)
        target_compile_options(desmm_ui PRIVATE /W4 /permissive- /utf-8)
        target_compile_definitions(desmm_ui PRIVATE _CRT_SECURE_NO_WARNINGS)
        target_link_options(desmm_ui PRIVATE /ENTRY:mainCRTStartup)
    endif()
    # The window loads its layout, strings, fonts and icons from an assets folder beside the program.
    if(MSVC)
        target_link_options(desmm_ui PRIVATE /DEPENDENTLOADFLAG:0x800)   # static imports: System32 only
    endif()
    add_custom_command(TARGET desmm_ui POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_SOURCE_DIR}/assets" "$<TARGET_FILE_DIR:desmm_ui>/assets"
        COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_SOURCE_DIR}/tests/fixtures/catalog/index.json" "$<TARGET_FILE_DIR:desmm_ui>/fixtures/catalog-index.json")
    set(DESMM_UI_BUILT TRUE)
else()
    message(STATUS "UI window not built (set DESMM_UI_DEPS_DIR to the folder with the pinned sources)")
endif()

# --- tests ---------------------------------------------------------------------------------------------------------
if(DESMM_BUILD_TESTS)
    enable_testing()
    add_executable(desmm_tests
        tests/test_main.cpp
        tests/helpers.cpp
        tests/test_load_order.cpp
        tests/test_ui_kit.cpp
        tests/test_art.cpp
        tests/test_classify.cpp
        tests/test_compat.cpp
        tests/test_convert.cpp
        tests/test_media.cpp
        tests/test_fuzz.cpp
        tests/test_safety.cpp
        tests/test_vcdiff.cpp
        tests/test_adapt.cpp
        tests/test_recipes.cpp
        tests/test_rpcs3_patch.cpp
        tests/test_soulbrandt022.cpp
        tests/test_conflicts.cpp
        tests/test_merge.cpp
        tests/test_ingame_bugs.cpp
        tests/test_zip.cpp
        tests/test_archives.cpp
        tests/test_install.cpp
        tests/test_restore.cpp
        tests/test_file_safety.cpp
        tests/test_download.cpp
        tests/test_misc.cpp
        tests/test_lock.cpp
        tests/test_ui.cpp
        tests/test_catalog.cpp
        tests/test_nexus.cpp
        tests/test_nexus_oauth.cpp
        tests/test_nexus_ui.cpp
        tests/test_requirements.cpp
        tests/test_nexus_window.cpp
        tests/test_safety_nexus.cpp
        tests/test_updates.cpp
        tests/test_randomizer.cpp
        tests/test_integration_safety.cpp
        tests/test_security_review.cpp
    )
    target_link_libraries(desmm_tests PRIVATE desmm_capi desmm_miniz desmm_ui_support)
    if(WIN32)
        target_link_libraries(desmm_tests PRIVATE psapi)
    endif()
    if(TARGET desmm_ui_lib)
        target_link_libraries(desmm_tests PRIVATE desmm_ui_lib)   # the window controller itself (no window): the Collections tests drive App::dispatch
        target_compile_definitions(desmm_tests PRIVATE DESMM_TEST_HAS_UI)
    endif()
    if(WIN32)
        target_link_libraries(desmm_tests PRIVATE ws2_32)   # the local servers of the window and safety tests
    endif()
    if(DESMM_ARCHIVE_DEPS_OK)
        target_link_libraries(desmm_tests PRIVATE desmm_archive_writer)   # the 7-Zip writer: the tests build .7z files themselves
        target_link_libraries(desmm_tests PRIVATE liblzma)
        target_compile_definitions(desmm_tests PRIVATE DESMM_HAVE_LZMA LZMA_API_STATIC)
        target_include_directories(desmm_tests PRIVATE ${_xz_src}/src/liblzma/api)
    endif()
    if(MSVC)
        target_compile_options(desmm_tests PRIVATE /W4 /permissive- /utf-8)
        target_compile_definitions(desmm_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
    endif()
    target_compile_definitions(desmm_tests PRIVATE DESMM_TEST_ROOT="${CMAKE_BINARY_DIR}/test-tmp" DESMM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
    add_test(NAME desmm_unit COMMAND desmm_tests)
    # the dependency pin check (cmake/CheckPin.cmake) on a throw-away repository
    add_test(NAME desmm_pin_check COMMAND ${CMAKE_COMMAND} -DWORK=${CMAKE_BINARY_DIR}/pin-check -DSOURCE=${CMAKE_SOURCE_DIR} -P ${CMAKE_SOURCE_DIR}/tests/pin_check.cmake)
    # the window's controller / keyboard / mouse navigation checks (tools/nav_e2e.py): scripted input on made-up data, the
    # look-alike art, the default window size; known bugs are expected failures there, anything new fails this test
    if(DESMM_UI_BUILT)
        find_package(Python3 COMPONENTS Interpreter QUIET)
        if(Python3_Interpreter_FOUND)
            add_test(NAME desmm_nav_e2e COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tools/nav_e2e.py" --exe "$<TARGET_FILE:desmm_ui>"
                     --out "${CMAKE_BINARY_DIR}/nav-e2e" --sizes 1180x780 --no-sheets --no-kit-game)
            set_tests_properties(desmm_nav_e2e PROPERTIES TIMEOUT 900)
            # the idle cost of the window with the moving fog (tools/bench_idle.py, docs/performance.md): fog on vs off on 4
            # CPUs, a hidden window, made-up data. About a minute and it wants a quiet PC, so it is opt-in: configure with
            # -DDESMM_PERF_TESTS=ON, then  ctest --preset release -L perf  (otherwise it is listed as disabled and skipped)
            add_test(NAME desmm_bench_idle COMMAND ${Python3_EXECUTABLE} "${CMAKE_SOURCE_DIR}/tools/bench_idle.py" --exe "$<TARGET_FILE:desmm_ui>"
                     --quick --seconds 20 --max-fog-pct 2.0 --out "${CMAKE_BINARY_DIR}/bench-idle")
            set_tests_properties(desmm_bench_idle PROPERTIES TIMEOUT 300 LABELS perf RUN_SERIAL TRUE)
            if(NOT DESMM_PERF_TESTS)
                set_tests_properties(desmm_bench_idle PROPERTIES DISABLED TRUE)
            endif()
        endif()
    endif()
    # a stand-in program for tools/ui_e2e.py (checks the Play button starts the right file from the right folder)
    add_executable(desmm_fake_soulbrandt tests/fake_soulbrandt.cpp)
    # a harness for tools/art_compare.py (the art port against Pillow, on synthetic images) and for running the extraction by hand
    add_executable(desmm_art_dev tests/art_dev.cpp)
    target_link_libraries(desmm_art_dev PRIVATE desmm_core desmm_miniz)
    if(WIN32)
        target_link_libraries(desmm_art_dev PRIVATE psapi)
    endif()
    if(DESMM_ARCHIVE_DEPS_OK)
        target_link_libraries(desmm_art_dev PRIVATE desmm_archive_writer)
    endif()
endif()
