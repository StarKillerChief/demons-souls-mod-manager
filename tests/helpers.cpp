// SPDX-License-Identifier: MIT
#include "helpers.hpp"

#include <atomic>
#include <cstring>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <unistd.h>
#endif
#include <fstream>

#include "desmm/sha256.hpp"
#include "miniz.h"

#ifndef DESMM_TEST_ROOT
#define DESMM_TEST_ROOT "test-tmp"
#endif

namespace th {

static unsigned long process_id() {   // parallel runs of the suite share the test folder
#ifdef _WIN32
    return GetCurrentProcessId();
#else
    return static_cast<unsigned long>(getpid());
#endif
}

TempDir::TempDir() {
    static std::atomic<int> counter{0};
    std::error_code ec;
    const fs::path base = fs::path(DESMM_TEST_ROOT);
    fs::create_directories(base, ec);
    p_ = base / ("t" + std::to_string(counter++) + "-" + std::to_string(desmm::unix_now() % 100000) + "-" + std::to_string(process_id()));
    fs::remove_all(p_, ec);
    fs::create_directories(p_, ec);
}
TempDir::~TempDir() {
    std::error_code ec;
    fs::remove_all(p_, ec);
}

void write_file(const fs::path& p, const std::string& content) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f.write(content.data(), std::streamsize(content.size()));
}

std::string read_file(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

void put(const fs::path& root, const std::string& rel, const std::string& content) { write_file(root / desmm::path_from_utf8(rel), content); }

std::map<std::string, std::string> snapshot(const fs::path& dir) {
    std::map<std::string, std::string> out;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file()) continue;
        out[desmm::generic_relative(it->path(), dir)] = desmm::sha256_hex(read_file(it->path()));
    }
    return out;
}

std::vector<std::string> list_dir(const fs::path& dir) {
    std::vector<std::string> out;
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) out.push_back(desmm::path_to_utf8(it->path().filename()));
    std::sort(out.begin(), out.end());
    return out;
}

ZEntry file(const std::string& name, const std::string& data, bool packed) {
    ZEntry e;
    e.name = name;
    e.data = data;
    e.packed = packed;
    return e;
}

namespace {
void le16(std::string& s, uint32_t v) {
    s.push_back(char(v & 0xFF));
    s.push_back(char((v >> 8) & 0xFF));
}
void le32(std::string& s, uint32_t v) {
    le16(s, v & 0xFFFF);
    le16(s, v >> 16);
}
}  // namespace

std::string build_zip(const std::vector<ZEntry>& entries) {
    std::string out, central;
    for (const ZEntry& e : entries) {
        std::string name = e.name;
        if (e.is_dir && (name.empty() || name.back() != '/')) name.push_back('/');
        std::string payload = e.data;
        uint32_t method = 0;
        if (e.packed && !e.is_dir) {
            size_t n = 0;
            void* p = tdefl_compress_mem_to_heap(e.data.data(), e.data.size(), &n, TDEFL_DEFAULT_MAX_PROBES);   // raw deflate
            payload.assign(static_cast<const char*>(p), n);
            mz_free(p);
            method = 8;
        }
        if (e.corrupt_data)
            for (size_t i = payload.size() / 2; i < payload.size(); ++i) payload[i] = char(payload[i] ^ 0xA5);
        const uint32_t crc = uint32_t(mz_crc32(MZ_CRC32_INIT, reinterpret_cast<const unsigned char*>(e.data.data()), e.data.size()));
        const uint32_t usize = e.declared_size >= 0 ? uint32_t(e.declared_size) : uint32_t(e.data.size());
        const uint32_t flags = e.encrypted ? 1u : 0u;
        const uint32_t offset = uint32_t(out.size());
        le32(out, 0x04034b50);
        le16(out, 20);
        le16(out, flags);
        le16(out, method);
        le16(out, 0);
        le16(out, 0x21);
        le32(out, crc);
        le32(out, uint32_t(payload.size()));
        le32(out, usize);
        le16(out, uint32_t(name.size()));
        le16(out, 0);
        out += name;
        out += payload;

        le32(central, 0x02014b50);
        le16(central, 0x031E);
        le16(central, 20);
        le16(central, flags);
        le16(central, method);
        le16(central, 0);
        le16(central, 0x21);
        le32(central, crc);
        le32(central, uint32_t(payload.size()));
        le32(central, usize);
        le16(central, uint32_t(name.size()));
        le16(central, 0);
        le16(central, 0);
        le16(central, 0);
        le16(central, 0);
        le32(central, e.is_dir && e.ext_attr == 0 ? (0040755u << 16) | 0x10u : e.ext_attr);
        le32(central, offset);
        central += name;
    }
    const uint32_t cd_off = uint32_t(out.size());
    out += central;
    le32(out, 0x06054b50);
    le16(out, 0);
    le16(out, 0);
    le16(out, uint32_t(entries.size()));
    le16(out, uint32_t(entries.size()));
    le32(out, uint32_t(central.size()));
    le32(out, cd_off);
    le16(out, 0);
    return out;
}

void write_zip(const fs::path& p, const std::vector<ZEntry>& entries) { write_file(p, build_zip(entries)); }

Env::Env(bool run) : running(run) {}

desmm::ManagerOptions Env::options() {
    desmm::ManagerOptions o;
    o.locate.mods_dir = desmm::path_to_utf8(mods());
    o.locate.data_dir = desmm::path_to_utf8(root.path());
    o.locate.use_environment = false;
    o.locate.probe_running_process = false;
    o.locate.search_near_executable = false;
    o.clock = [this] { return clock; };
    o.game_running = [this] { return running; };
    o.download_retry_ms = 0;
    o.ask_antivirus = false;   // the checks do not depend on the antivirus of the PC they run on
    return o;
}

std::unique_ptr<desmm::Manager> Env::open() {
    auto m = desmm::Manager::open(options());
    if (!m.ok()) {
        testing::report_failure(__FILE__, __LINE__, "Manager::open failed: " + m.error().message);
        return nullptr;
    }
    return std::move(m.value());
}

desmm::Manager& Env::mgr() {
    if (!owned) owned = open();
    return *owned;
}

std::vector<std::string> mods_entries(const fs::path& mods) { return list_dir(mods); }

}  // namespace th
