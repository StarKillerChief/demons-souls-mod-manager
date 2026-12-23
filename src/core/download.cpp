// SPDX-License-Identifier: MIT
#include "desmm/download.hpp"

#include <chrono>
#include <fstream>
#include <thread>

#include "desmm/sha256.hpp"
#include "desmm/util.hpp"

namespace fs = std::filesystem;

namespace desmm {
namespace {

bool transient_status(int s) { return s >= 500 || s == 408 || s == 429; }

// Is `n` the announced size, allowing `slack` bytes either way (a size announced in rounded kilobytes)?
bool size_matches(uint64_t n, uint64_t want, uint64_t slack) { return n + slack >= want && n <= want + slack; }

Diagnostic status_error(const std::string& label, int status) {
    std::string msg = "The server refused the download of \"" + label + "\" (error " + std::to_string(status) + ").";
    std::string hint = "Try again later.";
    if (status == 404 || status == 410) {
        msg = "The download of \"" + label + "\" is no longer available on the server (error " + std::to_string(status) + ").";
        hint = "The author may have moved or removed the file. Check the mod's page.";
    } else if (status == 401 || status == 403) {
        hint = "The author may have restricted the file. Check the mod's page.";
    }
    return make_error(ErrorCode::HttpStatus, label, msg, hint);
}

Result<std::string> hash_with_progress(const fs::path& file, const OpContext& ctx, double lo, double hi, const std::string& label) {
    std::ifstream f(file, std::ios::binary);
    if (!f) return make_error(ErrorCode::IoError, label, "The downloaded file could not be read back.", "Try again.");
    std::error_code ec;
    const uint64_t total = fs::file_size(file, ec);
    Sha256 s;
    std::vector<char> buf(1 << 20);
    uint64_t done = 0;
    while (f) {
        f.read(buf.data(), std::streamsize(buf.size()));
        const auto n = f.gcount();
        if (n > 0) {
            s.update(buf.data(), size_t(n));
            done += uint64_t(n);
            ctx.report_step("verify", lo, hi, done, total, label);
        }
        if (ctx.cancelled()) return make_error(ErrorCode::Cancelled, label, "The operation was cancelled.");
    }
    if (!f.eof()) return make_error(ErrorCode::IoError, label, "The downloaded file could not be read completely.", "Try again.");
    return s.finish_hex();
}

}  // namespace

fs::path archive_cache_path(const fs::path& cache_dir, const std::string& sha256) { return cache_dir / "archives" / path_from_utf8(sha256 + ".zip"); }

Result<Downloaded> cache_local_archive(const fs::path& file, const fs::path& cache_dir, const OpContext& ctx, double lo, double hi) {
    const std::string label = path_to_utf8(file.filename());
    auto h = hash_with_progress(file, ctx, lo, hi, label);
    if (!h.ok()) return h.error();
    Downloaded d;
    d.sha256 = h.value();
    d.path = archive_cache_path(cache_dir, d.sha256);
    std::error_code ec;
    d.size = fs::file_size(file, ec);
    if (fs::exists(d.path, ec) && fs::file_size(d.path, ec) == d.size) {
        d.from_cache = true;
        return d;
    }
    fs::create_directories(d.path.parent_path(), ec);
    fs::path tmp = d.path;
    tmp += ".part";
    fs::copy_file(file, tmp, fs::copy_options::overwrite_existing, ec);
    if (ec) return make_error(ErrorCode::IoError, label, "The archive could not be copied into the manager's cache.", "Check free disk space.");
    if (auto st = rename_retry(tmp, d.path); !st.ok()) {
        fs::remove(tmp, ec);
        return st.error();
    }
    return d;
}

Result<Downloaded> download_to_cache(IHttpClient& http, const DownloadRequest& rq, const DownloadOptions& opt, const OpContext& ctx, double lo, double hi) {
    const std::string label = rq.label.empty() ? url_for_messages(rq.url) : rq.label;
    if (auto st = validate_url(rq.url, opt.url_policy); !st.ok()) return st.error();
    const std::string expected = normalize_sha256_hex(rq.sha256);
    if (!rq.sha256.empty() && !is_sha256_hex(rq.sha256))
        return make_error(ErrorCode::InvalidArgument, label, "The checksum given for \"" + label + "\" is not a valid SHA-256 digest.", "Report this to whoever made the listing.");
    if (expected.empty() && !rq.allow_unverified)
        return make_error(ErrorCode::HashRequired, label, "There is no checksum for \"" + label + "\", so it will not be installed.",
                          "Install it from a file you trust instead, or report this to whoever made the listing.");

    const double mid = lo + (hi - lo) * 0.9;
    std::error_code ec;
    // A verified copy already in the cache is used as it is.
    if (!expected.empty()) {
        const fs::path cached = archive_cache_path(opt.cache_dir, expected);
        if (fs::exists(cached, ec)) {
            auto h = hash_with_progress(cached, ctx, mid, hi, label);
            if (h.ok() && h.value() == expected) {
                Downloaded d;
                d.path = cached;
                d.sha256 = expected;
                d.size = fs::file_size(cached, ec);
                d.verified = d.from_cache = true;
                return d;
            }
            if (!h.ok() && h.error().code == ErrorCode::Cancelled) return h.error();
            fs::remove(cached, ec);   // damaged: download it again
        }
    }

    const fs::path part = opt.cache_dir / "partial" / path_from_utf8(sha256_hex(rq.url) + ".part");
    fs::create_directories(part.parent_path(), ec);
    // The most this download may put on the disk, checked while it streams (not after).
    const uint64_t cap = rq.size && rq.size_slack < opt.max_size && rq.size <= opt.max_size - rq.size_slack ? rq.size + rq.size_slack : opt.max_size;
    auto too_big = [&] {
        fs::remove(part, ec);
        return make_error(ErrorCode::SizeMismatch, label,
                          "The file on the server for \"" + label + "\" is larger than " + (rq.size ? "the size that was announced" : "any mod may be") + ", so the download was stopped.",
                          "Refresh the listing and try again.");
    };
    Diagnostic last_err = make_error(ErrorCode::NetworkError, label, "The download of \"" + label + "\" failed.", "Check your internet connection and try again.");
    bool done = false;
    int restarts = 0;
    for (int attempt = 1; attempt <= std::max(1, opt.max_attempts) && !done;) {
        if (ctx.cancelled()) return make_error(ErrorCode::Cancelled, label, "The download was cancelled.");
        uint64_t have = fs::exists(part, ec) ? uint64_t(fs::file_size(part, ec)) : 0;
        if (have > cap) {
            fs::remove(part, ec);
            have = 0;
        }
        if (rq.size && !rq.size_slack && have == rq.size && have > 0) break;   // everything is here already; verify below

        HttpRequest req;
        req.url = rq.url;
        req.timeout_ms = opt.timeout_ms;
        req.headers = opt.headers;
        if (have > 0) req.range_from = have;
        std::ofstream out;
        bool restart = false, transient = false, aborted = false, fatal_set = false, over = false;
        std::optional<Diagnostic> fatal;
        uint64_t written = have, total_expected = rq.size;
        HttpCallbacks cb;
        cb.on_head = [&](const HttpHead& h) {
            if (h.status == 416) {
                fs::remove(part, ec);
                restart = true;
                return false;
            }
            if (h.status != 200 && h.status != 206) {
                if (transient_status(h.status)) {
                    transient = true;
                    last_err = status_error(label, h.status);
                } else {
                    fatal = status_error(label, h.status);
                    fatal_set = true;
                }
                return false;
            }
            if (h.total_length) total_expected = *h.total_length;
            if (rq.size && h.total_length && !size_matches(*h.total_length, rq.size, rq.size_slack)) {
                fatal = make_error(ErrorCode::SizeMismatch, label, "The file on the server for \"" + label + "\" is not the size that was announced, so it was not downloaded.",
                                   "Refresh the listing and try again.");
                fatal_set = true;
                return false;
            }
            if (h.total_length && *h.total_length > cap) {
                over = true;
                return false;
            }
            const bool append = h.status == 206 && have > 0;
            if (h.status == 206 && h.range_start != have) {
                fs::remove(part, ec);
                restart = true;
                return false;
            }
            if (!append) written = 0;
            out.open(part, std::ios::binary | (append ? std::ios::app : std::ios::trunc));
            if (!out) {
                fatal = make_error(ErrorCode::IoError, label, "The download could not be saved.", "Check free disk space and permissions.");
                fatal_set = true;
                return false;
            }
            return true;
        };
        cb.on_data = [&](const void* data, size_t n) {
            if (ctx.cancelled()) {
                aborted = true;
                return false;
            }
            if (written > cap || n > cap - written) {
                over = true;
                return false;
            }
            out.write(static_cast<const char*>(data), std::streamsize(n));
            if (!out) {
                fatal = make_error(ErrorCode::IoError, label, "The download could not be saved. The disk may be full.", "Free some disk space and try again.");
                fatal_set = true;
                return false;
            }
            written += n;
            ctx.report_step("download", lo, mid, written, total_expected, label);
            return true;
        };
        Status st = http.get(req, cb);
        if (out.is_open()) out.close();
        if (over) return too_big();
        if (fatal_set) return *fatal;
        if (aborted || ctx.cancelled()) return make_error(ErrorCode::Cancelled, label, "The download was cancelled. What was downloaded is kept, so it can be resumed.");
        if (restart) {
            if (++restarts > 3) return last_err;
            continue;   // does not count as an attempt
        }
        if (transient || !st.ok()) {
            if (!st.ok()) last_err = st.error();
            ++attempt;
            if (attempt <= opt.max_attempts && opt.retry_delay_ms > 0)
                std::this_thread::sleep_for(std::chrono::milliseconds(opt.retry_delay_ms << std::min(attempt - 2, 6)));
            continue;
        }
        done = true;
    }
    if (!done && !(rq.size && !rq.size_slack && fs::exists(part, ec) && fs::file_size(part, ec) == rq.size)) return last_err;
    // The server may not have said how long the file is (chunked answer): the bytes we hold must still be the announced size.
    if (rq.size) {
        const uint64_t got = fs::exists(part, ec) ? uint64_t(fs::file_size(part, ec)) : 0;
        if (!size_matches(got, rq.size, rq.size_slack)) {
            fs::remove(part, ec);
            return make_error(ErrorCode::SizeMismatch, label, "The file on the server for \"" + label + "\" is not the size that was announced (" + std::to_string(got) + " bytes, announced " + std::to_string(rq.size) + "), so it was not installed.",
                              "Refresh the listing and try again.");
        }
    }

    auto h = hash_with_progress(part, ctx, mid, hi, label);
    if (!h.ok()) return h.error();
    if (!expected.empty() && h.value() != expected) {
        fs::remove(part, ec);
        return make_error(ErrorCode::HashMismatch, label, "\"" + label + "\" does not match its checksum, so it was altered or damaged and was not installed.",
                          "Try again; if it keeps happening, report it to whoever made the listing.");
    }
    Downloaded d;
    d.sha256 = h.value();
    d.verified = !expected.empty();
    d.path = archive_cache_path(opt.cache_dir, d.sha256);
    d.size = fs::file_size(part, ec);
    fs::create_directories(d.path.parent_path(), ec);
    if (fs::exists(d.path, ec)) {
        fs::remove(part, ec);
        d.from_cache = true;
    } else if (auto st = rename_retry(part, d.path); !st.ok()) {
        return st.error();
    }
    return d;
}

}  // namespace desmm
