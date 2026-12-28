// SPDX-License-Identifier: MIT
// The C ABI over desmm::Manager (include/desmm/desmm.h). No exception, and no C++ type, crosses it.
#include <atomic>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>

#include "desmm/desmm.h"
#include "desmm/json.hpp"
#include "desmm/manager.hpp"
#include "desmm/manager_json.hpp"
#include "desmm/recipes.hpp"
#include "desmm/util.hpp"

struct desmm_manager {
    std::unique_ptr<desmm::Manager> m;
};
struct desmm_cancel {
    std::atomic<bool> flag{false};
};

namespace {

using desmm::Json;

char* dup_string(const std::string& s) {
    char* p = static_cast<char*>(std::malloc(s.size() + 1));
    if (!p) return nullptr;
    std::memcpy(p, s.c_str(), s.size() + 1);
    return p;
}

int emit(char** out, const Json& j, int code = 0) {
    if (out) *out = dup_string(j.dump(0));
    return code;
}

int fail(char** out, const desmm::Diagnostic& d) {
    Json j = Json::object_();
    j.set("error", desmm::to_json(d));
    return emit(out, j, int(d.code));
}

int fail_msg(char** out, desmm::ErrorCode code, const std::string& message, const std::string& hint = {}) {
    return fail(out, desmm::make_error(code, "", message, hint));
}

template <class T>
int emit_result(char** out, const desmm::Result<T>& r) {
    if (!r.ok()) return fail(out, r.error());
    return emit(out, desmm::to_json(r.value()));
}

int emit_status(char** out, const desmm::Status& s) {
    if (!s.ok()) return fail(out, s.error());
    Json j = Json::object_();
    j.set("ok", true);
    return emit(out, j);
}

const char* s_or_empty(const char* s) { return s ? s : ""; }

desmm::OpContext make_ctx(desmm_progress_fn cb, void* user, const desmm_cancel* cancel) {
    desmm::OpContext ctx;
    if (cb) {
        ctx.on_progress = [cb, user](const desmm::Progress& p) { cb(p.step.c_str(), p.percent, p.done, p.total, p.item.c_str(), user); };
    }
    if (cancel) ctx.cancel = &cancel->flag;
    return ctx;
}

desmm::ModSource source_from(const Json* j) {
    desmm::ModSource s;
    if (!j || !j->is_object()) return s;
    s.kind = j->str("kind", "unknown");
    s.url = j->str("url");
    s.repo = j->str("repo");
    s.tag = j->str("tag");
    s.asset = j->str("asset");
    s.nexus_mod_id = j->int_or("nexus_mod_id");
    s.nexus_file_id = j->int_or("nexus_file_id");
    return s;
}

// Runs `body`, turning any exception into an INTERNAL error.
template <class F>
int guarded(char** out, F&& body) {
    try {
        return body();
    } catch (const std::exception& e) {
        return fail_msg(out, desmm::ErrorCode::Internal, std::string("An unexpected error happened: ") + e.what(), "Try again; if it keeps happening, send the log.");
    } catch (...) {
        return fail_msg(out, desmm::ErrorCode::Internal, "An unexpected error happened.", "Try again; if it keeps happening, send the log.");
    }
}

template <class F>
int with_manager(desmm_manager* h, char** out, F&& body) {
    if (out) *out = nullptr;
    if (!h || !h->m) return fail_msg(out, desmm::ErrorCode::InvalidArgument, "No manager was given.");
    return guarded(out, [&] { return body(*h->m); });
}

int install_result(char** out, const desmm::Result<desmm::InstallOutcome>& r) {
    if (!r.ok()) return fail(out, r.error());
    const int code = r->status == desmm::InstallOutcome::Status::NeedsVariant ? int(desmm::ErrorCode::VariantRequired) : 0;
    return emit(out, desmm::to_json(r.value()), code);
}

}  // namespace

extern "C" {

DESMM_API int desmm_abi_version(void) { return DESMM_ABI_VERSION; }
DESMM_API const char* desmm_version(void) { return DESMM_VERSION; }
DESMM_API void desmm_free(char* s) { std::free(s); }

DESMM_API desmm_cancel* desmm_cancel_create(void) { return new (std::nothrow) desmm_cancel(); }
DESMM_API void desmm_cancel_request(desmm_cancel* t) {
    if (t) t->flag.store(true);
}
DESMM_API void desmm_cancel_destroy(desmm_cancel* t) { delete t; }

DESMM_API int desmm_open(const char* options_json, desmm_manager** out_manager, char** out_json) {
    if (out_json) *out_json = nullptr;
    if (out_manager) *out_manager = nullptr;
    return guarded(out_json, [&]() -> int {
        if (!out_manager) return fail_msg(out_json, desmm::ErrorCode::InvalidArgument, "out_manager is required.");
        desmm::ManagerOptions opt;
        const std::string text = s_or_empty(options_json);
        if (!text.empty()) {
            auto j = Json::parse(text);
            if (!j.ok() || !j->is_object()) return fail_msg(out_json, desmm::ErrorCode::InvalidArgument, "The options are not a JSON object.");
            opt.locate.program_dir = j->str("program_dir");
            opt.locate.mods_dir = j->str("mods_dir");
            opt.locate.data_dir = j->str("data_dir");
            opt.locate.manager_dir = j->str("manager_dir");
            opt.locate.game_dir = j->str("game_dir");
            opt.locate.use_environment = j->bool_or("use_environment", true);
            opt.locate.probe_running_process = j->bool_or("probe_running_process", true);
            opt.locate.search_near_executable = j->bool_or("search_near_executable", true);
            if (std::string v = j->str("app_version"); !v.empty()) opt.app_version = v;
        }
        auto m = desmm::Manager::open(std::move(opt));
        if (!m.ok()) return fail(out_json, m.error());
        auto* h = new (std::nothrow) desmm_manager();
        if (!h) return fail_msg(out_json, desmm::ErrorCode::Internal, "Out of memory.");
        h->m = std::move(m.value());
        *out_manager = h;
        return emit(out_json, desmm::to_json(h->m->where(), h->m->game_running(), false));
    });
}

DESMM_API void desmm_close(desmm_manager* h) { delete h; }

DESMM_API int desmm_where(desmm_manager* h, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) {
        auto st = m.state();
        const bool pending = st.ok() && st->pending_order.has_value();
        return emit(out, desmm::to_json(m.where(), m.game_running(), pending));
    });
}

DESMM_API int desmm_list(desmm_manager* h, int collect_files, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) { return emit_result(out, m.list(collect_files != 0)); });
}
DESMM_API int desmm_order(desmm_manager* h, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) { return emit_result(out, m.order()); });
}
DESMM_API int desmm_set_enabled(desmm_manager* h, const char* name, int on, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) { return emit_status(out, m.set_enabled(s_or_empty(name), on != 0)); });
}
DESMM_API int desmm_move(desmm_manager* h, const char* name, int how, unsigned amount, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) {
        desmm::MoveSpec spec;
        switch (how) {
            case 0: spec.kind = desmm::MoveSpec::Kind::Up; break;
            case 1: spec.kind = desmm::MoveSpec::Kind::Down; break;
            case 2: spec.kind = desmm::MoveSpec::Kind::Top; break;
            case 3: spec.kind = desmm::MoveSpec::Kind::Bottom; break;
            case 4: spec.kind = desmm::MoveSpec::Kind::ToIndex; break;
            default: return fail_msg(out, desmm::ErrorCode::InvalidArgument, "Unknown way of moving a mod.");
        }
        spec.amount = amount;
        return emit_status(out, m.move(s_or_empty(name), spec));
    });
}
DESMM_API int desmm_set_order(desmm_manager* h, const char* order_json, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) {
        auto j = Json::parse(s_or_empty(order_json));
        if (!j.ok() || !j->is_array()) return fail_msg(out, desmm::ErrorCode::InvalidArgument, "The order must be a JSON array of {\"name\",\"on\"}.");
        std::vector<desmm::OrderEntry> order;
        for (const Json& e : j->array) order.push_back({e.str("name"), e.bool_or("on")});
        return emit_status(out, m.set_order(order));
    });
}
DESMM_API int desmm_apply_pending(desmm_manager* h, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) { return emit_result(out, m.apply_pending()); });
}
DESMM_API int desmm_conflicts(desmm_manager* h, int only_enabled, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) { return emit_result(out, m.conflicts(only_enabled != 0)); });
}

DESMM_API int desmm_analyze(desmm_manager* h, const char* archive_path, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) { return emit_result(out, m.analyze(desmm::path_from_utf8(s_or_empty(archive_path)))); });
}

DESMM_API int desmm_compat(desmm_manager* h, const char* path, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) { return emit_result(out, m.compat(desmm::path_from_utf8(s_or_empty(path)))); });
}

DESMM_API int desmm_convert(desmm_manager* h, const char* request_json, desmm_progress_fn cb, void* user, const desmm_cancel* cancel, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) {
        auto j = Json::parse(s_or_empty(request_json));
        if (!j.ok() || !j->is_object()) return fail_msg(out, desmm::ErrorCode::InvalidArgument, "The convert request is not a JSON object.");
        desmm::ConvertRequest rq;
        rq.package = desmm::path_from_utf8(j->str("package"));
        rq.variant = j->str("variant");
        rq.name = j->str("name");
        rq.enable = j->bool_or("enable");
        rq.replace = j->bool_or("replace");
        if (!j->str("out_dir").empty()) rq.out_dir = desmm::path_from_utf8(j->str("out_dir"));
        if (!j->str("game_usrdir").empty()) rq.game_usrdir = desmm::path_from_utf8(j->str("game_usrdir"));
        return emit_result(out, m.convert_mod(rq, make_ctx(cb, user, cancel)));
    });
}

DESMM_API int desmm_recipes(desmm_manager* h, char** out) {
    return with_manager(h, out, [&](desmm::Manager&) {
        Json list = Json::array_();
        for (const desmm::Recipe& r : desmm::recipes()) {
            Json j = Json::object_();
            j.set("id", r.id);
            j.set("name", r.name);
            j.set("name_pt", r.name_pt);
            j.set("summary", r.summary);
            j.set("summary_pt", r.summary_pt);
            j.set("credit", r.credit);
            j.set("credit_mod", int64_t(r.credit_mod));
            list.array.push_back(std::move(j));
        }
        return emit(out, list);
    });
}

DESMM_API int desmm_make_recipe(desmm_manager* h, const char* request_json, desmm_progress_fn cb, void* user, const desmm_cancel* cancel, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) {
        auto j = Json::parse(s_or_empty(request_json));
        if (!j.ok() || !j->is_object()) return fail_msg(out, desmm::ErrorCode::InvalidArgument, "The request is not a JSON object.");
        desmm::RecipeRequest rq;
        rq.id = j->str("id");
        rq.enable = j->bool_or("enable");
        rq.replace = j->bool_or("replace");
        if (!j->str("out_dir").empty()) rq.out_dir = desmm::path_from_utf8(j->str("out_dir"));
        return emit_result(out, m.make_recipe(rq, make_ctx(cb, user, cancel)));
    });
}

DESMM_API int desmm_install(desmm_manager* h, const char* request_json, desmm_progress_fn cb, void* user, const desmm_cancel* cancel, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) {
        auto j = Json::parse(s_or_empty(request_json));
        if (!j.ok() || !j->is_object()) return fail_msg(out, desmm::ErrorCode::InvalidArgument, "The install request is not a JSON object.");
        desmm::InstallRequest rq;
        rq.archive = desmm::path_from_utf8(j->str("archive"));
        rq.name = j->str("name");
        if (const Json* v = j->get("variant"); v && v->type == Json::Type::Number && v->is_integer) rq.variant = int(v->integer);
        rq.enable = j->bool_or("enable");
        rq.replace = j->bool_or("replace");
        rq.version = j->str("version");
        rq.allow_incompatible = j->bool_or("allow_incompatible");
        rq.source = source_from(j->get("source"));
        return install_result(out, m.install_archive(rq, make_ctx(cb, user, cancel)));
    });
}

DESMM_API int desmm_install_github(desmm_manager* h, const char* request_json, desmm_progress_fn cb, void* user, const desmm_cancel* cancel, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) {
        auto j = Json::parse(s_or_empty(request_json));
        if (!j.ok() || !j->is_object()) return fail_msg(out, desmm::ErrorCode::InvalidArgument, "The install request is not a JSON object.");
        desmm::GithubInstallRequest rq;
        rq.repo = j->str("repo");
        rq.tag = j->str("tag");
        rq.asset = j->str("asset");
        rq.name = j->str("name");
        if (const Json* v = j->get("variant"); v && v->type == Json::Type::Number && v->is_integer) rq.variant = int(v->integer);
        rq.enable = j->bool_or("enable", true);
        rq.replace = j->bool_or("replace");
        rq.allow_unverified = j->bool_or("allow_unverified");
        return install_result(out, m.install_github(rq, make_ctx(cb, user, cancel)));
    });
}

DESMM_API int desmm_switch_variant(desmm_manager* h, const char* name, int variant, desmm_progress_fn cb, void* user, const desmm_cancel* cancel, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) { return install_result(out, m.switch_variant(s_or_empty(name), variant, make_ctx(cb, user, cancel))); });
}
DESMM_API int desmm_reinstall(desmm_manager* h, const char* name, desmm_progress_fn cb, void* user, const desmm_cancel* cancel, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) { return install_result(out, m.reinstall(s_or_empty(name), make_ctx(cb, user, cancel))); });
}
DESMM_API int desmm_uninstall(desmm_manager* h, const char* name, desmm_progress_fn cb, void* user, const desmm_cancel* cancel, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) { return emit_status(out, m.uninstall(s_or_empty(name), make_ctx(cb, user, cancel))); });
}
DESMM_API int desmm_fix(desmm_manager* h, const char* name, desmm_progress_fn cb, void* user, const desmm_cancel* cancel, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) { return emit_status(out, m.fix(s_or_empty(name), make_ctx(cb, user, cancel))); });
}

DESMM_API int desmm_restore_list(desmm_manager* h, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) { return emit_result(out, m.restore_points()); });
}
DESMM_API int desmm_restore_create(desmm_manager* h, const char* label, desmm_progress_fn cb, void* user, const desmm_cancel* cancel, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) { return emit_result(out, m.create_restore_point(s_or_empty(label), make_ctx(cb, user, cancel))); });
}
DESMM_API int desmm_restore_apply(desmm_manager* h, const char* id, desmm_progress_fn cb, void* user, const desmm_cancel* cancel, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) { return emit_result(out, m.apply_restore_point(s_or_empty(id), make_ctx(cb, user, cancel))); });
}
DESMM_API int desmm_begin_bisection(desmm_manager* h, desmm_progress_fn cb, void* user, const desmm_cancel* cancel, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) { return emit_result(out, m.begin_bisection(make_ctx(cb, user, cancel))); });
}

DESMM_API int desmm_set_meta(desmm_manager* h, const char* name, const char* patch_json, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) {
        auto j = Json::parse(s_or_empty(patch_json));
        if (!j.ok() || !j->is_object()) return fail_msg(out, desmm::ErrorCode::InvalidArgument, "The patch is not a JSON object.");
        desmm::MetaPatch p;
        if (j->get("note")) p.note = j->str("note");
        if (j->get("color")) p.color = j->str("color");
        if (j->get("group")) p.group = j->str("group");
        if (j->get("ignored_update_version")) p.ignored_update_version = j->str("ignored_update_version");
        return emit_status(out, m.set_meta(s_or_empty(name), p));
    });
}
DESMM_API int desmm_state(desmm_manager* h, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) { return emit_result(out, m.state()); });
}
DESMM_API int desmm_merge_plan(desmm_manager* h, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) { return emit_result(out, m.merge_plan()); });
}
DESMM_API int desmm_merge_apply(desmm_manager* h, desmm_progress_fn cb, void* user, const desmm_cancel* cancel, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) { return emit_result(out, m.merge_apply(make_ctx(cb, user, cancel))); });
}
DESMM_API int desmm_check(desmm_manager* h, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) { return emit_result(out, m.check()); });
}
DESMM_API int desmm_housekeeping(desmm_manager* h, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) { return emit_status(out, m.housekeeping()); });
}

DESMM_API int desmm_catalog_sources(desmm_manager* h, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) { return emit_result(out, m.catalog_sources()); });
}
DESMM_API int desmm_catalog_set_sources(desmm_manager* h, const char* sources_json, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) {
        auto j = Json::parse(s_or_empty(sources_json));
        if (!j.ok() || !j->is_array()) return fail_msg(out, desmm::ErrorCode::InvalidArgument, "The sources must be a JSON array of {\"url\",\"enabled\"}.");
        std::vector<desmm::CatalogSourceCfg> v;
        for (const Json& e : j->array) v.push_back({e.str("url"), e.bool_or("enabled", true)});
        return emit_status(out, m.set_catalog_sources(v));
    });
}
DESMM_API int desmm_catalog_refresh(desmm_manager* h, int network, desmm_progress_fn cb, void* user, const desmm_cancel* cancel, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) { return emit_result(out, m.catalog_refresh(network != 0, make_ctx(cb, user, cancel))); });
}
DESMM_API int desmm_install_catalog(desmm_manager* h, const char* request_json, desmm_progress_fn cb, void* user, const desmm_cancel* cancel, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) {
        auto j = Json::parse(s_or_empty(request_json));
        if (!j.ok() || !j->is_object()) return fail_msg(out, desmm::ErrorCode::InvalidArgument, "The install request is not a JSON object.");
        desmm::CatalogInstallRequest rq;
        rq.id = j->str("id");
        rq.variant = j->str("variant");
        rq.tag = j->str("tag");
        if (const Json* x = j->get("extras"); x && x->is_array())
            for (const Json& v : x->array)
                if (v.is_string()) rq.extras.push_back(v.string);
        if (const Json* o = j->get("options"); o && o->is_object())
            for (const auto& [k, v] : o->object)
                if (v.is_string()) rq.options[k] = v.string;
        if (const Json* v = j->get("archive_variant"); v && v->type == Json::Type::Number && v->is_integer) rq.archive_variant = int(v->integer);
        rq.enable = j->bool_or("enable", true);
        rq.replace = j->bool_or("replace");
        rq.allow_unverified = j->bool_or("allow_unverified");
        rq.with_requirements = j->bool_or("with_requirements", true);
        auto r = m.install_catalog(rq, make_ctx(cb, user, cancel));
        if (!r.ok()) return fail(out, r.error());
        const int code = r->status == desmm::CatalogInstallOutcome::Status::NeedsVariant ? int(desmm::ErrorCode::VariantRequired) : 0;
        return emit(out, desmm::to_json(r.value()), code);
    });
}
DESMM_API int desmm_check_updates(desmm_manager* h, desmm_progress_fn cb, void* user, const desmm_cancel* cancel, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) { return emit_result(out, m.check_updates(make_ctx(cb, user, cancel))); });
}
extern "C++" {   // returns a C++ type: not part of the C ABI
namespace {
desmm::Json nexus_status_json(const desmm::NexusStatus& s) {
    desmm::Json j = desmm::Json::object_();
    j.set("signed_in", s.signed_in);
    j.set("user_known", s.user_known);
    j.set("name", s.user.name);
    j.set("premium", s.user.premium);
    j.set("supporter", s.user.supporter);
    j.set("sso_available", s.sso_available);
    desmm::Json r = desmm::Json::object_();
    r.set("hourly_limit", s.rate.hourly_limit);
    r.set("hourly_remaining", s.rate.hourly_remaining);
    r.set("daily_limit", s.rate.daily_limit);
    r.set("daily_remaining", s.rate.daily_remaining);
    j.set("rate", std::move(r));
    return j;
}
}  // namespace
}  // extern "C++"
DESMM_API int desmm_nexus_status(desmm_manager* h, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) {
        auto s = m.nexus_status();
        if (!s.ok()) return fail(out, s.error());
        return emit(out, nexus_status_json(s.value()));
    });
}
DESMM_API int desmm_nexus_sign_in(desmm_manager* h, const char* key, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) {
        auto s = m.nexus_sign_in(s_or_empty(key));
        if (!s.ok()) return fail(out, s.error());
        return emit(out, nexus_status_json(s.value()));
    });
}
DESMM_API int desmm_nexus_sign_out(desmm_manager* h, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) {
        if (auto st = m.nexus_sign_out(); !st.ok()) return fail(out, st.error());
        auto s = m.nexus_status();
        if (!s.ok()) return fail(out, s.error());
        return emit(out, nexus_status_json(s.value()));
    });
}
DESMM_API int desmm_nexus_install_link(desmm_manager* h, const char* link, desmm_progress_fn cb, void* user, const desmm_cancel* cancel, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) {
        auto parsed = desmm::parse_nxm_link(s_or_empty(link));
        if (!parsed.ok()) return fail(out, parsed.error());
        auto r = m.install_nexus_link(parsed.value(), make_ctx(cb, user, cancel));
        if (!r.ok()) return fail(out, r.error());
        const int code = r->status == desmm::CatalogInstallOutcome::Status::NeedsVariant ? int(desmm::ErrorCode::VariantRequired) : 0;
        return emit(out, desmm::to_json(r.value()), code);
    });
}
DESMM_API int desmm_requirements(desmm_manager* h, const char* target, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) {
        const std::string t = s_or_empty(target);
        if (t.empty()) {
            auto issues = m.check_requirements();
            if (!issues.ok()) return fail(out, issues.error());
            return emit(out, desmm::to_json(issues.value()));
        }
        int64_t id = 0;
        if (auto parsed = desmm::parse_nexus_mod_url(t)) id = *parsed;
        if (id <= 0) {
            auto installed = m.nexus_installed();
            if (!installed.ok()) return fail(out, installed.error());
            for (const auto& [mod, where] : installed.value())
                if (desmm::ascii_lower(where.folder) == desmm::ascii_lower(t)) id = mod;
        }
        if (id <= 0)
            return fail_msg(out, desmm::ErrorCode::NotFound, "\"" + t + "\" is not a Nexus mod number, a mod page or an installed mod that came from Nexus.",
                            "Use the number in the mod's page address, like nexusmods.com/demonssouls/mods/179.");
        auto plan = m.plan_requirements({id});
        if (!plan.ok()) return fail(out, plan.error());
        Json j = desmm::to_json(plan.value());
        j.set("mod_id", id);
        return emit(out, j);
    });
}
DESMM_API int desmm_check_updates_nexus(desmm_manager* h, desmm_progress_fn cb, void* user, const desmm_cancel* cancel, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) { return emit_result(out, m.check_updates(make_ctx(cb, user, cancel), true)); });
}
DESMM_API int desmm_update(desmm_manager* h, const char* name, int allow_unverified, desmm_progress_fn cb, void* user, const desmm_cancel* cancel, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) { return install_result(out, m.update_mod(s_or_empty(name), allow_unverified != 0, make_ctx(cb, user, cancel))); });
}
DESMM_API int desmm_collection_export(desmm_manager* h, const char* name, const char* author, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) {
        auto c = m.export_collection(s_or_empty(name), s_or_empty(author));
        if (!c.ok()) return fail(out, c.error());
        return emit(out, desmm::collection_share_json(c.value()));
    });
}

extern "C++" {
namespace {
// A share file or a code: whichever the text is.
desmm::Result<desmm::Collection> collection_from_any(const std::string& text) {
    size_t i = 0;
    while (i < text.size() && std::isspace((unsigned char)text[i])) ++i;
    if (i < text.size() && text[i] == '{') return desmm::collection_from_file_text(text);
    return desmm::collection_from_code(text);
}
}  // namespace
}  // extern "C++"

DESMM_API int desmm_collection_plan(desmm_manager* h, const char* text, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) {
        auto c = collection_from_any(s_or_empty(text));
        if (!c.ok()) return fail(out, c.error());
        return emit_result(out, m.plan_collection(c.value()));
    });
}
DESMM_API int desmm_collection_install(desmm_manager* h, const char* text, int allow_unverified, desmm_progress_fn cb, void* user, const desmm_cancel* cancel, char** out) {
    return with_manager(h, out, [&](desmm::Manager& m) {
        auto c = collection_from_any(s_or_empty(text));
        if (!c.ok()) return fail(out, c.error());
        return emit_result(out, m.install_collection(c.value(), allow_unverified != 0, make_ctx(cb, user, cancel)));
    });
}

}  // extern "C"
