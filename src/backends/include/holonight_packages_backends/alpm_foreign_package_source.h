#pragma once

#include "holonight_packages_domain/foreign_package_source.h"

#include <expected>
#include <filesystem>
#include <memory>
#include <vector>

namespace holonight_packages_persistence {
class AlpmConnectionCache;
}  // namespace holonight_packages_persistence

namespace holonight_packages_backends {

// external-sources-aur (DESIGN D-3, F-6): the installed packages that no registered sync database holds, with the
// same definition of foreign as AlpmPackageSource. The sync databases come from an AlpmConnectionCache; the local
// database is read through a fresh handle on every call, so a package installed since the last call is seen.
class AlpmForeignPackageSource : public holonight_packages_domain::ForeignPackageSource {
 public:
  AlpmForeignPackageSource(std::filesystem::path database_root, std::filesystem::path database_path);
  ~AlpmForeignPackageSource() override;

  AlpmForeignPackageSource(const AlpmForeignPackageSource&) = delete;
  AlpmForeignPackageSource& operator=(const AlpmForeignPackageSource&) = delete;
  AlpmForeignPackageSource(AlpmForeignPackageSource&&) = delete;
  AlpmForeignPackageSource& operator=(AlpmForeignPackageSource&&) = delete;

  [[nodiscard]] std::expected<std::vector<holonight_packages_domain::ForeignPackage>,
                              holonight_packages_domain::ForeignSourceError>
  listForeign() const override;

 private:
  std::filesystem::path database_root_;
  std::filesystem::path database_path_;
  std::unique_ptr<holonight_packages_persistence::AlpmConnectionCache> connection_cache_;
};

}  // namespace holonight_packages_backends
