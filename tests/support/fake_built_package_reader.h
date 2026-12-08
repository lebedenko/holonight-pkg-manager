#pragma once

#include "holonight_packages_domain/build_ports.h"

#include <map>
#include <string>

namespace holonight_packages_testing {

// aur-build-workflow DESIGN 10.1: .PKGINFO identities keyed by file name. A file that is not in the map is unreadable.
class FakeBuiltPackageReader final : public holonight_packages_domain::BuiltPackageReader {
 public:
  [[nodiscard]] std::expected<holonight_packages_domain::BuiltPackageInfo, std::string> read(
      const std::filesystem::path& file) const override {
    const auto found = identities.find(file.filename().string());
    if (found == identities.end()) {
      return std::unexpected(std::string("not a package"));
    }
    return found->second;
  }

  std::map<std::string, holonight_packages_domain::BuiltPackageInfo> identities;
};

}  // namespace holonight_packages_testing
