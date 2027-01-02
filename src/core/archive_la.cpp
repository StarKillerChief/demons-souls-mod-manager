// SPDX-License-Identifier: MIT
// .7z and .rar reading through libarchive (BSD-2-Clause, static, pinned: cmake/ArchivePins.cmake). Same rules as the zip reader:
// the table of contents is read and judged first (no data is decoded for a .7z; a solid RAR is decoded only as far as it must be
// to reach the next header), and extraction reopens the archive and writes only the entries below the chosen content root.
//
// libarchive is used for reading only, never for writing to disk: every file is written here, below a folder we made,
// after the paths were checked. Its own "extract to disk" code is not even compiled in.
#ifdef DESMM_HAVE_LIBARCHIVE

#include <archive.h>
#include <archive_entry.h>

#include <algorithm>
#include <cstring>
#include <fstream>

#include "archive_internal.hpp"
#include "desmm/util.hpp"

extern "C" unsigned long long desmm_7z_decoder_memory(struct archive*);
extern "C" unsigned long long desmm_rar5_window_memory(struct archive*);

namespace fs = std::filesystem;

namespace desmm::la {
namespace {

struct ReadDeleter {
    void operator()(struct archive* a) const {
        if (a) archive_read_free(a);
    }
};
using ReadPtr = std::unique_ptr<struct archive, ReadDeleter>;

bool contains_ci(const std::string& hay, const char* needle) { return ascii_lower(hay).find(needle) != std::string::npos; }

// libarchive reports problems as text; turn the ones we know into the manager's own codes.
Diagnostic from_archive_error(struct archive* a, const std::string& label, const std::string& kind) {
    const char* msg = archive_error_string(a);
    const std::string m = msg ? msg : "";
    if (contains_ci(m, "encrypt") || contains_ci(m, "passphrase") || contains_ci(m, "password"))
        return make_error(ErrorCode::ArchiveEncrypted, label, "The archive is password protected, which mods should not be.", "Ask the author for an unprotected archive.");
    if (contains_ci(m, "multi-volume") || contains_ci(m, "multivolume") || contains_ci(m, "next volume") || contains_ci(m, "split archive"))
        return make_error(ErrorCode::ArchiveMultiVolume, label, "This file is one part of an archive that is split into several files, which this version cannot open yet.",
                          "Download the mod as a single file if the page offers one, or unpack the parts yourself and use a .zip.");
    if (contains_ci(m, "unsupported") || contains_ci(m, "not supported") || contains_ci(m, "unknown codec") || contains_ci(m, "unsupported compression") ||
        contains_ci(m, "unknown compression"))
        return make_error(ErrorCode::ArchiveUnsupportedCompression, label, "The archive uses a compression method that is not supported.",
                          "Ask the author to pack the mod again with standard settings.");
    return make_error(ErrorCode::ArchiveCorrupt, label,
                      std::string("The archive is damaged or is not a real ") + (kind == "7z" ? ".7z" : ".rar") + " file.", "Download it again.");
}

ReadPtr open_reader(const fs::path& file, const std::string& kind, const std::string& label, Diagnostic* err) {
    ReadPtr a(archive_read_new());
    if (!a) {
        *err = make_error(ErrorCode::Internal, label, "The archive reader could not start.", "Try again.");
        return {};
    }
    if (kind == "7z") archive_read_support_format_7zip(a.get());
    else {
        archive_read_support_format_rar5(a.get());
        archive_read_support_format_rar(a.get());
    }
#ifdef _WIN32
    const int rc = archive_read_open_filename_w(a.get(), file.c_str(), 1u << 16);
#else
    const int rc = archive_read_open_filename(a.get(), file.c_str(), 1u << 16);
#endif
    if (rc != ARCHIVE_OK) {
        *err = from_archive_error(a.get(), label, kind);
        if (err->code == ErrorCode::ArchiveCorrupt)
            *err = make_error(ErrorCode::ArchiveUnreadable, label, "The mod file could not be opened.", "Check that the file is not in use and try again.");
        return {};
    }
    return a;
}

// A RAR has no central directory, so a file cut short simply lists fewer entries. Every RAR writer ends the file with the
// end-of-archive block (RAR 5: 1D 77 56 51 03 05 04 00, RAR 4: C4 3D 7B 00 40 07 00); one that is missing means the file is
// incomplete. Looked for in the last 512 bytes, so a trailing recovery record or signature does not matter.
bool rar_has_end_block(const fs::path& file) {
    std::ifstream f(file, std::ios::binary);
    unsigned char head[8] = {};
    f.read(reinterpret_cast<char*>(head), sizeof head);
    if (f.gcount() < 8) return false;
    const bool rar5 = head[6] == 1;
    static const unsigned char end5[] = {0x1D, 0x77, 0x56, 0x51, 0x03, 0x05, 0x04, 0x00};
    static const unsigned char end4[] = {0xC4, 0x3D, 0x7B, 0x00, 0x40, 0x07, 0x00};
    const unsigned char* pat = rar5 ? end5 : end4;
    const size_t plen = rar5 ? sizeof end5 : sizeof end4;
    f.clear();
    f.seekg(0, std::ios::end);
    const std::streamoff size = f.tellg();
    const std::streamoff take = std::min<std::streamoff>(size, 512);
    std::string tail(size_t(take), '\0');
    f.seekg(size - take);
    f.read(tail.data(), take);
    if (size_t(f.gcount()) != size_t(take)) return false;
    return std::search(tail.begin(), tail.end(), pat, pat + plen, [](char c, unsigned char p) { return (unsigned char)c == p; }) != tail.end();
}

// What the archive's decoders will allocate (LZMA/LZMA2 dictionary, PPMd model, RAR 5 window), against the cap.
std::optional<Diagnostic> check_decoder_memory(struct archive* a, const std::string& kind, const std::string& label, const ZipLimits& limits) {
    const uint64_t cap = limits.max_decoder_memory ? limits.max_decoder_memory : default_decoder_memory_cap();
    const uint64_t need = kind == "7z" ? desmm_7z_decoder_memory(a) : archive_format(a) == ARCHIVE_FORMAT_RAR_V5 ? desmm_rar5_window_memory(a) : 0;   // RAR 4 windows are at most 4 MB
    if (need <= cap) return std::nullopt;
    const std::string mb = std::to_string((need + (1u << 20) - 1) >> 20);
    // the number of megabytes is the subject (the window shows it in its sentence); the file name travels in `related`
    return make_error(ErrorCode::ArchiveNeedsMemory, mb, "This archive needs " + mb + " MB of memory to open, more than this PC can spare (" + std::to_string(cap >> 20) + " MB).",
                      "Close other programs and try again, or ask the author for a version packed with a smaller dictionary.", {label});
}

std::string entry_name(struct archive_entry* e) {
    const char* u = archive_entry_pathname_utf8(e);
    if (u) return u;
    const char* raw = archive_entry_pathname(e);   // the name in the archive's own code page: kept only if it already is UTF-8
    return raw ? raw : "";
}

}  // namespace

Result<Listing> list(const fs::path& file, const std::string& kind, uint64_t file_size, const ZipLimits& limits) {
    const std::string label = path_to_utf8(file.filename());
    Diagnostic err;
    ReadPtr a = open_reader(file, kind, label, &err);
    if (!a) return err;

    Listing out;
    NameAudit audit;
    uint64_t total = 0;
    struct archive_entry* e = nullptr;
    while (true) {
        const int rc = archive_read_next_header(a.get(), &e);
        if (rc == ARCHIVE_EOF) break;
        if (rc != ARCHIVE_OK && rc != ARCHIVE_WARN) {   // ARCHIVE_WARN (a name that could not be converted, say) is judged below; worse is fatal
            Diagnostic d = from_archive_error(a.get(), label, kind);
            return d;
        }
        if (out.entries.size() + 1 > limits.max_entries)
            return make_error(ErrorCode::ArchiveTooManyEntries, label, "The archive contains an unreasonable number of files (more than " + std::to_string(limits.max_entries) + ").",
                              "Check that it is one mod.");
        if (auto mem = check_decoder_memory(a.get(), kind, label, limits)) return *mem;
        std::string name = entry_name(e);
        const unsigned ftype = archive_entry_filetype(e);
        const bool is_dir = ftype == AE_IFDIR;
        if (auto bad = check_archive_path(name, is_dir)) return *bad;
        if (is_dir && !name.empty() && name.back() == '/') name.pop_back();

        if (ftype == AE_IFLNK || archive_entry_symlink(e) || archive_entry_hardlink(e))
            return make_error(ErrorCode::ArchiveSymlink, name, "The archive contains a link (\"" + name + "\"), which is not allowed.", "Ask the author to ship real files instead of links.");
        if (ftype != 0 && ftype != AE_IFREG && ftype != AE_IFDIR)
            return make_error(ErrorCode::ArchiveSpecialFile, name, "The archive contains a special file (\"" + name + "\") that is not a plain file or folder.", "Ask the author to rebuild it with plain files.");
        if (archive_entry_is_encrypted(e) || archive_entry_is_data_encrypted(e) || archive_entry_is_metadata_encrypted(e))
            return make_error(ErrorCode::ArchiveEncrypted, name, "The archive is password protected, which mods should not be.", "Ask the author for an unprotected archive.");
        if (auto st = audit.add(name, is_dir); !st.ok()) return st.error();

        uint64_t size = 0;
        if (!is_dir) {
            const int64_t declared = archive_entry_size_is_set(e) ? int64_t(archive_entry_size(e)) : 0;
            if (declared < 0) return make_error(ErrorCode::ArchiveCorrupt, name, "The archive is damaged (a file has a negative size).", "Download it again.");
            size = uint64_t(declared);
            if (size > limits.max_entry_size)
                return make_error(ErrorCode::ArchiveEntryTooLarge, name, "A file in the archive (\"" + name + "\") is too large.", "This mod cannot be installed.");
            total += size;
            if (total > limits.max_total_size)
                return make_error(ErrorCode::ArchiveTooLarge, label, "The mod expands to more than the allowed total size.", "This mod cannot be installed.");
        }
        ZipEntry z;
        z.path = name;
        z.is_dir = is_dir;
        z.size = size;
        z.compressed_size = 0;   // not known per file in a solid archive
        z.index = uint32_t(out.entries.size());
        out.entries.push_back(std::move(z));
    }
    if (auto st = audit.finish(); !st.ok()) return st.error();
    if (kind == "rar" && !rar_has_end_block(file))
        return make_error(ErrorCode::ArchiveCorrupt, label, "The archive looks incomplete (it does not end the way a .rar file does).", "Download it again.");
    // The ratio of everything the archive says it holds to the size of the file itself.
    if ((total > limits.ratio_min_size && (file_size == 0 || total / file_size > limits.max_ratio)) ||
        (total > limits.whole_ratio_min_size && total / std::max<uint64_t>(file_size, 1) > limits.max_whole_ratio))
        return make_error(ErrorCode::ArchiveCompressionBomb, label, "The archive expands to an absurd size for its own size, which looks like a decompression bomb.",
                          "Do not install this mod; report it to whoever shared it.");
    out.total = total;
    return out;
}

Result<ExtractStats> extract(const fs::path& file, const std::string& kind, const std::vector<ZipEntry>& entries, const fs::path& dest, const std::string& prefix,
                             const ZipLimits& limits, const OpContext& ctx, double lo, double hi) {
    const std::string label = path_to_utf8(file.filename());
    const std::string want = prefix.empty() ? std::string() : prefix + "/";
    auto selected = [&](const ZipEntry& z) { return z.path.compare(0, want.size(), want) == 0 && z.path.size() > want.size(); };
    uint64_t selected_total = 0;
    size_t selected_files = 0;
    for (const ZipEntry& z : entries)
        if (!z.is_dir && selected(z)) {
            selected_total += z.size;
            ++selected_files;
        }

    Diagnostic err;
    ReadPtr a = open_reader(file, kind, label, &err);
    if (!a) return err;

    ExtractStats stats;
    uint64_t total_written = 0, last_report = 0;
    std::error_code ec;
    ctx.report_step("extract", lo, hi, 0, selected_total);
    // a folder-only selection still has to create its folders
    size_t index = 0, files_left = selected_files;
    struct archive_entry* e = nullptr;
    std::vector<char> scratch;
    while (index < entries.size()) {
        if (files_left == 0) {   // every wanted file is out: create the remaining wanted (empty) folders and stop reading
            for (; index < entries.size(); ++index) {
                const ZipEntry& z = entries[index];
                if (z.is_dir && selected(z)) fs::create_directories(dest / path_from_utf8(z.path.substr(want.size())), ec);
            }
            break;
        }
        const int rc = archive_read_next_header(a.get(), &e);
        if (rc == ARCHIVE_EOF) break;
        if (rc != ARCHIVE_OK && rc != ARCHIVE_WARN) return from_archive_error(a.get(), label, kind);
        const ZipEntry& z = entries[index++];
        if (entry_name(e) != z.path && entry_name(e) != z.path + "/")
            return make_error(ErrorCode::ArchiveCorrupt, z.path, "The archive changed while it was being read.", "Download it again.");
        if (!selected(z)) continue;
        const std::string rel = z.path.substr(want.size());
        if (z.is_dir) {
            fs::create_directories(dest / path_from_utf8(rel), ec);
            continue;
        }
        if (ctx.cancelled()) return make_error(ErrorCode::Cancelled, z.path, "The installation was cancelled.");
        const fs::path target = dest / path_from_utf8(rel);
        if (!path_inside(dest, target) || target.lexically_normal() == dest.lexically_normal())
            return make_error(ErrorCode::ArchiveUnsafePath, z.path, "A file in the archive would be written outside the mod folder.", "Do not install this mod.");
        fs::create_directories(target.parent_path(), ec);
        if (ec) return make_error(ErrorCode::IoError, z.path, "A folder could not be created.", "Check free disk space and permissions.");
        // Never write through an existing link or over an existing file.
        if (fs::symlink_status(target, ec).type() != fs::file_type::not_found)
            return make_error(ErrorCode::ArchiveDuplicateEntry, z.path, "The destination already contains \"" + rel + "\".", "Try the installation again.");
        std::ofstream out(target, std::ios::binary | std::ios::trunc);
        if (!out) return make_error(ErrorCode::IoError, z.path, "A file could not be written.", "Check free disk space and permissions.");

        uint64_t written = 0;
        const void* buf = nullptr;
        size_t n = 0;
        la_int64_t off = 0;
        int r;
        while ((r = archive_read_data_block(a.get(), &buf, &n, &off)) == ARCHIVE_OK || r == ARCHIVE_WARN) {
            if (r == ARCHIVE_WARN) return from_archive_error(a.get(), z.path, kind);   // a checksum that does not match, an unreadable block...
            if (uint64_t(off) != written)
                return make_error(ErrorCode::ArchiveCorrupt, z.path, "The file \"" + z.path + "\" in the archive is damaged.", "Download the mod again.");
            if (written + n > z.size || total_written + n > limits.max_total_size)
                return make_error(ErrorCode::ArchiveCompressionBomb, z.path, "A file in the archive (\"" + z.path + "\") holds more data than it declares, which looks like a decompression bomb.",
                                  "Do not install this mod; report it to whoever shared it.");
            // The ratio of what has really been written to what has really been read from the file.
            if (total_written + n > limits.ratio_min_size) {
                const int64_t read_so_far = archive_filter_bytes(a.get(), 0);
                if (read_so_far >= 0 && (total_written + n) / uint64_t(std::max<int64_t>(read_so_far, 1)) > limits.max_ratio)
                    return make_error(ErrorCode::ArchiveCompressionBomb, z.path, "A file in the archive (\"" + z.path + "\") expands to an absurd size, which looks like a decompression bomb.",
                                      "Do not install this mod; report it to whoever shared it.");
            }
            if (ctx.cancelled()) return make_error(ErrorCode::Cancelled, z.path, "The installation was cancelled.");
            out.write(static_cast<const char*>(buf), std::streamsize(n));
            if (!out) return make_error(ErrorCode::IoError, z.path, "A file could not be written. The disk may be full.", "Free some disk space and try again.");
            written += n;
            total_written += n;
            if (total_written - last_report >= (1u << 20)) {
                last_report = total_written;
                ctx.report_step("extract", lo, hi, total_written, selected_total, z.path);
            }
        }
        out.close();
        if (out.fail()) return make_error(ErrorCode::IoError, z.path, "A file could not be written. The disk may be full.", "Free some disk space and try again.");
        if (r != ARCHIVE_EOF) return from_archive_error(a.get(), z.path, kind);
        if (written != z.size) return make_error(ErrorCode::ArchiveCorrupt, z.path, "The file \"" + z.path + "\" in the archive is damaged.", "Download the mod again.");
        ++stats.files;
        --files_left;
    }
    if (stats.files != selected_files) return make_error(ErrorCode::ArchiveCorrupt, label, "The archive ended early.", "Download it again.");
    stats.bytes = total_written;
    ctx.report_step("extract", lo, hi, selected_total, selected_total);
    return stats;
}

Result<std::map<std::string, std::string>> read_files(const fs::path& file, const std::string& kind, const std::vector<ZipEntry>& entries,
                                                      const std::vector<std::string>& paths, uint64_t max_each) {
    const std::string label = path_to_utf8(file.filename());
    std::set<std::string> want(paths.begin(), paths.end());
    std::map<std::string, std::string> out;
    size_t wanted_left = 0;
    for (const ZipEntry& z : entries)
        if (!z.is_dir && want.count(z.path) && z.size <= max_each) ++wanted_left;
    if (wanted_left == 0) return out;
    Diagnostic err;
    ReadPtr a = open_reader(file, kind, label, &err);
    if (!a) return err;
    struct archive_entry* e = nullptr;
    size_t index = 0;
    while (index < entries.size() && wanted_left > 0) {
        const int rc = archive_read_next_header(a.get(), &e);
        if (rc == ARCHIVE_EOF) break;
        if (rc != ARCHIVE_OK && rc != ARCHIVE_WARN) return from_archive_error(a.get(), label, kind);
        const ZipEntry& z = entries[index++];
        if (entry_name(e) != z.path && entry_name(e) != z.path + "/")
            return make_error(ErrorCode::ArchiveCorrupt, z.path, "The archive changed while it was being read.", "Download it again.");
        if (z.is_dir || !want.count(z.path) || z.size > max_each) continue;
        std::string data;
        const void* buf = nullptr;
        size_t n = 0;
        la_int64_t off = 0;
        int r;
        while ((r = archive_read_data_block(a.get(), &buf, &n, &off)) == ARCHIVE_OK) {
            if (data.size() + n > z.size) return make_error(ErrorCode::ArchiveCompressionBomb, z.path, "A file in the archive holds more data than it declares.", "Do not install this mod.");
            data.append(static_cast<const char*>(buf), n);
        }
        if (r != ARCHIVE_EOF || data.size() != z.size) return from_archive_error(a.get(), z.path, kind);
        out[z.path] = std::move(data);
        --wanted_left;
    }
    return out;
}

}  // namespace desmm::la

#endif  // DESMM_HAVE_LIBARCHIVE
