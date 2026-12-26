#include "holonight_packages_domain/transaction_plan.h"

#include <algorithm>
#include <tuple>

namespace holonight_packages_domain {
namespace {

using InstallKey = std::tuple<std::string, std::string, std::string>;
using RemovalKey = std::tuple<std::string, std::string, ChangeKind>;

std::vector<InstallKey> installKeys(const ResolvedPlan& plan) {
  std::vector<InstallKey> keys;
  for (const PlannedChange& change : plan.changes) {
    if (change.kind != ChangeKind::Orphan && !plan.isRemoval()) {
      keys.emplace_back(change.name, change.new_version, change.repository);
    }
  }
  std::ranges::sort(keys);
  return keys;
}

std::vector<RemovalKey> removalKeys(const ResolvedPlan& plan) {
  std::vector<RemovalKey> keys;
  for (const PlannedChange& change : plan.changes) {
    if (plan.isRemoval() || change.kind == ChangeKind::Orphan) {
      keys.emplace_back(change.name, change.old_version, change.kind);
    }
  }
  std::ranges::sort(keys);
  return keys;
}

bool sameUpgrade(const UpgradeDetail& left, const UpgradeDetail& right) {
  return left.upgrades == right.upgrades && left.replacements == right.replacements &&
         left.new_dependencies == right.new_dependencies && left.held_back == right.held_back &&
         left.keyring_packages == right.keyring_packages;
}

}  // namespace

std::string_view changeKindName(ChangeKind kind) noexcept {
  switch (kind) {
    case ChangeKind::Target:
      return "target";
    case ChangeKind::Dependency:
      return "dependency";
    case ChangeKind::Orphan:
      return "orphan";
  }
  return "target";
}

bool samePlan(const ResolvedPlan& left, const ResolvedPlan& right) {
  if (left.action == PlanAction::Upgrade || right.action == PlanAction::Upgrade) {
    return left.action == right.action && left.upgrade.has_value() && right.upgrade.has_value() &&
           sameUpgrade(*left.upgrade, *right.upgrade);
  }
  return left.action == right.action &&
         (left.action != PlanAction::Install || left.provider_candidates == right.provider_candidates) &&
         installKeys(left) == installKeys(right) && removalKeys(left) == removalKeys(right) &&
         left.hooks == right.hooks;
}

}  // namespace holonight_packages_domain
