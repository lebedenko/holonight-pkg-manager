#include "holonight_packages_build/toolchain.h"

#include "holonight_packages_build/dependency_planning.h"

#include <algorithm>

namespace holonight_packages_build {

std::vector<std::string> planToolchain(const holonight_packages_domain::DependencyOracle& oracle) {
  std::vector<std::string> missing;
  if (!oracle.installedSatisfier("git")) {
    missing.emplace_back("git");
  }
  const std::vector<std::string> members = oracle.groupOrMetaMembers("base-devel");
  if (members.empty()) {
    if (!oracle.installedSatisfier("base-devel")) {
      missing.emplace_back("base-devel");
    }
  }
  for (const std::string& member : members) {
    if (!oracle.installedSatisfier(member)) {
      missing.push_back(parseDependency(member).name);
    }
  }
  std::ranges::sort(missing);
  missing.erase(std::ranges::unique(missing).begin(), missing.end());
  return missing;
}

}  // namespace holonight_packages_build
