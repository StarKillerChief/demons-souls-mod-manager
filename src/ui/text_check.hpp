// SPDX-License-Identifier: MIT
// Text that is in the document and never reaches the screen. RmlUi does not draw text placed directly in a flex box (only
// its element children become flex items), so such a name is silently missing and no contrast or layout check can see it.
#pragma once

#include <string>
#include <vector>

namespace Rml {
class Element;
}

namespace desmm::ui {

struct TextCheck {
    int names = 0;                        // name elements looked at (class rname, cn, fn, jn)
    std::vector<std::string> problems;    // "where: 'text'"
};
/// Walks everything under `root` that is displayed.
TextCheck check_drawn_text(Rml::Element* root);

}  // namespace desmm::ui
