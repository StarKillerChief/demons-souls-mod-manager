// SPDX-License-Identifier: MIT
// The parts of the Nexus integration that touch the operating system or are independent of the API: the key store (Windows
// DPAPI), the nxm:// protocol registration (HKCU only), the mailbox between two copies of the program, and the browser
// sign-in (SSO) exchange.
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <fstream>
#include <random>
#include <thread>

#include "desmm/json.hpp"
#include "desmm/nexus.hpp"
#include "desmm/util.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <wincrypt.h>
#endif

namespace fs = std::filesystem;

namespace desmm {

// ------------------------------------------------------------------------------------------------------------ the key

namespace {
constexpr const char* kKeyMagic = "DESMM-NEXUS-KEY-DPAPI-1\n";
constexpr const char* kKeyEntropy = "DemonsSoulsModManager.Nexus.v1";
}  // namespace

#ifdef _WIN32

Result<std::string> DpapiKeyStore::load() {
    std::error_code ec;
    if (!fs::exists(file_, ec)) return std::string();
    std::ifstream f(file_, std::ios::binary);
    std::string raw((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    const std::string magic = kKeyMagic;
    auto unreadable = [&] {
        return make_error(ErrorCode::NexusSignInRequired, "nexus", "The saved Nexus key cannot be read on this Windows account.", "Sign in to Nexus again.");
    };
    if (raw.size() <= magic.size() || raw.compare(0, magic.size(), magic) != 0 || raw.size() > (64u << 10)) return unreadable();
    DATA_BLOB in{DWORD(raw.size() - magic.size()), reinterpret_cast<BYTE*>(raw.data() + magic.size())};
    DATA_BLOB entropy{DWORD(std::char_traits<char>::length(kKeyEntropy)), reinterpret_cast<BYTE*>(const_cast<char*>(kKeyEntropy))};
    DATA_BLOB out{};
    if (!CryptUnprotectData(&in, nullptr, &entropy, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return unreadable();
    std::string key(reinterpret_cast<char*>(out.pbData), out.cbData);
    SecureZeroMemory(out.pbData, out.cbData);
    LocalFree(out.pbData);
    return key;
}

Status DpapiKeyStore::save(const std::string& key) {
    DATA_BLOB in{DWORD(key.size()), reinterpret_cast<BYTE*>(const_cast<char*>(key.data()))};
    DATA_BLOB entropy{DWORD(std::char_traits<char>::length(kKeyEntropy)), reinterpret_cast<BYTE*>(const_cast<char*>(kKeyEntropy))};
    DATA_BLOB out{};
    if (!CryptProtectData(&in, L"Demon's Souls Mod Manager: Nexus key", &entropy, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out))
        return make_error(ErrorCode::IoError, "nexus", "Windows could not protect the key.", "Try again.");
    std::string blob = std::string(kKeyMagic) + std::string(reinterpret_cast<char*>(out.pbData), out.cbData);
    LocalFree(out.pbData);
    std::error_code ec;
    fs::create_directories(file_.parent_path(), ec);
    return write_file_atomic(file_, blob);
}

#else

Result<std::string> DpapiKeyStore::load() { return make_error(ErrorCode::Unsupported, "nexus", "Saving the Nexus key is only supported on Windows in this version.", ""); }
Status DpapiKeyStore::save(const std::string&) { return make_error(ErrorCode::Unsupported, "nexus", "Saving the Nexus key is only supported on Windows in this version.", ""); }

#endif

Status DpapiKeyStore::clear() {
    std::error_code ec;
    fs::remove(file_, ec);
    if (ec) return make_error(ErrorCode::IoError, "nexus", "The saved key could not be removed.", "Delete the file nexus.key in the manager's folder.");
    return ok_status();
}

// ------------------------------------------------------------------------------------------------- the nxm protocol

#ifdef _WIN32

namespace {

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}

std::string narrow(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
    std::string o(size_t(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), o.data(), n, nullptr, nullptr);
    return o;
}

// --nxm-link: everything after it is a link, never an option (ui/cmdline.hpp). The older form without it is still safe.
std::wstring command_for(const fs::path& exe) { return L"\"" + exe.wstring() + L"\" --nxm-link \"%1\""; }

bool set_default(HKEY key, const std::wstring& value) {
    return RegSetValueExW(key, nullptr, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()), DWORD((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}

std::wstring read_default(HKEY root, const std::wstring& path) {
    HKEY k = nullptr;
    if (RegOpenKeyExW(root, path.c_str(), 0, KEY_READ, &k) != ERROR_SUCCESS) return {};
    DWORD type = 0, size = 0;
    std::wstring out;
    if (RegQueryValueExW(k, nullptr, nullptr, &type, nullptr, &size) == ERROR_SUCCESS && type == REG_SZ && size > 0 && size < 8192) {
        out.assign(size / sizeof(wchar_t) + 1, L'\0');
        if (RegQueryValueExW(k, nullptr, nullptr, &type, reinterpret_cast<BYTE*>(out.data()), &size) == ERROR_SUCCESS) out.resize(wcsnlen(out.c_str(), out.size()));
        else out.clear();
    }
    RegCloseKey(k);
    return out;
}

// A named value of a key as text (REG_SZ / REG_EXPAND_SZ); false when it is not there. name nullptr = the default value.
bool read_value(HKEY root, const std::wstring& path, const wchar_t* name, std::string* out) {
    HKEY k = nullptr;
    if (RegOpenKeyExW(root, path.c_str(), 0, KEY_READ, &k) != ERROR_SUCCESS) return false;
    DWORD type = 0, size = 0;
    bool ok = false;
    if (RegQueryValueExW(k, name, nullptr, &type, nullptr, &size) == ERROR_SUCCESS && (type == REG_SZ || type == REG_EXPAND_SZ) && size < 16384) {
        std::wstring w(size / sizeof(wchar_t) + 1, L'\0');
        if (RegQueryValueExW(k, name, nullptr, &type, reinterpret_cast<BYTE*>(w.data()), &size) == ERROR_SUCCESS) {
            w.resize(wcsnlen(w.c_str(), w.size()));
            *out = narrow(w);
            ok = true;
        }
    }
    RegCloseKey(k);
    return ok;
}

bool write_value(HKEY root, const std::wstring& path, const wchar_t* name, const std::wstring& value) {
    HKEY k = nullptr;
    if (RegCreateKeyExW(root, path.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) != ERROR_SUCCESS) return false;
    const bool ok = RegSetValueExW(k, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()), DWORD((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
    RegCloseKey(k);
    return ok;
}

void delete_value(HKEY root, const std::wstring& path, const wchar_t* name) {
    HKEY k = nullptr;
    if (RegOpenKeyExW(root, path.c_str(), 0, KEY_WRITE, &k) != ERROR_SUCCESS) return;
    RegDeleteValueW(k, name);
    RegCloseKey(k);
}

bool safe_root(const std::string& root) {
    // a path below HKCU; never empty and never an absolute registry path
    return !root.empty() && root.size() < 200 && root.find("..") == std::string::npos && root.front() != '\\';
}

}  // namespace

NxmRegistration NxmProtocol::query(const fs::path& exe) const {
    NxmRegistration r;
    if (!safe_root(root_)) return r;
    const std::wstring base = widen(root_) + L"\\nxm";
    const std::wstring cmd = read_default(HKEY_CURRENT_USER, base + L"\\shell\\open\\command");
    if (cmd.empty()) return r;
    r.registered = true;
    r.command = narrow(cmd);
    const std::wstring ours = L"\"" + exe.wstring() + L"\"";
    r.ours = cmd.size() >= ours.size() && _wcsnicmp(cmd.c_str(), ours.c_str(), ours.size()) == 0;
    return r;
}

NxmPrevious NxmProtocol::snapshot() const {
    NxmPrevious p;
    if (!safe_root(root_)) return p;
    const std::wstring base = widen(root_) + L"\\nxm";
    std::string cmd;
    p.existed = read_value(HKEY_CURRENT_USER, base + L"\\shell\\open\\command", nullptr, &cmd);
    if (!p.existed) return p;
    p.command = cmd;
    p.has_default = read_value(HKEY_CURRENT_USER, base, nullptr, &p.default_value);
    p.has_url_protocol = read_value(HKEY_CURRENT_USER, base, L"URL Protocol", &p.url_protocol);
    p.has_icon = read_value(HKEY_CURRENT_USER, base + L"\\DefaultIcon", nullptr, &p.icon);
    return p;
}

Status NxmProtocol::register_for(const fs::path& exe, NxmPrevious* previous) {
    if (!safe_root(root_)) return make_error(ErrorCode::InvalidArgument, "nxm", "The registry path is not valid.", "");
    const std::wstring base = widen(root_) + L"\\nxm";
    auto fail = [] {
        return make_error(ErrorCode::IoError, "nxm", "Windows would not let this program handle Nexus links.", "Try again; if it keeps failing, use Report a problem.");
    };
    // keep what another program had, before a single byte is written
    const NxmRegistration now = query(exe);
    if (now.registered && !now.ours && previous) *previous = snapshot();
    if (!write_value(HKEY_CURRENT_USER, base, nullptr, L"URL:Nexus Mods (Demon's Souls Mod Manager)")) return fail();
    if (!write_value(HKEY_CURRENT_USER, base, L"URL Protocol", L"")) return fail();
    if (!write_value(HKEY_CURRENT_USER, base + L"\\shell\\open\\command", nullptr, command_for(exe))) return fail();
    return ok_status();
}

Status NxmProtocol::restore(const fs::path& exe, const NxmPrevious& prev) {
    if (!safe_root(root_)) return make_error(ErrorCode::InvalidArgument, "nxm", "The registry path is not valid.", "");
    const NxmRegistration now = query(exe);
    if (!now.registered) return ok_status();
    if (!now.ours) return make_error(ErrorCode::AlreadyExists, "nxm", "Another program took over the Nexus links meanwhile, so nothing was changed.", "Turn it off in that program.");
    if (!prev.existed) return unregister(exe);
    const std::wstring base = widen(root_) + L"\\nxm";
    auto fail = [] { return make_error(ErrorCode::IoError, "nxm", "Windows would not give the Nexus links back.", "Try again."); };
    if (prev.has_default) { if (!write_value(HKEY_CURRENT_USER, base, nullptr, widen(prev.default_value))) return fail(); }
    else delete_value(HKEY_CURRENT_USER, base, nullptr);
    if (prev.has_url_protocol) { if (!write_value(HKEY_CURRENT_USER, base, L"URL Protocol", widen(prev.url_protocol))) return fail(); }
    else delete_value(HKEY_CURRENT_USER, base, L"URL Protocol");
    if (prev.has_icon) { if (!write_value(HKEY_CURRENT_USER, base + L"\\DefaultIcon", nullptr, widen(prev.icon))) return fail(); }
    if (!write_value(HKEY_CURRENT_USER, base + L"\\shell\\open\\command", nullptr, widen(prev.command))) return fail();
    return ok_status();
}

Status NxmProtocol::unregister(const fs::path& exe) {
    if (!safe_root(root_)) return make_error(ErrorCode::InvalidArgument, "nxm", "The registry path is not valid.", "");
    const NxmRegistration now = query(exe);
    if (!now.registered) return ok_status();
    if (!now.ours) return make_error(ErrorCode::AlreadyExists, "nxm", "Another program handles Nexus links, so nothing was changed.", "Turn it off in that program.");
    const LONG rc = RegDeleteTreeW(HKEY_CURRENT_USER, (widen(root_) + L"\\nxm").c_str());
    if (rc != ERROR_SUCCESS && rc != ERROR_FILE_NOT_FOUND) return make_error(ErrorCode::IoError, "nxm", "Windows would not remove the setting.", "Try again.");
    return ok_status();
}

#else

NxmRegistration NxmProtocol::query(const fs::path&) const { return {}; }
NxmPrevious NxmProtocol::snapshot() const { return {}; }
Status NxmProtocol::restore(const fs::path&, const NxmPrevious&) { return ok_status(); }
Status NxmProtocol::register_for(const fs::path&, NxmPrevious*) { return make_error(ErrorCode::Unsupported, "nxm", "Nexus links are only supported on Windows in this version.", ""); }
Status NxmProtocol::unregister(const fs::path&) { return ok_status(); }

#endif

std::string NxmPrevious::to_json() const {
    Json j = Json::object_();
    j.set("existed", existed);
    j.set("has_default", has_default);
    j.set("default", default_value);
    j.set("has_url_protocol", has_url_protocol);
    j.set("url_protocol", url_protocol);
    j.set("command", command);
    j.set("has_icon", has_icon);
    j.set("icon", icon);
    return j.dump(2);
}

Result<NxmPrevious> NxmPrevious::from_json(const std::string& text) {
    auto j = Json::parse(text, 1u << 16);
    if (!j.ok() || !j->is_object()) return make_error(ErrorCode::StateCorrupt, "nxm", "The saved previous Nexus link handler could not be read.", "");
    NxmPrevious p;
    p.existed = j->bool_or("existed");
    p.has_default = j->bool_or("has_default");
    p.default_value = j->str("default");
    p.has_url_protocol = j->bool_or("has_url_protocol");
    p.url_protocol = j->str("url_protocol");
    p.command = j->str("command");
    p.has_icon = j->bool_or("has_icon");
    p.icon = j->str("icon");
    return p;
}

// ----------------------------------------------------------------------------------------------------- the mailbox

struct NxmInbox::Impl {
#ifdef _WIN32
    HANDLE ready = nullptr, stop = nullptr;
#endif
    std::thread th;
};

NxmInbox::NxmInbox(fs::path dir, std::string event_name) : dir_(std::move(dir)), event_name_(std::move(event_name)), impl_(std::make_unique<Impl>()) {}

NxmInbox::~NxmInbox() { stop(); }

Status NxmInbox::post(const std::string& link) {
    if (link.empty() || link.size() > 4000) return make_error(ErrorCode::InvalidArgument, "nxm", "That link is not usable.", "");
    std::error_code ec;
    fs::create_directories(dir_, ec);
    static std::atomic<unsigned> counter{0};
    const auto ticks = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    const fs::path f = dir_ / path_from_utf8(std::to_string(ticks) + "-" + std::to_string(counter++) + ".nxm");
    if (auto w = write_file_atomic(f, link); !w.ok()) return w.error();
#ifdef _WIN32
    HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, widen("Local\\" + event_name_).c_str());
    if (ev) {
        SetEvent(ev);
        CloseHandle(ev);
    }
#endif
    return ok_status();
}

void NxmInbox::listen(std::function<void()> on_ready) {
#ifdef _WIN32
    if (impl_->th.joinable()) return;
    impl_->ready = CreateEventW(nullptr, FALSE, FALSE, widen("Local\\" + event_name_).c_str());
    impl_->stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!impl_->ready || !impl_->stop) return;
    HANDLE ready = impl_->ready, stop = impl_->stop;
    impl_->th = std::thread([ready, stop, on_ready = std::move(on_ready)] {
        HANDLE both[2] = {stop, ready};
        for (;;) {
            const DWORD w = WaitForMultipleObjects(2, both, FALSE, INFINITE);
            if (w == WAIT_OBJECT_0 || w == WAIT_FAILED) break;
            if (on_ready) on_ready();
        }
    });
#else
    (void)on_ready;
#endif
}

void NxmInbox::stop() {
    if (!impl_) return;
#ifdef _WIN32
    if (impl_->stop) SetEvent(impl_->stop);
    if (impl_->th.joinable()) impl_->th.join();
    if (impl_->ready) CloseHandle(impl_->ready);
    if (impl_->stop) CloseHandle(impl_->stop);
    impl_->ready = impl_->stop = nullptr;
#endif
}

std::vector<std::string> NxmInbox::drain() {
    std::vector<std::string> out;
    std::error_code ec;
    std::vector<fs::path> files;
    for (auto it = fs::directory_iterator(dir_, ec); !ec && it != fs::directory_iterator(); it.increment(ec))
        if (it->is_regular_file(ec) && it->path().extension() == ".nxm") files.push_back(it->path());
    std::sort(files.begin(), files.end());
    for (const fs::path& f : files) {
        auto text = read_text_file(f, 8192);
        fs::remove(f, ec);
        if (text.ok() && out.size() < 20) out.push_back(text.value());
    }
    return out;
}

// --------------------------------------------------------------------------------------------------------------- SSO

std::string nexus_sso_hello(const std::string& uuid, const std::string& token) {
    Json j = Json::object_();
    j.set("id", uuid);
    if (token.empty()) j.set("token", Json::null());
    else j.set("token", token);
    j.set("protocol", 2);
    return j.dump();
}

std::string nexus_sso_page(const std::string& slug, const std::string& uuid) { return "https://www.nexusmods.com/sso?id=" + uuid + "&application=" + slug; }

Result<std::string> nexus_sso_login(IWebSocket& socket, const NexusSsoOptions& o) {
    if (o.slug.empty() || o.slug.size() > 64 || !std::all_of(o.slug.begin(), o.slug.end(), [](char c) { return std::isalnum((unsigned char)c) || c == '-' || c == '_'; }))
        return make_error(ErrorCode::NexusNotAvailable, "nexus", "Signing in through the website is not available yet.", "Use your personal key for now.");
    std::string uuid;
    if (o.make_uuid) {
        uuid = o.make_uuid();
    } else {
        std::random_device rd;
        std::mt19937_64 gen(rd());
        static const char* hex = "0123456789abcdef";
        for (int i = 0; i < 32; ++i) {
            if (i == 8 || i == 12 || i == 16 || i == 20) uuid.push_back('-');
            uuid.push_back(i == 12 ? '4' : hex[i == 16 ? 8 + (gen() & 3) : (gen() & 15)]);
        }
    }
    if (auto st = socket.connect("wss://sso.nexusmods.com"); !st.ok()) return st.error();
    if (auto st = socket.send(nexus_sso_hello(uuid)); !st.ok()) return st.error();
    if (o.open_browser) o.open_browser(nexus_sso_page(o.slug, uuid));
    const auto start = std::chrono::steady_clock::now();
    for (;;) {
        if (o.cancel && o.cancel->load()) return make_error(ErrorCode::Cancelled, "nexus", "Sign-in cancelled.", "");
        if (std::chrono::steady_clock::now() - start > std::chrono::milliseconds(o.total_timeout_ms))
            return make_error(ErrorCode::NetworkError, "nexus", "Nexus did not answer in time.", "Try again, and approve the program on the Nexus page that opens.");
        auto msg = socket.receive(1000);
        if (!msg.ok()) return msg.error();
        if (msg.value().empty()) continue;
        auto j = Json::parse(msg.value(), 1u << 16);
        if (!j.ok() || !j->is_object()) continue;
        if (!j->bool_or("success", false)) {
            const Json* e = j->get("error");
            const std::string why = e && e->is_string() ? e->string : std::string();
            return make_error(ErrorCode::NexusSignInRequired, "nexus", "Nexus refused the sign-in" + (why.empty() ? std::string(".") : ": " + why.substr(0, 120)), "Try again.");
        }
        if (const Json* d = j->get("data"); d && d->is_object()) {
            const std::string key = d->str("api_key");
            if (!key.empty()) return key;   // the first answer only carries connection_token: keep waiting
        }
    }
}

}  // namespace desmm
