// SPDX-License-Identifier: MIT
// The Item Randomizer's actions (every one starts with "rnd").
#include <memory>
#include <random>

#include "desmm/randomizer.hpp"
#include "ui/app.hpp"
#include "ui/views_random.hpp"

namespace desmm::ui {

namespace {

unsigned new_seed() { return std::random_device{}() & kRandoSeedMask; }

}  // namespace

void App::start_random(const std::string& code) {
    auto backend_code = code;
    start_job(
        "install", kRandomizerModName, [this, backend_code](const ProgressFn& pr, const std::atomic<bool>* c) { return be_.randomizer_apply(backend_code, pr, c); },
        [this, backend_code](const OpResult& r) {
            if (!r.ok) {
                if (!r.cancelled) show_error(r.error, kRandomizerModName);
                refresh_library();
                return;
            }
            const std::vector<std::string> others = r.notes;
            const std::string note = r.profile_active ? "rnd.done.profile" : r.queued ? "rnd.done.queued" : "";
            refresh_library(r.name, [this, backend_code, others, note] {
                state_.rando.others = others;
                Modal m;
                m.kind = ModalKind::RandoDone;
                m.arg = backend_code;
                m.note = note;
                open_modal(std::move(m));
            });
        },
        {}, true);
}

bool App::do_random_action(const std::vector<std::string>& p) {
    const std::string& k = p[0];
    if (k.compare(0, 3, "rnd") != 0) return false;
    const std::string a1 = p.size() > 1 ? p[1] : std::string();
    RandoUi& r = state_.rando;
    auto open_options = [this] {
        Modal m;
        m.kind = ModalKind::Randomizer;
        open_modal(std::move(m));
    };
    if (k == "rnd" || k == "rndagain") {
        if (!state_.jobs.empty()) return true;   // one change at a time
        const RandoInfo info = be_.randomizer_info();
        if (info.foreign) {
            ErrorInfo e;
            e.code = 4;
            e.subject = kRandomizerModName;
            show_error(e, kRandomizerModName);
            return true;
        }
        r = RandoUi{};
        r.seed = new_seed();
        auto have = rando_code_parse(info.code);
        if (info.installed && have.ok()) {
            r.options = have->options;
            if (k == "rnd") r.seed = have->seed;
        }
        // with keys on, a new shuffle in the middle of a game can hide one: show the warning first
        if (k == "rnd" || (r.options & kRandoKeys)) open_options();
        else start_random(rando_code_text({r.options, r.seed}));
        return true;
    }
    if (k == "rndpre") {
        r.custom = a1 == "custom";
        if (a1 == "light") r.options = kRandoLight;
        if (a1 == "full") r.options = kRandoAll;
    } else if (k == "rndopt") {
        r.options ^= unsigned(std::atoi(a1.c_str())) & kRandoAll;
        r.custom = false;
    } else if (k == "rndnew") {
        r.seed = new_seed();
    } else if (k == "rndpaste") {
        auto c = rando_code_parse(plat_.get_clipboard ? plat_.get_clipboard() : std::string());
        if (c.ok()) {
            r.options = c->options;
            r.seed = c->seed;
            r.custom = false;
        }
        state_.modal.note = c.ok() ? std::string() : loc_.tr("rnd.paste.bad");
    } else if (k == "rndcopy") {
        if (plat_.set_clipboard && !a1.empty()) {
            plat_.set_clipboard(a1);
            set_toast(loc_.tr("rnd.copied"));
        }
    } else if (k == "rndgo") {
        if (state_.modal.kind != ModalKind::Randomizer || !r.options) return true;
        const std::string code = rando_code_text({r.options, r.seed});
        close_modal();
        start_random(code);
        return true;
    } else if (k == "rndspoil") {
        ++busy_;
        auto rows = std::make_shared<std::vector<RandoRow>>();
        auto err = std::make_shared<ErrorInfo>();
        auto ok = std::make_shared<bool>(false);
        worker_.submit([this, rows, err, ok] {
            *ok = be_.randomizer_spoiler(*rows, *err);
            main_.push([this, rows, err, ok] {
                --busy_;
                if (!*ok) return show_error(*err, kRandomizerModName);
                state_.rando.spoiler = std::move(*rows);
                Modal m;
                m.kind = ModalKind::RandoSpoiler;
                for (const char* kind : {"key", "map", "enemy", "boss", "shop", "start"}) {
                    for (const RandoRow& row : state_.rando.spoiler)
                        if (m.arg.empty() && row.kind == kind) m.arg = kind;
                }
                open_modal(std::move(m));
            });
        });
        return true;
    } else if (k == "rndkind") {
        state_.modal.arg = a1;
    } else {
        return true;   // "rndnop": a row that only takes the focus
    }
    rebuild_regions();
    return true;
}

}  // namespace desmm::ui
