#pragma once

#include <expected>
#include <string>
#include <vector>

namespace holonight_packages_domain {

// external-sources-aur (DESIGN 4.1): the installed packages that no sync database holds (SourceType::Foreign).
struct ForeignPackage {
  std::string name;
  std::string version;

  bool operator==(const ForeignPackage&) const = default;
};

struct ForeignSourceError {
  std::string message;  // developer-facing; logged only
};

class ForeignPackageSource {
 public:
  ForeignPackageSource() = default;
  ForeignPackageSource(const ForeignPackageSource&) = default;
  ForeignPackageSource(ForeignPackageSource&&) = default;
  ForeignPackageSource& operator=(const ForeignPackageSource&) = default;
  ForeignPackageSource& operator=(ForeignPackageSource&&) = default;
  virtual ~ForeignPackageSource();

  // Blocking and read-only, with a fresh local database view per call. Sorted by name, names unique.
  [[nodiscard]] virtual std::expected<std::vector<ForeignPackage>, ForeignSourceError> listForeign() const = 0;
};

}  // namespace holonight_packages_domain
