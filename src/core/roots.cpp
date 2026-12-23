// SPDX-License-Identifier: MIT
#include "desmm/roots.hpp"

#include <algorithm>
#include <map>
#include <set>

#include "desmm/classify.hpp"
#include "desmm/util.hpp"

namespace fs = std::filesystem;

namespace desmm {
namespace {

std::string join_rel(const std::string& parent, const std::string& name) { return parent.empty() ? name : parent + "/" + name; }

std::string last_component(const std::string& rel) {
    const size_t p = rel.rfind('/');
    return p == std::string::npos ? rel : rel.substr(p + 1);
}

std::vector<std::string> sorted(std::vector<std::string> v) {
    std::sort(v.begin(), v.end(), [](const std::string& a, const std::string& b) { return compare_ci(a, b) < 0; });
    return v;
}

}  // namespace

// A backup of the game's own files is named as one and nothing else: "Original", "Backup", "Original Files", "Vanilla (copy)".
// A name that goes on to say something more is a version of the mod ("original-textures-dim": Restored 6th Archstone).
bool is_backup_folder_name(const std::string& name) {
    static const std::set<std::string> backup{"original", "originals", "backup", "backups", "vanilla", "uninstall", "uninstaller", "unmodded"};
    static const std::set<std::string> filler{"file",    "files", "game", "games", "copy", "copies", "of",  "the",    "your",  "old",    "folder", "data",  "restore",
                                              "to",      "mod",   "mods", "usrdir", "ps3", "disc",   "for", "and",    "bak",   "stock",  "default", "remove", "here"};
    std::vector<std::string> words;
    std::string w;
    for (const char c : ascii_lower(name) + " ") {
        if ((c >= 'a' && c <= 'z') || static_cast<unsigned char>(c) >= 0x80) {
            w += c;
        } else if (!w.empty()) {   // digits and punctuation only separate words
            words.push_back(w);
            w.clear();
        }
    }
    if (words.empty() || !backup.count(words.front())) return false;
    return std::all_of(words.begin(), words.end(), [&](const std::string& x) { return backup.count(x) || filler.count(x); });
}

RootSearch find_content_roots(const SubdirsFn& subdirs) {
    RootSearch out;
    auto holds_game_folder = [&](const std::string& rel) {
        for (const std::string& s : subdirs(rel))
            if (is_game_folder(ascii_lower(s))) return true;
        return false;
    };
    std::vector<std::string> level{""};
    for (int depth = 0; depth <= 5 && !level.empty(); ++depth) {
        std::vector<std::string> usr, game, next;
        for (const std::string& d : level) {
            if (depth > 0 && ascii_lower(last_component(d)) == "usrdir") usr.push_back(d);
            else if (holds_game_folder(d)) game.push_back(d);
            for (const std::string& s : sorted(subdirs(d)))
                if (!is_backup_folder_name(s)) next.push_back(join_rel(d, s));
        }
        if (usr.size() > 1 || (usr.empty() && game.size() > 1)) {
            out.candidates = usr.size() > 1 ? usr : game;
            return out;
        }
        if (!usr.empty()) {
            out.candidates = {usr.front()};
            return out;
        }
        if (!game.empty()) {
            out.candidates = {game.front()};
            return out;
        }
        level = std::move(next);
    }
    out.loose = true;
    return out;
}

SubdirsFn subdirs_on_disk(const fs::path& top) {
    return [top](const std::string& rel) { return subfolder_names(rel.empty() ? top : top / path_from_utf8(rel)); };
}

SubdirsFn subdirs_from_paths(const std::vector<std::string>& paths) {
    auto tree = std::make_shared<std::map<std::string, std::set<std::string>>>();
    for (const std::string& p : paths) {
        // every proper prefix of a path is a folder; the last component may be a file (ignored unless it is a prefix)
        size_t pos = 0;
        while (true) {
            const size_t slash = p.find('/', pos);
            if (slash == std::string::npos) break;
            const std::string parent = pos == 0 ? std::string() : p.substr(0, pos - 1);
            (*tree)[parent].insert(p.substr(pos, slash - pos));
            pos = slash + 1;
        }
    }
    return [tree](const std::string& rel) {
        auto it = tree->find(rel);
        return it == tree->end() ? std::vector<std::string>() : std::vector<std::string>(it->second.begin(), it->second.end());
    };
}

std::string root_label(const std::string& root, const std::string& fallback) {
    std::vector<std::string> parts;
    size_t pos = 0;
    while (pos <= root.size()) {
        const size_t s = root.find('/', pos);
        parts.push_back(root.substr(pos, s == std::string::npos ? std::string::npos : s - pos));
        if (s == std::string::npos) break;
        pos = s + 1;
    }
    while (!parts.empty() && (parts.back().empty() || ascii_lower(parts.back()) == "usrdir" || ascii_lower(parts.back()) == "ps3_game")) parts.pop_back();
    if (parts.empty()) return fallback;
    std::string out;
    for (size_t i = 0; i < parts.size(); ++i) out += (i ? "/" : "") + parts[i];
    return out;
}

}  // namespace desmm
