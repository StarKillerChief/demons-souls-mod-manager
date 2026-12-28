// SPDX-License-Identifier: MIT
#include "ui/catalog_rows.hpp"

#include "desmm/collection.hpp"
#include "desmm/nexus.hpp"
#include "desmm/sha256.hpp"

namespace desmm::ui {

namespace {

uint32_t swatch_of(const std::string& name) {
    uint32_t h = 2166136261u;
    for (unsigned char c : name) h = (h ^ c) * 16777619u;
    return 0x1a1a1a + (h & 0x3f3f3f);
}

std::string no_tabs(std::string s) {
    for (char& c : s)
        if (c == '\t') c = ' ';
    return s;
}

}  // namespace

// A text in two languages travels as "pt-BR text<TAB>English text" (one text when both are the same), so the window
// can pick one without the Backend knowing the UI language.
std::string both_languages(const LText& t) {
    const std::string pt = no_tabs(t.get("pt-BR")), en = no_tabs(t.get("en"));
    if (pt.empty()) return en;
    return pt == en ? pt : pt + "\t" + en;
}

CatalogRow catalog_row_of(const CatalogEntry& e, const CatalogData& d) {
    CatalogRow r;
    r.id = e.id;
    r.certified = e.certified;
    r.name = e.name;
    r.author = e.author;
    r.description = both_languages(e.description);
    r.changelog = both_languages(e.changelog);
    r.badge = both_languages(e.badge);
    r.category = e.category;
    r.homepage = e.homepage;
    // the page shown is the one the files come from, whatever the list says; the author's name too, unless the list is ours
    if ((e.source.kind == "github" || e.source.kind == "generated") && !e.source.repo.empty()) {
        r.homepage = "https://github.com/" + e.source.repo;
        if (!e.certified) r.author = e.source.repo.substr(0, e.source.repo.find('/'));
    } else if (e.source.kind == "nexus" && e.source.mod_id > 0) {
        r.homepage = nexus_mod_page(e.source.mod_id);
    }
    r.thumb_url = e.thumbnail;   // a catalog may point at a picture on Nexus's servers
    r.version = e.version;
    if (e.fully_locked()) r.version = e.source.tag.size() > 1 && (e.source.tag[0] == 'v' || e.source.tag[0] == 'V') && e.source.tag[1] >= '0' && e.source.tag[1] <= '9' ? e.source.tag.substr(1) : e.source.tag;
    r.updated = e.updated;
    r.created = e.created;
    r.kind = e.source.kind;
    r.source = e.source.kind == "nexus" ? "Nexus" : e.source.kind == "none" ? "Página" : e.source.kind == "generated" ? "Incluído" : "GitHub";
    r.online = e.online;
    r.size = e.size;
    r.downloads = e.downloads;
    r.hidden = e.hidden;
    r.soon = e.soon;
    r.installable = e.installable();
    r.generated = e.source.kind == "generated";
    r.same_as_nexus = e.same_as_nexus;
    r.requires_ids = e.requires_;
    for (const auto& id : e.requires_) {
        const CatalogEntry* x = d.find(id);
        r.requires_names.push_back(x ? x->name : id);
    }
    for (const auto& v : e.variants) {
        CatalogVariantRow vr;
        vr.id = v.id;
        vr.label = both_languages(v.label);
        vr.description = both_languages(v.description);
        vr.size = v.size;
        vr.recommended = v.recommended;
        vr.optional = v.optional;
        r.variants.push_back(std::move(vr));
    }
    if (r.generated)
        if (const GeneratorDef* g = find_generator(e.source.generator))
            for (const auto& o : g->options) r.gen_options.push_back({o.id, o.choices, o.default_choice});
    r.folder_name = e.folder_name();
    r.swatch = swatch_of(e.name);
    return r;
}

CollectionRow collection_row_of(const Collection& c, const CatalogData& d) {
    CollectionRow r;
    r.id = c.id;
    r.name = c.name;
    r.author = c.author;
    r.description = both_languages(c.description);
    for (const auto& it : c.items) {
        const CatalogEntry* e = it.id.empty() ? nullptr : d.find(it.id);
        r.items.push_back({it.id, e ? e->name : it.name, it.version, it.on});
    }
    r.text = collection_to_file_text(c);
    return r;
}

CatalogView catalog_view_of(const CatalogData& d) {
    CatalogView v;
    for (const auto& e : d.entries) v.rows.push_back(catalog_row_of(e, d));
    for (const auto& c : d.collections) v.collections.push_back(collection_row_of(c, d));
    for (const auto& s : d.sources) v.sources.push_back({s.url, s.ok, s.stale, s.entries, s.error});
    v.warnings = d.warnings;
    return v;
}

std::string collection_key(const Collection& c) { return sha256_hex(collection_to_file_text(c)); }

std::vector<std::string> collection_keys(const ShareResult& made) {
    std::vector<std::string> keys;
    for (const std::string& text : {made.code, made.file_text})
        if (const auto c = collection_from_any(text); !text.empty() && c.ok()) keys.push_back(collection_key(c.value()));
    return keys;
}

}  // namespace desmm::ui
