#include "rules.h"

#include <algorithm>

namespace holonight_packages_advisor {
namespace {

bool sameUnit(const UnitState& left, const UnitState& right) {
  return left.name == right.name && left.scope == right.scope;
}

std::string label(const UnitState& unit) { return unit.name + " (" + std::string(scopeName(unit.scope)) + ")"; }

}  // namespace

// P3 (REQ-F-024): units that failed after the update and not before it. Without a baseline the failed units are only
// listed, as information.
void ruleP3(const RuleContext& context, RuleOutput& out) {
  const auto& failed = context.host->systemd.failed;
  if (failed.empty()) {
    return;
  }
  std::vector<EvidenceRow> newly;
  std::vector<EvidenceRow> before;
  std::vector<EvidenceRow> unknown;
  for (const UnitState& unit : failed) {
    if (context.baseline == nullptr || !context.baseline->failed_queried.contains(unit.scope)) {
      unknown.push_back({.label = "Failed", .value = label(unit)});
      continue;
    }
    const bool was_failed = std::ranges::any_of(context.baseline->failed_units,
                                                [&unit](const UnitState& old) { return sameUnit(old, unit); });
    if (!was_failed) {
      out.failedServices().push_back({.scope = unit.scope, .unit = unit.name});
    }
    (was_failed ? before : newly)
        .push_back({.label = was_failed ? "Already failed before the update" : "Newly failed", .value = label(unit)});
  }
  if (!unknown.empty()) {
    out.finding({
        .rule_id = "P3",
        .severity = Severity::Info,
        .level = Level::None,
        .title = "failed units",
        .explanation = "These units are failed; the state before the update is not known.",
        .evidence = std::move(unknown),
    });
  }
  if (newly.empty()) {
    return;
  }
  newly.insert(newly.end(), before.begin(), before.end());
  out.finding({
      .rule_id = "P3",
      .severity = Severity::Action,
      .level = Level::RestartServices,
      .title = "units failed after the update",
      .explanation = "These units were not failed before the update. Review their status.",
      .evidence = std::move(newly),
  });
}

}  // namespace holonight_packages_advisor
