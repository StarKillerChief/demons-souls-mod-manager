// SPDX-License-Identifier: MIT
#include "desmm/report_set.hpp"

#include <algorithm>

#include "desmm/util.hpp"

namespace desmm {

namespace {

constexpr size_t kRecent = 8;

std::vector<const CollectionItem*> on_items(const Collection& c) {
    std::vector<const CollectionItem*> v;
    for (const auto& i : c.items)
        if (i.on) v.push_back(&i);
    return v;
}

}  // namespace

bool looks_like_path(const std::string& name) {
    return name.find_first_of("\\/") != std::string::npos || (name.size() > 1 && name[1] == ':') || name.find("%USERPROFILE%") != std::string::npos;
}

bool same_mods_on(const Collection& a, const Collection& b) {
    const auto x = on_items(a), y = on_items(b);
    if (x.size() != y.size() || x.empty()) return false;
    for (size_t i = 0; i < x.size(); ++i) {
        const CollectionItem &p = *x[i], &q = *y[i];
        if (!p.id.empty() && !q.id.empty()) {
            if (p.id != q.id) return false;
        } else if (ascii_lower(p.name) != ascii_lower(q.name)) {
            return false;
        }
        if (!p.version.empty() && !q.version.empty() && p.version != q.version) return false;
        if (!p.variant.empty() && !q.variant.empty() && p.variant != q.variant) return false;
    }
    return true;
}

ReportSet make_report_set(Collection current, const std::vector<Collection>& saved) {
    ReportSet r;
    r.any = !current.items.empty();
    if (!r.any) return r;
    current.items.erase(std::remove_if(current.items.begin(), current.items.end(), [](const CollectionItem& i) { return looks_like_path(i.name); }), current.items.end());
    for (const auto& i : current.items) {
        if (!i.on) continue;
        ++r.on;
        if (i.id.empty()) r.from_file.push_back(i.name);
    }
    if (current.items.empty()) return r;
    const Collection* match = nullptr;
    for (const auto& s : saved)
        if (same_mods_on(s, current) && !looks_like_path(s.name)) {
            match = &s;
            break;
        }
    const Collection& use = match ? *match : current;
    if (match) r.collection = match->name;
    r.code = collection_to_code(use);
    r.file_text = collection_to_file_text(use);
    return r;
}

std::vector<Collection> read_recent_collections(const std::string& file) {
    std::vector<Collection> out;
    auto text = read_text_file(path_from_utf8(file), 4u << 20);
    if (!text.ok()) return out;
    auto j = Json::parse(text.value(), 4u << 20);
    if (!j.ok()) return out;
    const Json* list = j->get("recent");
    if (!list || !list->is_array()) return out;
    for (const Json& e : list->array)
        if (auto c = collection_from_json(e); c.ok()) out.push_back(std::move(c.value()));
    return out;
}

bool remember_recent_collection(const std::string& file, const std::string& collection_file_text) {
    auto c = collection_from_file_text(collection_file_text);
    if (!c.ok()) return false;
    std::vector<Collection> all = read_recent_collections(file);
    all.erase(std::remove_if(all.begin(), all.end(), [&](const Collection& o) { return o.name == c->name && same_mods_on(o, c.value()); }), all.end());
    all.insert(all.begin(), std::move(c.value()));
    if (all.size() > kRecent) all.resize(kRecent);
    Json list = Json::array_();
    for (const auto& e : all) list.push(collection_to_json(e));
    Json root = Json::object_();
    root.set("recent", std::move(list));
    return write_file_atomic(path_from_utf8(file), root.dump(2) + "\n").ok();
}

}  // namespace desmm
