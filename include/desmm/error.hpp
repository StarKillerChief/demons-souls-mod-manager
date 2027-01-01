// SPDX-License-Identifier: MIT
// Structured diagnostics shared by the whole core. Every failure carries a stable machine-readable code, a
// plain-language English message and a hint naming the fix the UI can offer as a button.
// Adapted from the BOLETARIA mod platform core (MIT).
#pragma once

#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace desmm {

// The numeric values are part of the C ABI (include/desmm/desmm.h): append only, never renumber.
enum class ErrorCode : int {
    Ok = 0,
    InvalidArgument = 1,
    IoError = 2,
    NotFound = 3,            // a mod, restore point or file does not exist
    AlreadyExists = 4,       // a mod with that name is installed already
    GameRunning = 5,         // the change cannot be made while Soulbrandt runs
    Cancelled = 6,
    Unsupported = 7,         // e.g. a format or feature this version lacks
    InvalidModName = 8,
    VariantRequired = 9,     // the archive holds several versions; the caller must pick one
    VariantInvalid = 10,
    StateCorrupt = 11,
    SoulbrandtNotFound = 12,
    Internal = 13,
    NothingToInstall = 15,   // the mod's page has no file that can be installed from here
    NeedsNewerManager = 16,  // made for a newer version of this program
    ProfileActive = 14,      // a mod profile (mods\soulbrandt.me3) decides what is on; load_order.txt is not read, so the change would do nothing
    // Archives.
    ArchiveUnreadable = 20,
    ArchiveNotZip = 21,
    ArchiveCorrupt = 22,
    ArchiveTooManyEntries = 23,
    ArchiveEntryTooLarge = 24,
    ArchiveTooLarge = 25,
    ArchiveCompressionBomb = 26,
    ArchiveUnsafePath = 27,
    ArchiveSymlink = 28,
    ArchiveSpecialFile = 29,
    ArchiveEncrypted = 30,
    ArchiveUnsupportedCompression = 31,
    ArchiveDuplicateEntry = 32,
    ArchiveNeedsMemory = 34,   // its decoders would need more memory than the cap (min of 512 MB and a quarter of the RAM)
    ArchiveMultiVolume = 33,   // part of a multi-volume set (.part1.rar, .7z.001): refused for now
    // Network.
    InsecureUrl = 40,
    NetworkError = 41,
    HttpStatus = 42,
    HashMismatch = 43,
    HashRequired = 44,
    SizeMismatch = 45,
    ReleaseNotFound = 46,
    AssetNotFound = 47,
    NexusNotAvailable = 48,
    NexusSignInRequired = 49,   // the call needs the player's Nexus key and there is none (or Nexus refused it)
    NexusNeedsWebsite = 50,     // a free account: the file must be started from the mod's page (nxm link)
    NexusRateLimited = 51,      // Nexus asked us to slow down; `related` carries the time to wait, in seconds
    NexusBadAnswer = 53,        // Nexus answered, but not with something this program can read (not a connection problem)
    NexusPortBusy = 54,         // the sign-in through the website could not listen: another program uses the port
    NexusLinkExpired = 52,      // the nxm link's key has expired: click the download on the page again
    // Restore points.
    RestorePointNotFound = 60,
    RestoreSourceMissing = 61,
    // Mods built on this PC (the PT-BR translation).
    GeneratorFailed = 70,    // the build tool ran and failed
    GameFilesMissing = 71,   // the player's own game folder is not known yet
    // Compatibility (docs/compatibility.md).
    ModIncompatible = 80,    // the package is a kind Soulbrandt cannot load and the manager does not install (a Block finding)
    ConvertMismatch = 81,    // building a mod from the player's own files failed: their file is not the one the mod was made for
    NotApproved = 84,        // the file is not the one our list approved (or the list no longer has the mod)
    ModUnsafe = 83,          // a program hidden among the mod's files, or something the antivirus of this PC reported
    ConvertDamaged = 82,     // the package's own patch, data.json or list cannot be used: nothing is built
};

/// What a downloaded file is good for after its installation failed with this error.
enum class AfterFailure {
    Keep,      // the cause may go away: trying again uses the same file
    Refetch,   // the file came damaged: it goes, and trying again downloads it afresh
    Useless,   // the same file would always fail: it goes
};
AfterFailure after_failure(ErrorCode code);
/// The file is sound but not for this program (a tool, a save, one with a password): the player chooses to delete or keep it.
/// Never true for a file that is damaged or was refused as unsafe: those go at once.
bool player_decides(ErrorCode code);

/// Stable identifier such as "archive.unsafe_path"; never changes once published.
const char* code_name(ErrorCode code);

struct Diagnostic {
    ErrorCode code = ErrorCode::IoError;
    std::string subject;               // archive entry, mod name, path ...
    std::string message;               // plain language, English
    std::string hint;                  // what the UI can offer ("Close the game and try again")
    std::vector<std::string> related;  // other names / paths involved
};

inline Diagnostic make_error(ErrorCode code, std::string subject, std::string message, std::string hint = {},
                             std::vector<std::string> related = {}) {
    return Diagnostic{code, std::move(subject), std::move(message), std::move(hint), std::move(related)};
}

/// Minimal expected<T, Diagnostic>.
template <class T>
class Result {
public:
    Result(T value) : v_(std::move(value)) {}            // NOLINT(google-explicit-constructor)
    Result(Diagnostic error) : v_(std::move(error)) {}   // NOLINT(google-explicit-constructor)
    bool ok() const { return v_.index() == 0; }
    explicit operator bool() const { return ok(); }
    T& value() { return std::get<0>(v_); }
    const T& value() const { return std::get<0>(v_); }
    const Diagnostic& error() const { return std::get<1>(v_); }
    T* operator->() { return &std::get<0>(v_); }
    const T* operator->() const { return &std::get<0>(v_); }

private:
    std::variant<T, Diagnostic> v_;
};

struct Ok {};
using Status = Result<Ok>;
inline Status ok_status() { return Status(Ok{}); }

}  // namespace desmm
