// SPDX-License-Identifier: MIT
// What a problem report must not say about this PC: the folders and the name of the Windows user.
#pragma once

#include <string>

namespace desmm::ui {

struct RedactSet {
    std::string home;         // %USERPROFILE%, UTF-8
    std::string home_short;   // its 8.3 spelling ("" = none)
    std::string user;         // the Windows user name
};

RedactSet redact_set_of_this_pc();
std::string redact_user(std::string text, const RedactSet& set);

}  // namespace desmm::ui
