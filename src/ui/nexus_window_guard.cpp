// SPDX-License-Identifier: MIT
// See nexus_window_guard.hpp. The overrides are the ones Microsoft documents for CreateCoreWebView2EnvironmentWithOptions.
#include "ui/nexus_window_guard.hpp"

#include <cwctype>
#include <system_error>

#include "desmm/browser_profile.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <shobjidl_core.h>
#include <softpub.h>
#include <wincrypt.h>
#include <wintrust.h>
#endif

namespace fs = std::filesystem;

namespace desmm::ui {

std::string webview_refusal(const WebViewProbe& p) {
    for (const std::wstring& name : p.env_names) {
        std::wstring up;
        for (wchar_t c : name) up += wchar_t(std::towupper(c));
        if (up.rfind(L"WEBVIEW2_", 0) == 0) {
            std::string out = "environment variable ";
            for (wchar_t c : up) out += c < 128 ? char(c) : '?';
            return out;
        }
    }
    if (p.registry_has) {
        const std::wstring base = L"Software\\Policies\\Microsoft\\Edge\\WebView2\\";
        for (const bool machine : {true, false}) {
            for (const wchar_t* key : {L"BrowserExecutableFolder", L"AdditionalBrowserArguments", L"ReleaseChannels", L"ReleaseChannelPreference", L"ChannelSearchKind", L"UserDataFolder"})
                for (const std::wstring& id : p.app_ids)
                    if (p.registry_has(machine, base + key, id)) {
                        std::string out = "policy override ";
                        for (const wchar_t* c = key; *c; ++c) out += char(*c);
                        return out;
                    }
            // older loaders
            for (const std::wstring& id : p.app_ids)
                if (p.registry_has(machine, L"Software\\Policies\\Microsoft\\EmbeddedBrowserWebView\\LoaderOverride\\" + id, L"")) return "policy override LoaderOverride";
        }
    }
    std::error_code ec;
    for (const fs::path& dir : p.runtime_dirs) {
        const fs::path exe = dir / kWebViewExe;
        if (fs::exists(exe, ec) && (!p.microsoft_signed || !p.microsoft_signed(exe))) return "a browser runtime that Microsoft did not sign";
    }
    if (!p.profile_dir.empty() && (is_link(p.profile_dir) || is_link(p.profile_dir / "EBWebView"))) return "the profile folder is a link";
    return {};
}

#ifdef _WIN32

bool signed_by_microsoft(const fs::path& file) {
    WINTRUST_FILE_INFO info{};
    info.cbStruct = sizeof info;
    info.pcwszFilePath = file.c_str();
    WINTRUST_DATA data{};
    data.cbStruct = sizeof data;
    data.dwUIChoice = WTD_UI_NONE;
    data.fdwRevocationChecks = WTD_REVOKE_NONE;
    data.dwUnionChoice = WTD_CHOICE_FILE;
    data.pFile = &info;
    data.dwStateAction = WTD_STATEACTION_VERIFY;
    data.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL;
    GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    bool ok = false;
    if (WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &action, &data) == ERROR_SUCCESS) {
        CRYPT_PROVIDER_DATA* provider = WTHelperProvDataFromStateData(data.hWVTStateData);
        CRYPT_PROVIDER_SGNR* signer = provider ? WTHelperGetProvSignerFromChain(provider, 0, FALSE, 0) : nullptr;
        if (signer && signer->csCertChain > 0 && signer->pasCertChain[0].pCert) {
            wchar_t org[256] = {};
            char oid[] = szOID_ORGANIZATION_NAME;
            CertGetNameStringW(signer->pasCertChain[0].pCert, CERT_NAME_ATTR_TYPE, 0, oid, org, 256);
            ok = std::wstring(org) == L"Microsoft Corporation";
        }
    }
    data.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &action, &data);
    return ok;
}

namespace {

bool registry_value_exists(bool machine, const std::wstring& key, const std::wstring& value) {
    const HKEY root = machine ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
    for (const REGSAM view : {REGSAM(KEY_WOW64_64KEY), REGSAM(KEY_WOW64_32KEY)}) {
        HKEY k = nullptr;
        if (RegOpenKeyExW(root, key.c_str(), 0, KEY_QUERY_VALUE | view, &k) != ERROR_SUCCESS) continue;
        const bool has = value.empty() || RegQueryValueExW(k, value.c_str(), nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
        RegCloseKey(k);
        if (has) return true;
    }
    return false;
}

// Where Edge's updater says each WebView2 runtime channel lives.
std::vector<fs::path> registered_runtimes() {
    std::vector<fs::path> out;
    for (const HKEY root : {HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER})
        for (const wchar_t* channel : {L"{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}", L"{2CD8A007-E189-409D-A2C8-9AF4EF3C72AA}", L"{0D50BFEC-CD6A-4F9A-964C-C7416E3ACB10}",
                                       L"{65C35B14-6C1D-4122-AC46-7148CC9D6497}"}) {
            const std::wstring key = std::wstring(L"Software\\Microsoft\\EdgeUpdate\\ClientState\\") + channel;
            wchar_t text[1024] = {};
            DWORD size = sizeof text - sizeof(wchar_t);
            const REGSAM view = root == HKEY_LOCAL_MACHINE ? RRF_SUBKEY_WOW6432KEY : 0;
            if (RegGetValueW(root, key.c_str(), L"EBWebView", RRF_RT_REG_SZ | view, nullptr, text, &size) == ERROR_SUCCESS && text[0]) out.emplace_back(text);
        }
    return out;
}

}  // namespace

WebViewProbe system_webview_probe(const fs::path& profile_dir, const std::wstring& runtime_folder) {
    WebViewProbe p;
    p.profile_dir = profile_dir;
    if (LPWCH block = GetEnvironmentStringsW()) {
        for (const wchar_t* e = block; *e; e += wcslen(e) + 1) {
            const std::wstring line = e;
            const size_t eq = line.find(L'=', 1);
            p.env_names.push_back(line.substr(0, eq));
        }
        FreeEnvironmentStringsW(block);
    }
    PWSTR aumid = nullptr;
    if (SUCCEEDED(GetCurrentProcessExplicitAppUserModelID(&aumid)) && aumid) {
        p.app_ids.emplace_back(aumid);
        CoTaskMemFree(aumid);
    }
    std::wstring exe(32768, L'\0');
    exe.resize(GetModuleFileNameW(nullptr, exe.data(), DWORD(exe.size())));
    p.app_ids.push_back(fs::path(exe).filename().wstring());
    p.app_ids.push_back(fs::path(exe).stem().wstring());
    p.app_ids.emplace_back(L"*");
    p.registry_has = registry_value_exists;
    p.runtime_dirs = runtime_folder.empty() ? registered_runtimes() : std::vector<fs::path>{runtime_folder};
    p.microsoft_signed = signed_by_microsoft;
    return p;
}

#else

bool signed_by_microsoft(const fs::path&) { return false; }
WebViewProbe system_webview_probe(const fs::path& profile_dir, const std::wstring&) {
    WebViewProbe p;
    p.profile_dir = profile_dir;
    return p;
}

#endif

}  // namespace desmm::ui
