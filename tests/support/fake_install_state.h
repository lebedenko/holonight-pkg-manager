#pragma once

#include "holonight_packages_domain/build_ports.h"

#include <algorithm>
#include <map>
#include <string>
#include <vector>

namespace holonight_packages_testing {

// aur-build-workflow DESIGN 10.1: local database facts from a map.
class FakeInstallState final : public holonight_packages_domain::InstallStateSource {
 public:
  [[nodiscard]] std::optional<Facts> factsOf(std::string_view package) const override {
    const auto found = packages.find(std::string(package));
    if (found == packages.end()) {
      return std::nullopt;
    }
    return found->second;
  }
  [[nodiscard]] std::vector<std::string> installedOfBase(std::string_view pkgbase) const override {
    std::vector<std::string> names;
    for (const auto& [name, facts] : packages) {
      if ((facts.base.empty() ? name : facts.base) == pkgbase) {
        names.push_back(name);
      }
    }
    return names;
  }

  void install(const std::string& name, const std::string& version = "1.0-1", bool asDependency = false,
               const std::string& base = {}) {
    packages[name] = Facts{.version = version, .dependency_reason = asDependency, .required_by = {}, .base = base};
  }

  std::map<std::string, Facts> packages;
};

}  // namespace holonight_packages_testing
