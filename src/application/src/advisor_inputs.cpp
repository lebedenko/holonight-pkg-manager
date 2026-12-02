#include "holonight_packages_application/advisor_inputs.h"

namespace holonight_packages_application {
namespace {

using holonight_packages_advisor::Change;
using holonight_packages_advisor::ChangeKind;

ChangeKind kindOf(const std::string& old_version, const std::string& new_version) {
  if (old_version.empty()) {
    return ChangeKind::Install;
  }
  return new_version.empty() ? ChangeKind::Remove : ChangeKind::Upgrade;
}

}  // namespace

ChangeSet changesFromPlan(const holonight_packages_domain::ResolvedPlan& plan) {
  ChangeSet changes;
  if (plan.upgrade) {
    for (const auto& entry : plan.upgrade->upgrades) {
      changes.push_back(Change{
          .name = entry.name,
          .old_version = entry.old_version,
          .new_version = entry.new_version,
          .kind = ChangeKind::Upgrade,
          .replaced_by = {},
      });
    }
    for (const auto& entry : plan.upgrade->replacements) {
      changes.push_back(Change{
          .name = entry.old_name,
          .old_version = entry.old_version,
          .new_version = entry.new_version,
          .kind = ChangeKind::Replace,
          .replaced_by = entry.new_name,
      });
    }
    for (const auto& entry : plan.upgrade->new_dependencies) {
      changes.push_back(Change{
          .name = entry.name,
          .old_version = {},
          .new_version = entry.version,
          .kind = ChangeKind::Install,
          .replaced_by = {},
      });
    }
    return changes;
  }
  for (const auto& change : plan.changes) {
    changes.push_back(Change{
        .name = change.name,
        .old_version = change.old_version,
        .new_version = change.new_version,
        .kind = kindOf(change.old_version, change.new_version),
        .replaced_by = {},
    });
  }
  return changes;
}

ChangeSet changesFromResult(std::span<const holonight_packages_domain::ChangedPackage> changed) {
  ChangeSet changes;
  for (const auto& package : changed) {
    const bool removal = package.action == holonight_packages_domain::ChangeAction::Remove;
    changes.push_back(Change{
        .name = package.name,
        .old_version = package.old_version,
        .new_version = removal ? std::string() : package.new_version,
        .kind = removal ? ChangeKind::Remove : kindOf(package.old_version, package.new_version),
        .replaced_by = {},
    });
  }
  return changes;
}

holonight_packages_advisor::ExecutionFacts toAdvisorFacts(const holonight_packages_domain::ExecutionFacts& facts) {
  holonight_packages_advisor::ExecutionFacts converted{
      .reported = facts.reported,
      .commit_started = facts.commit_started,
      .pacnew = facts.pacnew,
      .pacsave = facts.pacsave,
      .failed_hooks = {},
      .failed_scriptlets = {},
  };
  for (const auto& hook : facts.failed_hooks) {
    converted.failed_hooks.push_back({
        .name = hook.name,
        .file_path = hook.file_path,
        .kind = holonight_packages_advisor::HookKind::Generic,
        .classified = false,
    });
  }
  for (const auto& scriptlet : facts.failed_scriptlets) {
    converted.failed_scriptlets.push_back({.package = scriptlet.package, .operation = scriptlet.operation});
  }
  return converted;
}

}  // namespace holonight_packages_application
