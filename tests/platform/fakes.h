#pragma once

#include "holonight_packages_domain/local_package_facts.h"
#include "holonight_packages_platform/systemd_port.h"

#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace holonight_advisor_testing {

using holonight_packages_platform::SystemdError;
using holonight_packages_platform::SystemdPort;
using holonight_packages_platform::SystemdScope;
using holonight_packages_platform::SystemdUnit;

// A scripted systemd port: per scope, the units it knows (filtered by the asked patterns) and the failed ones, or an
// error for every question.
class FakeSystemdPort final : public SystemdPort {
 public:
  std::map<SystemdScope, std::vector<SystemdUnit>> units_of;
  std::map<SystemdScope, std::vector<SystemdUnit>> failed_of;
  std::map<SystemdScope, SystemdError> error_of;
  std::vector<std::pair<SystemdScope, std::vector<std::string>>> asked;

  std::expected<std::vector<SystemdUnit>, SystemdError> units(SystemdScope scope,
                                                              std::span<const std::string> patterns) override {
    asked.emplace_back(scope, std::vector<std::string>(patterns.begin(), patterns.end()));
    if (const auto error = error_of.find(scope); error != error_of.end()) {
      return std::unexpected(error->second);
    }
    return units_of[scope];
  }
  std::expected<std::vector<SystemdUnit>, SystemdError> failedUnits(SystemdScope scope) override {
    if (const auto error = error_of.find(scope); error != error_of.end()) {
      return std::unexpected(error->second);
    }
    return failed_of[scope];
  }
};

class FakeLocalPackageFactsSource final : public holonight_packages_domain::LocalPackageFactsSource {
 public:
  holonight_packages_domain::LocalFactsResult result;
  bool fail = false;
  mutable std::vector<std::vector<std::string>> asked;

  std::expected<holonight_packages_domain::LocalFactsResult, holonight_packages_domain::LocalFactsError> read(
      std::span<const std::string> names) const override {
    asked.emplace_back(names.begin(), names.end());
    if (fail) {
      return std::unexpected(holonight_packages_domain::LocalFactsError{.message = "broken"});
    }
    return result;
  }
};

}  // namespace holonight_advisor_testing
