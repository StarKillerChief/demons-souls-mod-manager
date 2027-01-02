// SPDX-License-Identifier: MIT
// Adapted from the BOLETARIA mod platform core's package reader (MIT): the same hazard checks, without the manifest.
#include "desmm/zip_reader.hpp"

#include <algorithm>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif
#include <cstring>
#include <fstream>
#include <set>

#include "archive_internal.hpp"
#include "desmm/util.hpp"
#include "miniz.h"

namespace fs = std::filesystem;

namespace desmm {
namespace {

constexpr size_t kMaxRelativePathLength = 240;
constexpr size_t kMaxPathComponentLength = 128;

bool is_reserved_device(std::string_view component) {
    const auto dot = component.find('.');
    std::string stem = ascii_lower(component.substr(0, dot));
    while (!stem.empty() && stem.back() == ' ') stem.pop_back();
    if (stem == "con" || stem == "prn" || stem == "aux" || stem == "nul" || stem == "conin$" || stem == "conout$") return true;
    return stem.size() == 4 && (stem.compare(0, 3, "com") == 0 || stem.compare(0, 3, "lpt") == 0) && stem[3] >= '0' && stem[3] <= '9';
}

struct FileSource {
    std::ifstream f;
    uint64_t sz = 0;
    size_t read(uint64_t ofs, void* buf, size_t n) {
        f.clear();
        f.seekg(std::streamoff(ofs));
        if (!f) return 0;
        f.read(static_cast<char*>(buf), std::streamsize(n));
        return size_t(f.gcount());
    }
};

size_t zip_read(void* opaque, mz_uint64 ofs, void* buf, size_t n) { return static_cast<FileSource*>(opaque)->read(ofs, buf, n); }

// Streaming sink with hard limits: writes at most the declared size, and at most the total.
struct Sink {
    std::ofstream out;
    uint64_t written = 0, limit = 0;
    uint64_t* total_written = nullptr;
    uint64_t total_limit = 0;
    bool overflow = false, io_error = false, cancelled = false;
    const OpContext* ctx = nullptr;
    uint64_t last_report = 0, report_total = 0;
    double lo = 0, hi = 100;
    const std::string* item = nullptr;
};

size_t sink_write(void* opaque, mz_uint64, const void* buf, size_t n) {
    auto* s = static_cast<Sink*>(opaque);
    if (s->written + n > s->limit || *s->total_written + n > s->total_limit) {
        s->overflow = true;   // more data than the header promised: a lying (bomb) entry
        return 0;
    }
    if (s->ctx && s->ctx->cancelled()) {
        s->cancelled = true;
        return 0;
    }
    s->out.write(static_cast<const char*>(buf), std::streamsize(n));
    if (!s->out) {
        s->io_error = true;
        return 0;
    }
    s->written += n;
    *s->total_written += n;
    if (s->ctx && *s->total_written - s->last_report >= (1u << 20)) {
        s->last_report = *s->total_written;
        s->ctx->report_step("extract", s->lo, s->hi, *s->total_written, s->report_total, *s->item);
    }
    return n;
}

}  // namespace

std::optional<Diagnostic> check_archive_path(const std::string& path, bool allow_trailing_slash) {
    auto bad = [&](const std::string& why) {
        return make_error(ErrorCode::ArchiveUnsafePath, path.substr(0, 120), "The file path \"" + path.substr(0, 120) + "\" is not allowed: " + why + ".",
                          "Ask the mod's author to rebuild the archive with plain relative paths.");
    };
    if (path.empty()) return bad("it is empty");
    if (path.size() > kMaxRelativePathLength) return bad("it is too long");
    if (!is_valid_utf8(path)) return bad("it is not valid UTF-8 text");
    if (path.find('\\') != std::string::npos) return bad("it uses backslashes");
    if (path.front() == '/') return bad("it is an absolute path");
    if (path.size() >= 2 && path[1] == ':') return bad("it names a drive");
    std::string_view body = path;
    if (body.back() == '/') {
        if (!allow_trailing_slash) return bad("it ends with a slash");
        body.remove_suffix(1);
        if (body.empty()) return bad("it is an absolute path");
    }
    for (char ch : body) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (c < 0x20 || c == 0x7F) return bad("it contains control characters");
        if (c == ':') return bad("it contains ':'");
        if (c == '<' || c == '>' || c == '"' || c == '|' || c == '?' || c == '*') return bad(std::string("it contains '") + ch + "'");
    }
    size_t pos = 0;
    while (true) {
        const size_t s = body.find('/', pos);
        const std::string_view comp = body.substr(pos, s == std::string_view::npos ? std::string_view::npos : s - pos);
        if (comp.empty()) return bad("it has an empty folder name");
        if (comp == ".") return bad("it contains a '.' component");
        if (comp == "..") return bad("it tries to leave the mod folder with '..'");
        if (comp.size() > kMaxPathComponentLength) return bad("a name in it is too long");
        if (comp.back() == '.' || comp.back() == ' ') return bad("a name in it ends with a dot or space");
        if (is_reserved_device(comp)) return bad("it uses a reserved Windows device name");
        if (s == std::string_view::npos) break;
        pos = s + 1;
    }
    return std::nullopt;
}

Diagnostic duplicate_entry_error(const std::string& name) {
    return make_error(ErrorCode::ArchiveDuplicateEntry, name, "The archive contains \"" + name + "\" more than once (names that differ only by letter case are the same file on Windows).",
                      "Ask the author to rebuild it.");
}

Status NameAudit::add(const std::string& name, bool is_dir) {
    if (!seen_lower_.insert(ascii_lower(name)).second) return duplicate_entry_error(name);
    if (!is_dir) file_lower_.insert(ascii_lower(name));
    return ok_status();
}

Status NameAudit::finish() const {
    // A name used as both a file and a folder ("a" and "a/b") cannot be extracted.
    for (const std::string& f : file_lower_)
        for (size_t p = f.find('/'); p != std::string::npos; p = f.find('/', p + 1))
            if (file_lower_.count(f.substr(0, p)))
                return make_error(ErrorCode::ArchiveDuplicateEntry, f, "The archive uses \"" + f.substr(0, p) + "\" as both a file and a folder.", "Ask the author to rebuild it.");
    return ok_status();
}

uint64_t default_decoder_memory_cap() {
    uint64_t cap = 512ull << 20;
#ifdef _WIN32
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof ms;
    if (GlobalMemoryStatusEx(&ms) && ms.ullTotalPhys > 0) cap = std::min<uint64_t>(cap, ms.ullTotalPhys / 4);
#endif
    return cap;
}

bool archive_formats_7z_rar_available() {
#ifdef DESMM_HAVE_LIBARCHIVE
    return true;
#else
    return false;
#endif
}

bool is_multi_volume_name(const std::string& file_name) {
    const std::string n = ascii_lower(file_name);
    auto ends = [&](const char* t) {
        const size_t l = std::strlen(t);
        return n.size() >= l && n.compare(n.size() - l, l, t) == 0;
    };
    auto digits_before = [&](size_t end) {   // number of ASCII digits that end at n[end)
        size_t k = 0;
        while (k < end && n[end - 1 - k] >= '0' && n[end - 1 - k] <= '9') ++k;
        return k;
    };
    // "name.7z.001", "name.zip.001", "name.rar.001": the split parts of 7-Zip (three or more digits)
    {
        const size_t d = digits_before(n.size());
        if (d >= 3 && d < n.size()) {
            const std::string head = n.substr(0, n.size() - d);
            for (const char* k : {".7z.", ".zip.", ".rar."}) {
                const size_t l = std::strlen(k);
                if (head.size() >= l && head.compare(head.size() - l, l, k) == 0) return true;
            }
        }
    }
    // "name.part1.rar", "name.part01.rar"
    if (ends(".rar")) {
        const size_t e = n.size() - 4;
        const size_t d = digits_before(e);
        if (d > 0 && e >= d + 5 && n.compare(e - d - 5, 5, ".part") == 0) return true;
    }
    // old RAR volumes "name.r00", "name.r01": the first part is name.rar itself, the rest end in .rNN
    if (n.size() > 4 && n[n.size() - 4] == '.' && n[n.size() - 3] == 'r' && n[n.size() - 2] >= '0' && n[n.size() - 2] <= '9' && n[n.size() - 1] >= '0' && n[n.size() - 1] <= '9') return true;
    return false;
}

bool archive_name_openable(const std::string& file_name) {
    const std::string n = ascii_lower(file_name);
    auto ends = [&](const char* t) {
        const size_t l = std::strlen(t);
        return n.size() >= l && n.compare(n.size() - l, l, t) == 0;
    };
    if (is_multi_volume_name(file_name)) return false;
    if (ends(".zip") || ends(".bmod")) return true;
    return archive_formats_7z_rar_available() && (ends(".7z") || ends(".rar"));
}

namespace {
// RAR 4 and 5 both flag "this file is a volume of a set" in the first (main) header; read it without any decoding.
bool rar_is_volume(const fs::path& file) {
    std::ifstream f(file, std::ios::binary);
    unsigned char b[64] = {};
    f.read(reinterpret_cast<char*>(b), sizeof b);
    const size_t n = size_t(f.gcount());
    if (n >= 20 && std::memcmp(b, "Rar!\x1A\x07\x00", 7) == 0)   // RAR 4: marker (7), then CRC(2) type(1) flags(2) size(2)
        return b[9] == 0x73 && (b[10] & 0x01) != 0;
    if (n >= 20 && std::memcmp(b, "Rar!\x1A\x07\x01\x00", 8) == 0) {   // RAR 5: marker (8), then CRC32(4), size(vint), type(vint), flags(vint), archive flags(vint)
        size_t i = 12;
        auto vint = [&](uint64_t& out) {
            out = 0;
            for (int shift = 0; i < n && shift < 63; shift += 7) {
                const unsigned char c = b[i++];
                out |= uint64_t(c & 0x7F) << shift;
                if (!(c & 0x80)) return true;
            }
            return false;
        };
        uint64_t size = 0, type = 0, flags = 0, aflags = 0;
        if (!vint(size) || !vint(type) || !vint(flags) || type != 1) return false;
        if (flags & 0x01) { uint64_t extra = 0; if (!vint(extra)) return false; }   // an extra-area size comes first when flag 0x01 is set
        if (flags & 0x02) { uint64_t data = 0; if (!vint(data)) return false; }
        return vint(aflags) && (aflags & 0x01) != 0;
    }
    return false;
}
}  // namespace

std::string sniff_archive_kind(const fs::path& file) {
    std::ifstream f(file, std::ios::binary);
    unsigned char m[8] = {};
    f.read(reinterpret_cast<char*>(m), sizeof m);
    const auto n = size_t(f.gcount());
    if (n >= 6 && std::memcmp(m, "\x37\x7A\xBC\xAF\x27\x1C", 6) == 0) return "7z";
    if (n >= 6 && std::memcmp(m, "Rar!\x1A\x07", 6) == 0) return "rar";
    if (n >= 4 && m[0] == 'P' && m[1] == 'K') return "zip";
    return {};
}

struct ZipArchive::Impl {
    fs::path file;            // the archive on disk (the libarchive backend reopens it to extract)
    std::string kind = "zip";   // "zip" (miniz), "7z" or "rar" (libarchive)
    FileSource src;
    mz_zip_archive zip{};
    bool open = false;
    ZipLimits limits;
    std::vector<ZipEntry> entries;
    uint64_t total = 0;
    ~Impl() {
        if (open) mz_zip_reader_end(&zip);
    }
};

ZipArchive::ZipArchive() = default;
ZipArchive::ZipArchive(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
ZipArchive::ZipArchive(ZipArchive&&) noexcept = default;
ZipArchive& ZipArchive::operator=(ZipArchive&&) noexcept = default;
ZipArchive::~ZipArchive() = default;

const std::vector<ZipEntry>& ZipArchive::entries() const { return impl_->entries; }
uint64_t ZipArchive::total_uncompressed_size() const { return impl_->total; }

std::vector<std::string> ZipArchive::file_paths() const {
    std::vector<std::string> out;
    for (const auto& e : impl_->entries)
        if (!e.is_dir) out.push_back(e.path);
    return out;
}

Result<ZipArchive> ZipArchive::open(const fs::path& file, const ZipLimits& limits) {
    const std::string label = path_to_utf8(file.filename());
    std::error_code ec;
    const uint64_t sz = fs::file_size(file, ec);
    if (ec) return make_error(ErrorCode::ArchiveUnreadable, label, "The mod file could not be opened.", "Check that the file exists and try again.");
    const std::string kind = sniff_archive_kind(file);
    if (is_multi_volume_name(label) || (kind == "rar" && rar_is_volume(file)))
        return make_error(ErrorCode::ArchiveMultiVolume, label, "This file is one part of an archive that is split into several files, which this version cannot open yet.",
                          "Download the mod as a single file if the page offers one, or unpack the parts yourself and use a .zip.");
    if (kind == "7z" || kind == "rar") {
        if (sz > limits.max_archive_size)
            return make_error(ErrorCode::ArchiveTooLarge, label, "The mod file is larger than the allowed maximum.", "This mod cannot be installed.");
#ifdef DESMM_HAVE_LIBARCHIVE
        auto listing = la::list(file, kind, sz, limits);
        if (!listing.ok()) return listing.error();
        auto impl = std::make_unique<Impl>();
        impl->file = file;
        impl->kind = kind;
        impl->limits = limits;
        impl->entries = std::move(listing->entries);
        impl->total = listing->total;
        return ZipArchive(std::move(impl));
#else
        return make_error(ErrorCode::Unsupported, label, std::string("This is a ") + (kind == "7z" ? "7-Zip (.7z)" : "WinRAR (.rar)") + " archive, which this build cannot open.",
                          "Unpack it yourself and zip the mod's folder, or download the .zip version of the mod if there is one.");
#endif
    }
    if (sz > limits.max_archive_size)
        return make_error(ErrorCode::ArchiveTooLarge, label, "The mod file is larger than the allowed maximum.", "This mod cannot be installed.");

    auto impl = std::make_unique<Impl>();
    impl->file = file;
    impl->limits = limits;
    impl->src.f.open(file, std::ios::binary);
    if (!impl->src.f) return make_error(ErrorCode::ArchiveUnreadable, label, "The mod file could not be opened.", "Check that the file is not in use and try again.");
    impl->src.sz = sz;
    auto& zip = impl->zip;
    std::memset(&zip, 0, sizeof zip);
    zip.m_pRead = zip_read;
    zip.m_pIO_opaque = &impl->src;
    if (!mz_zip_reader_init(&zip, sz, 0))
        return make_error(ErrorCode::ArchiveNotZip, label, "This file is not a valid .zip archive.",
                          "Download the file again, or check that it is the mod's archive and not a different kind of file.");
    impl->open = true;

    const mz_uint count = mz_zip_reader_get_num_files(&zip);
    if (count > limits.max_entries)
        return make_error(ErrorCode::ArchiveTooManyEntries, label, "The archive contains an unreasonable number of files (" + std::to_string(count) + ").",
                          "Check that it is one mod.");

    NameAudit audit;
    uint64_t total = 0;
    for (mz_uint i = 0; i < count; ++i) {
        mz_zip_archive_file_stat st;
        if (!mz_zip_reader_file_stat(&zip, i, &st))
            return make_error(ErrorCode::ArchiveCorrupt, label, "The archive is damaged (an entry could not be read).", "Download it again.");
        std::string name(st.m_filename);
        if (name.size() >= sizeof(st.m_filename) - 1)
            return make_error(ErrorCode::ArchiveUnsafePath, name.substr(0, 60) + "...", "A file name inside the archive is far too long.", "Ask the author to rebuild it.");
        const bool is_dir = st.m_is_directory != 0;
        if (auto bad = check_archive_path(name, is_dir)) return *bad;
        if (is_dir && name.back() == '/') name.pop_back();

        const uint32_t fmt = (st.m_external_attr >> 16) & 0170000;   // Unix st_mode file type, if any
        if (fmt == 0120000 || (st.m_external_attr & 0x400))
            return make_error(ErrorCode::ArchiveSymlink, name, "The archive contains a symbolic link (\"" + name + "\"), which is not allowed.", "Ask the author to ship real files instead of links.");
        if (fmt != 0 && fmt != 0100000 && fmt != 0040000)
            return make_error(ErrorCode::ArchiveSpecialFile, name, "The archive contains a special file (\"" + name + "\") that is not a plain file or folder.", "Ask the author to rebuild it with plain files.");
        if (st.m_is_encrypted)
            return make_error(ErrorCode::ArchiveEncrypted, name, "The archive is password protected, which mods should not be.", "Ask the author for an unprotected archive.");
        if (!is_dir && (!st.m_is_supported || (st.m_method != 0 && st.m_method != MZ_DEFLATED)))
            return make_error(ErrorCode::ArchiveUnsupportedCompression, name, "A file in the archive uses a compression method that is not supported.",
                              "Ask the author to re-zip the mod with standard (deflate) compression.");
        if (auto au = audit.add(name, is_dir); !au.ok()) return au.error();
        if (!is_dir) {
            if (st.m_uncomp_size > limits.max_entry_size)
                return make_error(ErrorCode::ArchiveEntryTooLarge, name, "A file in the archive (\"" + name + "\") is too large.", "This mod cannot be installed.");
            if (st.m_uncomp_size > limits.ratio_min_size && (st.m_comp_size == 0 || st.m_uncomp_size / st.m_comp_size > limits.max_ratio))
                return make_error(ErrorCode::ArchiveCompressionBomb, name, "A file in the archive (\"" + name + "\") expands to an absurd size, which looks like a decompression bomb.",
                                  "Do not install this mod; report it to whoever shared it.");
            total += st.m_uncomp_size;
            if (total > limits.max_total_size)
                return make_error(ErrorCode::ArchiveTooLarge, label, "The mod expands to more than the allowed total size.", "This mod cannot be installed.");
        }
        ZipEntry e;
        e.path = name;
        e.is_dir = is_dir;
        e.size = is_dir ? 0 : st.m_uncomp_size;
        e.compressed_size = st.m_comp_size;
        e.index = i;
        impl->entries.push_back(std::move(e));
    }
    if (total > limits.whole_ratio_min_size && total / std::max<uint64_t>(sz, 1) > limits.max_whole_ratio)
        return make_error(ErrorCode::ArchiveCompressionBomb, label, "The archive expands to an absurd size for its own size, which looks like a decompression bomb.",
                          "Do not install this mod; report it to whoever shared it.");
    impl->total = total;
    if (auto au = audit.finish(); !au.ok()) return au.error();
    return ZipArchive(std::move(impl));
}

Result<ExtractStats> ZipArchive::extract(const fs::path& dest, const std::string& prefix, const OpContext& ctx, double lo, double hi) {
    auto& im = *impl_;
    std::error_code ec;
    fs::create_directories(dest, ec);
    if (ec) return make_error(ErrorCode::IoError, path_to_utf8(dest), "The mod's folder could not be created.", "Check free disk space and permissions.");
    const std::string want = prefix.empty() ? std::string() : prefix + "/";
    uint64_t selected_total = 0;
    for (const ZipEntry& e : im.entries)
        if (!e.is_dir && e.path.compare(0, want.size(), want) == 0 && e.path.size() > want.size()) selected_total += e.size;
    uint64_t room = im.limits.free_space;
    if (room == 0) {
        const auto s = fs::space(dest, ec);
        room = ec ? ~0ull : uint64_t(s.available);
    }
    if (selected_total > 0 && (room < im.limits.space_to_leave || selected_total > room - im.limits.space_to_leave))
        return make_error(ErrorCode::IoError, path_to_utf8(dest), "There is not enough free disk space for this mod.", "Free some disk space and try again.");
#ifdef DESMM_HAVE_LIBARCHIVE
    if (im.kind != "zip") return la::extract(im.file, im.kind, im.entries, dest, prefix, im.limits, ctx, lo, hi);
#endif

    ExtractStats stats;
    uint64_t total_written = 0;
    ctx.report_step("extract", lo, hi, 0, selected_total);
    for (const ZipEntry& e : im.entries) {
        if (e.path.compare(0, want.size(), want) != 0 || e.path.size() <= want.size()) continue;
        const std::string rel = e.path.substr(want.size());
        if (e.is_dir) {
            fs::create_directories(dest / path_from_utf8(rel), ec);
            continue;
        }
        if (ctx.cancelled()) return make_error(ErrorCode::Cancelled, e.path, "The installation was cancelled.");
        const fs::path target = dest / path_from_utf8(rel);
        if (!path_inside(dest, target) || target.lexically_normal() == dest.lexically_normal())
            return make_error(ErrorCode::ArchiveUnsafePath, e.path, "A file in the archive would be written outside the mod folder.", "Do not install this mod.");
        fs::create_directories(target.parent_path(), ec);
        if (ec) return make_error(ErrorCode::IoError, e.path, "A folder could not be created.", "Check free disk space and permissions.");
        // Never write through an existing link or over an existing file.
        if (fs::symlink_status(target, ec).type() != fs::file_type::not_found)
            return make_error(ErrorCode::ArchiveDuplicateEntry, e.path, "The destination already contains \"" + rel + "\".", "Try the installation again.");
        Sink s;
        s.limit = e.size;
        s.total_written = &total_written;
        s.total_limit = im.limits.max_total_size;
        s.ctx = &ctx;
        s.report_total = selected_total;
        s.lo = lo;
        s.hi = hi;
        s.item = &e.path;
        s.out.open(target, std::ios::binary | std::ios::trunc);
        if (!s.out) return make_error(ErrorCode::IoError, e.path, "A file could not be written.", "Check free disk space and permissions.");
        const bool ok = mz_zip_reader_extract_to_callback(&im.zip, e.index, sink_write, &s, 0) != 0;
        s.out.close();
        if (s.out.fail() && ok) s.io_error = true;
        if (s.cancelled) return make_error(ErrorCode::Cancelled, e.path, "The installation was cancelled.");
        if (s.io_error) return make_error(ErrorCode::IoError, e.path, "A file could not be written. The disk may be full.", "Free some disk space and try again.");
        if (s.overflow)
            return make_error(ErrorCode::ArchiveCompressionBomb, e.path, "A file in the archive (\"" + e.path + "\") holds more data than it declares, which looks like a decompression bomb.",
                              "Do not install this mod; report it to whoever shared it.");
        if (!ok || s.written != e.size)
            return make_error(ErrorCode::ArchiveCorrupt, e.path, "The file \"" + e.path + "\" in the archive is damaged.", "Download the mod again.");
        ++stats.files;
    }
    stats.bytes = total_written;
    ctx.report_step("extract", lo, hi, selected_total, selected_total);
    return stats;
}

Result<std::map<std::string, std::string>> ZipArchive::read_files(const std::vector<std::string>& paths, uint64_t max_each) {
    auto& im = *impl_;
#ifdef DESMM_HAVE_LIBARCHIVE
    if (im.kind != "zip") return la::read_files(im.file, im.kind, im.entries, paths, max_each);
#endif
    std::map<std::string, std::string> out;
    const std::set<std::string> want(paths.begin(), paths.end());
    for (const ZipEntry& e : im.entries) {
        if (e.is_dir || !want.count(e.path) || e.size > max_each) continue;
        std::string data(size_t(e.size), '\0');
        if (e.size > 0 && !mz_zip_reader_extract_to_mem(&im.zip, e.index, data.data(), data.size(), 0))
            return make_error(ErrorCode::ArchiveCorrupt, e.path, "The file \"" + e.path + "\" in the archive is damaged.", "Download the mod again.");
        out[e.path] = std::move(data);
    }
    return out;
}

}  // namespace desmm
