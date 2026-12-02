#pragma once

#include "holonight_packages_advisor/host_facts.h"

#include <memory>
#include <vector>

namespace holonight_packages_advisor {

// Captured at Apply, before the transaction (deterministic-advisor REQ-F-042, DESIGN D-12).
struct Baseline {
  std::vector<UnitState> failed_units;
  std::set<Scope> failed_queried;
  ProcessTable processes;                                         // deleted-only
  std::shared_ptr<const std::vector<PackageFacts>> old_packages;  // the changed packages' lists before the change
  std::vector<CoverageNote> coverage;
};

}  // namespace holonight_packages_advisor
