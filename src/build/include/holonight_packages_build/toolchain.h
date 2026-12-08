#pragma once

#include "holonight_packages_domain/build_ports.h"

#include <string>
#include <vector>

namespace holonight_packages_build {

// REQ-F-024: the packages a build needs before anything else: "git" if nothing installed satisfies it, and every member
// of "base-devel" (the group's packages, or the dependency names of a meta-package of that name) that nothing installed
// satisfies. When the sync databases know no "base-devel" and it is not installed, the name itself is listed. Sorted;
// empty when the toolchain is complete.
[[nodiscard]] std::vector<std::string> planToolchain(const holonight_packages_domain::DependencyOracle& oracle);

}  // namespace holonight_packages_build
