// SPDX-License-Identifier: MIT
#include "desmm/manager_json.hpp"

#include "desmm/util.hpp"

namespace desmm {
namespace {

Json strings(const std::vector<std::string>& v) {
    Json a = Json::array_();
    for (const std::string& s : v) a.push(s);
    return a;
}

Json order_json(const std::vector<OrderEntry>& v) {
    Json a = Json::array_();
    for (const OrderEntry& e : v) {
        Json j = Json::object_();
        j.set("name", e.name);
        j.set("on", e.on);
        a.push(std::move(j));
    }
    return a;
}

Json variant_json(const ArchiveVariant& v) {
    Json j = Json::object_();
    j.set("index", v.index);
    j.set("path", v.path);
    j.set("label", v.label);
    j.set("files", v.files);
    j.set("bytes", v.bytes);
    j.set("kind", kind_word(v.kind));
    j.set("online", v.kind == Kind::Look);
    return j;
}

Json mod_info_json(const ModInfo& m) {
    Json j = Json::object_();
    j.set("name", m.name);
    j.set("folder", path_to_utf8(m.folder));
    j.set("root", m.root_rel);
    j.set("enabled", m.enabled);
    j.set("usable", m.usable());
    j.set("kind", kind_word(m.kind));
    j.set("kind_label", kind_label(m.kind));
    j.set("online", m.kind == Kind::Look);
    Json p = Json::object_();
    p.set("code", problem_code(m.problem));
    p.set("label", problem_label(m.problem));
    p.set("reason", m.reason);
    p.set("advice", problem_advice(m.problem));
    j.set("problem", std::move(p));
    j.set("files", m.files);
    j.set("unused_files", m.unused_files);
    j.set("areas", strings(m.areas));
    j.set("gameplay_samples", strings(m.gameplay_samples));
    j.set("unused_samples", strings(m.unused_samples));
    j.set("locked_samples", strings(m.locked_samples));
    j.set("variants", strings(m.variants));
    Json mv = Json::array_();
    for (const Move& mo : m.moves) {
        Json x = Json::object_();
        x.set("from", mo.from);
        x.set("to", mo.to);
        mv.push(std::move(x));
    }
    j.set("moves", std::move(mv));
    return j;
}

}  // namespace

Json to_json(const Diagnostic& d) {
    Json j = Json::object_();
    j.set("code", code_name(d.code));
    j.set("code_number", int(d.code));
    j.set("subject", d.subject);
    j.set("message", d.message);
    j.set("hint", d.hint);
    j.set("related", strings(d.related));
    return j;
}

Json to_json(const Locations& l, bool running, bool pending) {
    Json j = Json::object_();
    Json prog = Json::object_();
    prog.set("found", l.program_found);
    prog.set("how", l.program_how);
    prog.set("dir", path_to_utf8(l.program_dir));
    prog.set("exe", path_to_utf8(l.exe_path));
    prog.set("exe_name", l.exe_name);
    prog.set("portable", l.portable);
    prog.set("version", l.version);
    prog.set("version_how", l.version_how);
    prog.set("version_known", l.version_known);
    prog.set("mods_supported", l.mods_supported);
    prog.set("running", running);
    j.set("soulbrandt", std::move(prog));
    j.set("data_dir", path_to_utf8(l.data_dir));
    j.set("mods_dir", path_to_utf8(l.mods_dir));
    j.set("mods_dir_overridden", l.mods_dir_overridden);
    j.set("manager_dir", path_to_utf8(l.manager_dir));
    j.set("game_usrdir", path_to_utf8(l.game_usrdir));
    j.set("game_how", l.game_how);
    j.set("pending_order", pending);
    return j;
}

Json to_json(const ModMeta& m) {
    Json j = Json::object_();
    Json s = Json::object_();
    s.set("kind", m.source.kind);
    s.set("url", m.source.url);
    s.set("repo", m.source.repo);
    s.set("tag", m.source.tag);
    s.set("asset", m.source.asset);
    s.set("nexus_mod_id", m.source.nexus_mod_id);
    s.set("nexus_file_id", m.source.nexus_file_id);
    s.set("catalog", m.source.catalog);
    s.set("variant_id", m.source.variant_id);
    s.set("extra", m.source.extra);
    s.set("options", m.source.options);
    j.set("source", std::move(s));
    j.set("version", m.version);
    j.set("note", m.note);
    j.set("color", m.color);
    j.set("group", m.group);
    j.set("ignored_update_version", m.ignored_update_version);
    j.set("installed_at", m.installed_at);
    j.set("archive_sha256", m.archive_sha256);
    j.set("variant", m.variant);
    Json vs = Json::array_();
    for (const VariantRecord& v : m.variants) {
        Json x = Json::object_();
        x.set("index", v.index);
        x.set("path", v.path);
        x.set("label", v.label);
        vs.push(std::move(x));
    }
    j.set("variants", std::move(vs));
    return j;
}

Json to_json(const ModView& v) {
    Json j = mod_info_json(v.info);
    j.set("position", v.position);
    j.set("file_enabled", v.file_enabled);
    j.set("queued", v.queued);
    j.set("adopted", v.adopted);
    j.set("meta", to_json(v.meta));
    return j;
}

Json to_json(const std::vector<ModView>& v) {
    Json a = Json::array_();
    for (const ModView& m : v) a.push(to_json(m));
    return a;
}

Json to_json(const OrderView& v) {
    Json j = Json::object_();
    j.set("file", order_json(v.file));
    if (v.pending) j.set("pending", order_json(*v.pending));
    else j.set("pending", Json::null());
    j.set("effective", order_json(v.effective));
    j.set("dropped", strings(v.dropped));
    j.set("duplicates", strings(v.duplicates));
    return j;
}

Json to_json(const ConflictIndex& c) {
    Json j = Json::object_();
    Json files = Json::array_();
    for (const FileConflict& f : c.files) {
        Json x = Json::object_();
        x.set("path", f.path);
        x.set("providers", strings(f.providers));
        x.set("winner", f.winner);
        files.push(std::move(x));
    }
    j.set("files", std::move(files));
    Json mods = Json::array_();
    for (const ModConflicts& m : c.mods) {
        Json x = Json::object_();
        x.set("name", m.name);
        x.set("provided", m.provided);
        x.set("wins", strings(m.wins));
        Json loses = Json::array_();
        for (const LostFile& l : m.loses) {
            Json y = Json::object_();
            y.set("path", l.path);
            y.set("winner", l.winner);
            loses.push(std::move(y));
        }
        x.set("loses", std::move(loses));
        mods.push(std::move(x));
    }
    j.set("mods", std::move(mods));
    return j;
}

Json to_json(const ArchiveAnalysis& a) {
    Json j = Json::object_();
    j.set("archive", a.archive);
    j.set("suggested_name", a.suggested_name);
    Json vs = Json::array_();
    for (const ArchiveVariant& v : a.variants) vs.push(variant_json(v));
    j.set("variants", std::move(vs));
    j.set("needs_choice", a.needs_choice);
    j.set("loose", a.loose);
    j.set("files", a.files);
    j.set("bytes", a.bytes);
    return j;
}

Json to_json(const InstallOutcome& o) {
    Json j = Json::object_();
    j.set("status", o.status == InstallOutcome::Status::Installed ? "installed" : "needs_variant");
    j.set("name", o.name);
    j.set("replaced", o.replaced);
    j.set("enabled", o.enabled);
    j.set("order_queued", o.order_queued);
    j.set("restore_id", o.restore_id);
    if (o.status == InstallOutcome::Status::Installed) j.set("mod", mod_info_json(o.info));
    j.set("analysis", to_json(o.analysis));
    return j;
}

Json to_json(const RestorePoint& p) {
    Json j = Json::object_();
    j.set("id", p.id);
    j.set("label", p.label);
    j.set("reason", p.reason);
    j.set("created", p.created);
    j.set("created_unix", p.created_unix);
    j.set("load_order_present", p.load_order_present);
    Json fs_ = Json::array_();
    for (const TreeInfo& t : p.folders) {
        Json x = Json::object_();
        x.set("name", t.name);
        x.set("tree_hash", t.tree_hash);
        x.set("files", t.files);
        x.set("bytes", t.bytes);
        fs_.push(std::move(x));
    }
    j.set("folders", std::move(fs_));
    Json d = Json::array_();
    for (const Displaced& x : p.displaced) {
        Json e = Json::object_();
        e.set("name", x.name);
        e.set("kind", x.kind);
        e.set("location", x.location);
        e.set("path", x.path);
        e.set("tree_hash", x.tree_hash);
        d.push(std::move(e));
    }
    j.set("displaced", std::move(d));
    return j;
}

Json to_json(const std::vector<RestorePoint>& v) {
    Json a = Json::array_();
    for (const RestorePoint& p : v) a.push(to_json(p));
    return a;
}

Json to_json(const RestoreReport& r) {
    Json j = Json::object_();
    j.set("restored_id", r.restored_id);
    j.set("undo_id", r.undo_id);
    j.set("kept", strings(r.kept));
    j.set("restored", strings(r.restored));
    j.set("set_aside", strings(r.set_aside));
    return j;
}

Json to_json(const CheckReport& r) {
    Json j = Json::object_();
    j.set("ok", r.ok());
    Json a = Json::array_();
    for (const CheckIssue& i : r.issues) {
        Json x = Json::object_();
        x.set("severity", i.severity);
        x.set("code", i.code);
        x.set("subject", i.subject);
        x.set("message", i.message);
        a.push(std::move(x));
    }
    j.set("issues", std::move(a));
    j.set("errors", r.count("error"));
    j.set("warnings", r.count("warning"));
    return j;
}

Json to_json(const PendingReport& r) {
    Json j = Json::object_();
    j.set("had_pending", r.had_pending);
    j.set("applied", r.applied);
    j.set("entries", r.entries);
    return j;
}

Json to_json(const ManagerState& s) {
    Json j = Json::object_();
    j.set("schema", s.schema);
    Json mods = Json::object_();
    for (const auto& [n, m] : s.mods) mods.set(n, to_json(m));
    j.set("mods", std::move(mods));
    if (s.pending_order) j.set("pending_order", order_json(*s.pending_order));
    return j;
}

}  // namespace desmm
