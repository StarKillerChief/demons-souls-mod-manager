// SPDX-License-Identifier: MIT
#include "ui/fake_net.hpp"

#include <algorithm>
#include <fstream>

#include "desmm/json.hpp"
#include "desmm/sha256.hpp"
#include "desmm/util.hpp"

namespace fs = std::filesystem;

namespace desmm::ui {

namespace {

constexpr const char* kHost = "https://fake.invalid/";

std::string repo_dir(const std::string& repo) {
    std::string d = repo;
    std::replace(d.begin(), d.end(), '/', '_');
    const size_t at = repo.find('/');
    return at == std::string::npos ? d : repo.substr(0, at) + "__" + repo.substr(at + 1);
}

Result<std::string> slurp(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return make_error(ErrorCode::NotFound, path_to_utf8(p), "Not there.", "");
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

}  // namespace

Status FolderHttp::get(const HttpRequest& rq, const HttpCallbacks& cb) {
    HttpHead h;
    if (rq.url.compare(0, std::char_traits<char>::length(kHost), kHost) != 0) {
        h.status = 404;
        if (cb.on_head) cb.on_head(h);
        return ok_status();
    }
    const std::string rel = rq.url.substr(std::char_traits<char>::length(kHost));
    if (rel.find("..") != std::string::npos) {
        h.status = 404;
        if (cb.on_head) cb.on_head(h);
        return ok_status();
    }
    auto data = slurp(root_ / path_from_utf8(rel));
    if (!data.ok()) {
        h.status = 404;
        if (cb.on_head) cb.on_head(h);
        return ok_status();
    }
    std::string body = data.value();
    h.status = 200;
    h.total_length = body.size();
    if (rq.range_from && *rq.range_from > 0 && *rq.range_from < body.size()) {
        h.status = 206;
        h.range_start = *rq.range_from;
        body = body.substr(size_t(*rq.range_from));
    }
    h.content_length = body.size();
    if (cb.on_head && !cb.on_head(h)) return ok_status();
    for (size_t sent = 0; sent < body.size();) {
        const size_t n = std::min<size_t>(64 * 1024, body.size() - sent);
        if (cb.on_data && !cb.on_data(body.data() + sent, n)) return ok_status();
        sent += n;
    }
    return ok_status();
}

Result<ReleaseInfo> FolderReleases::by_tag(const std::string& repo, const std::string& tag) {
    const fs::path dir = root_ / repo_dir(repo) / path_from_utf8(tag);
    auto text = slurp(dir / "release.json");
    if (!text.ok()) return make_error(ErrorCode::ReleaseNotFound, repo, "GitHub has no release like that for \"" + repo + "\".", "");
    auto j = Json::parse(text.value());
    if (!j.ok()) return make_error(ErrorCode::ReleaseNotFound, repo, "The fake release file is not valid.", "");
    ReleaseInfo r;
    r.repo = repo;
    r.tag = tag;
    r.name = tag;
    r.body = j->str("notes", "Notes for " + tag);
    if (const Json* a = j->get("assets"); a && a->is_array())
        for (const Json& e : a->array) {
            ReleaseAsset as;
            as.name = e.str("name");
            const std::string file = e.str("file", as.name);
            auto bytes = slurp(dir / path_from_utf8(file));
            if (!bytes.ok()) continue;
            as.url = std::string(kHost) + repo_dir(repo) + "/" + tag + "/" + file;
            as.size = bytes->size();
            if (!e.bool_or("nodigest")) as.sha256 = sha256_hex(bytes.value());
            r.assets.push_back(std::move(as));
        }
    return r;
}

Result<ReleaseInfo> FolderReleases::latest(const std::string& repo) {
    auto tag = slurp(root_ / repo_dir(repo) / "latest.txt");
    if (!tag.ok()) return make_error(ErrorCode::ReleaseNotFound, repo, "GitHub has no release like that for \"" + repo + "\".", "");
    std::string t = tag.value();
    while (!t.empty() && (t.back() == '\n' || t.back() == '\r' || t.back() == ' ')) t.pop_back();
    return by_tag(repo, t);
}

Result<std::vector<ReleaseInfo>> FolderReleases::list(const std::string& repo) {
    auto l = latest(repo);
    if (!l.ok()) return l.error();
    return std::vector<ReleaseInfo>{l.value()};
}

Result<ProcessResult> FakeBuildTool::run(const ProcessSpec& spec, const std::function<void(const std::string&)>& on_line, const std::atomic<bool>*) {
    std::string out, fonts;
    for (size_t i = 0; i + 1 < spec.args.size(); ++i) {
        if (spec.args[i] == "--mod-out") out = spec.args[i + 1];
        if (spec.args[i] == "--fonts") fonts = spec.args[i + 1];
    }
    ProcessResult r;
    if (out.empty()) {
        r.exit_code = 2;
        return r;
    }
    if (on_line) {
        on_line(R"(@@{"step": "fonts", "fonts": ")" + fonts + R"("})");
        on_line(R"(@@{"step": "loading", "n": 9, "total": 17, "screen": "08"})");
    }
    const fs::path dir = path_from_utf8(out);
    auto put = [&](const std::string& rel, const std::string& text) {
        const fs::path p = dir / path_from_utf8(rel);
        std::error_code ec;
        fs::create_directories(p.parent_path(), ec);
        std::ofstream f(p, std::ios::binary);
        f << text;
    };
    put("font/na_english/dsfont24.tpf.dcx", "stand-in font (" + fonts + ")");
    put("msg/na_english/menu.msgbnd.dcx", "stand-in text");
    put("LEIA-ME.txt", "Tradução PT-BR (stand-in)\n");
    return r;
}

}  // namespace desmm::ui
