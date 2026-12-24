// SPDX-License-Identifier: MIT
#include "ui/osk.hpp"

#include <algorithm>
#include <vector>

#include "ui/views_detail.hpp"

namespace desmm::ui {
namespace {

std::vector<std::string> characters(const std::string& s) {
    std::vector<std::string> out;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        const size_t n = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        out.push_back(s.substr(i, n));
        i += n;
    }
    return out;
}

std::string join(const std::vector<std::string>& v) {
    std::string s;
    for (const auto& c : v) s += c;
    return s;
}

const std::vector<std::string>& page(int which) {
    static const std::vector<std::string> pages[] = {characters("1234567890-"), characters("qwertyuiop@"), characters("asdfghjklç."), characters("zxcvbnm,?:/"),
                                                     characters("áàâãéêíóôõú"), characters("+=_&%#~!()'")};
    return pages[which];
}

constexpr int kFnOf[kOskCols] = {0, 0, 1, 2, 2, 3, 3, 4, 4, 5, 5};

}  // namespace

size_t utf8_length(const std::string& s) {
    return size_t(std::count_if(s.begin(), s.end(), [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }));
}

bool OskState::can_confirm() const {
    if (field == OskField::Search || field == OskField::Note) return true;
    return text.find_first_not_of(' ') != std::string::npos;
}

std::string osk_key(const OskState& s, int row, int col) {
    if (row < 0 || row >= kOskRows || col < 0 || col >= kOskCols) return {};
    const std::string c = page(row == 1 && s.alt ? (s.symbols() ? 5 : 4) : row)[size_t(col)];
    return s.shift ? detail::upper_utf8(c) : c;
}

OskFn osk_fn_at(int col) { return OskFn(kFnOf[std::clamp(col, 0, kOskCols - 1)]); }

int osk_fn_col(OskFn f) {
    for (int c = 0; c < kOskCols; ++c)
        if (kFnOf[c] == int(f)) return c;
    return 0;
}

bool osk_insert(OskState& s, const std::string& utf8) {
    std::vector<std::string> v = characters(s.text);
    s.caret = std::min(s.caret, v.size());
    bool any = false;
    for (const std::string& c : characters(utf8)) {
        if (c.size() == 1 && (static_cast<unsigned char>(c[0]) < 0x20 || c[0] == 0x7F)) continue;
        if (s.limit && v.size() >= s.limit) break;
        v.insert(v.begin() + std::ptrdiff_t(s.caret), c);
        ++s.caret;
        any = true;
    }
    s.text = join(v);
    return any;
}

bool osk_erase(OskState& s) {
    std::vector<std::string> v = characters(s.text);
    s.caret = std::min(s.caret, v.size());
    if (s.caret == 0) return false;
    v.erase(v.begin() + std::ptrdiff_t(--s.caret));
    s.text = join(v);
    return true;
}

void osk_clear(OskState& s) {
    s.text.clear();
    s.caret = 0;
}

void osk_caret(OskState& s, int delta) { s.caret = size_t(std::clamp(int(s.caret) + delta, 0, int(utf8_length(s.text)))); }

void osk_move(OskState& s, Dir d) {
    if (d == Dir::Up || d == Dir::Down) {
        s.row = (s.row + (d == Dir::Down ? 1 : kOskRows)) % (kOskRows + 1);
        return;
    }
    const int step = d == Dir::Right ? 1 : -1;
    if (s.row == kOskRows) {
        s.col = osk_fn_col(OskFn((int(osk_fn_at(s.col)) + step + 6) % 6));
        return;
    }
    s.col = (s.col + step + kOskCols) % kOskCols;
}

}  // namespace desmm::ui
