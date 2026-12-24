// SPDX-License-Identifier: MIT
// The on-screen keyboard for a controller: the typed text, the caret and which key is selected. No SDL, no RmlUi (unit tested).
// Eleven keys by four rows, then a row of functions that also have a button of their own on the controller.
#pragma once

#include <string>

#include "ui/nav.hpp"

namespace desmm::ui {

enum class OskField { Search, Name, Note, Key, Address };
enum class OskFn { Shift, Alt, Space, Erase, Back, Go };

struct OskState {
    bool open = false;
    OskField field = OskField::Search;
    std::string element;        // the id of the text field being filled
    std::string title, go;      // the heading and the confirm key's word
    std::string text;
    size_t caret = 0;           // in characters
    size_t limit = 0;           // characters; 0 = no limit
    bool shift = false, alt = false;
    int row = 1, col = 0;       // the selected key; row 4 = the functions

    bool hidden() const { return field == OskField::Key; }                                    // shown as dots
    bool symbols() const { return field == OskField::Key || field == OskField::Address; }     // the second page holds signs, not accents
    bool can_confirm() const;   // names, keys and addresses cannot be empty
};

constexpr int kOskCols = 11, kOskRows = 4;

size_t utf8_length(const std::string& s);
/// What the key at (row, col) types, with the shift and the second page applied.
std::string osk_key(const OskState& s, int row, int col);
/// The function under a column of the last row, and the first column of a function.
OskFn osk_fn_at(int col);
int osk_fn_col(OskFn f);

/// Types at the caret (typed on a key, a real keyboard or pasted): control characters are dropped, the limit is kept. True if something was typed.
bool osk_insert(OskState& s, const std::string& utf8);
bool osk_erase(OskState& s);
void osk_clear(OskState& s);
void osk_caret(OskState& s, int delta);
void osk_move(OskState& s, Dir d);

}  // namespace desmm::ui
