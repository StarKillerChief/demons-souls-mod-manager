// SPDX-License-Identifier: MIT
// The pictures and videos of a mod's page: what is taken from a text we did not write, and from where.
#include "desmm/error.hpp"
#include "desmm/media.hpp"
#include "desmm/nexus.hpp"
#include "helpers.hpp"

using namespace desmm;

TEST(media_finds_each_video_once_and_nothing_that_is_not_an_id) {
    const auto v = youtube_ids("[youtube]AAAAAAAAAAA[/youtube] https://youtu.be/BBBBBBBBBBB?t=3 https://www.youtube.com/watch?v=CCCCCCCCCCC&x=1 "
                               "https://www.youtube.com/embed/DDDDDDDDDDD https://youtu.be/AAAAAAAAAAA https://youtu.be/short https://youtu.be/<script>aa");
    CHECK_EQ(v.size(), size_t(4));
    for (const auto& id : v) CHECK(valid_youtube_id(id));
    CHECK(!valid_youtube_id("AAAAAAAAAA\""));
    CHECK(!valid_youtube_id("AAAAAAAAAAAA"));
    std::string many;
    for (int i = 0; i < 40; ++i) many += "https://youtu.be/" + std::string(9, 'x') + char('a' + i / 10) + char('a' + i % 10) + " ";
    CHECK(youtube_ids(many).size() <= 8);
}

TEST(media_only_known_servers_may_give_a_picture) {
    for (const char* ok : {"staticdelivery.nexusmods.com", "i.ytimg.com", "raw.githubusercontent.com", "camo.githubusercontent.com"}) CHECK(picture_host_allowed(ok));
    for (const char* bad : {"", "example.com", "nexusmods.com.evil.example", "evilnexusmods.com", "i.ytimg.com.evil.example", "127.0.0.1", "evil.example\\.nexusmods.com", "evil.example%5c.nexusmods.com", "a@i.ytimg.com", "gist.githubusercontent.com.x"}) CHECK(!picture_host_allowed(bad));
}

TEST(media_repository_of_an_address) {
    CHECK_EQ(github_repo_of("https://github.com/owner/some-mod"), std::string("owner/some-mod"));
    CHECK_EQ(github_repo_of("https://github.com/owner/some-mod/releases/tag/v1"), std::string("owner/some-mod"));
    for (const char* bad : {"", "https://github.com/owner", "http://github.com/a/b", "https://github.com.evil.example/a/b", "https://github.com/../b", "https://gitlab.com/a/b"}) CHECK(github_repo_of(bad).empty());
}

TEST(media_readme_keeps_pictures_and_drops_badges_and_strangers) {
    const auto v = readme_media("<img src=\"https://img.shields.io/badge/a.png\"><img src=\"https://raw.githubusercontent.com/o/m/main/one.png\" alt=\"One\">"
                                "<img src=\"https://raw.githubusercontent.com/o/m/main/logo.svg\"><img src=\"https://evil.example/two.png\">"
                                "<img src=\"https://raw.githubusercontent.com/o/m/main/anim.gif\"><img src=\"https://raw.githubusercontent.com/o/m/main/ico.png\" width=\"16\">"
                                "<img src=\"javascript:alert(1)\"><a href=\"https://youtu.be/AAAAAAAAAAA\">v</a><img src=\"unterminated", "o/m");
    CHECK_EQ(v.size(), size_t(2));
    if (v.size() != 2) return;
    CHECK(!v[0].video);
    CHECK(v[0].full_url.find("one.png") != std::string::npos);
    CHECK(v[1].video);
    CHECK_EQ(v[1].video_id, std::string("AAAAAAAAAAA"));
}

TEST(media_of_a_nexus_page_puts_pictures_before_videos) {
    NexusModDetail d;
    d.gallery = {{"https://staticdelivery.nexusmods.com/t1.jpg", "https://staticdelivery.nexusmods.com/l1.jpg", "One"}, {"https://staticdelivery.nexusmods.com/t2.jpg", "", "Two"}};
    d.raw_description = "see https://youtu.be/AAAAAAAAAAA";
    const auto v = nexus_media(d);
    CHECK(v.size() >= 3);
    if (v.size() < 3) return;
    CHECK(!v.front().video);
    CHECK(v.back().video);
    for (const auto& m : v) CHECK(!m.full_url.empty());   // a picture without a large copy shows its small one
}
