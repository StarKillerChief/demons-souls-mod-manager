// SPDX-License-Identifier: MIT
#include "desmm/media.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>

#include "desmm/error.hpp"
#include "desmm/http.hpp"
#include "desmm/nexus.hpp"
#include "desmm/sources.hpp"
#include "desmm/updates.hpp"
#include "desmm/util.hpp"

namespace desmm {
namespace {

constexpr size_t kMaxPictures = 24, kMaxVideos = 8;

bool id_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_'; }

bool ends(const std::string& s, const std::string& tail) { return s.size() >= tail.size() && s.compare(s.size() - tail.size(), tail.size(), tail) == 0; }

std::string host_of(const std::string& url) {
    const size_t p = url.find("://");
    if (p == std::string::npos) return {};
    const size_t from = p + 3, to = url.find_first_of("/?#:", from);
    return ascii_lower(url.substr(from, to == std::string::npos ? std::string::npos : to - from));
}

std::string unescape(std::string s) {
    for (size_t at = 0; (at = s.find("&amp;", at)) != std::string::npos; ++at) s.replace(at, 5, "&");
    return s;
}

/// The value of `name="..."` inside one tag ("" = none).
std::string attribute(const std::string& tag, const std::string& name) {
    for (size_t at = 0; (at = tag.find(name + "=\"", at)) != std::string::npos; ++at) {
        if (at == 0 || !std::isspace(static_cast<unsigned char>(tag[at - 1]))) continue;
        const size_t from = at + name.size() + 2, to = tag.find('"', from);
        return to == std::string::npos ? std::string() : unescape(tag.substr(from, to - from));
    }
    return {};
}

}  // namespace

bool valid_youtube_id(const std::string& id) { return id.size() == 11 && std::all_of(id.begin(), id.end(), id_char); }

std::vector<std::string> youtube_ids(const std::string& text) {
    std::vector<std::string> out;
    const std::string low = ascii_lower(text);
    static const char* const kMarks[] = {"[youtube]", "youtu.be/", "youtube.com/watch?v=", "youtube.com/embed/", "youtube-nocookie.com/embed/", "youtube.com/shorts/"};
    std::vector<std::pair<size_t, std::string>> found;
    for (const std::string mark : kMarks)
        for (size_t at = 0; (at = low.find(mark, at)) != std::string::npos; at += mark.size()) {
            const std::string id = text.substr(at + mark.size(), 11);
            const size_t next = at + mark.size() + 11;
            if (valid_youtube_id(id) && (next >= text.size() || !id_char(text[next]))) found.emplace_back(at, id);
        }
    std::sort(found.begin(), found.end());
    for (const auto& [at, id] : found)
        if (std::find(out.begin(), out.end(), id) == out.end() && out.size() < kMaxVideos) out.push_back(id);
    return out;
}

MediaItem youtube_item(const std::string& id) {
    MediaItem m;
    m.video = true;
    m.video_id = id;
    m.thumb_url = "https://i.ytimg.com/vi/" + id + "/mqdefault.jpg";
    m.full_url = "https://i.ytimg.com/vi/" + id + "/hqdefault.jpg";
    return m;
}

bool picture_host_allowed(const std::string& h) {
    const std::string host = ascii_lower(h);
    if (host.empty() || host.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789.-") != std::string::npos) return false;   // "evil.example\\.nexusmods.com"
    if (host == "nexusmods.com" || ends(host, ".nexusmods.com")) return true;
    return host == "i.ytimg.com" || host == "github.com" || host == "raw.githubusercontent.com" || host == "camo.githubusercontent.com" || host == "user-images.githubusercontent.com" || host == "private-user-images.githubusercontent.com";
}

std::vector<MediaItem> nexus_media(const NexusModDetail& mod) {
    std::vector<MediaItem> out;
    for (const NexusPicture& p : mod.gallery) {
        MediaItem m;
        m.thumb_url = p.thumb_url;
        m.full_url = p.large_url.empty() ? p.thumb_url : p.large_url;
        m.title = p.title;
        const bool lead = !mod.info.thumbnail_url.empty() && (mod.info.thumbnail_url == p.large_url || mod.info.thumbnail_url == p.thumb_url);
        out.insert(lead ? out.begin() : out.end(), std::move(m));
    }
    if (out.empty() && !mod.info.thumbnail_url.empty()) {
        MediaItem m;
        m.thumb_url = m.full_url = mod.info.thumbnail_url;
        out.push_back(std::move(m));
    }
    for (const std::string& id : youtube_ids(mod.raw_description)) out.push_back(youtube_item(id));
    return out;
}

std::string github_repo_of(const std::string& url) {
    const std::string head = "https://github.com/";
    if (ascii_lower(url.substr(0, head.size())) != head) return {};
    const size_t a = url.find('/', head.size());
    if (a == std::string::npos) return {};
    const size_t b = url.find_first_of("/?#", a + 1);
    std::string repo = url.substr(head.size(), (b == std::string::npos ? url.size() : b) - head.size());
    if (ends(repo, ".git")) repo.resize(repo.size() - 4);
    return valid_github_repo(repo) ? repo : std::string();
}

std::vector<MediaItem> readme_media(const std::string& html, const std::string& repo) {
    std::vector<MediaItem> out;
    for (size_t at = 0; (at = html.find("<img", at)) != std::string::npos; ++at) {
        const size_t end = html.find('>', at);
        if (end == std::string::npos) break;
        const std::string tag = html.substr(at, end - at);
        std::string src = attribute(tag, "src");
        if (const std::string real = attribute(tag, "data-canonical-src"); !real.empty()) {   // a picture from elsewhere, served through GitHub's own proxy
            const std::string low = ascii_lower(real);
            if (low.find("shields.io") != std::string::npos || low.find("badge") != std::string::npos || low.find("star-history") != std::string::npos || low.find(".svg") != std::string::npos || low.find(".gif") != std::string::npos) continue;
            if (picture_host_allowed(host_of(real))) src = real;
        }
        if (src.empty() || src.compare(0, 5, "data:") == 0 || src.compare(0, 2, "//") == 0) continue;
        if (src.find("://") == std::string::npos) {   // a file of the repository
            if (src.find(':') != std::string::npos) continue;   // "javascript:", "file:"
            while (src.compare(0, 2, "./") == 0) src.erase(0, 2);
            if (!src.empty() && src[0] == '/') src.erase(0, 1);
            // "/owner/name/blob/branch/file" and "/owner/name/raw/branch/file" are the same file, seen through the site
            const std::string own = repo + "/";
            if (src.compare(0, own.size(), own) == 0) {
                src = "https://github.com/" + src;
            } else {
                if (src.find("..") != std::string::npos) continue;
                src = "https://raw.githubusercontent.com/" + repo + "/HEAD/" + src;
            }
        }
        if (const size_t blob = src.find("/blob/"); src.compare(0, 19, "https://github.com/") == 0 && blob != std::string::npos) src.replace(blob, 6, "/raw/");
        if (src.compare(0, 8, "https://") != 0 || !picture_host_allowed(host_of(src))) continue;
        const std::string path = ascii_lower(src.substr(0, src.find_first_of("?#")));
        if (ends(path, ".svg") || ends(path, ".gif") || path.find("/workflows/") != std::string::npos || path.find("/badge") != std::string::npos) continue;
        // icons say so with their size
        const int w = std::atoi(attribute(tag, "width").c_str()), h = std::atoi(attribute(tag, "height").c_str());
        if ((w > 0 && w < 160 && attribute(tag, "width").find('%') == std::string::npos) || (h > 0 && h < 90 && attribute(tag, "height").find('%') == std::string::npos)) continue;
        if (std::any_of(out.begin(), out.end(), [&](const MediaItem& m) { return m.full_url == src; })) continue;
        MediaItem m;
        m.thumb_url = m.full_url = src;
        m.title = attribute(tag, "alt");
        if (out.size() < kMaxPictures) out.push_back(std::move(m));
    }
    for (const std::string& id : youtube_ids(unescape(html))) out.push_back(youtube_item(id));
    return out;
}

Result<std::string> fetch_readme_html(IHttpClient& http, const std::string& repo) {
    if (!valid_github_repo(repo)) return make_error(ErrorCode::InvalidArgument, repo, "Not a repository name.", "");
    HttpRequest rq;
    rq.url = "https://api.github.com/repos/" + repo + "/readme";
    rq.headers = {{"Accept", "application/vnd.github.html+json"}, {"X-GitHub-Api-Version", "2022-11-28"}};
    rq.timeout_ms = 15000;
    std::string body;
    int status = 0;
    HttpCallbacks cb;
    cb.on_head = [&](const HttpHead& h) {
        status = h.status;
        return h.status == 200;
    };
    cb.on_data = [&](const void* d, size_t n) {
        body.append(static_cast<const char*>(d), n);
        return body.size() < (4u << 20);
    };
    if (auto st = http.get(rq, cb); !st.ok()) return st.error();
    if (status == 404) return std::string();
    if (status != 200) return make_error(ErrorCode::HttpStatus, repo, "GitHub answered with error " + std::to_string(status) + ".", "Try again later.");
    return body;
}

}  // namespace desmm
