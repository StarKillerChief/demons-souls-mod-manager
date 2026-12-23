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
    j.set("unread_files", m.unread_files);
    Json unread = Json::array_();
    for (const UnreadGroup& g : m.unread) {
        Json x = Json::object_();
        x.set("code", g.code);
        x.set("reason", g.reason);
        x.set("reason_pt", g.reason_pt);
        x.set("count", g.count);
        x.set("samples", strings(g.samples));
        unread.push(std::move(x));
    }
    j.set("unread", std::move(unread));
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
    // Soulbrandt 0.2.2 (docs/143 4c, 4g, 8)
    j.set("program_file", m.program_file);
    j.set("program_patched", m.program_patched);
    j.set("program_problem", m.program_problem);
    j.set("patch_files", strings(m.patch_files));
    j.set("plugins", strings(m.plugins));
    j.set("features", strings(m.features));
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
    j.set("data_how", l.data_how);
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
    j.set("adapted", m.adapted);
    j.set("adapted_for", m.adapted_for);
    return j;
}

Json to_json(const ModView& v) {
    Json j = mod_info_json(v.info);
    j.set("position", v.position);
    j.set("file_enabled", v.file_enabled);
    j.set("queued", v.queued);
    j.set("from_profile", v.from_profile);
    j.set("adapted", v.adapted);
    j.set("adapted_for", v.adapted_for);
    j.set("outside_mods", v.outside_mods);
    j.set("adopted", v.adopted);
    j.set("meta", to_json(v.meta));
    return j;
}

Json to_json(const std::vector<ModView>& v) {
    Json a = Json::array_();
    for (const ModView& m : v) a.push(to_json(m));
    return a;
}

Json to_json(const Profile& p) {
    Json j = Json::object_();
    j.set("present", p.present);
    j.set("usable", p.usable);
    j.set("file", path_to_utf8(p.file));
    j.set("why_not", p.why_not);
    Json pk = Json::array_();
    for (const ProfilePackage& x : p.packages) {   // me3's load order: the one that loads later gives a file
        Json y = Json::object_();
        y.set("name", x.name);
        y.set("id", x.id);
        y.set("folder", path_to_utf8(x.folder));
        y.set("in_mods_folder", x.in_mods_dir);
        y.set("enabled", x.enabled);
        pk.push(std::move(y));
    }
    j.set("packages", std::move(pk));
    j.set("missing", strings(p.missing));
    Json nat = Json::array_();
    for (const ProfileNative& n : p.natives) {
        Json y = Json::object_();
        y.set("path", n.path);
        y.set("file_name", n.file_name);
        y.set("status", plugin_status_code(n.status));
        y.set("sha256", n.sha256);
        nat.push(std::move(y));
    }
    j.set("natives", std::move(nat));
    j.set("ignored_keys", strings(p.ignored_keys));
    return j;
}

Json to_json(const OrderView& v) {
    Json j = Json::object_();
    j.set("profile", to_json(v.profile));
    if (v.profile_effective) j.set("profile_effective", order_json(*v.profile_effective));
    else j.set("profile_effective", Json::null());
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
        x.set("merged", f.merged);
        files.push(std::move(x));
    }
    j.set("files", std::move(files));
    Json mods = Json::array_();
    for (const ModConflicts& m : c.mods) {
        Json x = Json::object_();
        x.set("name", m.name);
        x.set("provided", m.provided);
        x.set("merged", m.merged);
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

Json to_json(const CompatReport& r) {
    Json j = Json::object_();
    j.set("needs_external_program", r.needs_external_program);
    j.set("ps5", r.ps5);
    j.set("ps5_maybe", r.ps5_maybe);
    j.set("convertible", r.convertible);
    j.set("blocks_install", r.blocks_install());
    j.set("has_game_files", r.has_game_files);
    j.set("worst", compat_action_code(r.worst));
    j.set("headline_pt", r.headline_pt());
    Json fs = Json::array_();
    for (const CompatFinding& f : r.findings) {
        Json x = Json::object_();
        x.set("kind", f.code);
        x.set("action", compat_action_code(f.action));
        x.set("confidence", confidence_code(f.confidence));
        x.set("reason", f.reason);
        x.set("message_pt", f.message_pt);
        x.set("button_pt", f.button_pt);
        x.set("needs_external_program", f.needs_external_program);
        Json ev = Json::array_();
        for (const std::string& e : f.evidence) ev.push(Json::string_(e));
        x.set("evidence", std::move(ev));
        fs.push(std::move(x));
    }
    j.set("findings", std::move(fs));
    return j;
}

Json to_json(const ConvertOutcome& o) {
    Json j = Json::object_();
    Json a = Json::array_();
    for (size_t i = 0; i < o.built.size(); ++i) {
        Json x = Json::object_();
        if (i < o.installed.size()) {
            x.set("name", o.installed[i].name);
            x.set("enabled", o.installed[i].enabled);
        }
        x.set("variant", o.built[i].variant);
        x.set("folder", path_to_utf8(o.built[i].folder));
        Json files = Json::array_();
        for (const ConvertedFile& f : o.built[i].files) {
            Json y = Json::object_();
            y.set("path", f.rel);
            y.set("bytes", f.bytes);
            y.set("sha256", f.sha256);
            y.set("checked_against_author", f.checked_against_author);
            files.push(std::move(y));
        }
        x.set("files", std::move(files));
        a.push(std::move(x));
    }
    j.set("built", std::move(a));
    j.set("installed_count", o.installed.size());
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
    Json left = Json::array_();
    for (const LeftOut& l : a.left_out) {
        Json x = Json::object_();
        x.set("folder", l.folder);
        x.set("reason", l.reason);
        x.set("files", l.files);
        left.push(std::move(x));
    }
    j.set("left_out", std::move(left));
    j.set("files", a.files);
    j.set("bytes", a.bytes);
    j.set("compat", to_json(a.compat));
    return j;
}

Json to_json(const InstallOutcome& o) {
    Json j = Json::object_();
    j.set("status", o.status == InstallOutcome::Status::Installed ? "installed" : "needs_variant");
    j.set("name", o.name);
    j.set("replaced", o.replaced);
    j.set("enabled", o.enabled);
    j.set("profile_active", o.profile_active);
    j.set("order_queued", o.order_queued);
    j.set("restore_id", o.restore_id);
    if (o.status == InstallOutcome::Status::Installed) j.set("mod", mod_info_json(o.info));
    j.set("analysis", to_json(o.analysis));
    Json tool_warnings = Json::array_();
    for (const auto& w : o.warnings) tool_warnings.push(w);
    j.set("tool_warnings", std::move(tool_warnings));
    Json notes = Json::array_();
    for (const InstallNote& n : o.notes) {
        Json x = Json::object_();
        x.set("code", n.code);
        x.set("list", n.list);
        x.set("message", n.en);
        x.set("message_pt", n.pt);
        notes.push(std::move(x));
    }
    j.set("notes", std::move(notes));
    return j;
}

Json to_json(const LText& t) {
    Json j = Json::object_();
    for (const auto& p : t.by_lang) j.set(p.first, p.second);
    return j;
}

Json to_json(const CatalogEntry& e) {
    Json j = Json::object_();
    j.set("id", e.id);
    j.set("name", e.name);
    j.set("author", e.author);
    j.set("description", to_json(e.description));
    j.set("changelog", to_json(e.changelog));
    j.set("badge", to_json(e.badge));
    j.set("category", e.category);
    j.set("homepage", e.homepage);
    j.set("thumbnail", e.thumbnail);
    j.set("version", e.version);
    j.set("size", e.size);
    j.set("downloads", e.downloads);
    j.set("updated", e.updated);
    j.set("created", e.created);
    j.set("online", e.online);
    j.set("hidden", e.hidden);
    j.set("soon", e.soon);
    j.set("installable", e.installable());
    j.set("origin", e.origin);
    Json req = Json::array_();
    for (const auto& r : e.requires_) req.push(r);
    j.set("requires", std::move(req));
    Json s = Json::object_();
    s.set("kind", e.source.kind);
    s.set("repo", e.source.repo);
    s.set("asset", e.source.asset);
    s.set("generator", e.source.generator);
    s.set("game", e.source.game);
    s.set("mod_id", e.source.mod_id);
    Json files = Json::array_();
    for (int64_t f : e.source.file_ids) files.push(Json::integer_(f));
    s.set("file_ids", std::move(files));
    j.set("source", std::move(s));
    Json vs = Json::array_();
    for (const auto& v : e.variants) {
        Json x = Json::object_();
        x.set("id", v.id);
        x.set("label", to_json(v.label));
        x.set("description", to_json(v.description));
        x.set("asset", v.asset);
        x.set("file_id", v.file_id);
        x.set("size", v.size);
        x.set("recommended", v.recommended);
        x.set("optional", v.optional);
        vs.push(std::move(x));
    }
    j.set("variants", std::move(vs));
    return j;
}

Json to_json(const CatalogData& d) {
    Json j = Json::object_();
    Json es = Json::array_();
    for (const auto& e : d.entries) es.push(to_json(e));
    j.set("entries", std::move(es));
    Json cs = Json::array_();
    for (const auto& c : d.collections) cs.push(collection_to_json(c));
    j.set("collections", std::move(cs));
    Json ss = Json::array_();
    for (const auto& s : d.sources) {
        Json x = Json::object_();
        x.set("url", s.url);
        x.set("ok", s.ok);
        x.set("stale", s.stale);
        x.set("entries", uint64_t(s.entries));
        x.set("error", s.error);
        ss.push(std::move(x));
    }
    j.set("sources", std::move(ss));
    Json ws = Json::array_();
    for (const auto& w : d.warnings) ws.push(w);
    j.set("warnings", std::move(ws));
    return j;
}

Json to_json(const CatalogInstallOutcome& o) {
    Json j = Json::object_();
    j.set("status", o.status == CatalogInstallOutcome::Status::Installed ? "installed" : "needs_variant");
    Json names = Json::array_();
    for (const auto& n : o.names) names.push(n);
    j.set("names", std::move(names));
    Json skipped = Json::array_();
    for (const auto& n : o.skipped) skipped.push(n);
    j.set("skipped", std::move(skipped));
    Json notes = Json::array_();
    for (const auto& n : o.notes) notes.push(n);
    j.set("notes", std::move(notes));
    Json inst = Json::array_();
    for (const auto& i : o.installed) inst.push(to_json(i));
    j.set("installed", std::move(inst));
    if (o.status == CatalogInstallOutcome::Status::NeedsVariant) j.set("analysis", to_json(o.needs_variant));
    return j;
}

Json to_json(const UpdateInfo& u) {
    Json j = Json::object_();
    j.set("name", u.name);
    j.set("source_kind", u.source_kind);
    j.set("repo", u.repo);
    j.set("installed_version", u.installed_version);
    j.set("latest_version", u.latest_version);
    j.set("update_available", u.update_available);
    j.set("ignored", u.ignored);
    j.set("digest_missing", u.digest_missing);
    j.set("release_url", u.release_url);
    if (u.nexus_mod_id) {
        j.set("nexus_mod_id", u.nexus_mod_id);
        j.set("nexus_file_id", u.nexus_file_id);
    }
    j.set("notes", u.notes);
    j.set("error", u.error);
    return j;
}

Json to_json(const std::vector<UpdateInfo>& v) {
    Json a = Json::array_();
    for (const auto& u : v) a.push(to_json(u));
    Json j = Json::object_();
    j.set("updates", std::move(a));
    return j;
}

Json to_json(const std::vector<CatalogSourceCfg>& v) {
    Json a = Json::array_();
    for (const auto& s : v) {
        Json x = Json::object_();
        x.set("url", s.url);
        x.set("enabled", s.enabled);
        a.push(std::move(x));
    }
    Json j = Json::object_();
    j.set("sources", std::move(a));
    return j;
}

Json to_json(const CollectionPlan& p) {
    Json j = Json::object_();
    j.set("collection", collection_to_json(p.collection));
    j.set("to_install", uint64_t(p.to_install));
    Json items = Json::array_();
    for (const auto& i : p.items) {
        Json x = Json::object_();
        x.set("id", i.item.id);
        x.set("name", i.name);
        x.set("state", i.state);
        x.set("version", i.item.version);
        x.set("installed_version", i.installed_version);
        x.set("note", i.note);
        x.set("homepage", i.homepage);
        items.push(std::move(x));
    }
    j.set("items", std::move(items));
    return j;
}

Json collection_share_json(const Collection& c) {
    Json j = Json::object_();
    j.set("collection", collection_to_json(c));
    j.set("file", collection_to_file_text(c));
    j.set("code", collection_to_code(c));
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

Json to_json(const MergeReport& r) {
    Json j = Json::object_();
    j.set("disc_known", r.disc_known);
    j.set("merged_mod_present", r.merged_mod_present);
    j.set("merged_mod_on", r.merged_mod_on);
    j.set("up_to_date", r.up_to_date);
    j.set("notes", strings(r.notes));
    Json items = Json::array_();
    for (const MergeItem& i : r.items) {
        Json x = Json::object_();
        x.set("path", i.path);
        x.set("mods", strings(i.mods));
        Json given = Json::array_();
        for (const auto& g : i.given) given.push(strings(g));
        x.set("given", std::move(given));
        x.set("clashes", strings(i.clashes));
        x.set("needed", i.needed);
        x.set("combinable", i.combinable);
        x.set("why_not", i.why_not);
        items.push(std::move(x));
    }
    j.set("items", std::move(items));
    Json hidden = Json::array_();
    for (const HiddenContent& h : r.hidden) {
        Json x = Json::object_();
        x.set("winner", h.winner);
        x.set("loser", h.loser);
        x.set("paths", strings(h.paths));
        x.set("count", h.count);
        x.set("textures", strings(h.textures));
        x.set("combinable", h.combinable);
        x.set("message", h.message);
        x.set("message_pt", h.message_pt);
        hidden.push(std::move(x));
    }
    j.set("hidden", std::move(hidden));
    if (!r.pair.state.empty()) {
        Json p = Json::object_();
        p.set("state", r.pair.state);
        p.set("why", r.pair.why);
        p.set("archstones", r.pair.archstones);
        p.set("ruler", r.pair.ruler);
        p.set("files", strings(r.pair.files));
        j.set("pair", std::move(p));
    }
    return j;
}

Json to_json(const MergeOutcome& o) {
    Json j = Json::object_();
    j.set("action", o.action == MergeOutcome::Action::Built ? "built" : o.action == MergeOutcome::Action::Removed ? "removed" : "nothing");
    j.set("mod", o.mod);
    j.set("files", strings(o.files));
    j.set("report", to_json(o.report));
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
        x.set("message_pt", i.message_pt);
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
