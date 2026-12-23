// SPDX-License-Identifier: MIT
// The item randomizer inside the manager: an ordinary installed mod (restore points, on/off, uninstall), built here.
#include "desmm/manager.hpp"
#include "desmm/util.hpp"

namespace fs = std::filesystem;

namespace desmm {
namespace {

bool item_table_file(const std::string& lower) {
    for (const char* p : {"param/gameparam/gameparamna.parambnd.dcx", "param/gameparam/gameparamna.parambnd", "param/gameparam/gameparam.parambnd.dcx",
                          "param/gameparam/gameparam.parambnd"})
        if (lower == p) return true;
    return false;
}

}  // namespace

RandoState Manager::randomizer_state_unlocked() {
    RandoState s;
    for (const std::string& n : subfolder_names(loc_.mods_dir)) {
        if (ascii_lower(n) != ascii_lower(kRandomizerModName)) continue;
        auto code = rando_read_marker(loc_.mods_dir / path_from_utf8(n));
        if (!code.ok()) {
            s.foreign = true;
            return s;
        }
        s.installed = true;
        s.code = code.value();
        s.code_text = rando_code_text(s.code);
        if (auto ov = order_unlocked(); ov.ok())
            for (const OrderEntry& e : ov->profile_effective ? *ov->profile_effective : ov->effective)
                if (e.name == n) s.enabled = e.on;
    }
    return s;
}

Result<RandoState> Manager::randomizer_state() {
    std::lock_guard<std::mutex> lock(mu_);
    return randomizer_state_unlocked();
}

Result<RandoOutcome> Manager::randomizer_apply(const RandoCode& code, bool enable, const OpContext& ctx) {
    std::lock_guard<std::mutex> lock(mu_);
    ProcessLock plock_;
    if (Diagnostic why_; !lock_for_change(plock_, &why_)) return why_;
    ++proc_lock_depth_;
    struct Depth_ { int& d; ~Depth_() { --d; } } depth_{proc_lock_depth_};
    return randomizer_apply_unlocked(code, enable, ctx, 0, 100);
}

Result<RandoOutcome> Manager::randomizer_apply_unlocked(const RandoCode& code, bool enable, const OpContext& ctx_in, double lo, double hi) {
    const OpContext ctx = slice(ctx_in, lo, hi);
    (void)apply_pending_unlocked();
    if (randomizer_state_unlocked().foreign)
        return make_error(ErrorCode::AlreadyExists, kRandomizerModName, "A mod named \"Item Randomizer\" that the manager did not make is already installed.",
                          "Uninstall it or rename its folder, then try again.");
    ctx.report_step("verify", 0, 30, 0, 1, kRandomizerModName);
    auto game = load_rando_game(loc_.game_usrdir);
    if (!game.ok()) return game.error();
    if (ctx.cancelled()) return make_error(ErrorCode::Cancelled, kRandomizerModName, "Cancelled.", "");
    ctx.report_step("extract", 30, 45, 0, 1, kRandomizerModName);
    auto layout = rando_generate(game.value(), code);
    if (!layout.ok()) return layout.error();

    std::error_code ec;
    fs::create_directories(staging_dir(), ec);
    const fs::path built = staging_dir() / path_from_utf8("randomizer-" + std::to_string(now()));
    remove_all_quiet(built);
    ctx.report_step("extract", 45, 60, 0, 1, kRandomizerModName);
    if (auto st = rando_write_mod(game.value(), code, layout.value(), built); !st.ok()) {
        remove_all_quiet(built);
        return st.error();
    }
    if (ctx.cancelled()) {
        remove_all_quiet(built);
        return make_error(ErrorCode::Cancelled, kRandomizerModName, "Cancelled.", "");
    }

    RandoOutcome out;
    out.code_text = rando_code_text(code);
    InstallRequest rq;
    rq.staged_folder = built;
    rq.name = kRandomizerModName;
    rq.enable = enable;
    rq.replace = true;
    rq.allow_incompatible = true;
    rq.source.kind = "randomizer";
    rq.source.options = "code=" + out.code_text;
    auto installed = install_unlocked(rq, ctx, 60, 100);
    if (!installed.ok()) {
        remove_all_quiet(built);
        return installed.error();
    }
    out.install = std::move(installed.value());
    // over an earlier one the install keeps it on or off as it was: asked for on, turn it on
    if (enable && out.install.replaced && !out.install.enabled && !out.install.profile_active) {
        if (auto ov = order_unlocked(); ov.ok())
            if (auto next = order_set_enabled(ov->effective, out.install.name, true); next.ok())
                if (commit_order(next.value()).ok()) out.install.enabled = true;
    }

    // other mods that change the item tables: they stay as they are, the game merges; say which values clash
    if (auto views = list_unlocked(true); views.ok())
        for (const ModView& v : views.value()) {
            if (!v.info.enabled || v.info.name == out.install.name) continue;
            for (const ModFile& f : v.info.file_list) {
                if (!item_table_file(ascii_lower(f.rel))) continue;
                auto bytes = read_text_file(v.info.root / path_from_utf8(f.rel));
                if (!bytes.ok()) continue;
                auto over = rando_overlap(game.value(), layout.value(), bytes.value());
                // a file that cannot be compared is still named: the player should know it is there
                if (over.ok() && over->touches == 0) continue;
                out.others.push_back({v.info.name, over.ok() ? over->rows : 0});
                break;
            }
        }
    return out;
}

Result<std::vector<RandoSpoiler>> Manager::randomizer_spoiler() {
    std::lock_guard<std::mutex> lock(mu_);
    const RandoState s = randomizer_state_unlocked();
    if (!s.installed) return make_error(ErrorCode::NotFound, kRandomizerModName, "The Item Randomizer is not installed.", "");
    auto game = load_rando_game(loc_.game_usrdir);
    if (!game.ok()) return game.error();
    auto layout = rando_generate(game.value(), s.code);
    if (!layout.ok()) return layout.error();
    return rando_spoiler(game.value(), layout.value());
}

}  // namespace desmm
