#include "holonight_packages_advisor/unit_files.h"
#include "holonight_packages_platform/host_facts_collector.h"

#include <set>

namespace holonight_packages_platform {
namespace {

using holonight_packages_advisor::Scope;
using holonight_packages_advisor::UnitState;

Scope scopeOf(SystemdScope scope) { return scope == SystemdScope::System ? Scope::System : Scope::User; }

std::string_view noteFor(SystemdScope scope, const SystemdError& error) {
  const bool system = scope == SystemdScope::System;
  switch (error.kind) {
    case SystemdError::Kind::NoBus:
      return system ? "no system bus" : "no user bus";
    case SystemdError::Kind::NotRunning:
      return system ? "the system manager is not running" : "the user manager is not running";
    case SystemdError::Kind::Failed:
      break;
  }
  return system ? "the system manager did not answer" : "the user manager did not answer";
}

// The states of the units the changed packages ship, and the failed units, from both managers through the port
// (REQ-F-019, REQ-F-024, REQ-F-040, REQ-F-041). One manager that cannot be asked leaves a note; the other is still
// asked.
class SystemdCollector final : public FactCollector {
 public:
  explicit SystemdCollector(std::shared_ptr<SystemdPort> port) : port_(std::move(port)) {}

  [[nodiscard]] std::string_view id() const noexcept override { return "systemd"; }
  [[nodiscard]] bool wanted(CollectPurpose /*purpose*/) const noexcept override { return true; }

  [[nodiscard]] std::expected<void, CollectorError> collect(CollectContext& context) override {
    if (!port_) {
      return std::unexpected(CollectorError{.message = "systemd is not available."});
    }
    const bool units = context.purpose != CollectPurpose::Baseline;
    const bool failed = context.purpose != CollectPurpose::PreReport;
    for (const SystemdScope scope : {SystemdScope::System, SystemdScope::User}) {
      const auto unit_problem = units ? collectUnits(context, scope) : std::nullopt;
      const auto failed_problem = failed ? collectFailed(context, scope) : std::nullopt;
      if (unit_problem) {
        context.host->coverage.push_back({.source = "systemd", .text = *unit_problem});
      }
      if (failed_problem && failed_problem != unit_problem) {
        context.host->coverage.push_back({.source = "systemd", .text = *failed_problem});
      }
    }
    return {};
  }

 private:
  std::optional<std::string> collectUnits(CollectContext& context, SystemdScope scope) {
    std::set<std::string> patterns;
    for (const auto& package : context.host->packages) {
      for (const auto& unit : holonight_packages_advisor::shippedUnits(package.files)) {
        if (unit.scope == scopeOf(scope)) {
          patterns.insert(unit.pattern());
        }
      }
    }
    if (patterns.empty()) {
      return std::nullopt;  // nothing to ask this manager
    }
    const std::vector<std::string> list(patterns.begin(), patterns.end());
    auto answer = port_->units(scope, list);
    if (!answer) {
      return std::string(noteFor(scope, answer.error()));
    }
    for (auto& unit : *answer) {
      context.host->systemd.units.push_back(UnitState{
          .name = std::move(unit.name),
          .scope = scopeOf(scope),
          .active_state = std::move(unit.active_state),
          .sub_state = std::move(unit.sub_state),
      });
    }
    return std::nullopt;
  }

  std::optional<std::string> collectFailed(CollectContext& context, SystemdScope scope) {
    auto answer = port_->failedUnits(scope);
    if (!answer) {
      return std::string(noteFor(scope, answer.error()));
    }
    context.host->systemd.failed_queried.insert(scopeOf(scope));
    for (auto& unit : *answer) {
      context.host->systemd.failed.push_back(UnitState{
          .name = std::move(unit.name),
          .scope = scopeOf(scope),
          .active_state = std::move(unit.active_state),
          .sub_state = std::move(unit.sub_state),
      });
    }
    return std::nullopt;
  }

  std::shared_ptr<SystemdPort> port_;
};

}  // namespace

std::unique_ptr<FactCollector> makeSystemdCollector(std::shared_ptr<SystemdPort> port) {
  return std::make_unique<SystemdCollector>(std::move(port));
}

}  // namespace holonight_packages_platform
