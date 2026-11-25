// SPDX-License-Identifier: MIT
// An offline stand-in for the internet and for the PT-BR build tool, used ONLY by the end-to-end check
// (tools/ui_e2e.py, through `--fake-net DIR` on a `--real` snapshot run). It serves releases from a folder:
//
//   DIR/<owner>__<repo>/<tag>/release.json     {"assets": [{"name": "a.zip", "file": "a.zip", "nodigest": false}]}
//   DIR/<owner>__<repo>/<tag>/<files...>
//   DIR/<owner>__<repo>/latest.txt             the tag "latest" means
//
// A fake Nexus is answered from DIR/nexus/ (never the real Nexus):
//   https://api.nexusmods.com/v1/...   ->  DIR/nexus/v1/...   (a file named like the URL path, ".json" added when missing)
//   https://api.nexusmods.com/v3/...   ->  DIR/nexus/v3/...   (a POST of the search reads v3/mods/search.json)
//   https://cf-files.nexusmods.com/... ->  DIR/nexus/cdn/...  and  https://staticdelivery.nexusmods.com/... -> DIR/nexus/img/...
// With the file DIR/nexus/free present, a download link asked for with no key/expires is refused (403), like a free account.
// API requests with no Application-Name header are refused (400), and DIR/nexus/requests.log records every request (the
// method, the path, the application headers, and only WHETHER an apikey header was sent, never its value).
//
// Asset URLs look like https://fake.invalid/<owner>__<repo>/<tag>/<name> and are answered from the same folder, with
// Range support. The fake build tool writes what the real PT-BR tool writes (a mod folder with the game's folders and
// a note), without running any program. Nothing here touches the real network or any game file.
#pragma once

#include <filesystem>
#include <string>

#include "desmm/http.hpp"
#include "desmm/runner.hpp"
#include "desmm/sources.hpp"

namespace desmm::ui {

class FolderHttp final : public IHttpClient {
public:
    explicit FolderHttp(std::filesystem::path root) : root_(std::move(root)) {}
    Status get(const HttpRequest& request, const HttpCallbacks& callbacks) override;

private:
    std::filesystem::path root_;
};

class FolderReleases final : public IReleaseResolver {
public:
    explicit FolderReleases(std::filesystem::path root) : root_(std::move(root)) {}
    Result<ReleaseInfo> latest(const std::string& repo) override;
    Result<ReleaseInfo> by_tag(const std::string& repo, const std::string& tag) override;
    Result<std::vector<ReleaseInfo>> list(const std::string& repo) override;

private:
    std::filesystem::path root_;
};

class FakeBuildTool final : public IProcessRunner {
public:
    Result<ProcessResult> run(const ProcessSpec& spec, const std::function<void(const std::string&)>& on_line, const std::atomic<bool>* cancel) override;
};

}  // namespace desmm::ui
