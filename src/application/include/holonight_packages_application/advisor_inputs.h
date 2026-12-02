#pragma once

#include "holonight_packages_advisor/change.h"
#include "holonight_packages_advisor/execution_facts.h"
#include "holonight_packages_domain/execution_facts.h"
#include "holonight_packages_domain/transaction_plan.h"
#include "holonight_packages_domain/transaction_result.h"

#include <span>
#include <vector>

namespace holonight_packages_application {

using ChangeSet = std::vector<holonight_packages_advisor::Change>;

// deterministic-advisor DESIGN 5.6: the advisor's normalized changes and facts from the domain's types. Pure.
// Install/remove plans: an empty old version is Install, an empty new version Remove, otherwise Upgrade. Upgrade plans:
// upgrades, new dependencies (Install) and replacements (Replace of the installed package, replaced_by the new one).
[[nodiscard]] ChangeSet changesFromPlan(const holonight_packages_domain::ResolvedPlan& plan);
// A result's changed list: Remove, or Install with an empty old version, otherwise Upgrade.
[[nodiscard]] ChangeSet changesFromResult(std::span<const holonight_packages_domain::ChangedPackage> changed);
// The helper's facts; the failed hooks stay unclassified until the service reads their files.
[[nodiscard]] holonight_packages_advisor::ExecutionFacts toAdvisorFacts(
    const holonight_packages_domain::ExecutionFacts& facts);

}  // namespace holonight_packages_application
