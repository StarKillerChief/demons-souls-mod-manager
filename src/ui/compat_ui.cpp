// SPDX-License-Identifier: MIT
#include "ui/compat_ui.hpp"

#include <unordered_map>

namespace desmm::ui {

namespace {

// the row's own text; the analysis wants the description in one string, the catalog keeps "pt<TAB>en" pairs
std::string en_of(const std::string& both) {
    const size_t tab = both.find('\t');
    return tab == std::string::npos ? both : both.substr(tab + 1);
}

desmm::CompatMeta meta_of(const CatalogRow& r, const CatalogVariantRow* only) {
    desmm::CompatMeta m;
    m.name = r.name;
    m.summary = en_of(r.description);
    m.description = r.details;
    m.category = r.category;
    if (only) {
        if (!only->file_name.empty()) m.file_names.push_back(only->file_name);
        else if (!only->label.empty()) m.file_names.push_back(en_of(only->label));
        for (const auto& v : r.variants)
            if (v.id != only->id && !v.file_name.empty()) m.other_files.push_back(v.file_name);
    } else {
        for (const auto& v : r.variants) {
            if (!v.file_name.empty()) m.file_names.push_back(v.file_name);
            else if (!v.label.empty()) m.file_names.push_back(en_of(v.label));
        }
    }
    return m;
}

}  // namespace

CompatInfo compat_info_of(const desmm::CompatReport& rep) {
    CompatInfo c;
    c.analysed = true;
    c.needs_program = rep.needs_external_program;
    c.ps5 = rep.ps5;
    c.ps5_maybe = rep.ps5_maybe;
    c.convertible = rep.convertible;
    c.blocks = rep.blocks_install();
    for (const desmm::CompatFinding& f : rep.findings) {
        CompatNote n;
        n.kind = f.code;
        n.action = desmm::compat_action_code(f.action);
        n.confidence = desmm::confidence_code(f.confidence);
        n.message_pt = f.message_pt;
        n.message_en = f.reason;
        n.button_pt = f.button_pt;
        n.needs_program = f.needs_external_program;
        c.notes.push_back(std::move(n));
    }
    return c;
}

namespace {

CompatInfo analyse_meta(const desmm::CompatMeta& m) {
    const desmm::CompatReport rep = desmm::analyze_compat_meta(m);
    CompatInfo c = compat_info_of(rep);
    // sure enough to stop before the download: a Block finding (a DeSPatcher mod is downloaded and looked at: the manager may build it)
    for (const desmm::CompatFinding& f : rep.findings)
        if (f.action == desmm::CompatAction::Block) c.pre_block = true;
    return c;
}

}  // namespace

// The Nexus mods the core converts inside Install (docs/compatibility.md section 11): Better Archstones, Storm Ruler Anywhere,
// Unisex Armor Simplified, Rusted Embers (its known release, section 14) and the keyboard icon templates.
bool adapts_on_install(int64_t id) { return id == 32 || id == 44 || id == 114 || id == 122 || id == 179; }

const CompatInfo& compat_of_row(const CatalogRow& row) {
    static const CompatInfo none;
    if (row.kind != "nexus" || adapts_on_install(row.nexus_mod_id)) return none;   // the catalog's own entries are made for Soulbrandt
    struct Entry { size_t key = 0; CompatInfo info; };
    static std::unordered_map<std::string, Entry> cache;
    const size_t key = row.details.size() * 131 + row.variants.size() * 17 + row.name.size() + (row.detail_loaded ? 1 : 0);
    auto it = cache.find(row.id);
    if (it != cache.end() && it->second.key == key) return it->second.info;
    Entry e;
    e.key = key;
    e.info = analyse_meta(meta_of(row, nullptr));
    return cache[row.id] = std::move(e), cache[row.id].info;
}

CompatInfo compat_of_file(const CatalogRow& row, const CatalogVariantRow& file) {
    if (adapts_on_install(row.nexus_mod_id)) return {};
    return analyse_meta(meta_of(row, &file));
}

std::string compat_note_text(const CompatNote& n, const std::string& lang) {
    if (lang.compare(0, 2, "pt") == 0 && !n.message_pt.empty()) return n.message_pt;
    return n.message_en.empty() ? n.message_pt : n.message_en;
}

std::string compat_headline(const CompatInfo& c, const std::string& lang) { return c.notes.empty() ? std::string() : compat_note_text(c.notes.front(), lang); }

}  // namespace desmm::ui
