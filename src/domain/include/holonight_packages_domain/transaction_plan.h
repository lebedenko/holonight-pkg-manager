#pragma once

#include "holonight_packages_domain/transaction_request.h"
#include "holonight_packages_domain/upgrade_plan.h"

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace holonight_packages_domain {

// Why a package is part of the plan. Targets were named by the caller; the others were derived.
enum class ChangeKind : std::uint8_t { Target, Dependency, Orphan };

[[nodiscard]] std::string_view changeKindName(ChangeKind kind) noexcept;

// The repository token of a planned change that installs a locally built package file. The GUI maps it to its own
// text; it is never the name of a sync repository.
inline constexpr std::string_view kLocalRepositoryToken = "local";

struct PlannedChange {
  std::string name;
  ChangeKind kind = ChangeKind::Target;
  std::string old_version;           // installed version; empty on a fresh install
  std::string new_version;           // empty on removal
  std::string repository;            // sync repository; empty on removal (remove plans open no sync database)
  std::uint64_t download_bytes = 0;  // volatile: not part of plan equality

  bool operator==(const PlannedChange&) const = default;
};

struct HookPreview {
  std::string name;
  bool conditional = false;  // a file trigger could not be evaluated before the download

  bool operator==(const HookPreview&) const = default;
};

// The totals of an install, remove or local plan (install-provider-choice REQ-F-008, REQ-F-009): the remaining download
// bytes (zero for a removal and a local plan) and the installed-size change in bytes (negative for a net removal).
// GetPlanTotals returns them; they never take part in plan equality.
struct PlanTotals {
  std::uint64_t download_bytes = 0;
  std::int64_t installed_size_change = 0;

  bool operator==(const PlanTotals&) const = default;
};

// The resolved plan that a preview shows and that Execute re-resolves and compares.
struct ResolvedPlan {
  PlanAction action = PlanAction::Install;
  std::vector<PlannedChange> changes;     // sorted by (kind, name)
  std::vector<HookPreview> hooks;         // libalpm hook order
  std::vector<std::string> mirror_hosts;  // volatile: journal only
  // Set exactly when action == Upgrade; `changes` and `hooks` stay empty then (system-upgrade DESIGN 4.1).
  std::optional<UpgradeDetail> upgrade;
  // Volatile: never part of samePlan. Set by the resolver for install, remove and local plans.
  std::optional<PlanTotals> totals;
  // Helper-only membership of each answered install question. Presentation keeps libalpm's order.
  std::map<std::string, std::set<std::string>> provider_candidates;

  [[nodiscard]] bool isRemoval() const noexcept { return action == PlanAction::Remove; }
};

// REQ-F-043: equal action and install provider candidate sets; equal install sets by (name, new_version, repository),
// role-insensitive; equal removal sets by (name, old_version) with the Target/Orphan role kept; equal ordered hook
// lists. Download sizes and mirror hosts never take part, nor do the totals. For an upgrade (system-upgrade REQ-F-025):
// equal upgrades, replacements, new dependencies and held-back packages by name, versions and repository, and an equal
// keyring list; download and size totals and mirror hosts never take part.
[[nodiscard]] bool samePlan(const ResolvedPlan& left, const ResolvedPlan& right);

}  // namespace holonight_packages_domain
