// SPDX-License-Identifier: MIT
// Shared by the zip reader (miniz) and the 7-Zip / RAR reader (libarchive): the checks that do not depend on the format.
#pragma once

#include <map>
#include <set>
#include <string>

#include "desmm/error.hpp"
#include "desmm/zip_reader.hpp"

namespace desmm {

/// Names that differ only by letter case are the same file on Windows; a name cannot be both a file and a folder.
class NameAudit {
public:
    /// `name` is already path-checked, '/' separated, without a trailing slash.
    Status add(const std::string& name, bool is_dir);
    /// Call after the last entry.
    Status finish() const;

private:
    std::set<std::string> seen_lower_, file_lower_;
};

/// Plain-language refusal for a name that the archive uses twice.
Diagnostic duplicate_entry_error(const std::string& name);

#ifdef DESMM_HAVE_LIBARCHIVE
namespace la {
struct Listing {
    std::vector<ZipEntry> entries;
    uint64_t total = 0;
};
/// Lists a .7z or .rar and applies every safety rule; nothing is written. `kind` is "7z" or "rar".
Result<Listing> list(const std::filesystem::path& file, const std::string& kind, uint64_t file_size, const ZipLimits& limits);
/// Extracts the files below `prefix` (see ZipArchive::extract). `entries` is the listing made by list().
Result<ExtractStats> extract(const std::filesystem::path& file, const std::string& kind, const std::vector<ZipEntry>& entries, const std::filesystem::path& dest,
                             const std::string& prefix, const ZipLimits& limits, const OpContext& ctx, double lo, double hi);
/// Reads the named small files into memory (see ZipArchive::read_files).
Result<std::map<std::string, std::string>> read_files(const std::filesystem::path& file, const std::string& kind, const std::vector<ZipEntry>& entries,
                                                      const std::vector<std::string>& paths, uint64_t max_each);
}  // namespace la
#endif

}  // namespace desmm
