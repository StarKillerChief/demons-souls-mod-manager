// SPDX-License-Identifier: MIT
#include "ui/text_check.hpp"

#include <RmlUi/Core.h>
#include <RmlUi/Core/ElementText.h>

namespace desmm::ui {

namespace {

std::string where(Rml::Element* e) {
    std::string out;
    for (Rml::Element* p = e; p && out.size() < 120; p = p->GetParentNode()) {
        if (p->GetClassNames().empty() && p->GetId().empty()) continue;
        out += p->GetTagName() + (p->GetId().empty() ? "" : "#" + p->GetId()) + (p->GetClassNames().empty() ? "" : "." + p->GetClassNames()) + " < ";
    }
    return out;
}

bool blank(const Rml::String& s) { return s.find_first_not_of(" \t\r\n") == Rml::String::npos; }

bool has_text(Rml::Element* e) {
    for (int i = 0; i < e->GetNumChildren(); ++i) {
        Rml::Element* c = e->GetChild(i);
        if (auto* t = dynamic_cast<Rml::ElementText*>(c)) {
            if (!blank(t->GetText())) return true;
        } else if (c->GetComputedValues().display() != Rml::Style::Display::None && has_text(c)) {
            return true;
        }
    }
    return false;
}

void walk(Rml::Element* e, TextCheck& out) {
    const Rml::Style::Display d = e->GetComputedValues().display();
    if (d == Rml::Style::Display::None) return;
    const bool flex = d == Rml::Style::Display::Flex || d == Rml::Style::Display::InlineFlex;
    for (const char* cls : {"rname", "cn", "fn", "jn"}) {
        if (!e->IsClassSet(cls) || !e->IsVisible(true)) continue;
        ++out.names;
        const Rml::Vector2f size = e->GetBox().GetSize(Rml::BoxArea::Border);
        if (!has_text(e)) out.problems.push_back("empty name: " + where(e));
        else if (size.x < 1.f || size.y < 1.f) out.problems.push_back("name with no room: " + where(e));
        break;
    }
    for (int i = 0; i < e->GetNumChildren(); ++i) {
        Rml::Element* c = e->GetChild(i);
        if (auto* t = dynamic_cast<Rml::ElementText*>(c)) {
            if (flex && !blank(t->GetText())) out.problems.push_back("text directly in a flex box: " + where(e) + " '" + t->GetText().substr(0, 40) + "'");
        } else {
            walk(c, out);
        }
    }
}

}  // namespace

TextCheck check_drawn_text(Rml::Element* root) {
    TextCheck out;
    if (root) walk(root, out);
    return out;
}

}  // namespace desmm::ui
