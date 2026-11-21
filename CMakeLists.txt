# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.25)
project(desmm VERSION 0.1.0 LANGUAGES C CXX)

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

# --- core ---------------------------------------------------------------------------------------------------------
add_library(desmm_core STATIC
    src/core/util.cpp
    src/core/error.cpp
    src/core/json.cpp
    src/core/json_write.cpp
    src/core/sha256.cpp
    src/core/platform.cpp
    src/core/http.cpp
    src/core/http_winhttp.cpp
    src/core/locator.cpp
    src/core/load_order.cpp
    src/core/classify.cpp
    src/core/conflicts.cpp
    src/core/zip_reader.cpp
    src/core/roots.cpp
    src/core/state.cpp
    src/core/process_lock.cpp
    src/core/download.cpp
    src/core/sources.cpp
    src/core/restore.cpp
    src/core/manager.cpp
    src/core/manager_install.cpp
    src/core/manager_json.cpp
)
target_include_directories(desmm_core PUBLIC include)
target_link_libraries(desmm_core PRIVATE desmm_miniz)
if(WIN32)
    target_link_libraries(desmm_core PUBLIC winhttp version)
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
set_target_properties(desmm_cli PROPERTIES OUTPUT_NAME desmm)
target_link_libraries(desmm_cli PRIVATE desmm_capi)
if(WIN32)
    target_link_libraries(desmm_cli PRIVATE shell32)
endif()
if(MSVC)
    target_compile_options(desmm_cli PRIVATE /W4 /permissive- /utf-8)
    target_compile_definitions(desmm_cli PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()

# --- tests ---------------------------------------------------------------------------------------------------------
if(DESMM_BUILD_TESTS)
    enable_testing()
    add_executable(desmm_tests
        tests/test_main.cpp
        tests/helpers.cpp
        tests/test_load_order.cpp
        tests/test_classify.cpp
        tests/test_conflicts.cpp
        tests/test_zip.cpp
        tests/test_install.cpp
        tests/test_restore.cpp
        tests/test_download.cpp
        tests/test_misc.cpp
        tests/test_lock.cpp
    )
    target_link_libraries(desmm_tests PRIVATE desmm_capi desmm_miniz)
    if(MSVC)
        target_compile_options(desmm_tests PRIVATE /W4 /permissive- /utf-8)
        target_compile_definitions(desmm_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
    endif()
    target_compile_definitions(desmm_tests PRIVATE DESMM_TEST_ROOT="${CMAKE_BINARY_DIR}/test-tmp")
    add_test(NAME desmm_unit COMMAND desmm_tests)
endif()
