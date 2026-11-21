// SPDX-License-Identifier: MIT
// UI localization: string tables kept in data files, never in code (CLAUDE.md 8.2, 11.2; ADR 0003 section 6.3).
//
// A language file is a flat JSON object { "key": "text", ... } in UTF-8. Placeholders are {0}, {1}, ...
// Lookup order: current language, then the fallback language (English), then a visible "[key]" marker so a
// missing string is obvious in a screenshot and is recorded in missing().
//
// The UI language is independent of the game text language.
#pragma once

#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace desmm::ui {

class Localizer {
public:
    /// Parses a flat JSON string table. Returns false and fills `error` on malformed input.
    bool load_text(const std::string& lang, std::string_view json, std::string* error = nullptr);
    /// Loads <dir>/<lang>.json for every file found. Returns the number of languages loaded.
    int load_dir(const std::filesystem::path& dir);

    bool has_language(const std::string& lang) const { return tables_.count(lang) != 0; }
    std::vector<std::string> languages() const;
    bool set_language(const std::string& lang);  ///< false if not loaded (current language unchanged)
    const std::string& language() const { return current_; }
    void set_fallback(const std::string& lang) { fallback_ = lang; }

    /// Pseudo-localization: every string gets about +40% length with accented letters and brackets. Used by tests and
    /// a debug switch to prove layouts tolerate expansion (PT-BR is about +30%).
    void set_pseudo(bool on) { pseudo_ = on; }
    bool pseudo() const { return pseudo_; }

    std::string tr(const std::string& key) const;
    std::string tr(const std::string& key, const std::vector<std::string>& args) const;
    bool has(const std::string& key) const;  ///< in the current language or the fallback

    /// Keys that were requested but not found (for the log and for tests).
    const std::set<std::string>& missing() const { return missing_; }

    /// For the translation-parity test: keys of a language, and its placeholder set per key.
    std::vector<std::string> keys(const std::string& lang) const;
    const std::string* raw(const std::string& lang, const std::string& key) const;
    static std::vector<int> placeholders(std::string_view text);

    /// Decodes UTF-8 to code points (invalid bytes become U+FFFD). Used by the font coverage test.
    static std::vector<char32_t> codepoints(std::string_view utf8);

private:
    std::string pseudoize(const std::string& s) const;

    std::map<std::string, std::map<std::string, std::string>> tables_;
    std::string current_ = "en";
    std::string fallback_ = "en";
    bool pseudo_ = false;
    mutable std::set<std::string> missing_;
};

}  // namespace desmm::ui
