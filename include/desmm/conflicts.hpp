// SPDX-License-Identifier: MIT
// The conflict index: for each game-relative file, which mods provide it and which one wins from the current order
// (the higher mod wins). Per mod, the files it wins and the files it loses.
// Only mods the game can use take part (no "needs attention" mods); by default only the ones that are on.
#pragma once

#include <string>
#include <vector>

#include "desmm/classify.hpp"

namespace desmm {

struct FileConflict {
    std::string path;                    // below the content root, lower case, '/'
    std::vector<std::string> providers;  // mod names, in load order (the first wins)
    std::string winner;
    /// Soulbrandt 0.2.2 (docs/143 4d) combines param archives and text archives that several mods that are on have: the
    /// game gets one file with the changes of all of them, so nobody "loses" it (unless two change the same value, where
    /// the higher mod's is used; or a file cannot be read, where the higher mod gives it whole). Equipment pieces
    /// (parts/) are merged only when that is safe, so they stay ordinary conflicts here.
    bool merged = false;
};

struct LostFile {
    std::string path;
    std::string winner;                  // the higher mod that gives the file instead
};

struct ModConflicts {
    std::string name;
    size_t provided = 0;                 // files it provides in all (that take part)
    size_t merged = 0;                   // shared files the game combines (not in wins / loses)
    std::vector<std::string> wins;       // contested files it wins
    std::vector<LostFile> loses;         // contested files a higher mod wins
};

struct ConflictIndex {
    std::vector<FileConflict> files;     // only files with two or more providers, sorted by path
    std::vector<ModConflicts> mods;      // every taking-part mod, in load order
    /// Per mod: how many of its files the other (higher) mods replace, and by which mod (for "Move this mod up to use its own").
    std::vector<ModConflicts>::const_iterator find(const std::string& name) const {
        for (auto it = mods.begin(); it != mods.end(); ++it)
            if (it->name == name) return it;
        return mods.end();
    }
};

/// `mods` in load order, scanned with ScanOptions::collect_files. Files beside the game's folders and files the
/// game never opens are not part of the index. With only_enabled = false, disabled mods take part as if they were on.
ConflictIndex build_conflicts(const std::vector<ModInfo>& mods, bool only_enabled = true);

}  // namespace desmm
