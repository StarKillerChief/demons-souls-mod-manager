// SPDX-License-Identifier: MIT
// The pictures and videos of a mod's page: Nexus's gallery and the YouTube videos its text links, or the pictures of a GitHub
// README. Only addresses are read here; nothing is downloaded and no page is run.
#pragma once

#include <string>
#include <vector>

namespace desmm {

class IHttpClient;
struct NexusModDetail;
template <class T> class Result;

struct MediaItem {
    bool video = false;
    std::string thumb_url;   // small, for the strip and the panel's first look
    std::string full_url;    // for the full window view
    std::string title;
    std::string video_id;    // videos: the YouTube id
};

/// 11 characters of YouTube's own alphabet; anything else is not a video id (it goes into an address).
bool valid_youtube_id(const std::string& id);
/// The videos a text links or embeds ([youtube]ID[/youtube], youtu.be/ID, youtube.com/watch?v=ID, /embed/ID, /shorts/ID), each once, in order.
std::vector<std::string> youtube_ids(const std::string& text);
MediaItem youtube_item(const std::string& id);

/// The servers a picture may come from: Nexus's, GitHub's and YouTube's preview pictures.
bool picture_host_allowed(const std::string& host);

/// Pictures first (the page's main one leads), then the videos.
std::vector<MediaItem> nexus_media(const NexusModDetail& mod);

/// "owner/name" of a https://github.com/owner/name... address; "" when it is not one.
std::string github_repo_of(const std::string& url);
/// The pictures and videos of a README as GitHub renders it. Badges, icons, animations and drawings (svg) are left out.
std::vector<MediaItem> readme_media(const std::string& html, const std::string& repo);
/// The rendered README, or another page of the repository's root ("README.pt-BR.md"). "" when the repository has none.
Result<std::string> fetch_readme_html(IHttpClient& http, const std::string& repo, const std::string& file = {});
/// What a README says about the mod, as plain text: no pictures, no title, no line of links, and nothing from "Install" or "Download" on
/// (this program does that part). Paragraphs are separated by an empty line.
std::string readme_text(const std::string& html);

}  // namespace desmm
