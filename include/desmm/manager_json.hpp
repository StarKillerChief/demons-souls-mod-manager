// SPDX-License-Identifier: MIT
// JSON for every result the manager returns: what the C ABI hands to the UI and what the CLI prints with --json.
// Field names are part of the ABI contract (docs/architecture.md): add fields freely, never rename or remove.
#pragma once

#include <vector>

#include "desmm/conflicts.hpp"
#include "desmm/json.hpp"
#include "desmm/manager.hpp"

namespace desmm {

Json to_json(const Diagnostic& d);
Json to_json(const Locations& l, bool game_running, bool pending_order);
Json to_json(const ModView& v);
Json to_json(const std::vector<ModView>& v);
Json to_json(const OrderView& v);
Json to_json(const ConflictIndex& c);
Json to_json(const ArchiveAnalysis& a);
Json to_json(const InstallOutcome& o);
Json to_json(const RestorePoint& p);
Json to_json(const std::vector<RestorePoint>& v);
Json to_json(const RestoreReport& r);
Json to_json(const CheckReport& r);
Json to_json(const PendingReport& r);
Json to_json(const ModMeta& m);
Json to_json(const ManagerState& s);

}  // namespace desmm
