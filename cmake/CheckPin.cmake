# SPDX-License-Identifier: MIT
# The check of a dependency tree kept outside this repository: a checkout at the pinned commit with nothing changed,
# added or ignored in it. Without git there is nothing to check with, and configure says so.
function(desmm_check_tree label dir commit)
    find_package(Git QUIET)
    if(NOT GIT_FOUND)
        message(WARNING "${label}: git was not found, so ${dir} was not checked against its pin")
        return()
    endif()
    execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${dir}" rev-parse HEAD OUTPUT_VARIABLE _head OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE _rc)
    if(NOT _rc EQUAL 0)
        message(FATAL_ERROR "${label}: ${dir} is not a git checkout, so it cannot be checked against its pin")
    endif()
    if(NOT _head STREQUAL "${commit}")
        message(FATAL_ERROR "${label}: ${dir} is at ${_head}, expected the pinned ${commit}")
    endif()
    execute_process(COMMAND "${GIT_EXECUTABLE}" --no-optional-locks -C "${dir}" status --porcelain --ignored --untracked-files=all
                    OUTPUT_VARIABLE _changes ERROR_QUIET RESULT_VARIABLE _rc)
    if(NOT _rc EQUAL 0 OR NOT _changes STREQUAL "")
        string(SUBSTRING "${_changes}" 0 600 _shown)
        message(FATAL_ERROR "${label}: ${dir} was changed after checkout:\n${_shown}")
    endif()
endfunction()
