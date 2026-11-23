// SPDX-License-Identifier: MIT
// For test and command line programs: a failed assertion, a crash or an abort writes its message to stderr and ends the
// process with a non-zero code. It never opens a modal dialog (Debug Assertion Failed, Windows error reporting).
#pragma once

#ifdef _WIN32
#  define WIN32_LEAN_AND_MEAN
#  define NOMINMAX
#  include <windows.h>
#  include <crtdbg.h>
#  include <cstdlib>
#  include <initializer_list>
#endif

namespace desmm {

inline void never_open_dialogs() {
#ifdef _WIN32
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    _set_error_mode(_OUT_TO_STDERR);
#  ifdef _DEBUG
    for (int t : {_CRT_WARN, _CRT_ERROR, _CRT_ASSERT}) {
        _CrtSetReportMode(t, _CRTDBG_MODE_FILE);
        _CrtSetReportFile(t, _CRTDBG_FILE_STDERR);
    }
#  endif
#endif
}

}  // namespace desmm
