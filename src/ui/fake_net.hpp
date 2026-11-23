// SPDX-License-Identifier: MIT
// An offline stand-in for the internet and for the PT-BR build tool, used ONLY by the end-to-end check
// (tools/ui_e2e.py, through `--fake-net DIR` on a `--real` snapshot run). It serves releases from a folder:
//
//   DIR/<owner>__<repo>/<tag>/release.json     {"assets": [{"name": "a.zip", "file": "a.zip", "nodigest": false}]}
//   DIR/<owner>__<repo>/<tag>/<files...>
//   DIR/<owner>__<repo>/latest.txt             the tag "latest" means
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
