// SPDX-License-Identifier: MIT
#include "desmm/state.hpp"

#include "desmm/json.hpp"
#include "desmm/util.hpp"

namespace fs = std::filesystem;

namespace desmm {
namespace {

Json source_json(const ModSource& s) {
    Json j = Json::object_();
    j.set("kind", s.kind);
    if (!s.url.empty()) j.set("url", s.url);
    if (!s.repo.empty()) j.set("repo", s.repo);
    if (!s.tag.empty()) j.set("tag", s.tag);
    if (!s.asset.empty()) j.set("asset", s.asset);
    if (s.nexus_mod_id) j.set("nexus_mod_id", s.nexus_mod_id);
    if (s.nexus_file_id) j.set("nexus_file_id", s.nexus_file_id);
    if (!s.catalog.empty()) j.set("catalog", s.catalog);
    if (!s.variant_id.empty()) j.set("variant_id", s.variant_id);
    if (!s.extra.empty()) j.set("extra", s.extra);
    if (!s.asset_pattern.empty()) j.set("asset_pattern", s.asset_pattern);
    if (!s.locked.empty()) j.set("locked", s.locked);
    if (s.certified) j.set("certified", true);
    if (!s.options.empty()) j.set("options", s.options);
    if (!s.arrived.empty()) j.set("arrived", s.arrived);
    return j;
}

ModSource source_from(const Json* j) {
    ModSource s;
    if (!j || !j->is_object()) return s;
    s.kind = j->str("kind", "unknown");
    s.url = j->str("url");
    s.repo = j->str("repo");
    s.tag = j->str("tag");
    s.asset = j->str("asset");
    s.nexus_mod_id = j->int_or("nexus_mod_id");
    s.nexus_file_id = j->int_or("nexus_file_id");
    s.catalog = j->str("catalog");
    s.variant_id = j->str("variant_id");
    s.extra = j->str("extra");
    s.asset_pattern = j->str("asset_pattern");
    s.locked = j->str("locked");
    s.certified = j->bool_or("certified");
    s.options = j->str("options");
    s.arrived = j->str("arrived");
    return s;
}

}  // namespace

std::string state_to_json(const ManagerState& st) {
    Json root = Json::object_();
    root.set("schema", st.schema);
    Json mods = Json::object_();
    for (const auto& [name, m] : st.mods) {
        Json j = Json::object_();
        j.set("source", source_json(m.source));
        j.set("version", m.version);
        j.set("note", m.note);
        j.set("color", m.color);
        j.set("group", m.group);
        j.set("ignored_update_version", m.ignored_update_version);
        if (m.adapted) j.set("adapted", true);
        if (!m.adapted_for.empty()) j.set("adapted_for", m.adapted_for);
        j.set("installed_at", m.installed_at);
        j.set("archive_sha256", m.archive_sha256);
        j.set("variant", m.variant);
        Json vs = Json::array_();
        for (const VariantRecord& v : m.variants) {
            Json vj = Json::object_();
            vj.set("index", v.index);
            vj.set("path", v.path);
            vj.set("label", v.label);
            vs.push(std::move(vj));
        }
        j.set("variants", std::move(vs));
        mods.set(name, std::move(j));
    }
    root.set("mods", std::move(mods));
    if (st.pending_order) {
        Json p = Json::array_();
        for (const OrderEntry& e : *st.pending_order) {
            Json ej = Json::object_();
            ej.set("name", e.name);
            ej.set("on", e.on);
            p.push(std::move(ej));
        }
        root.set("pending_order", std::move(p));
    }
    return root.dump(2) + "\n";
}

Result<ManagerState> state_from_json(const std::string& text) {
    auto parsed = Json::parse(text, 64u << 20);
    if (!parsed.ok() || !parsed->is_object())
        return make_error(ErrorCode::StateCorrupt, "state.json", "The manager's records file (state.json) could not be read.",
                          "It was left untouched. Move it aside and the manager starts fresh; your mods are not affected.");
    ManagerState st;
    st.schema = int(parsed->int_or("schema", 1));
    if (const Json* mods = parsed->get("mods"); mods && mods->is_object()) {
        for (const auto& [name, j] : mods->object) {
            if (!j.is_object()) continue;
            ModMeta m;
            m.source = source_from(j.get("source"));
            m.version = j.str("version");
            m.note = j.str("note");
            m.color = j.str("color");
            m.group = j.str("group");
            m.ignored_update_version = j.str("ignored_update_version");
            m.installed_at = j.str("installed_at");
            m.archive_sha256 = j.str("archive_sha256");
            m.variant = int(j.int_or("variant", -1));
            if (const Json* vs = j.get("variants"); vs && vs->is_array())
                for (const Json& v : vs->array) m.variants.push_back({int(v.int_or("index")), v.str("path"), v.str("label")});
            m.adapted = j.bool_or("adapted");
            m.adapted_for = j.str("adapted_for");
            st.mods[name] = std::move(m);
        }
    }
    if (const Json* p = parsed->get("pending_order"); p && p->is_array()) {
        std::vector<OrderEntry> order;
        for (const Json& e : p->array) order.push_back({e.str("name"), e.bool_or("on")});
        st.pending_order = std::move(order);
    }
    return st;
}

Result<ManagerState> load_state(const fs::path& file) {
    std::error_code ec;
    if (!fs::exists(file, ec)) return ManagerState{};
    auto text = read_text_file(file, 64u << 20);
    if (!text.ok()) return make_error(ErrorCode::StateCorrupt, "state.json", "The manager's records file (state.json) could not be read.", "Check that it is not in use.");
    return state_from_json(text.value());
}

Status save_state(const fs::path& file, const ManagerState& state) { return write_file_atomic(file, state_to_json(state)); }

}  // namespace desmm
