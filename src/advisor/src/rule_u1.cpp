#include "change_index.h"
#include "holonight_packages_advisor/unit_files.h"
#include "rules.h"

namespace holonight_packages_advisor {

// U1 (REQ-F-019, REQ-F-027): a changed package ships a .service unit that is active. Before the transaction the local
// list is the old one; after it, the list read after the transaction, so a removed package contributes no unit.
void ruleU1(const RuleContext& context, RuleOutput& out) {
  Finding finding{
      .rule_id = "U1",
      .severity = Severity::Action,
      .level = Level::RestartServices,
      .title = "services from changed packages are running",
      .explanation = "A running service keeps the old program until it is restarted.",
      .evidence = {},
  };
  for (const Change& change : context.changes) {
    const PackageFacts* package = context.index->installed(change.name);
    if (package == nullptr) {
      continue;
    }
    for (const ShippedUnit& unit : shippedUnits(package->files)) {
      for (const UnitState& state : context.host->systemd.units) {
        if (state.scope != unit.scope || !unit.matches(state.name) ||
            (state.active_state != "active" && state.active_state != "reloading")) {
          continue;
        }
        if (context.phase == Phase::Post) {
          out.restartServices().push_back({.scope = state.scope, .unit = state.name});
        }
        finding.evidence.push_back({.label = "Unit", .value = state.name});
        finding.evidence.push_back({.label = "Manager", .value = std::string(scopeName(state.scope))});
        finding.evidence.push_back({.label = "Package", .value = change.name});
      }
    }
  }
  if (!finding.evidence.empty()) {
    out.finding(std::move(finding));
  }
}

}  // namespace holonight_packages_advisor
