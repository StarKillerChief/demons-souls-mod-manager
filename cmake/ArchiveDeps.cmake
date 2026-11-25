# SPDX-License-Identifier: MIT
# libarchive 3.8.11 (BSD-2-Clause), static, with zlib, bzip2 and liblzma built from pinned source trees outside this
# repository. Only the 7-Zip and RAR (RAR4, RAR5) readers are used by the manager; the 7-Zip writer is compiled into a
# separate test-only library so the tests can build .7z files at test time. UnRAR is deliberately not used.
# Defines the targets desmm_archive (reader) and desmm_archive_writer (tests only), and DESMM_ARCHIVE_DEPS_OK.
include(${CMAKE_CURRENT_LIST_DIR}/ArchivePins.cmake)

set(DESMM_ARCHIVE_DEPS_OK FALSE)
function(desmm_check_archive_pin dir commit out_ok)
    set(${out_ok} FALSE PARENT_SCOPE)
    if(NOT EXISTS "${DESMM_ARCHIVE_DEPS_DIR}/${dir}")
        message(STATUS "archive: ${DESMM_ARCHIVE_DEPS_DIR}/${dir} not found")
        return()
    endif()
    find_package(Git QUIET)
    if(GIT_FOUND)
        execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${DESMM_ARCHIVE_DEPS_DIR}/${dir}" rev-parse HEAD
                        OUTPUT_VARIABLE _head OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE _rc)
        if(_rc EQUAL 0 AND NOT _head STREQUAL "${commit}")
            message(FATAL_ERROR "archive: ${dir} is at ${_head}, expected the pinned ${commit} (see cmake/ArchivePins.cmake)")
        endif()
    endif()
    set(${out_ok} TRUE PARENT_SCOPE)
endfunction()

desmm_check_archive_pin(${DESMM_PIN_LIBARCHIVE_DIR} ${DESMM_PIN_LIBARCHIVE_COMMIT} _la)
desmm_check_archive_pin(${DESMM_PIN_ZLIB_DIR} ${DESMM_PIN_ZLIB_COMMIT} _zl)
desmm_check_archive_pin(${DESMM_PIN_XZ_DIR} ${DESMM_PIN_XZ_COMMIT} _xz)
desmm_check_archive_pin(${DESMM_PIN_BZIP2_DIR} ${DESMM_PIN_BZIP2_COMMIT} _bz)
if(_la AND _zl AND _xz AND _bz)
    set(DESMM_ARCHIVE_DEPS_OK TRUE)
    set(_la_src "${DESMM_ARCHIVE_DEPS_DIR}/${DESMM_PIN_LIBARCHIVE_DIR}/libarchive")
    set(_zl_src "${DESMM_ARCHIVE_DEPS_DIR}/${DESMM_PIN_ZLIB_DIR}")
    set(_xz_src "${DESMM_ARCHIVE_DEPS_DIR}/${DESMM_PIN_XZ_DIR}")
    set(_bz_src "${DESMM_ARCHIVE_DEPS_DIR}/${DESMM_PIN_BZIP2_DIR}")

    # zlib (zlib licence): static only, no examples.
    set(ZLIB_BUILD_TESTING OFF CACHE BOOL "" FORCE)
    set(ZLIB_BUILD_SHARED OFF CACHE BOOL "" FORCE)
    set(ZLIB_BUILD_STATIC ON CACHE BOOL "" FORCE)
    set(ZLIB_INSTALL OFF CACHE BOOL "" FORCE)
    add_subdirectory(${_zl_src} ${CMAKE_BINARY_DIR}/archive-zlib EXCLUDE_FROM_ALL)

    # xz / liblzma (0BSD): the library only, single-threaded, no tools, no translations.
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
    set(XZ_THREADS "no" CACHE STRING "" FORCE)
    set(XZ_NLS OFF CACHE BOOL "" FORCE)
    set(XZ_DOXYGEN OFF CACHE BOOL "" FORCE)
    foreach(_t XZ XZDEC LZMADEC LZMAINFO SCRIPTS SYMLINKS)
        set(XZ_TOOL_${_t} OFF CACHE BOOL "" FORCE)
    endforeach()
    add_subdirectory(${_xz_src} ${CMAKE_BINARY_DIR}/archive-xz EXCLUDE_FROM_ALL)

    # bzip2 1.0.8 (bzip2 licence, BSD-style): the library files only.
    add_library(desmm_bzip2 STATIC
        ${_bz_src}/blocksort.c ${_bz_src}/bzlib.c ${_bz_src}/compress.c ${_bz_src}/crctable.c
        ${_bz_src}/decompress.c ${_bz_src}/huffman.c ${_bz_src}/randtable.c)
    target_include_directories(desmm_bzip2 PUBLIC ${_bz_src})
    target_compile_definitions(desmm_bzip2 PRIVATE _CRT_SECURE_NO_WARNINGS)
    if(MSVC)
        target_compile_options(desmm_bzip2 PRIVATE /w)
    endif()

    # libarchive: the core, the reader plumbing and the 7-Zip / RAR / RAR5 readers.
    set(_la_files
        archive_acl.c archive_blake2s_ref.c archive_blake2sp_ref.c archive_check_magic.c archive_cryptor.c archive_digest.c
        archive_entry.c archive_entry_copy_stat.c archive_entry_link_resolver.c archive_entry_sparse.c archive_entry_stat.c
        archive_entry_strmode.c archive_entry_xattr.c archive_hmac.c archive_match.c archive_options.c archive_pack_dev.c
        archive_parse_date.c archive_pathmatch.c archive_ppmd7.c archive_ppmd8.c archive_random.c archive_rb.c archive_read.c
        archive_read_add_passphrase.c archive_read_data_into_fd.c archive_read_open_filename.c archive_read_open_memory.c
        archive_read_set_format.c archive_read_set_options.c archive_read_support_filter_none.c
        archive_read_support_format_rar.c
        archive_string.c archive_string_sprintf.c archive_time.c archive_util.c archive_version_details.c archive_virtual.c
        archive_windows.c archive_crc32.c)
    set(_la_srcs)
    foreach(_f ${_la_files})
        if(EXISTS "${_la_src}/${_f}")
            list(APPEND _la_srcs "${_la_src}/${_f}")
        endif()
    endforeach()
    # the 7-Zip and RAR 5 readers come through wrappers that add a memory probe (src/core/archive_probe_*.c)
    list(APPEND _la_srcs ${CMAKE_CURRENT_LIST_DIR}/../src/core/archive_probe_7z.c ${CMAKE_CURRENT_LIST_DIR}/../src/core/archive_probe_rar5.c)
    add_library(desmm_archive STATIC ${_la_srcs})
    target_include_directories(desmm_archive PRIVATE ${CMAKE_CURRENT_LIST_DIR}/archive ${_xz_src}/src/liblzma/api ${_zl_src} ${CMAKE_BINARY_DIR}/archive-zlib ${_bz_src} PUBLIC ${_la_src})
    target_compile_definitions(desmm_archive PUBLIC LIBARCHIVE_STATIC PRIVATE HAVE_CONFIG_H LZMA_API_STATIC _CRT_NONSTDC_NO_WARNINGS _CRT_SECURE_NO_DEPRECATE)
    target_link_libraries(desmm_archive PRIVATE zlibstatic desmm_bzip2 liblzma)
    target_link_libraries(desmm_archive PUBLIC bcrypt)
    if(MSVC)
        target_compile_options(desmm_archive PRIVATE /w)
    endif()

    # Test-only: the 7-Zip writer, so tests can create .7z archives from synthetic data at test time.
    set(_lw_files archive_write.c archive_write_set_format.c archive_write_set_format_7zip.c archive_write_open_memory.c
        archive_write_open_filename.c archive_write_open_fd.c archive_write_add_filter.c archive_write_add_filter_none.c archive_write_set_options.c
        archive_write_set_passphrase.c archive_write_add_filter_by_name.c archive_write_set_format_by_name.c)
    set(_lw_srcs)
    foreach(_f ${_lw_files})
        if(EXISTS "${_la_src}/${_f}")
            list(APPEND _lw_srcs "${_la_src}/${_f}")
        endif()
    endforeach()
    add_library(desmm_archive_writer STATIC ${_lw_srcs})
    target_include_directories(desmm_archive_writer PRIVATE ${CMAKE_CURRENT_LIST_DIR}/archive ${_xz_src}/src/liblzma/api ${_zl_src} ${CMAKE_BINARY_DIR}/archive-zlib ${_bz_src})
    target_compile_definitions(desmm_archive_writer PRIVATE HAVE_CONFIG_H LZMA_API_STATIC _CRT_NONSTDC_NO_WARNINGS _CRT_SECURE_NO_DEPRECATE)
    target_link_libraries(desmm_archive_writer PUBLIC desmm_archive)
    if(MSVC)
        target_compile_options(desmm_archive_writer PRIVATE /w)
    endif()
endif()
