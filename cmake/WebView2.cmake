# SPDX-License-Identifier: MIT
# Unpacks the pinned WebView2 SDK into the build folder. Sets DESMM_WEBVIEW2_OK and defines the target desmm_webview2.
include(${CMAKE_CURRENT_LIST_DIR}/WebView2Pins.cmake)

set(DESMM_WEBVIEW2_OK FALSE)
set(_pkg "${DESMM_WEBVIEW2_DIR}/${DESMM_PIN_WEBVIEW2_FILE}")
if(NOT EXISTS "${_pkg}")
    message(STATUS "WebView2: ${_pkg} not found (see cmake/WebView2Pins.cmake); the Nexus download window uses the browser instead")
    return()
endif()
file(SHA256 "${_pkg}" _sha)
if(NOT _sha STREQUAL DESMM_PIN_WEBVIEW2_SHA256)
    message(FATAL_ERROR "WebView2: ${_pkg} has SHA-256 ${_sha}, expected the pinned ${DESMM_PIN_WEBVIEW2_SHA256}")
endif()
set(_out "${CMAKE_BINARY_DIR}/webview2-${DESMM_PIN_WEBVIEW2_VERSION}")
if(NOT EXISTS "${_out}/build/native/include/WebView2.h")
    file(ARCHIVE_EXTRACT INPUT "${_pkg}" DESTINATION "${_out}"
         PATTERNS "build/native/include/*" "build/native/x64/WebView2LoaderStatic.lib" "LICENSE.txt" "NOTICE.txt")
endif()
add_library(desmm_webview2 INTERFACE)
target_include_directories(desmm_webview2 SYSTEM INTERFACE "${_out}/build/native/include")
target_link_libraries(desmm_webview2 INTERFACE "${_out}/build/native/x64/WebView2LoaderStatic.lib" version shlwapi)
set(DESMM_WEBVIEW2_OK TRUE)
