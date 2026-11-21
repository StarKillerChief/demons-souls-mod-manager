// SPDX-License-Identifier: MIT
// Safe .zip reading and extraction for mod archives. Nothing in an archive is ever executed; extraction writes
// regular files only, below a destination folder chosen by the caller.
//
// Limits and hazards handled (the rules of the BOLETARIA mod platform ADR 0008, kept here): entry count, archive,
// entry and total size, a decompression ratio check, no symbolic links or special files, no encryption, no absolute
// or drive paths, no "..", no backslashes, no Windows device names ("CON", "NUL"...), no trailing dot or space, no
// ':' (alternate data streams) or other characters Windows forbids, no names that differ only by letter case, no name
// used as both a file and a folder, and streaming enforcement of the declared sizes (a lying entry aborts).
// .7z and .rar are recognised and refused with a clear "unsupported" error.
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "desmm/error.hpp"
#include "desmm/progress.hpp"

namespace desmm {

struct ZipLimits {
    size_t max_entries = 200000;
    uint64_t max_archive_size = 8ull << 30;   // the archive file itself
    uint64_t max_entry_size = 4ull << 30;     // one decompressed file
    uint64_t max_total_size = 16ull << 30;    // all decompressed files together
    uint64_t max_ratio = 1000;                // decompressed : compressed, per entry...
    uint64_t ratio_min_size = 64ull << 20;    // ...checked only for entries larger than this (deflate tops out near 1032:1;
                                              // the total-size cap and streaming enforcement are the real defences)
};

struct ZipEntry {
    std::string path;   // '/' separated, no trailing slash
    bool is_dir = false;
    uint64_t size = 0;
    uint64_t compressed_size = 0;
    uint32_t index = 0;
};

struct ExtractStats {
    size_t files = 0;
    uint64_t bytes = 0;
};

/// Checks one archive-relative path (a single trailing '/' is allowed for folder entries). nullopt = safe.
std::optional<Diagnostic> check_archive_path(const std::string& path, bool allow_trailing_slash);

/// What kind of archive a file is, from its first bytes: "zip", "7z", "rar", or "" for anything else.
std::string sniff_archive_kind(const std::filesystem::path& file);

class ZipArchive {
public:
    struct Impl;
    ZipArchive();   // empty; only useful as the target of a move
    explicit ZipArchive(std::unique_ptr<Impl> impl);
    ZipArchive(ZipArchive&&) noexcept;
    ZipArchive& operator=(ZipArchive&&) noexcept;
    ~ZipArchive();

    /// Opens `file`, validates the container and every entry. Never extracts. Returns Unsupported for .7z / .rar.
    static Result<ZipArchive> open(const std::filesystem::path& file, const ZipLimits& limits = {});

    const std::vector<ZipEntry>& entries() const;
    uint64_t total_uncompressed_size() const;
    /// '/'-separated paths of the files (not the folders).
    std::vector<std::string> file_paths() const;

    /// Extracts the regular files below `prefix` ("" = all; otherwise entries under "prefix/") into `dest`
    /// (created if missing), with the prefix removed. Reports step "extract" between `lo` and `hi` percent.
    /// On failure or cancellation partial output is left in `dest`; the caller owns cleanup.
    Result<ExtractStats> extract(const std::filesystem::path& dest, const std::string& prefix, const OpContext& ctx = {},
                                 double lo = 0, double hi = 100);

private:
    std::unique_ptr<Impl> impl_;
};

}  // namespace desmm
