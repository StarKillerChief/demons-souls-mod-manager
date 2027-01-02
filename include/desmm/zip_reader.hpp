// SPDX-License-Identifier: MIT
// Safe .zip reading and extraction for mod archives. Nothing in an archive is ever executed; extraction writes
// regular files only, below a destination folder chosen by the caller.
//
// Limits and hazards handled (the rules of the BOLETARIA mod platform ADR 0008, kept here): entry count, archive,
// entry and total size, a decompression ratio check, no symbolic links or special files, no encryption, no absolute
// or drive paths, no "..", no backslashes, no Windows device names ("CON", "NUL"...), no trailing dot or space, no
// ':' (alternate data streams) or other characters Windows forbids, no names that differ only by letter case, no name
// used as both a file and a folder, and streaming enforcement of the declared sizes (a lying entry aborts).
//
// .7z and .rar are read through libarchive (BSD-2-Clause; 7-Zip with LZMA/LZMA2/PPMd/BZip2/Deflate/BCJ/Delta filters, RAR 4 and
// RAR 5) when the build has it (DESMM_HAVE_LIBARCHIVE); the very same rules apply to every format, and the same class
// serves them, so nothing above this file knows which format it is reading. Encrypted archives (any format) and the parts of
// multi-volume sets are refused with their own error codes. Without libarchive, .7z / .rar are refused as "unsupported".
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "desmm/error.hpp"
#include "desmm/progress.hpp"

namespace desmm {

/// Applies to every format. For .7z and .rar the compressed size is known only for the whole archive, so the ratio check is made
/// on the archive as a whole (declared total over file size) and again on the bytes really written during extraction.
struct ZipLimits {
    size_t max_entries = 200000;
    uint64_t max_archive_size = 8ull << 30;   // the archive file itself
    uint64_t max_entry_size = 4ull << 30;     // one decompressed file
    uint64_t max_total_size = 16ull << 30;    // all decompressed files together
    uint64_t max_decoder_memory = 0;          // .7z / .rar: the most memory the decoders may ask for; 0 = min(512 MB, 25% of the physical RAM)
    uint64_t max_ratio = 1000;                // decompressed : compressed, per entry...
    uint64_t ratio_min_size = 64ull << 20;    // ...checked only for entries larger than this (deflate tops out near 1032:1;
                                              // the total-size cap and streaming enforcement are the real defences)
    uint64_t max_whole_ratio = 200;           // everything inside : the archive file, for archives that open to more than...
    uint64_t whole_ratio_min_size = 1ull << 30;   // ...this: many entries, each under the limits above, or sharing the same data
    uint64_t free_space = 0;                  // room on the destination's drive; 0 = ask the system (tests set it)
    uint64_t space_to_leave = 512ull << 20;   // an extraction never fills the drive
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

/// The decoder memory cap used when ZipLimits::max_decoder_memory is 0: min(512 MB, a quarter of the physical RAM).
uint64_t default_decoder_memory_cap();

/// Checks one archive-relative path (a single trailing '/' is allowed for folder entries). nullopt = safe.
std::optional<Diagnostic> check_archive_path(const std::string& path, bool allow_trailing_slash);

/// What kind of archive a file is, from its first bytes: "zip", "7z", "rar", or "" for anything else.
std::string sniff_archive_kind(const std::filesystem::path& file);

/// True when this build can open .7z and .rar (it was linked with libarchive).
bool archive_formats_7z_rar_available();
/// True for the file names of the parts of a split archive: "x.part1.rar", "x.part01.rar", "x.r00", "x.7z.001".
bool is_multi_volume_name(const std::string& file_name);
/// Whether a file with this name (a download's name, a Nexus file name) is something this build can install:
/// .zip and .bmod always, .7z and .rar when available, never the parts of a split archive.
bool archive_name_openable(const std::string& file_name);

class ZipArchive {
public:
    struct Impl;
    ZipArchive();   // empty; only useful as the target of a move
    explicit ZipArchive(std::unique_ptr<Impl> impl);
    ZipArchive(ZipArchive&&) noexcept;
    ZipArchive& operator=(ZipArchive&&) noexcept;
    ~ZipArchive();

    /// Opens `file`, validates the container and every entry. Never extracts. Handles .zip, and .7z / .rar when available.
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

    /// Reads a few small files into memory (nothing is written to disk): the evidence the compatibility analysis looks at. Entries that are
    /// not in the archive, are folders, or declare more than `max_each` bytes are left out of the answer. Same safety rules as extract().
    Result<std::map<std::string, std::string>> read_files(const std::vector<std::string>& paths, uint64_t max_each);

private:
    std::unique_ptr<Impl> impl_;
};

}  // namespace desmm
