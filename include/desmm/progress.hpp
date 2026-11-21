// SPDX-License-Identifier: MIT
// Progress and cancellation plumbing for long operations (download, verify, extract, swap).
// An operation reports a step name plus an overall percent (0..100); the UI draws one bar per operation.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>

namespace desmm {

struct Progress {
    std::string step;          // "snapshot", "download", "verify", "extract", "swap", "finish", ...
    double percent = 0;        // overall, 0..100, never decreases within one operation
    uint64_t done = 0;         // bytes (or items) done within this step
    uint64_t total = 0;        // 0 when unknown
    std::string item;          // current file or mod, when relevant
};

using ProgressFn = std::function<void(const Progress&)>;

struct OpContext {
    ProgressFn on_progress;                         // may be empty
    const std::atomic<bool>* cancel = nullptr;      // set to true from any thread to cancel
    bool cancelled() const { return cancel && cancel->load(std::memory_order_relaxed); }
    void report(const Progress& p) const { if (on_progress) on_progress(p); }

    /// Maps a step's own 0..1 fraction onto a slice [lo, hi] of the overall bar.
    void report_step(const char* step, double lo, double hi, uint64_t done, uint64_t total, const std::string& item = {}) const {
        if (!on_progress) return;
        Progress p;
        p.step = step;
        const double f = total ? double(done) / double(total) : 0.0;
        p.percent = lo + (hi - lo) * (f > 1.0 ? 1.0 : f);
        p.done = done;
        p.total = total;
        p.item = item;
        on_progress(p);
    }
};

/// A context whose percent (0..100 in the child's terms) is mapped onto the slice [lo, hi] of the parent's bar.
inline OpContext slice(const OpContext& parent, double lo, double hi) {
    OpContext c;
    c.cancel = parent.cancel;
    if (parent.on_progress) {
        ProgressFn cb = parent.on_progress;
        c.on_progress = [cb, lo, hi](const Progress& p) {
            Progress q = p;
            q.percent = lo + (hi - lo) * (p.percent / 100.0);
            cb(q);
        };
    }
    return c;
}

}  // namespace desmm
