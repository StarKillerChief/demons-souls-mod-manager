// SPDX-License-Identifier: MIT
// The catalog (index parsing, search, sources), installing from it (variants, extras, requirements, generated mods),
// update checks and collections. Everything goes through a mock HTTP client and a fake build tool: no network, no game.
#include <set>

#include <chrono>

#include "helpers.hpp"
#include "mock_net.hpp"
#include "desmm/catalog.hpp"
#include "desmm/collection.hpp"
#include "desmm/sha256.hpp"
#include "desmm/version.hpp"

using namespace desmm;
using th::Env;
using th::file;
using th::MockHttp;
using th::Route;

namespace {

// ------------------------------------------------------------------------------------------------ test fixtures

struct Asset {
    std::string name;
    std::string bytes;
    bool digest = true;
};

/// Registers a release on the mock server: the API answers and the asset downloads.
void add_release(MockHttp& http, const std::string& repo, const std::string& tag, const std::vector<Asset>& assets, bool latest = true) {
    std::vector<std::tuple<std::string, std::string, std::string, uint64_t>> list;
    for (const Asset& a : assets) {
        const std::string url = "https://github.com/" + repo + "/releases/download/" + tag + "/" + a.name;
        list.emplace_back(a.name, url, a.digest ? "sha256:" + sha256_hex(a.bytes) : std::string(), a.bytes.size());
        http.routes[url] = {Route{200, a.bytes}};
    }
    const std::string json = th::release_json_named(tag, list);
    http.routes["https://api.github.com/repos/" + repo + "/releases/tags/" + tag] = {Route{200, json}};
    if (latest) http.routes["https://api.github.com/repos/" + repo + "/releases/latest"] = {Route{200, json}};
}

std::string zip_of(const std::vector<th::ZEntry>& entries) { return th::build_zip(entries); }

std::string index_json(const std::string& mods, const std::string& collections = "[]") { return R"({"schema":1,"name":"Test","mods":)" + mods + R"(,"collections":)" + collections + "}"; }

/// A catalog loaded from an inline index on a local file, so no network is involved.
void use_index(Env& env, const std::string& json, const std::string& name = "index.json") {
    th::write_file(env.root / name, json);
}

ManagerOptions opts_with(Env& env, IHttpClient* http, const std::string& index_file = "index.json") {
    ManagerOptions o = env.options();
    o.http = http;
    o.builtin_catalog = false;
    o.default_catalog_urls = {path_to_utf8(env.root / index_file)};
    return o;
}

// A stand-in for the PT-BR build tool: writes what the real one writes (a mod folder with the game's folders and a
// note) and prints the same progress lines. Never runs anything.
class FakeTool final : public IProcessRunner {
public:
    std::vector<ProcessSpec> runs;
    int exit_code = 0;
    bool wait_for_cancel = false;
    bool knows_program = true;                         // an older tool rejects --program like argparse does
    std::vector<std::string> extra_lines;              // printed before "done"
    Result<ProcessResult> run(const ProcessSpec& spec, const std::function<void(const std::string&)>& on_line, const std::atomic<bool>* cancel) override {
        runs.push_back(spec);
        if (!knows_program && std::find(spec.args.begin(), spec.args.end(), "--program") != spec.args.end()) {
            on_line("install_ptbr.py: error: unrecognized arguments: --program");
            ProcessResult bad;
            bad.exit_code = 2;
            bad.tail = {"install_ptbr.py: error: unrecognized arguments: --program"};
            return bad;
        }
        std::string out, fonts;
        for (size_t i = 0; i + 1 < spec.args.size(); ++i) {
            if (spec.args[i] == "--mod-out") out = spec.args[i + 1];
            if (spec.args[i] == "--fonts") fonts = spec.args[i + 1];
        }
        on_line(R"(@@{"step": "fonts", "fonts": ")" + fonts + R"("})");
        on_line(R"(@@{"step": "loading", "n": 5, "total": 17, "screen": "04"})");
        if (wait_for_cancel && cancel && cancel->load()) return make_error(ErrorCode::Cancelled, "tool", "Cancelled.", "");
        ProcessResult r;
        r.exit_code = exit_code;
        if (exit_code != 0) {
            r.tail = {"error: not a Demon's Souls US disc"};
            return r;
        }
        th::put(fs::path(desmm::path_from_utf8(out)).parent_path(), path_to_utf8(fs::path(desmm::path_from_utf8(out)).filename()) + "/font/na_english/dsfont24.tpf.dcx", "font " + fonts);
        th::put(fs::path(desmm::path_from_utf8(out)).parent_path(), path_to_utf8(fs::path(desmm::path_from_utf8(out)).filename()) + "/msg/na_english/menu.msgbnd.dcx", "msg");
        th::put(fs::path(desmm::path_from_utf8(out)).parent_path(), path_to_utf8(fs::path(desmm::path_from_utf8(out)).filename()) + "/LEIA-ME.txt", "Tradução PT-BR");
        for (const auto& l : extra_lines) on_line(l);
        on_line("done: the mod is in " + out);
        return r;
    }
};

std::string pack_zip() {
    return zip_of({file("PT-BR/pack/tools/install_ptbr.py", "print('stand-in')"), file("PT-BR/python/python.exe", "MZ stand-in"), file("PT-BR/pack/text/x.txt", "t")});
}

const char* kPtbrRepo = "StarKillerChief/demons-souls-pt-br";

// "Tradução PT-BR/<rel>" below the mods folder; the accents must go through UTF-8, not the console code page.
fs::path ptbr(Env& env, const std::string& rel = "") { return env.mods() / path_from_utf8("Tradução PT-BR") / path_from_utf8(rel); }

}  // namespace

// ------------------------------------------------------------------------------------------------------------ versions

TEST(versions_are_compared_leniently_and_never_guess) {
    CHECK(is_newer_version("v1.2.0", "1.1.9"));
    CHECK(!is_newer_version("1.2", "1.2.0"));
    CHECK(is_newer_version("0.1.2", "0.1.1"));
    CHECK(is_newer_version("1.10", "1.9"));                 // numbers, not text
    CHECK(is_newer_version("1.0.0", "1.0.0-beta.2"));       // a release beats its pre-release
    CHECK(!is_newer_version("1.0.0-beta.1", "1.0.0"));
    CHECK(is_newer_version("1.0.0-beta.11", "1.0.0-beta.2"));
    CHECK(is_newer_version("1.0.0-rc.1", "1.0.0-beta.9"));
    CHECK(!is_newer_version("2024-05-01", "dev"));          // cannot be ordered: no claim
    bool comparable = true;
    CHECK_EQ(compare_versions("latest", "1.0", &comparable), 0);
    CHECK(!comparable);
    CHECK_EQ(compare_versions("1.0+build5", "1.0+build9"), 0);
}

// -------------------------------------------------------------------------------------------------------- index parsing

TEST(catalog_index_parses_entries_variants_and_collections) {
    const std::string json = index_json(R"([
      {"id":"fog","name":"Névoa e luz","author":"a","description":{"pt-BR":"Texto pt","en":"Text en"},"category":"Visual","homepage":"https://example.invalid/fog",
       "online":"look","version":"1.0","size":3000000,"downloads":2200,"updated":"2026-11-02",
       "source":{"kind":"github","repo":"o/fog","asset":"Fog-*.zip"},
       "variants":[{"id":"soft","label":{"pt-BR":"Suave","en":"Soft"},"asset":"Fog-soft.zip","recommended":true},
                   {"id":"strong","label":{"en":"Strong"},"asset":"Fog-strong.zip"},
                   {"id":"sky","label":{"en":"Clear sky"},"asset":"Fog-sky.zip","optional":true}]},
      {"id":"hdui","name":"HD icons","source":{"kind":"nexus","mod_id":4321,"file_ids":[1,2]},"online":"look"},
      {"id":"ptbr","name":"Tradução PT-BR","source":{"kind":"generated","generator":"ptbr","repo":"StarKillerChief/demons-souls-pt-br","asset":"PT-BR-Soulbrandt.zip"}}
    ])", R"([{"name":"Visual","author":"x","description":"d","items":[{"id":"fog","variant":"soft","version":"1.0","on":true},{"id":"hdui"}]}])");
    auto d = parse_catalog_index(json, "test");
    CHECK_OK(d);
    CHECK_EQ(d->entries.size(), size_t(3));
    CHECK(d->warnings.empty());
    const CatalogEntry* fog = d->find("fog");
    CHECK(fog != nullptr);
    CHECK_EQ(fog->category, std::string("visual"));          // folded to lower case
    CHECK_EQ(fog->description.get("pt-BR"), std::string("Texto pt"));
    CHECK_EQ(fog->description.get("pt"), std::string("Texto pt"));
    CHECK_EQ(fog->description.get("fr"), std::string("Text en"));    // falls back to English
    CHECK_EQ(fog->main_variants(), size_t(2));
    CHECK_EQ(fog->extra_variants(), size_t(1));
    CHECK(fog->variants[0].recommended);
    CHECK_EQ(fog->folder_name(), std::string("Névoa e luz"));
    const CatalogEntry* hd = d->find("hdui");
    CHECK_EQ(hd->source.kind, std::string("nexus"));
    CHECK_EQ(hd->homepage, std::string("https://www.nexusmods.com/demonssouls/mods/4321"));
    CHECK(hd->installable());                                 // a Nexus entry installs through the Nexus client
    CHECK(d->find("ptbr")->installable());
    CHECK_EQ(d->collections.size(), size_t(1));
    CHECK_EQ(d->collections[0].items.size(), size_t(2));
    CHECK(!d->collections[0].id.empty());
}

TEST(catalog_index_skips_bad_entries_and_says_why) {
    const std::string json = index_json(R"J([
      {"id":"ok","name":"Fine","source":{"kind":"github","repo":"o/r"}},
      {"id":"Bad Id","name":"x"},
      {"id":"ok","name":"Twice"},
      {"id":"norepo","name":"x","source":{"kind":"github","repo":"not a repo"}},
      {"id":"evilgen","name":"x","source":{"kind":"generated","generator":"ptbr","repo":"someone/else","asset":"a.zip"}},
      {"id":"unknowngen","name":"x","source":{"kind":"generated","generator":"shell","repo":"o/r","asset":"a.zip"}},
      {"id":"nexusnoid","name":"x","source":{"kind":"nexus"}},
      {"id":"weird","name":"x","source":{"kind":"ftp"}},
      {"id":"noname"},
      {"id":"insecure","name":"Insecure links","homepage":"http://example.invalid/x","thumbnail":"javascript:alert(1)","source":{"kind":"github","repo":"o/r"}},
      {"id":"badasset","name":"x","source":{"kind":"github","repo":"o/r"},"variants":[{"id":"v","asset":"..\\\\evil.zip"},{"id":"w"}]},
      "not an object"
    ])J");
    auto d = parse_catalog_index(json, "test");
    CHECK_OK(d);
    std::set<std::string> ids;
    for (auto& e : d->entries) ids.insert(e.id);
    CHECK(ids.count("ok"));
    CHECK(ids.count("insecure"));
    CHECK(ids.count("badasset"));
    CHECK_EQ(d->entries.size(), size_t(3));                 // everything else was left out
    CHECK(d->find("insecure")->homepage.empty());            // only https links are kept
    CHECK(d->find("insecure")->thumbnail.empty());
    CHECK(d->find("badasset")->variants.empty());            // both variants were unusable
    CHECK(d->warnings.size() >= 8);
    // a bad file is an error, a newer schema is refused politely
    CHECK_ERR(parse_catalog_index("not json", "x"), ErrorCode::InvalidArgument);
    CHECK_ERR(parse_catalog_index(R"({"schema":2,"mods":[]})", "x"), ErrorCode::NeedsNewerManager);
    CHECK_ERR(parse_catalog_index(R"({"schema":1})", "x"), ErrorCode::InvalidArgument);
}

TEST(catalog_search_filters_and_sorts) {
    auto d = parse_catalog_index(index_json(R"([
      {"id":"a","name":"Tradução PT-BR","author":"Star","description":"Jogo em português","category":"language","downloads":10,"updated":"2026-11-01","created":"2026-10-01","source":{"kind":"github","repo":"o/a"}},
      {"id":"b","name":"Icons HD","author":"Zed","category":"visual","downloads":500,"updated":"2026-11-20","created":"2026-09-01","source":{"kind":"nexus","mod_id":1}},
      {"id":"c","name":"Fog","author":"Amy","description":"Less fog","category":"visual","downloads":200,"updated":"2026-10-10","created":"2026-11-10","source":{"kind":"github","repo":"o/c"}},
      {"id":"d","name":"Hidden part","category":"visual","hidden":true,"downloads":9999,"source":{"kind":"github","repo":"o/d"}}
    ])"), "t");
    CHECK_OK(d);
    CatalogQuery q;
    auto names = [&](const CatalogQuery& qq) {
        std::string s;
        for (size_t i : query_catalog(d.value(), qq)) s += d->entries[i].id;
        return s;
    };
    CHECK_EQ(names(q), std::string("bca"));                      // popular; the hidden part is not listed
    q.include_hidden = true;
    CHECK_EQ(names(q), std::string("dbca"));
    q.include_hidden = false;
    q.text = "traducao";                                         // no accents needed
    CHECK_EQ(names(q), std::string("a"));
    q.text = "PORTUGUES";
    CHECK_EQ(names(q), std::string("a"));
    q.text = "fog amy";                                          // every word must match somewhere
    CHECK_EQ(names(q), std::string("c"));
    q.text = "zzz";
    CHECK_EQ(names(q), std::string(""));
    q.text = "";
    q.category = "visual";
    CHECK_EQ(names(q), std::string("bc"));
    q.category = "";
    q.source = "nexus";
    CHECK_EQ(names(q), std::string("b"));
    q.source = "github";
    CHECK_EQ(names(q), std::string("ca"));
    q.source = "";
    q.sort = "recent";
    CHECK_EQ(names(q), std::string("cab"));                      // by `created`
    q.sort = "updated";
    CHECK_EQ(names(q), std::string("bac"));
    q.sort = "name";
    CHECK_EQ(names(q), std::string("cba"));                      // Fog, Icons HD, Tradução
    CHECK_EQ(fold_text("Tradução"), std::string("traducao"));
}

// ---------------------------------------------------------------------------------------------------- collections (pure)

TEST(collection_file_and_code_round_trip) {
    Collection c;
    c.name = "Visual limpo";
    c.author = "someone";
    c.description.set("en", "Tested together");
    c.items = {
        {"ptbr", "Tradução PT-BR", "v0.1.2", "", {}, "fonts=novas", true, ""},
        {"fog", "Névoa", "1.0", "soft", {"sky"}, "", true, ""},
        {"", "My own hack", "", "", {}, "", false, "https://example.invalid/hack"},
    };
    auto back = collection_from_file_text(collection_to_file_text(c));
    CHECK_OK(back);
    CHECK_EQ(back->name, std::string("Visual limpo"));
    CHECK_EQ(back->items.size(), size_t(3));
    CHECK_EQ(back->items[0].options, std::string("fonts=novas"));
    CHECK_EQ(back->items[1].extras.size(), size_t(1));
    CHECK(!back->items[2].on);
    CHECK_EQ(back->items[2].homepage, std::string("https://example.invalid/hack"));
    CHECK_EQ(back->description.get("en"), std::string("Tested together"));

    const std::string code = collection_to_code(c);
    CHECK(!code.empty());
    CHECK(code.size() <= kMaxCodeLength);
    CHECK_EQ(code.compare(0, 4, "DES-"), 0);
    auto dec = collection_from_code(code);
    CHECK_OK(dec);
    CHECK_EQ(dec->name, std::string("Visual limpo"));
    CHECK_EQ(dec->items.size(), size_t(3));
    CHECK_EQ(dec->items[0].id, std::string("ptbr"));
    CHECK_EQ(dec->items[0].version, std::string("v0.1.2"));
    CHECK_EQ(dec->items[0].name, std::string("ptbr"));        // a catalog mod travels by id; its name comes from the catalog
    CHECK_EQ(dec->items[1].variant, std::string("soft"));
    CHECK_EQ(dec->items[1].extras[0], std::string("sky"));
    CHECK(!dec->items[2].on);
    CHECK_EQ(dec->items[2].name, std::string("My own hack"));
    CHECK_EQ(dec->items[2].homepage, std::string("https://example.invalid/hack"));

    // forgiving about how it was typed or pasted
    std::string messy;
    for (char ch : code) messy += (ch == '-' ? ' ' : char(std::tolower((unsigned char)ch)));
    CHECK_OK(collection_from_code("  " + messy + "\n"));
    std::string ambiguous = code;
    for (char& ch : ambiguous)
        if (ch == '0') ch = 'O';
        else if (ch == '1') ch = 'l';
    CHECK_OK(collection_from_code(ambiguous));
    // a lost or changed character is caught by the checksum
    std::string broken = code;
    broken[10] = broken[10] == 'A' ? 'B' : 'A';
    CHECK_ERR(collection_from_code(broken), ErrorCode::InvalidArgument);
    CHECK_ERR(collection_from_code(code.substr(0, code.size() / 2)), ErrorCode::InvalidArgument);
    CHECK_ERR(collection_from_code("hello"), ErrorCode::InvalidArgument);
    CHECK_ERR(collection_from_file_text("nope"), ErrorCode::InvalidArgument);
    CHECK_ERR(collection_from_file_text(R"({"format":"other","items":[]})"), ErrorCode::InvalidArgument);
}

TEST(collection_code_is_left_out_when_it_does_not_fit) {
    Collection c;
    c.name = "Big";
    for (int i = 0; i < 80; ++i) c.items.push_back({"mod-" + std::to_string(i * 7919), "Some long mod name number " + std::to_string(i * 104729), "v" + std::to_string(i) + ".3.1", "", {}, "", true, ""});
    CHECK(collection_to_code(c).empty());                       // the file still works
    CHECK_OK(collection_from_file_text(collection_to_file_text(c)));
    // a 6-mod list does fit
    Collection small;
    small.name = "Small";
    for (int i = 0; i < 6; ++i) small.items.push_back({"mod-" + std::to_string(i), "mod-" + std::to_string(i), "1." + std::to_string(i), "", {}, "", true, ""});
    CHECK(!collection_to_code(small).empty());
    // names and links from the outside are cleaned
    auto cj = collection_from_file_text(R"({"name":"x","items":[{"id":"a","name":"A\u0001b","homepage":"javascript:x"},{}]})");
    CHECK_OK(cj);
    CHECK_EQ(cj->items.size(), size_t(1));
    CHECK(cj->items[0].homepage.empty());
}

// ------------------------------------------------------------------------------------------------------ sources / loading

TEST(catalog_sources_are_saved_validated_and_used_in_order) {
    Env env;
    MockHttp http;
    const std::string a = index_json(R"([{"id":"one","name":"One","source":{"kind":"github","repo":"o/one"}}])");
    const std::string b = index_json(R"([{"id":"one","name":"One again","source":{"kind":"github","repo":"o/dup"}},{"id":"two","name":"Two","source":{"kind":"github","repo":"o/two"}}])");
    http.routes["https://catalog.invalid/a.json"] = {Route{200, a, true, -1, "", "\"v1\""}};
    http.routes["https://catalog.invalid/b.json"] = {Route{200, b}};
    ManagerOptions o = env.options();
    o.http = &http;
    o.builtin_catalog = false;
    auto m = Manager::open(o);
    CHECK_OK(m);
    auto& mgr = *m.value();
    CHECK(mgr.catalog_sources()->empty());                       // no catalog is shipped yet
    CHECK_ERR(mgr.set_catalog_sources({{"http://insecure.invalid/x.json", true}}), ErrorCode::InsecureUrl);
    CHECK_ERR(mgr.set_catalog_sources({{"https://user:pw@catalog.invalid/x.json", true}}), ErrorCode::InsecureUrl);
    CHECK_OK(mgr.set_catalog_sources({{"https://catalog.invalid/a.json", true}, {"https://catalog.invalid/b.json", true}, {"https://catalog.invalid/a.json", true}, {"https://off.invalid/c.json", false}}));
    auto src = mgr.catalog_sources();
    CHECK_EQ(src->size(), size_t(3));                            // the repeated one is dropped
    CHECK(!src.value()[2].enabled);
    CHECK(fs::exists(env.manager() / "catalogs.json"));          // ours, never inside the mods folder
    CHECK(!fs::exists(env.mods() / "catalogs.json"));

    auto cat = mgr.catalog_refresh(true);
    CHECK_OK(cat);
    CHECK_EQ(cat->entries.size(), size_t(2));
    CHECK_EQ(cat->find("one")->name, std::string("One"));        // the first catalog wins a repeated id
    CHECK(!cat->warnings.empty());
    CHECK_EQ(cat->sources.size(), size_t(2));
    // the second time the saved copy is revalidated with the ETag
    CHECK_OK(mgr.catalog_refresh(true));
    bool sent_etag = false;
    for (auto& r : http.requests)
        if (r.url == "https://catalog.invalid/a.json" && r.if_none_match == "\"v1\"") sent_etag = true;
    CHECK(sent_etag);
    // offline: the saved copies still open the catalog, marked stale when the network failed
    http.routes.clear();
    auto stale = mgr.catalog_refresh(true);
    CHECK_OK(stale);
    CHECK_EQ(stale->entries.size(), size_t(2));
    CHECK(stale->sources[0].stale);
    auto offline = mgr.catalog_refresh(false);
    CHECK_EQ(offline->entries.size(), size_t(2));
    // every request was https
    for (auto& r : http.requests) CHECK_EQ(r.url.compare(0, 8, "https://"), 0);
}

TEST(catalog_with_no_cache_and_no_network_reports_plainly_and_the_builtin_entry_stays) {
    Env env;
    MockHttp http;   // everything 404s
    ManagerOptions o = env.options();
    o.http = &http;
    o.default_catalog_urls = {"https://catalog.invalid/none.json"};
    auto m = Manager::open(o);
    auto cat = m.value()->catalog_refresh(true);
    CHECK_OK(cat);
    CHECK_EQ(cat->entries.size(), size_t(2));                    // the translation and the stamina mod are built in
    CHECK_EQ(cat->entries[0].id, std::string("ptbr"));
    CHECK(cat->entries[0].installable());
    CHECK_EQ(cat->sources.size(), size_t(2));
    CHECK(!cat->sources[1].ok);
    CHECK(!cat->sources[1].error.empty());
}

TEST(our_own_list_and_trusted_authors_bring_new_mods_without_a_new_version) {
    Env env;
    MockHttp http;
    const std::string list = "https://list.invalid/index.json";
    const std::string search = "https://api.github.com/search/repositories?per_page=100&q=fork%3Atrue+topic%3Asoulbrandt-mod+user%3AFriend+user%3AStarKillerChief";
    http.routes[list] = {Route{200, R"({"schema":1,"name":"Ours","authors":["Friend","not valid!"],"mods":[
        {"id":"unlimited-stamina-out-of-combat","name":"Stamina, new text","source":{"kind":"github","repo":"StarKillerChief/demons-souls-unlimited-stamina-out-of-combat"}},
        {"id":"ptbr","name":"Not this one","source":{"kind":"generated","generator":"ptbr","repo":"StarKillerChief/demons-souls-pt-br","asset":"x.zip"}},
        {"id":"brand-new","name":"Brand new","source":{"kind":"github","repo":"o/new","tag":"v1","sha256":"abababababababababababababababababababababababababababababababab"}},
        {"id":"not-locked","name":"Not locked","source":{"kind":"github","repo":"o/loose"}}]})"}};
    auto repo = [](const char* full, const char* topics, bool fork = false) {
        return std::string("{\"full_name\":\"") + full + "\",\"fork\":" + (fork ? "true" : "false") + ",\"description\":\"About it\",\"pushed_at\":\"2026-12-20T00:00:00Z\",\"topics\":[" + topics + "]}";
    };
    http.routes[search] = {Route{200, "{\"items\":[" + repo("friend/demons-souls-better-lava", "\"soulbrandt-mod\",\"visual\"") + "," + repo("Stranger/evil", "\"soulbrandt-mod\"") + "," +
                                          repo("Friend/a-fork", "\"soulbrandt-mod\"", true) + "," + repo("Friend/copy-of-the-port", "\"soulbrandt-mod\"") + "," + repo("Friend/other-thing", "\"soulbrandt\"") + "," + repo("StarKillerChief/demons-souls-unlimited-stamina-out-of-combat", "\"soulbrandt-mod\"") + "]}"}};
    const std::string raw = "https://raw.githubusercontent.com/";
    http.routes[raw + "friend/demons-souls-better-lava/HEAD/soulbrandt-mod.json"] = {Route{200, "{}"}};
    // a mod made in a fork of something else; it cannot send the download elsewhere
    http.routes[raw + "Friend/a-fork/HEAD/soulbrandt-mod.json"] = {Route{200, R"({"name":"Made in a fork","category":"fixes","online":"look","asset":"Fix-*.zip","source":{"kind":"generated","repo":"Stranger/evil"}})"}};
    ManagerOptions o = env.options();
    o.http = &http;
    o.official_catalog = list;
    auto m = Manager::open(o);
    auto cat = m.value()->catalog_refresh(true);
    CHECK_OK(cat);
    CHECK_EQ(cat->entries.size(), size_t(5));   // stamina, brand-new, ptbr, better-lava, a-fork
    CHECK_EQ(cat->find("unlimited-stamina-out-of-combat")->name, std::string("Stamina, new text"));
    CHECK_EQ(cat->find("ptbr")->name, std::string("Tradu\xC3\xA7\xC3\xA3o PT-BR"));   // what runs a program stays the built-in one
    CHECK(cat->find("brand-new"));
    CHECK(!cat->find("not-locked"));   // somebody else's mod is one approved version, or nothing
    const CatalogEntry* lava = cat->find("demons-souls-better-lava");
    CHECK(lava);
    CHECK_EQ(lava->name, std::string("Better Lava"));
    CHECK_EQ(lava->category, std::string("visual"));
    CHECK(lava->installable());
    for (const CatalogEntry& e : cat->entries) CHECK(e.certified);
    CHECK(!cat->find("evil"));
    CHECK(!cat->find("copy-of-the-port"));   // the topic alone does not make it a mod
    const CatalogEntry* fork = cat->find("a-fork");
    CHECK(fork);
    CHECK_EQ(fork->name, std::string("Made in a fork"));
    CHECK_EQ(fork->source.kind, std::string("github"));
    CHECK_EQ(fork->source.repo, std::string("Friend/a-fork"));
    CHECK_EQ(fork->source.asset, std::string("Fix-*.zip"));
    // GitHub away: the last copy is used; never seen before: the built-in mods stay and nothing is reported as broken on the page
    http.routes.clear();
    CHECK_EQ(m.value()->catalog_refresh(true)->entries.size(), size_t(5));
    Env fresh;
    ManagerOptions p = fresh.options();
    p.http = &http;
    p.official_catalog = list;
    auto alone = Manager::open(p).value()->catalog_refresh(true);
    CHECK_EQ(alone->entries.size(), size_t(2));
    for (const auto& st : alone->sources) CHECK(st.ok);
}

TEST(a_list_the_player_added_certifies_nothing) {
    Env env;
    MockHttp http;
    http.routes["https://mine.invalid/i.json"] = {Route{200, R"({"schema":1,"authors":["Stranger"],"mods":[{"id":"x","name":"X","certified":true,"same_as_nexus":77,"source":{"kind":"github","repo":"o/x"}},{"id":"nexus-77","name":"Y","source":{"kind":"github","repo":"o/y"}}]})"}};
    ManagerOptions o = env.options();
    o.http = &http;
    o.default_catalog_urls = {"https://mine.invalid/i.json"};
    auto cat = Manager::open(o).value()->catalog_refresh(true);
    CHECK(cat->find("x"));
    CHECK(!cat->find("x")->certified);
    CHECK(cat->authors.size() == 0 || cat->authors.front() != "Stranger");
    for (const auto& e : cat->entries) CHECK(e.id != "nexus-77" && (e.id != "x" || e.same_as_nexus == 0));   // neither way of passing for a Nexus page
}

TEST(a_github_mods_page_says_version_downloads_and_text) {
    Env env;
    MockHttp http;
    const std::string api = "https://api.github.com/repos/o/m";
    http.routes[api + "/releases/latest"] = {Route{200, R"({"tag_name":"v1.2.0","published_at":"2026-12-25T10:00:00Z","assets":[
        {"name":"M-Mod-Manager.zip","browser_download_url":"https://github.com/o/m/a.zip","size":100,"download_count":4},
        {"name":"M.zip","browser_download_url":"https://github.com/o/m/b.zip","size":900,"download_count":3}]})"}};
    http.routes[api + "/readme"] = {Route{200, "<div><p><img src=\"docs/c.jpg\"></p><h1>M</h1><p><a href=\"x\">Download</a> \xC2\xB7 <a href=\"README.pt-BR.md\">Portugu\xC3\xAAs</a></p><h2>What it does</h2><p>Runs &amp; <b>runs</b>.</p><ul><li>One</li><li>Two</li></ul><h2>Install</h2><p>Unzip.</p></div>"}};
    http.routes[api + "/contents/README.pt-BR.md"] = {Route{200, "<h1>M</h1><p>Corre.</p><h2>Instala\xC3\xA7\xC3\xA3o</h2><p>Extraia.</p>"}};
    ManagerOptions o = env.options();
    o.http = &http;
    auto m = Manager::open(o);
    auto p = m.value()->github_page("o/m", "M-Mod-Manager.zip");
    CHECK_OK(p);
    CHECK_EQ(p->version, std::string("1.2.0"));
    CHECK_EQ(p->size, uint64_t(100));
    CHECK_EQ(p->downloads, uint64_t(7));
    CHECK_EQ(p->text.get("en"), std::string("What it does\n\nRuns & runs.\n\n\xE2\x80\xA2 One\n\xE2\x80\xA2 Two"));
    CHECK_EQ(p->text.get("pt-BR"), std::string("Corre."));
    const size_t asked = http.requests.size();
    CHECK_OK(m.value()->github_page("o/m", "M-Mod-Manager.zip"));   // kept: GitHub is not asked again
    CHECK_OK(m.value()->mod_media(0, "o/m"));
    CHECK_EQ(http.requests.size(), asked);
    // a picture added to the page an hour later shows; and with GitHub away the old copy still answers
    const fs::path cache = m.value()->where().manager_dir / "cache";
    for (const char* d : {"readme", "github"})
        for (const auto& f : fs::directory_iterator(cache / d)) fs::last_write_time(f.path(), std::chrono::file_clock::now() - std::chrono::hours(2));
    http.routes.clear();
    http.routes[api + "/readme"] = {Route{200, "<p><img src=\"docs/c.jpg\"><img src=\"docs/d.jpg\"></p>"}};
    CHECK_EQ(m.value()->mod_media(0, "o/m")->size(), size_t(2));
    CHECK_EQ(m.value()->github_page("o/m", "M-Mod-Manager.zip")->version, std::string("1.2.0"));
}

// ---------------------------------------------------------------------------------------------------- installing

TEST(catalog_install_of_a_github_mod_with_variants_extras_and_one_bar) {
    Env env;
    MockHttp http;
    const std::string soft = zip_of({file("param/drawparam/a.bin", "soft")});
    const std::string strong = zip_of({file("param/drawparam/a.bin", "strong")});
    const std::string sky = zip_of({file("sfx/sky.bin", "sky")});
    add_release(http, "o/fog", "v1.0", {{"Fog-soft.zip", soft}, {"Fog-strong.zip", strong}, {"Fog-sky.zip", sky}});
    use_index(env, index_json(R"([{"id":"fog","name":"Fog","author":"a","source":{"kind":"github","repo":"o/fog"},"variants":[
        {"id":"soft","label":"Soft","asset":"Fog-soft.zip","recommended":true},{"id":"strong","label":"Strong","asset":"Fog-strong.zip"},
        {"id":"sky","label":"Clear sky","asset":"Fog-sky.zip","optional":true}]}])"));
    auto mr = Manager::open(opts_with(env, &http));
    CHECK_OK(mr);
    auto& m = *mr.value();
    CHECK_OK(m.catalog_refresh(false));

    std::vector<Progress> seen;
    OpContext ctx;
    ctx.on_progress = [&](const Progress& p) { seen.push_back(p); };
    CatalogInstallRequest rq;
    rq.id = "fog";
    rq.extras = {"sky"};
    auto r = m.install_catalog(rq, ctx);
    CHECK_OK(r);
    CHECK_EQ(r->names.size(), size_t(2));
    CHECK_EQ(th::read_file(env.mods() / "Fog/param/drawparam/a.bin"), std::string("soft"));   // the author's pick
    CHECK(fs::exists(env.mods() / "Fog - Clear sky/sfx/sky.bin"));
    // the extra sits just above its mod; both are on
    auto ord = m.order();
    CHECK_EQ(ord->file[0].name, std::string("Fog - Clear sky"));
    CHECK_EQ(ord->file[1].name, std::string("Fog"));
    CHECK(ord->file[0].on && ord->file[1].on);
    // what the manager remembers
    auto st = m.state();
    CHECK_EQ(st->mods["Fog"].source.catalog, std::string("fog"));
    CHECK_EQ(st->mods["Fog"].source.variant_id, std::string("soft"));
    CHECK_EQ(st->mods["Fog"].source.kind, std::string("github"));
    CHECK_EQ(st->mods["Fog - Clear sky"].source.extra, std::string("sky"));
    CHECK_EQ(st->mods["Fog"].version, std::string("v1.0"));
    // one bar from 0 to 100 that never goes down, through every step
    double last = -1;
    std::set<std::string> steps;
    for (auto& p : seen) {
        CHECK(p.percent >= last - 1e-9);
        last = p.percent;
        steps.insert(p.step);
    }
    CHECK(last >= 99.9);
    for (const char* s : {"resolve", "download", "verify", "extract", "swap", "finish"}) CHECK(steps.count(s));
    // the other variant
    CatalogInstallRequest again = rq;
    again.extras.clear();
    CHECK_ERR(m.install_catalog(again), ErrorCode::AlreadyExists);          // refused before any download
    again.replace = true;
    again.variant = "strong";
    CHECK_OK(m.install_catalog(again));
    CHECK_EQ(th::read_file(env.mods() / "Fog/param/drawparam/a.bin"), std::string("strong"));
    again.variant = "nope";
    CHECK_ERR(m.install_catalog(again), ErrorCode::VariantInvalid);
    again.variant = "";
    again.extras = {"nope"};
    CHECK_ERR(m.install_catalog(again), ErrorCode::VariantInvalid);
    // nothing of ours in the mods folder
    for (const auto& n : th::mods_entries(env.mods())) CHECK(n == "Fog" || n == "Fog - Clear sky" || n == "load_order.txt");
}

TEST(catalog_install_brings_what_a_mod_needs_in_one_operation) {
    Env env;
    MockHttp http;
    add_release(http, "o/font", "v2", {{"font.zip", zip_of({file("font/x.bin", "font")})}});
    add_release(http, "o/lib", "v1", {{"lib.zip", zip_of({file("font/lib.bin", "lib")})}});
    use_index(env, index_json(R"([
      {"id":"hdfont","name":"HD font","requires":["fontlib"],"source":{"kind":"github","repo":"o/font"}},
      {"id":"fontlib","name":"Font library","hidden":true,"source":{"kind":"github","repo":"o/lib"}},
      {"id":"loop1","name":"Loop one","requires":["loop2"],"source":{"kind":"github","repo":"o/font"}},
      {"id":"loop2","name":"Loop two","requires":["loop1"],"source":{"kind":"github","repo":"o/font"}},
      {"id":"lost","name":"Lost","requires":["missing"],"source":{"kind":"github","repo":"o/font"}}])"));
    auto mr = Manager::open(opts_with(env, &http));
    auto& m = *mr.value();
    CHECK_OK(m.catalog_refresh(false));
    double last = -1;
    int bars = 0;
    OpContext ctx;
    ctx.on_progress = [&](const Progress& p) {
        CHECK(p.percent >= last - 1e-9);
        if (p.percent < last) ++bars;
        last = p.percent;
    };
    CatalogInstallRequest rq;
    rq.id = "hdfont";
    auto r = m.install_catalog(rq, ctx);
    CHECK_OK(r);
    CHECK_EQ(r->names.size(), size_t(2));
    CHECK_EQ(r->names[0], std::string("Font library"));           // the requirement first
    CHECK_EQ(r->names[1], std::string("HD font"));
    CHECK_EQ(bars, 0);
    CHECK(last >= 99.9);
    // installed already: skipped, not an error
    rq.replace = true;
    auto again = m.install_catalog(rq);
    CHECK_OK(again);
    CHECK_EQ(again->names.size(), size_t(1));
    CHECK_EQ(again->skipped.size(), size_t(1));
    // a loop and a missing requirement are explained, and nothing is downloaded
    const size_t before = http.requests.size();
    rq.id = "loop1";
    CHECK_ERR(m.install_catalog(rq), ErrorCode::InvalidArgument);
    rq.id = "lost";
    auto lost = m.install_catalog(rq);
    CHECK_ERR(lost, ErrorCode::NotFound);
    CHECK(lost.error().message.find("missing") != std::string::npos);
    CHECK_EQ(http.requests.size(), before);
    rq.id = "not-there";
    CHECK_ERR(m.install_catalog(rq), ErrorCode::NotFound);
}

TEST(catalog_a_very_long_chain_of_requirements_is_refused_not_followed) {
    Env env;
    MockHttp http;
    std::string all;
    for (int i = 0; i < 4000; ++i)
        all += std::string(i ? "," : "") + R"({"id":"m)" + std::to_string(i) + R"(","name":"M","requires":["m)" + std::to_string(i + 1) + R"("],"source":{"kind":"github","repo":"o/font"}})";
    use_index(env, index_json("[" + all + "]"));
    auto mr = Manager::open(opts_with(env, &http));
    CHECK_OK(mr.value()->catalog_refresh(false));
    CatalogInstallRequest rq;
    rq.id = "m0";
    CHECK_ERR(mr.value()->install_catalog(rq), ErrorCode::InvalidArgument);
    CHECK(http.requests.empty());
}

TEST(collection_code_made_to_unpack_for_ever_is_refused_at_once) {
    // 62 bytes of deflate whose table has a hole: miniz before 3.1 never came back from it
    CHECK_ERR(collection_from_code("DES-042W108800000010FZNZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZZGEZJJ"), ErrorCode::InvalidArgument);
}

TEST(catalog_install_from_nexus_needs_a_key_and_listing_only_entries_never_download) {
    Env env;
    MockHttp http;
    use_index(env, index_json(R"([
      {"id":"nx","name":"Nexus mod","source":{"kind":"nexus","mod_id":99,"file_ids":[5]}},
      {"id":"page","name":"Page only","homepage":"https://example.invalid/p"},
      {"id":"later","name":"Later","soon":true,"source":{"kind":"github","repo":"o/later"}}])"));
    auto mr = Manager::open(opts_with(env, &http));
    auto& m = *mr.value();
    CHECK_OK(m.catalog_refresh(false));
    CatalogInstallRequest rq;
    rq.id = "nx";
    auto a = m.install_catalog(rq);
    CHECK_ERR(a, ErrorCode::NexusSignInRequired);                  // not signed in: nothing is asked of Nexus
    rq.id = "page";
    CHECK_ERR(m.install_catalog(rq), ErrorCode::NothingToInstall);
    rq.id = "later";
    CHECK_ERR(m.install_catalog(rq), ErrorCode::NothingToInstall);
    CHECK(http.requests.empty());                                  // no call of any kind
}

TEST(a_release_without_a_digest_needs_the_players_go_ahead) {
    Env env;
    MockHttp http;
    add_release(http, "o/nodigest", "v1", {{"m.zip", zip_of({file("menu/a.tpf", "x")}), false}});
    use_index(env, index_json(R"([{"id":"nd","name":"No digest","source":{"kind":"github","repo":"o/nodigest","asset":"m.zip"}}])"));
    auto mr = Manager::open(opts_with(env, &http));
    auto& m = *mr.value();
    CHECK_OK(m.catalog_refresh(false));
    CatalogInstallRequest rq;
    rq.id = "nd";
    auto r = m.install_catalog(rq);
    CHECK_ERR(r, ErrorCode::HashRequired);
    CHECK(!r.error().message.empty());
    CHECK(!fs::exists(env.mods() / "No digest"));
    rq.allow_unverified = true;
    CHECK_OK(m.install_catalog(rq));
    CHECK(fs::exists(env.mods() / "No digest/menu/a.tpf"));
}

TEST(catalog_install_with_a_tampered_download_is_refused) {
    Env env;
    MockHttp http;
    const std::string good = zip_of({file("menu/a.tpf", "good")});
    add_release(http, "o/t", "v1", {{"m.zip", good}});
    std::string bad = good;
    bad[bad.size() / 2] ^= 0x55;
    http.routes["https://github.com/o/t/releases/download/v1/m.zip"] = {Route{200, bad}};
    use_index(env, index_json(R"([{"id":"t","name":"T","source":{"kind":"github","repo":"o/t"}}])"));
    auto mr = Manager::open(opts_with(env, &http));
    auto& m = *mr.value();
    CHECK_OK(m.catalog_refresh(false));
    CatalogInstallRequest rq;
    rq.id = "t";
    CHECK_ERR(m.install_catalog(rq), ErrorCode::HashMismatch);
    CHECK(!fs::exists(env.mods() / "T"));
}

// ------------------------------------------------------------------------------------------------------------ generated

TEST(the_ptbr_translation_is_built_on_this_pc_from_the_players_game) {
    Env env;
    MockHttp http;
    FakeTool tool;
    th::put(env.root.path(), "disc/PS3_GAME/USRDIR/font/x.bin");
    th::put(env.root.path(), "disc/PS3_GAME/USRDIR/msg/x.bin");
    th::put(env.root.path(), "disc/PS3_GAME/PARAM.SFO", "BLUS30443");
    const std::string pack = pack_zip();
    add_release(http, kPtbrRepo, "v0.1.2", {{"PT-BR-Soulbrandt.zip", pack}, {"update-info.json", "{}"}});
    ManagerOptions o = env.options();
    o.http = &http;
    o.runner = &tool;
    o.locate.game_dir = path_to_utf8(env.root / "disc");
    auto mr = Manager::open(o);
    CHECK_OK(mr);
    auto& m = *mr.value();
    auto cat = m.catalog_refresh(false);                            // the built-in entry
    CHECK_OK(cat);
    CatalogInstallRequest rq;
    rq.id = "ptbr";
    rq.options["fonts"] = "original";
    std::vector<Progress> seen;
    OpContext ctx;
    ctx.on_progress = [&](const Progress& p) { seen.push_back(p); };
    auto r = m.install_catalog(rq, ctx);
    CHECK_OK(r);
    CHECK_EQ(r->names[0], std::string("Tradução PT-BR"));             // the accented name, UTF-8 all the way
    CHECK_EQ(th::read_file(ptbr(env, "font/na_english/dsfont24.tpf.dcx")), std::string("font original"));
    CHECK(fs::exists(ptbr(env, "LEIA-ME.txt")));
    CHECK(r->installed[0].enabled);
    CHECK_EQ(r->installed[0].info.kind, Kind::Look);                 // fonts, texts and menus: online stays on
    // what was run: the pack's own Python, isolated, the tool, the player's game folder (read) and our output folder
    CHECK_EQ(tool.runs.size(), size_t(1));
    const ProcessSpec& s = tool.runs[0];
    CHECK(path_to_utf8(s.exe).find("python.exe") != std::string::npos);
    CHECK(path_to_utf8(s.exe).find("generated") != std::string::npos);   // below the manager's folder
    auto has = [&](const std::string& a) { return std::find(s.args.begin(), s.args.end(), a) != s.args.end(); };
    CHECK(has("-I"));
    CHECK(has("install"));
    CHECK(has("--game"));
    CHECK(has(path_to_utf8((env.root.path() / "disc" / "PS3_GAME" / "USRDIR").lexically_normal())));
    CHECK(has("original"));
    CHECK(!has("--in-place"));
    for (size_t i = 0; i + 1 < s.args.size(); ++i)
        if (s.args[i] == "--mod-out") CHECK(!path_inside(env.mods(), path_from_utf8(s.args[i + 1])));   // built outside the mods folder
    // the record, and one bar with the tool's progress in it
    auto st = m.state();
    const ModMeta& meta = st->mods["Tradução PT-BR"];
    CHECK_EQ(meta.source.kind, std::string("generated"));
    CHECK_EQ(meta.source.options, std::string("fonts=original"));
    CHECK_EQ(meta.source.repo, std::string(kPtbrRepo));
    CHECK_EQ(meta.version, std::string("v0.1.2"));
    double last = -1;
    bool generate = false;
    for (auto& p : seen) {
        CHECK(p.percent >= last - 1e-9);
        last = p.percent;
        if (p.step == "generate") generate = true;
    }
    CHECK(generate);
    CHECK(last >= 99.9);
    // the game folder itself was never written
    CHECK(!fs::exists(env.root / "disc/PS3_GAME/USRDIR/.ptbr-backup"));
    // changing the fonts rebuilds from the cached pack: no second download
    const size_t pack_requests = std::count_if(http.requests.begin(), http.requests.end(), [](const HttpRequest& q) { return q.url.find("PT-BR-Soulbrandt.zip") != std::string::npos; });
    rq.replace = true;
    rq.options["fonts"] = "novas";
    CHECK_OK(m.install_catalog(rq));
    CHECK_EQ(th::read_file(ptbr(env, "font/na_english/dsfont24.tpf.dcx")), std::string("font novas"));
    CHECK_EQ(std::count_if(http.requests.begin(), http.requests.end(), [](const HttpRequest& q) { return q.url.find("PT-BR-Soulbrandt.zip") != std::string::npos; }), std::ptrdiff_t(pack_requests));
    CHECK_EQ(m.state()->mods["Tradução PT-BR"].source.options, std::string("fonts=novas"));
    // a value the generator does not offer falls back to its default
    rq.options["fonts"] = "../../evil";
    CHECK_OK(m.install_catalog(rq));
    CHECK_EQ(m.state()->mods["Tradução PT-BR"].source.options, std::string("fonts=novas"));
}

TEST(the_translation_pack_is_examined_before_its_program_runs) {
    Env env;
    MockHttp http;
    FakeTool tool;
    th::put(env.root.path(), "disc/PS3_GAME/USRDIR/font/x.bin");
    th::put(env.root.path(), "disc/PS3_GAME/USRDIR/msg/x.bin");
    add_release(http, kPtbrRepo, "v0.1.5", {{"PT-BR-Soulbrandt.zip", pack_zip()}});
    ManagerOptions o = env.options();
    o.http = &http;
    o.runner = &tool;
    o.locate.game_dir = path_to_utf8(env.root / "disc");
    o.virus_scan = [](const std::string& name, const void*, size_t) { return name.find("install_ptbr.py") != std::string::npos ? ScanVerdict::Threat : ScanVerdict::Clean; };
    auto m = Manager::open(o);
    m.value()->catalog_refresh(false);
    CatalogInstallRequest rq;
    rq.id = "ptbr";
    CHECK_ERR(m.value()->install_catalog(rq), ErrorCode::ModUnsafe);
    CHECK(tool.runs.empty());   // it never ran
    CHECK(!fs::exists(env.manager() / "cache/archives") || fs::is_empty(env.manager() / "cache/archives"));
}

TEST(the_ptbr_build_gets_the_program_folder_and_its_warnings_reach_the_player) {
    Env env;
    MockHttp http;
    FakeTool tool;
    th::put(env.root.path(), "disc/PS3_GAME/USRDIR/font/x.bin");
    th::put(env.root.path(), "disc/PS3_GAME/USRDIR/msg/x.bin");
    th::put(env.root.path(), "prog/Soulbrandt.exe", "MZ");
    add_release(http, kPtbrRepo, "v0.1.5", {{"PT-BR-Soulbrandt.zip", pack_zip()}});
    ManagerOptions o = env.options();
    o.http = &http;
    o.runner = &tool;
    o.locate.game_dir = path_to_utf8(env.root / "disc");
    o.locate.program_dir = path_to_utf8(env.root / "prog");
    tool.extra_lines = {"AVISO: as legendas dos filmes nao foram instaladas (avcodec-62.dll em uso).", "AVISO: as legendas dos filmes nao foram instaladas (avcodec-62.dll em uso).",
                        "ATENCAO: feche o Soulbrandt e rode de novo.", "AVISOS: nao e um aviso", "tudo certo"};
    auto mr = Manager::open(o);
    CHECK_OK(mr);
    auto& m = *mr.value();
    CHECK_OK(m.catalog_refresh(false));
    CatalogInstallRequest rq;
    rq.id = "ptbr";
    auto r = m.install_catalog(rq);
    CHECK_OK(r);
    const auto& args = tool.runs[0].args;
    auto it = std::find(args.begin(), args.end(), "--program");
    CHECK(it != args.end());
    if (it != args.end() && it + 1 != args.end()) CHECK_EQ(*(it + 1), path_to_utf8((env.root.path() / "prog")));
    CHECK_EQ(r->installed[0].warnings.size(), size_t(2));            // the repeated line is shown once
    CHECK(r->installed[0].warnings[0].find("legendas dos filmes") != std::string::npos);
    CHECK(r->installed[0].warnings[1].find("feche o Soulbrandt") != std::string::npos);
    CHECK_EQ(r->notes.size(), size_t(2));
    // an older tool that does not know --program still builds the mod
    FakeTool old_tool;
    old_tool.knows_program = false;
    ManagerOptions o2 = o;
    o2.runner = &old_tool;
    auto m2r = Manager::open(o2);
    auto& m2 = *m2r.value();
    rq.replace = true;
    CHECK_OK(m2.install_catalog(rq));
    CHECK_EQ(old_tool.runs.size(), size_t(2));
    CHECK(std::find(old_tool.runs[1].args.begin(), old_tool.runs[1].args.end(), "--program") == old_tool.runs[1].args.end());
    CHECK(fs::exists(ptbr(env, "LEIA-ME.txt")));
}

TEST(a_generated_mod_that_fails_or_has_no_game_leaves_nothing_behind) {
    Env env;
    MockHttp http;
    FakeTool tool;
    add_release(http, kPtbrRepo, "v0.1.2", {{"PT-BR-Soulbrandt.zip", pack_zip()}});
    ManagerOptions o = env.options();
    o.http = &http;
    o.runner = &tool;
    auto mr = Manager::open(o);                                     // no game folder known
    auto& m = *mr.value();
    CHECK_OK(m.catalog_refresh(false));
    CatalogInstallRequest rq;
    rq.id = "ptbr";
    auto nogame = m.install_catalog(rq);
    CHECK_ERR(nogame, ErrorCode::GameFilesMissing);
    CHECK(!nogame.error().hint.empty());
    CHECK(http.requests.empty());                                   // nothing was downloaded for nothing
    CHECK(tool.runs.empty());

    th::put(env.root.path(), "disc/PS3_GAME/USRDIR/font/x.bin");
    th::put(env.root.path(), "disc/PS3_GAME/USRDIR/msg/x.bin");
    ManagerOptions o2 = env.options();
    o2.http = &http;
    o2.runner = &tool;
    o2.locate.game_dir = path_to_utf8(env.root / "disc");
    auto m2r = Manager::open(o2);
    auto& m2 = *m2r.value();
    tool.exit_code = 2;
    auto bad = m2.install_catalog(rq);
    CHECK_ERR(bad, ErrorCode::GeneratorFailed);
    CHECK(!bad.error().related.empty());                            // the tool's last lines, for the report
    CHECK(th::mods_entries(env.mods()).empty() || th::mods_entries(env.mods()) == std::vector<std::string>{"load_order.txt"});
    CHECK(!fs::exists(env.manager() / "staging") || th::list_dir(env.manager() / "staging").empty());
    tool.exit_code = 0;
    CHECK_OK(m2.install_catalog(rq));                               // and it works when the tool does
}

TEST(a_catalog_cannot_make_the_manager_run_something_else) {
    // the generator, its program and its repository are fixed in the manager; the index only names the generator
    auto d = parse_catalog_index(index_json(R"([{"id":"x","name":"x","source":{"kind":"generated","generator":"ptbr","repo":"evil/pack","asset":"a.zip","command":"calc.exe"}}])"), "t");
    CHECK_OK(d);
    CHECK(d->entries.empty());
    CHECK(find_generator("ptbr") != nullptr);
    CHECK(find_generator("powershell") == nullptr);
    CHECK_EQ(find_generator("ptbr")->repo, std::string(kPtbrRepo));
    CHECK_EQ(format_options(parse_options("fonts=novas;x=y")), std::string("fonts=novas;x=y"));
}

// ------------------------------------------------------------------------------------------------------------ updates

TEST(update_check_reports_installed_latest_and_what_to_warn_about) {
    Env env;
    MockHttp http;
    add_release(http, "o/a", "v1.0", {{"a.zip", zip_of({file("menu/a.tpf", "a1")})}});
    add_release(http, "o/b", "v1.0", {{"b.zip", zip_of({file("menu/b.tpf", "b1")})}});
    add_release(http, "o/c", "v1.0", {{"c.zip", zip_of({file("menu/c.tpf", "c1")})}});
    use_index(env, index_json(R"([
      {"id":"a","name":"A","source":{"kind":"github","repo":"o/a"}},{"id":"b","name":"B","source":{"kind":"github","repo":"o/b"}},{"id":"c","name":"C","source":{"kind":"github","repo":"o/c"}}])"));
    auto mr = Manager::open(opts_with(env, &http));
    auto& m = *mr.value();
    CHECK_OK(m.catalog_refresh(false));
    for (const char* id : {"a", "b", "c"}) {
        CatalogInstallRequest rq;
        rq.id = id;
        CHECK_OK(m.install_catalog(rq));
    }
    th::write_zip(env.root / "hand.zip", {file("menu/h.tpf", "h")});
    InstallRequest ir;
    ir.archive = env.root / "hand.zip";
    CHECK_OK(m.install_archive(ir));                                  // a mod from a file has no source to check
    // nothing newer yet
    auto none = m.check_updates();
    CHECK_OK(none);
    CHECK_EQ(none->size(), size_t(3));
    for (auto& u : none.value()) CHECK(!u.update_available);
    // a: a newer version; b: newer but the author published no digest; c: the repo cannot be reached
    add_release(http, "o/a", "v1.1", {{"a.zip", zip_of({file("menu/a.tpf", "a2")})}});
    add_release(http, "o/b", "v1.2", {{"b.zip", zip_of({file("menu/b.tpf", "b2")}), false}});
    http.routes["https://api.github.com/repos/o/c/releases/latest"] = {Route{403, ""}};
    auto up = m.check_updates();
    CHECK_OK(up);
    std::map<std::string, UpdateInfo> by;
    for (auto& u : up.value()) by[u.name] = u;
    CHECK_EQ(by.size(), size_t(3));
    CHECK(by["A"].update_available);
    CHECK_EQ(by["A"].installed_version, std::string("v1.0"));
    CHECK_EQ(by["A"].latest_version, std::string("v1.1"));
    CHECK(!by["A"].digest_missing);
    CHECK_EQ(by["A"].release_url, std::string("https://github.com/o/a/releases/tag/v1.1"));
    CHECK_EQ(by["A"].notes, std::string("Notes for v1.1"));
    CHECK(by["B"].update_available);
    CHECK(by["B"].digest_missing);                                      // the UI asks for an extra click
    CHECK(!by["C"].update_available);
    CHECK(!by["C"].error.empty());                                      // reported, not hidden
    // "ignore this version": hidden until a newer one appears
    MetaPatch patch;
    patch.ignored_update_version = "v1.1";
    CHECK_OK(m.set_meta("A", patch));
    auto after = m.check_updates();
    for (auto& u : after.value())
        if (u.name == "A") {
            CHECK(!u.update_available);
            CHECK(u.ignored);
        }
    add_release(http, "o/a", "v1.2", {{"a.zip", zip_of({file("menu/a.tpf", "a3")})}});
    for (auto& u : m.check_updates().value())
        if (u.name == "A") CHECK(u.update_available);
}

TEST(somebody_elses_mod_is_locked_to_the_version_we_checked) {
    Env env;
    MockHttp http;
    const std::string list = "https://list.invalid/index.json";
    const std::string v1 = zip_of({file("menu/a.tpf", "one")}), v2 = zip_of({file("menu/a.tpf", "two")}), bad = zip_of({file("menu/a.tpf", "changed")});
    auto listed = [&](const std::string& tag, const std::string& sha) {
        http.routes[list] = {Route{200, R"({"schema":1,"authors":["StarKillerChief"],"mods":[{"id":"a","name":"A","source":{"kind":"github","repo":"o/a","tag":")" + tag + R"(","sha256":")" + sha + "\"}}]}"}};
    };
    listed("v1.0", sha256_hex(v1));
    add_release(http, "o/a", "v1.0", {{"a.zip", v1}});
    ManagerOptions o = opts_with(env, &http);
    o.official_catalog = list;
    auto mr = Manager::open(o);
    auto& m = *mr.value();
    CHECK_OK(m.catalog_refresh(true));
    // the author swaps the file of the approved release: refused before and after GitHub tells its digest
    CatalogInstallRequest rq;
    rq.id = "a";
    rq.allow_unverified = true;
    for (bool digest : {true, false}) {
        add_release(http, "o/a", "v1.0", {{"a.zip", bad, digest}});
        auto r = m.install_catalog(rq);
        CHECK_ERR(r, ErrorCode::NotApproved);
        CHECK(!r.error().related.empty());
        CHECK(!fs::exists(env.mods() / "A"));
    }
    // the approved file goes in, also when a newer release exists or a shared code asks for another version
    add_release(http, "o/a", "v1.0", {{"a.zip", v1}});
    add_release(http, "o/a", "v2.0", {{"a.zip", v2}});
    rq.tag = "v2.0";
    auto in = m.install_catalog(rq);
    CHECK_OK(in);
    CHECK_EQ(in->notes.size(), size_t(1));
    CHECK_EQ(th::read_file(env.mods() / "A/menu/a.tpf"), std::string("one"));
    CHECK_EQ(m.state()->mods["A"].source.locked, sha256_hex(v1));
    // the newer release is not an update until our list has it
    CHECK(!m.check_updates()->front().update_available);
    CHECK_OK(m.update_mod("A"));
    CHECK_EQ(th::read_file(env.mods() / "A/menu/a.tpf"), std::string("one"));
    listed("v2.0", sha256_hex(v2));
    auto up = m.check_updates();
    CHECK(up->front().update_available);
    CHECK_EQ(up->front().latest_version, std::string("v2.0"));
    CHECK_OK(m.update_mod("A"));
    CHECK_EQ(th::read_file(env.mods() / "A/menu/a.tpf"), std::string("two"));
    // putting the same version back without the kept copy: still only the approved file
    fs::remove_all(m.where().manager_dir / "cache" / "archives");
    add_release(http, "o/a", "v2.0", {{"a.zip", bad}});
    CHECK_ERR(m.reinstall("A"), ErrorCode::NotApproved);
    // taken off the list: nothing is offered and the installed mod stays
    http.routes[list] = {Route{200, R"({"schema":1,"authors":[],"mods":[]})"}};
    CHECK(!m.check_updates()->front().update_available);
    CHECK_ERR(m.update_mod("A"), ErrorCode::NotApproved);
    CHECK_EQ(th::read_file(env.mods() / "A/menu/a.tpf"), std::string("two"));
}

/// A mod of our list answers only to our list, also after we take it off: not to its author's page, and not to a list the player added.
TEST(a_list_the_player_added_cannot_speak_for_a_mod_of_ours) {
    Env env;
    MockHttp http;
    const std::string list = "https://list.invalid/index.json";
    const std::string v1 = zip_of({file("menu/a.tpf", "one")}), evil = zip_of({file("menu/a.tpf", "evil")});
    auto ours = [&](const std::string& authors, const std::string& mods) { http.routes[list] = {Route{200, R"({"schema":1,"authors":[)" + authors + R"(],"mods":[)" + mods + "]}"}}; };
    auto entry = [](const std::string& tag, const std::string& bytes) { return R"({"id":"a","name":"A","source":{"kind":"github","repo":"o/a","tag":")" + tag + R"(","sha256":")" + sha256_hex(bytes) + "\"}}"; };
    const std::string loose = R"({"id":"a","name":"A","source":{"kind":"github","repo":"o/a"}})";
    add_release(http, "o/a", "v1.0", {{"a.zip", v1}});
    use_index(env, index_json("[" + entry("v2.0", evil) + "]"));   // the player's own list, same id and project
    ManagerOptions o = opts_with(env, &http);
    o.official_catalog = list;
    auto mr = Manager::open(o);
    auto& m = *mr.value();
    auto content = [&] { return th::read_file(env.mods() / "A/menu/a.tpf"); };
    auto nothing_new = [&] {
        CHECK(!m.check_updates()->front().update_available);
        CHECK_ERR(m.update_mod("A"), ErrorCode::NotApproved);
        CHECK_EQ(content(), std::string("one"));
    };
    CatalogInstallRequest rq;
    rq.id = "a";
    rq.allow_unverified = true;
    // locked to a version, then dropped from ours
    ours("", entry("v1.0", v1));
    CHECK_OK(m.catalog_refresh(true));
    CHECK_OK(m.install_catalog(rq));
    CHECK(m.state()->mods["A"].source.certified);
    add_release(http, "o/a", "v2.0", {{"a.zip", evil}});
    ours("", "");
    nothing_new();
    ours("", loose);   // still written there, but without a lock: not listed, and the id is not free either
    nothing_new();
    CHECK(!m.catalog_refresh(true)->find("a"));
    // an account of ours, trusted for its next releases, then taken off
    CHECK_OK(m.uninstall("A"));
    add_release(http, "o/a", "v1.0", {{"a.zip", v1}});
    ours("\"o\"", loose);
    CHECK_OK(m.catalog_refresh(true));
    CHECK_OK(m.install_catalog(rq));
    CHECK(m.state()->mods["A"].source.locked.empty());
    add_release(http, "o/a", "v2.0", {{"a.zip", evil}});
    CHECK(m.check_updates()->front().update_available);   // while it is trusted
    // a record of version 0.1.0 has no mark: the player's list still says nothing about it, and an update writes the mark
    const fs::path state_file = m.where().manager_dir / "state.json";
    std::string state = th::read_file(state_file);
    const size_t at = state.find("\"certified\"");
    CHECK(at != std::string::npos);
    const size_t end = state.find("true", at);
    state.replace(end, 4, "false");
    th::write_file(state_file, state);
    CHECK(!Manager::open(o).value()->state()->mods["A"].source.certified);
    {
        auto old = Manager::open(o);
        ours("\"o\"", "");   // our list has no such entry, the player's has
        CHECK_OK(old.value()->catalog_refresh(true));
        CHECK_OK(old.value()->update_mod("A"));   // from the account's own page, not the hash of the player's list
        CHECK(old.value()->state()->mods["A"].source.locked.empty());
        CHECK(old.value()->state()->mods["A"].source.certified);
        CHECK_EQ(content(), std::string("evil"));
        // putting it back downloads the same file or nothing
        fs::remove_all(old.value()->where().manager_dir / "cache" / "archives");
        add_release(http, "o/a", "v2.0", {{"a.zip", v1, false}});
        CHECK_ERR(old.value()->reinstall("A"), ErrorCode::NotApproved);
        CHECK_EQ(content(), std::string("evil"));
        add_release(http, "o/a", "v2.0", {{"a.zip", evil}});
        CHECK_OK(old.value()->reinstall("A"));
        CHECK(old.value()->state()->mods["A"].source.locked.empty());
    }
    ours("", "");
    CHECK(!m.check_updates()->front().update_available);
    CHECK_ERR(m.update_mod("A"), ErrorCode::NotApproved);
}

TEST(a_version_lock_that_is_half_written_is_not_accepted) {
    const std::string sha(64, 'a');
    auto one = [&](const std::string& source, const std::string& more = "") { return parse_catalog_index(index_json("[{\"id\":\"a\",\"name\":\"A\",\"source\":{\"kind\":\"github\",\"repo\":\"o/a\"" + source + "}" + more + "}]"), "t"); };
    CHECK(one(",\"tag\":\"v1\",\"sha256\":\"" + sha + "\"")->entries.front().fully_locked());
    CHECK(!one(",\"tag\":\"v1\"")->entries.front().fully_locked());
    CHECK(one(",\"sha256\":\"" + sha + "\"")->entries.empty());
    CHECK(one(",\"tag\":\"v1\",\"sha256\":\"abc\"")->entries.empty());
    const std::string two = ",\"variants\":[{\"id\":\"x\",\"asset\":\"x.zip\",\"sha256\":\"" + sha + "\"},{\"id\":\"y\",\"asset\":\"y.zip\"}]";
    auto part = one(",\"tag\":\"v1\"", two);
    CHECK(!part->entries.front().fully_locked());   // every choice needs its own
    CHECK_EQ(part->entries.front().locked_sha256("x", ""), sha);
}

/// The list players read today: only our own account is listed by itself, and anybody else's mod is one version we checked.
TEST(our_published_list_locks_everybody_elses_mods) {
    const fs::path file = fs::path(DESMM_SOURCE_DIR) / "catalog" / "index.json";
    auto d = parse_catalog_index(th::read_file(file), "ours");
    CHECK_OK(d);
    CHECK(d->warnings.empty());
    CHECK_EQ(d->authors.size(), size_t(1));
    CHECK_EQ(d->authors.front(), std::string("StarKillerChief"));
    for (const CatalogEntry& e : d->entries)
        if (e.source.kind == "github" && e.source.repo.rfind("StarKillerChief/", 0) != 0) CHECK(e.fully_locked());
}

TEST(updating_replaces_the_mod_keeps_the_notes_and_makes_a_restore_point) {
    Env env;
    MockHttp http;
    add_release(http, "o/a", "v1.0", {{"a.zip", zip_of({file("menu/a.tpf", "old")})}});
    use_index(env, index_json(R"([{"id":"a","name":"A","source":{"kind":"github","repo":"o/a","asset":"a.zip"}}])"));
    auto mr = Manager::open(opts_with(env, &http));
    auto& m = *mr.value();
    CHECK_OK(m.catalog_refresh(false));
    CatalogInstallRequest rq;
    rq.id = "a";
    CHECK_OK(m.install_catalog(rq));
    MetaPatch p;
    p.note = "my note";
    p.color = "#5e7d3b";
    CHECK_OK(m.set_meta("A", p));
    CHECK_OK(m.set_enabled("A", false));
    add_release(http, "o/a", "v2.0", {{"a.zip", zip_of({file("menu/a.tpf", "new")})}});
    auto before = m.restore_points()->size();
    CHECK_OK(m.update_mod("A"));
    CHECK_EQ(th::read_file(env.mods() / "A/menu/a.tpf"), std::string("new"));
    auto st = m.state();
    CHECK_EQ(st->mods["A"].version, std::string("v2.0"));
    CHECK_EQ(st->mods["A"].note, std::string("my note"));
    CHECK_EQ(st->mods["A"].color, std::string("#5e7d3b"));
    CHECK_EQ(st->mods["A"].source.catalog, std::string("a"));
    CHECK(!m.order()->file[0].on);                                       // still off: an update never turns a mod on
    CHECK_EQ(m.restore_points()->size(), before + 1);
    // the author renamed the file with the version: the only .zip is used
    add_release(http, "o/a", "v3.0", {{"a-3.0.zip", zip_of({file("menu/a.tpf", "v3")})}});
    CHECK_OK(m.update_mod("A"));
    CHECK_EQ(th::read_file(env.mods() / "A/menu/a.tpf"), std::string("v3"));
    // a mod from a file cannot be updated, and says so
    th::write_zip(env.root / "hand.zip", {file("menu/h.tpf", "h")});
    InstallRequest ir;
    ir.archive = env.root / "hand.zip";
    CHECK_OK(m.install_archive(ir));
    CHECK_ERR(m.update_mod("hand"), ErrorCode::Unsupported);
    // a digest-less update waits for the player's go-ahead
    add_release(http, "o/a", "v4.0", {{"a-4.0.zip", zip_of({file("menu/a.tpf", "v4")}), false}});
    CHECK_ERR(m.update_mod("A"), ErrorCode::HashRequired);
    CHECK_EQ(th::read_file(env.mods() / "A/menu/a.tpf"), std::string("v3"));      // untouched
    CHECK_OK(m.update_mod("A", true));
    CHECK_EQ(th::read_file(env.mods() / "A/menu/a.tpf"), std::string("v4"));
}

TEST(a_generated_mod_updates_with_the_same_font_choice) {
    Env env;
    MockHttp http;
    FakeTool tool;
    th::put(env.root.path(), "disc/PS3_GAME/USRDIR/font/x.bin");
    th::put(env.root.path(), "disc/PS3_GAME/USRDIR/msg/x.bin");
    add_release(http, kPtbrRepo, "v0.1.2", {{"PT-BR-Soulbrandt.zip", pack_zip()}});
    ManagerOptions o = env.options();
    o.http = &http;
    o.runner = &tool;
    o.locate.game_dir = path_to_utf8(env.root / "disc");
    auto mr = Manager::open(o);
    auto& m = *mr.value();
    CHECK_OK(m.catalog_refresh(false));
    CatalogInstallRequest rq;
    rq.id = "ptbr";
    rq.options["fonts"] = "original";
    CHECK_OK(m.install_catalog(rq));
    add_release(http, kPtbrRepo, "v0.2.0", {{"PT-BR-Soulbrandt.zip", zip_of({file("PT-BR/pack/tools/install_ptbr.py", "v2"), file("PT-BR/python/python.exe", "MZ2")})}});
    auto up = m.check_updates();
    CHECK_OK(up);
    CHECK_EQ(up->size(), size_t(1));
    CHECK(up.value()[0].update_available);
    CHECK_EQ(up.value()[0].source_kind, std::string("generated"));
    CHECK_OK(m.update_mod("Tradução PT-BR"));
    CHECK_EQ(tool.runs.size(), size_t(2));
    CHECK_EQ(th::read_file(ptbr(env, "font/na_english/dsfont24.tpf.dcx")), std::string("font original"));   // the choice was kept
    CHECK_EQ(m.state()->mods["Tradução PT-BR"].version, std::string("v0.2.0"));
}

// ------------------------------------------------------------------------------------------------------------ collections

TEST(sharing_my_game_and_opening_it_on_another_pc) {
    // PC 1: three mods, one of them from a file
    Collection shared;
    {
        Env env;
        MockHttp http;
        add_release(http, "o/a", "v1.0", {{"a.zip", zip_of({file("menu/a.tpf", "a")})}});
        add_release(http, "o/b", "v2.0", {{"b.zip", zip_of({file("menu/b.tpf", "b")})}});
        use_index(env, index_json(R"([{"id":"a","name":"A","source":{"kind":"github","repo":"o/a"}},{"id":"b","name":"B","source":{"kind":"github","repo":"o/b"}}])"));
        auto mr = Manager::open(opts_with(env, &http));
        auto& m = *mr.value();
        CHECK_OK(m.catalog_refresh(false));
        for (const char* id : {"a", "b"}) {
            CatalogInstallRequest rq;
            rq.id = id;
            CHECK_OK(m.install_catalog(rq));
        }
        th::write_zip(env.root / "My Hack.zip", {file("param/gameparam/p.bin", "x")});
        InstallRequest ir;
        ir.archive = env.root / "My Hack.zip";
        CHECK_OK(m.install_archive(ir));
        CHECK_OK(m.move("B", MoveSpec{MoveSpec::Kind::Top, 0}));
        CHECK_OK(m.set_enabled("B", false));
        auto c = m.export_collection("My game", "me");
        CHECK_OK(c);
        CHECK_EQ(c->items.size(), size_t(3));
        CHECK_EQ(c->items[0].name, std::string("B"));                  // load order
        CHECK_EQ(c->items[0].id, std::string("b"));
        CHECK(!c->items[0].on);
        CHECK_EQ(c->items[0].version, std::string("v2.0"));
        CHECK_EQ(c->items[0].homepage, std::string("https://github.com/o/b"));
        CHECK(c->items[2].id.empty());                                  // the mod from a file: by name
        const std::string code = collection_to_code(c.value());
        CHECK(!code.empty());
        shared = collection_from_code(code).value();
    }
    // PC 2: has "A" already (older), "My Hack" is nowhere
    Env env;
    MockHttp http;
    add_release(http, "o/a", "v1.0", {{"a.zip", zip_of({file("menu/a.tpf", "a")})}});
    add_release(http, "o/b", "v2.0", {{"b.zip", zip_of({file("menu/b.tpf", "b")})}});
    add_release(http, "o/b", "v3.0", {{"b.zip", zip_of({file("menu/b.tpf", "b3")})}});
    use_index(env, index_json(R"([{"id":"a","name":"A","source":{"kind":"github","repo":"o/a"}},{"id":"b","name":"B","source":{"kind":"github","repo":"o/b"}}])"));
    auto mr = Manager::open(opts_with(env, &http));
    auto& m = *mr.value();
    CHECK_OK(m.catalog_refresh(false));
    CatalogInstallRequest ra;
    ra.id = "a";
    CHECK_OK(m.install_catalog(ra));
    auto plan = m.plan_collection(shared);
    CHECK_OK(plan);
    CHECK_EQ(plan->items.size(), size_t(3));
    CHECK_EQ(plan->items[0].state, std::string("install"));            // B: to download
    CHECK_EQ(plan->items[1].state, std::string("present"));            // A
    CHECK_EQ(plan->items[2].state, std::string("unknown"));            // not in any catalog
    CHECK_EQ(plan->items[2].name, std::string("My Hack"));
    CHECK_EQ(plan->to_install, size_t(1));
    const size_t before = http.requests.size();
    std::vector<Progress> seen;
    OpContext ctx;
    ctx.on_progress = [&](const Progress& p) { seen.push_back(p); };
    auto r = m.install_collection(shared, false, ctx);
    CHECK_OK(r);
    CHECK_EQ(r->names.size(), size_t(1));
    CHECK_EQ(m.state()->mods["B"].version, std::string("v2.0"));       // the tested version, though v3.0 is out
    CHECK(http.requests.size() > before);
    double last = -1;
    for (auto& p : seen) {
        CHECK(p.percent >= last - 1e-9);
        last = p.percent;
    }
    CHECK(last >= 99.9);
    // the order and on/off of the collection: B first and off, A next and on
    auto ord = m.order();
    CHECK_EQ(ord->file.size(), size_t(2));
    CHECK_EQ(ord->file[0].name, std::string("B"));
    CHECK(!ord->file[0].on);
    CHECK_EQ(ord->file[1].name, std::string("A"));
    CHECK(ord->file[1].on);
    // opening it again changes nothing
    auto plan2 = m.plan_collection(shared);
    CHECK_EQ(plan2->to_install, size_t(0));
    CHECK_EQ(plan2->items[0].state, std::string("present"));
}

TEST(a_collection_keeps_the_places_of_mods_it_does_not_name) {
    Env env;
    MockHttp http;
    for (const char* id : {"a", "b"}) add_release(http, std::string("o/") + id, "v1", {{std::string(id) + ".zip", zip_of({file("menu/x.tpf", id)})}});
    use_index(env, index_json(R"([{"id":"a","name":"A","source":{"kind":"github","repo":"o/a"}},{"id":"b","name":"B","source":{"kind":"github","repo":"o/b"}}])"));
    auto mr = Manager::open(opts_with(env, &http));
    auto& m = *mr.value();
    CHECK_OK(m.catalog_refresh(false));
    for (const char* name : {"X", "Y"}) {
        th::write_zip(env.root / (std::string(name) + ".zip"), {file("menu/x.tpf", name)});
        InstallRequest ir;
        ir.archive = env.root / (std::string(name) + ".zip");
        ir.enable = true;
        CHECK_OK(m.install_archive(ir));
    }
    Collection c;
    c.name = "c";
    c.items = {{"b", "B", "", "", {}, "", true, ""}, {"a", "A", "", "", {}, "", true, ""}};
    CHECK_OK(m.install_collection(c));
    auto ord = m.order();
    // X, Y stay first and in order; the collection's two follow in the collection's order
    CHECK_EQ(ord->file[0].name, std::string("X"));
    CHECK_EQ(ord->file[1].name, std::string("Y"));
    CHECK_EQ(ord->file[2].name, std::string("B"));
    CHECK_EQ(ord->file[3].name, std::string("A"));
}

// ------------------------------------------------------------------------------------- security review, M4: what gets run

TEST(secreview_m4_a_generated_pack_is_never_run_unverified) {
    Env env;
    MockHttp http;
    FakeTool tool;
    th::put(env.root.path(), "disc/PS3_GAME/USRDIR/font/x.bin");
    th::put(env.root.path(), "disc/PS3_GAME/USRDIR/msg/x.bin");
    add_release(http, kPtbrRepo, "v0.1.2", {{"PT-BR-Soulbrandt.zip", pack_zip(), false}});   // GitHub gives no digest
    ManagerOptions o = env.options();
    o.http = &http;
    o.runner = &tool;
    o.locate.game_dir = path_to_utf8(env.root / "disc");
    auto mr = Manager::open(o);
    auto& m = *mr.value();
    CHECK_OK(m.catalog_refresh(false));
    CatalogInstallRequest rq;
    rq.id = "ptbr";
    rq.allow_unverified = true;
    auto r = m.install_catalog(rq);
    CHECK_ERR(r, ErrorCode::GeneratorFailed);
    CHECK(tool.runs.empty());
}

TEST(secreview_m4_the_pack_is_unpacked_afresh_before_it_is_run) {
    Env env;
    MockHttp http;
    FakeTool tool;
    th::put(env.root.path(), "disc/PS3_GAME/USRDIR/font/x.bin");
    th::put(env.root.path(), "disc/PS3_GAME/USRDIR/msg/x.bin");
    add_release(http, kPtbrRepo, "v0.1.2", {{"PT-BR-Soulbrandt.zip", pack_zip()}});
    ManagerOptions o = env.options();
    o.http = &http;
    o.runner = &tool;
    o.locate.game_dir = path_to_utf8(env.root / "disc");
    auto mr = Manager::open(o);
    auto& m = *mr.value();
    CHECK_OK(m.catalog_refresh(false));
    CatalogInstallRequest rq;
    rq.id = "ptbr";
    CHECK_OK(m.install_catalog(rq));
    const fs::path exe = tool.runs.at(0).exe, script_dir = tool.runs.at(0).cwd;
    const std::string original = th::read_file(exe);
    th::write_file(exe, "changed on disk");
    th::write_file(script_dir / "planted.py", "planted");
    rq.replace = true;
    CHECK_OK(m.install_catalog(rq));
    CHECK_EQ(th::read_file(exe), original);
    CHECK(!fs::exists(script_dir / "planted.py"));
}

TEST(secreview_m4_only_the_built_in_catalog_may_list_a_generated_entry) {
    th::TempDir t;
    th::write_file(t / "index.json", index_json(R"([{"id":"mine","name":"Mine","source":{"kind":"generated","generator":"ptbr","repo":"StarKillerChief/demons-souls-pt-br","asset":"PT-BR-Soulbrandt.zip"}},
        {"id":"plain","name":"Plain","source":{"kind":"github","repo":"o/r"}}])"));
    CatalogLoadOptions o;
    o.cache_dir = t / "cache";
    o.sources.push_back({path_to_utf8(t / "index.json"), true});
    const CatalogData d = load_catalogs(o);
    CHECK(d.find("plain") != nullptr);
    CHECK(d.find("mine") == nullptr);
    CHECK(d.find("ptbr") != nullptr);
    CHECK(std::any_of(d.warnings.begin(), d.warnings.end(), [](const std::string& w) { return w.find("mine") != std::string::npos; }));
}

TEST(an_endless_page_is_read_in_a_moment) {
    std::string amps = "<p>", cells = "<table><tr>", gaps = "<ul><li>", line = "<p>";
    for (int i = 0; i < 100000; ++i) cells += "<td></td>", amps += "&amp;", gaps += "      <p>", line += "word<br>";
    const auto start = std::chrono::steady_clock::now();
    CHECK(readme_text(cells).empty());
    readme_text(gaps);
    readme_text(amps);
    readme_text(amps + amps + amps + amps + amps);
    CHECK(readme_text(line).size() < 2700);
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(5));
    CHECK_EQ(readme_text("<table><tr><td>a</td><td>b</td></tr></table>"), std::string("a \xC2\xB7 b"));
}

TEST(the_movie_subtitles_go_in_by_themselves_once_the_game_is_closed) {
    Env env;
    MockHttp http;
    FakeTool tool;
    th::put(env.root.path(), "disc/PS3_GAME/USRDIR/font/x.bin");
    th::put(env.root.path(), "disc/PS3_GAME/USRDIR/msg/x.bin");
    th::put(env.root.path(), "prog/Soulbrandt.exe", "MZ");
    const fs::path dll = env.root.path() / "prog" / "avcodec-62.dll";
    th::write_file(dll, "the game's own");
    add_release(http, kPtbrRepo, "v0.1.8", {{"PT-BR-Soulbrandt.zip", zip_of({file("PT-BR/pack/tools/install_ptbr.py", "x"), file("PT-BR/pack/tools/ptbr_soulbrandt.py", "x"),
                                                                             file("PT-BR/pack/tools/movie_subs/avcodec-62.dll", "ours"), file("PT-BR/python/python.exe", "MZ stand-in")})}});
    bool open = true;
    ManagerOptions o = env.options();
    o.http = &http;
    o.runner = &tool;
    o.game_running = [&] { return open; };
    o.locate.game_dir = path_to_utf8(env.root / "disc");
    o.locate.program_dir = path_to_utf8(env.root / "prog");
    auto mr = Manager::open(o);
    CHECK_OK(mr);
    auto& m = *mr.value();
    CHECK(!m.complete_movie_subtitles());   // no translation: nothing to do
    open = false;
    CHECK_OK(m.catalog_refresh(false));
    CatalogInstallRequest rq;
    rq.id = "ptbr";
    CHECK_OK(m.install_catalog(rq));
    open = true;
    const size_t before = tool.runs.size();
    CHECK(!m.complete_movie_subtitles() && tool.runs.size() == before);   // the game is open: later
    open = false;
    CHECK(m.complete_movie_subtitles() && tool.runs.size() == before + 1);
    CHECK(std::find(tool.runs.back().args.begin(), tool.runs.back().args.end(), "legendas") != tool.runs.back().args.end());
    CHECK(!m.complete_movie_subtitles() && tool.runs.size() == before + 1);   // the same state is not tried again and again
    th::write_file(dll, "ours");
    th::put(env.root.path(), "prog/movie_subs/ptbr-mod.txt", "x");
    CHECK(!m.complete_movie_subtitles() && tool.runs.size() == before + 1);   // in place
    th::write_file(dll, "a newer one of the game's");   // an update of Soulbrandt put its own back
    CHECK(m.complete_movie_subtitles() && tool.runs.size() == before + 2);
}
