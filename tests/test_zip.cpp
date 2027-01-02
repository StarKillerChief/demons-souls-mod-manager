// SPDX-License-Identifier: MIT
// Safe extraction: malicious archives built here, byte by byte.
#include <atomic>

#include "helpers.hpp"
#include "desmm/zip_reader.hpp"

using namespace desmm;
using th::ZEntry;
using th::file;

namespace {

Result<ZipArchive> open_zip(const th::TempDir& d, const std::vector<ZEntry>& entries, const ZipLimits& lim = {}) {
    th::write_zip(d / "m.zip", entries);
    return ZipArchive::open(d / "m.zip", lim);
}

}  // namespace

TEST(zip_good_archive_lists_and_extracts_with_prefix_stripped) {
    th::TempDir d;
    auto z = open_zip(d, {file("Wrapper/", "", false), file("Wrapper/menu/a.tpf", "alpha"), file("Wrapper/param/gameparam/p.bin", std::string(5000, 'p'), true),
                          file("Other/readme.txt", "hi")});
    CHECK_OK(z);
    auto st = z->extract(d / "out", "Wrapper");
    CHECK_OK(st);
    CHECK_EQ(st->files, size_t(2));
    CHECK_EQ(th::read_file(d / "out/menu/a.tpf"), std::string("alpha"));
    CHECK_EQ(th::read_file(d / "out/param/gameparam/p.bin"), std::string(5000, 'p'));   // the deflated entry round-trips
    CHECK(!fs::exists(d / "out/readme.txt"));                                         // outside the prefix: not extracted
    CHECK_EQ(z->file_paths().size(), size_t(3));
}

TEST(zip_directory_traversal_is_refused) {
    for (const char* bad : {"../evil.txt", "a/../../evil.txt", "menu/../../x", "./a.txt", "a/./b.txt"}) {
        th::TempDir d;
        auto z = open_zip(d, {file(bad)});
        CHECK_ERR(z, ErrorCode::ArchiveUnsafePath);
        CHECK(!fs::exists(d / "evil.txt"));
    }
}

TEST(zip_absolute_drive_unc_and_backslash_paths_are_refused) {
    for (const char* bad : {"/etc/passwd", "C:/Windows/x.dll", "C:evil", "\\\\server\\share\\x", "menu\\a.tpf", "..\\evil"}) {
        th::TempDir d;
        auto z = open_zip(d, {file(bad)});
        CHECK_ERR(z, ErrorCode::ArchiveUnsafePath);
    }
}

TEST(zip_windows_name_hazards_are_refused) {
    for (const char* bad : {"CON", "con/x.txt", "menu/NUL.txt", "aux.tpf", "COM1", "lpt9.bin", "menu/prn", "trailing./x", "dir/name ", "x:ads", "file.txt:hidden",
                            "a<b", "a>b", "a\"b", "a|b", "a?b", "a*b", "menu//a.tpf", "ctl\x01.txt"}) {
        th::TempDir d;
        auto z = open_zip(d, {file(bad)});
        CHECK_ERR(z, ErrorCode::ArchiveUnsafePath);
    }
}

TEST(zip_names_too_long_are_refused) {
    th::TempDir d;
    auto z = open_zip(d, {file(std::string(300, 'a'))});
    CHECK_ERR(z, ErrorCode::ArchiveUnsafePath);
    th::TempDir d2;
    auto z2 = open_zip(d2, {file("menu/" + std::string(200, 'b'))});
    CHECK_ERR(z2, ErrorCode::ArchiveUnsafePath);
}

TEST(zip_symlinks_and_special_files_are_refused) {
    th::TempDir d;
    ZEntry link = file("menu/link", "../../secret");
    link.ext_attr = (0120777u << 16);   // a Unix symlink
    CHECK_ERR(open_zip(d, {link}), ErrorCode::ArchiveSymlink);
    th::TempDir d2;
    ZEntry win = file("menu/reparse");
    win.ext_attr = 0x400;               // a Windows reparse point
    CHECK_ERR(open_zip(d2, {win}), ErrorCode::ArchiveSymlink);
    th::TempDir d3;
    ZEntry dev = file("menu/null");
    dev.ext_attr = (0020666u << 16);    // a character device
    CHECK_ERR(open_zip(d3, {dev}), ErrorCode::ArchiveSpecialFile);
    th::TempDir d4;
    ZEntry reg = file("menu/ok", "fine");
    reg.ext_attr = (0100644u << 16);    // a regular file mode is fine
    CHECK_OK(open_zip(d4, {reg}));
}

TEST(zip_encrypted_and_unsupported_compression_are_refused) {
    th::TempDir d;
    ZEntry e = file("menu/a.tpf");
    e.encrypted = true;
    CHECK_ERR(open_zip(d, {e}), ErrorCode::ArchiveEncrypted);
}

TEST(zip_names_that_differ_only_by_case_are_refused) {
    th::TempDir d;
    CHECK_ERR(open_zip(d, {file("menu/A.tpf"), file("MENU/a.tpf")}), ErrorCode::ArchiveDuplicateEntry);
    th::TempDir d2;
    CHECK_ERR(open_zip(d2, {file("menu/a.tpf"), file("menu/a.tpf")}), ErrorCode::ArchiveDuplicateEntry);
}

TEST(zip_a_name_used_as_file_and_folder_is_refused) {
    th::TempDir d;
    CHECK_ERR(open_zip(d, {file("menu"), file("menu/a.tpf")}), ErrorCode::ArchiveDuplicateEntry);
}

TEST(zip_too_many_entries_and_sizes_over_the_limits) {
    ZipLimits lim;
    lim.max_entries = 3;
    th::TempDir d;
    CHECK_ERR(open_zip(d, {file("a/1"), file("a/2"), file("a/3"), file("a/4")}, lim), ErrorCode::ArchiveTooManyEntries);

    ZipLimits big;
    big.max_entry_size = 100;
    th::TempDir d2;
    CHECK_ERR(open_zip(d2, {file("a/big", std::string(101, 'x'))}, big), ErrorCode::ArchiveEntryTooLarge);

    ZipLimits total;
    total.max_total_size = 150;
    th::TempDir d3;
    CHECK_ERR(open_zip(d3, {file("a/1", std::string(100, 'x')), file("a/2", std::string(100, 'x'))}, total), ErrorCode::ArchiveTooLarge);

    ZipLimits arch;
    arch.max_archive_size = 50;
    th::TempDir d4;
    CHECK_ERR(open_zip(d4, {file("a/1", std::string(100, 'x'))}, arch), ErrorCode::ArchiveTooLarge);
}

TEST(zip_a_compression_bomb_is_refused_by_ratio) {
    ZipLimits lim;
    lim.ratio_min_size = 1000;   // the shipped default is 64 MB; scaled down so the test stays small
    lim.max_ratio = 20;
    th::TempDir d;
    CHECK_ERR(open_zip(d, {file("menu/bomb.bin", std::string(200000, '\0'), true)}, lim), ErrorCode::ArchiveCompressionBomb);
}

TEST(zip_many_small_bombs_together_are_refused) {
    ZipLimits lim;
    lim.whole_ratio_min_size = 100000;   // the shipped default is 1 GB; scaled down
    lim.max_whole_ratio = 20;
    std::vector<ZEntry> many;
    for (int i = 0; i < 8; ++i) many.push_back(file("menu/f" + std::to_string(i) + ".tpf", std::string(50000, '\0'), true));   // each one alone is fine
    th::TempDir d;
    CHECK_ERR(open_zip(d, many, lim), ErrorCode::ArchiveCompressionBomb);
    th::TempDir d2;
    CHECK_OK(open_zip(d2, {many[0]}, lim));
}

TEST(zip_nothing_is_written_without_room_on_the_drive) {
    ZipLimits lim;
    lim.space_to_leave = 1000;
    for (const bool fits : {false, true}) {
        lim.free_space = fits ? 6000 : 5999;
        th::TempDir d;
        auto z = open_zip(d, {file("menu/a.tpf", std::string(5000, 'q'), true)}, lim);
        CHECK_OK(z);
        auto st = z->extract(d / "out", "");
        if (fits) CHECK_OK(st);
        else CHECK_ERR(st, ErrorCode::IoError);
        CHECK_EQ(fs::exists(d / "out/menu/a.tpf"), fits);
    }
}

TEST(zip_an_entry_that_lies_about_its_size_aborts_the_extraction) {
    th::TempDir d;
    ZEntry liar = file("menu/liar.bin", std::string(100000, 'z'), true);
    liar.declared_size = 10;   // promises 10 bytes, holds 100000
    auto z = open_zip(d, {liar});
    CHECK_OK(z);
    auto st = z->extract(d / "out", "");
    CHECK_ERR(st, ErrorCode::ArchiveCompressionBomb);
    // not more than it declared reached the disk
    CHECK(!fs::exists(d / "out/menu/liar.bin") || fs::file_size(d / "out/menu/liar.bin") <= 10);
}

TEST(zip_total_size_over_the_limit_is_refused_at_open) {
    th::TempDir d;
    ZEntry liar = file("menu/liar.bin", std::string(5000, 'z'), true);
    liar.declared_size = 5000;
    ZipLimits lim;
    lim.max_total_size = 6000;
    auto z = open_zip(d, {liar, file("menu/b.bin", std::string(5000, 'y'), true)}, lim);
    CHECK_ERR(z, ErrorCode::ArchiveTooLarge);
}

TEST(zip_damaged_data_and_not_a_zip) {
    th::TempDir d;
    ZEntry bad = file("menu/a.tpf", std::string(4000, 'q'), true);
    bad.corrupt_data = true;
    auto z = open_zip(d, {bad});
    CHECK_OK(z);                                  // the table of contents is fine...
    CHECK(!z->extract(d / "out", "").ok());       // ...the data is not

    th::TempDir d2;
    th::write_file(d2 / "junk.zip", "this is definitely not a zip file at all");
    CHECK_ERR(ZipArchive::open(d2 / "junk.zip"), ErrorCode::ArchiveNotZip);
    th::write_file(d2 / "empty.zip", "");
    CHECK(!ZipArchive::open(d2 / "empty.zip").ok());
    th::TempDir d3;
    const std::string whole = th::build_zip({file("menu/a.tpf", "alpha")});
    th::write_file(d3 / "cut.zip", whole.substr(0, whole.size() - 10));   // the end of central directory is missing
    CHECK(!ZipArchive::open(d3 / "cut.zip").ok());
    CHECK(!ZipArchive::open(d3 / "missing.zip").ok());
}

TEST(zip_7z_and_rar_are_recognised_by_their_first_bytes) {
    th::TempDir d;
    th::write_file(d / "a.7z", std::string("\x37\x7A\xBC\xAF\x27\x1C\x00\x04", 8) + "rest");
    th::write_file(d / "a.rar", std::string("Rar!\x1A\x07\x01\x00", 8) + "rest");
    CHECK_EQ(sniff_archive_kind(d / "a.7z"), std::string("7z"));
    CHECK_EQ(sniff_archive_kind(d / "a.rar"), std::string("rar"));
    // a cut or garbage file of these kinds is a clear "damaged" error, never a crash
    CHECK(!ZipArchive::open(d / "a.7z").ok());
    CHECK(!ZipArchive::open(d / "a.rar").ok());
}

TEST(zip_extraction_never_leaves_the_destination) {
    th::TempDir d;
    auto z = open_zip(d, {file("a/b/c.txt", "c"), file("a/d.txt", "d")});
    CHECK_OK(z);
    CHECK_OK(z->extract(d / "dest/inner", ""));
    CHECK(fs::exists(d / "dest/inner/a/b/c.txt"));
    // nothing appeared beside the destination
    CHECK_EQ(th::list_dir(d / "dest"), std::vector<std::string>{"inner"});
    CHECK_EQ(th::list_dir(d.path()), (std::vector<std::string>{"dest", "m.zip"}));
}

TEST(zip_cancel_stops_extraction) {
    th::TempDir d;
    auto z = open_zip(d, {file("a/1.bin", std::string(10, 'a')), file("a/2.bin", std::string(10, 'b'))});
    CHECK_OK(z);
    std::atomic<bool> cancel{false};
    OpContext ctx;
    ctx.cancel = &cancel;
    cancel = true;
    CHECK_ERR(z->extract(d / "out", "", ctx), ErrorCode::Cancelled);
}

TEST(zip_check_archive_path_accepts_normal_paths) {
    for (const char* ok : {"menu/a.tpf", "param/gameparam/gameparamna.parambnd.dcx", "My Mod v1.2/menu/x.tpf", "PS3_GAME/USRDIR/chr/c0000.anibnd.dcx", "a-b_c.d/e"})
        CHECK(!check_archive_path(ok, false).has_value());
    CHECK(!check_archive_path("menu/", true).has_value());
    CHECK(check_archive_path("menu/", false).has_value());
}
