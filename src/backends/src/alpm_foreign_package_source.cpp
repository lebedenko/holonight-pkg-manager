#include "holonight_packages_backends/alpm_foreign_package_source.h"

#include "holonight_packages_persistence/alpm_connection_cache.h"

#include <algorithm>
#include <alpm.h>
#include <expected>
#include <filesystem>
#include <memory>
#include <utility>
#include <vector>

namespace holonight_packages_backends {

namespace {

using holonight_packages_domain::ForeignPackage;
using holonight_packages_domain::ForeignSourceError;

bool heldBySyncDatabase(const char* name, const std::vector<alpm_db_t*>& sync_databases) {
  return std::ranges::any_of(sync_databases,
                             [name](alpm_db_t* sync_db) { return alpm_db_get_pkg(sync_db, name) != nullptr; });
}

}  // namespace

AlpmForeignPackageSource::AlpmForeignPackageSource(std::filesystem::path database_root,
                                                   std::filesystem::path database_path)
    : database_root_(std::move(database_root)),
      database_path_(std::move(database_path)),
      connection_cache_(
          std::make_unique<holonight_packages_persistence::AlpmConnectionCache>(database_root_, database_path_)) {}

AlpmForeignPackageSource::~AlpmForeignPackageSource() = default;

std::expected<std::vector<ForeignPackage>, ForeignSourceError> AlpmForeignPackageSource::listForeign() const {
  auto connection = connection_cache_->connection();
  if (!connection.has_value()) {
    return std::unexpected(ForeignSourceError{.message = std::move(connection.error().message)});
  }

  alpm_errno_t init_error = ALPM_ERR_OK;
  const std::unique_ptr<alpm_handle_t, holonight_packages_persistence::detail::AlpmHandleDeleter> local_handle(
      alpm_initialize(database_root_.c_str(), database_path_.c_str(), &init_error));
  if (!local_handle) {
    return std::unexpected(ForeignSourceError{.message = alpm_strerror(init_error)});
  }

  alpm_list_t* pkgcache = alpm_db_get_pkgcache(alpm_get_localdb(local_handle.get()));
  if (pkgcache == nullptr && alpm_errno(local_handle.get()) != ALPM_ERR_OK) {
    return std::unexpected(ForeignSourceError{.message = alpm_strerror(alpm_errno(local_handle.get()))});
  }

  std::vector<ForeignPackage> packages;
  for (alpm_list_t* node = pkgcache; node != nullptr; node = alpm_list_next(node)) {
    auto* pkg = static_cast<alpm_pkg_t*>(node->data);
    const char* name = alpm_pkg_get_name(pkg);
    const char* version = alpm_pkg_get_version(pkg);
    if (name == nullptr || version == nullptr) {
      return std::unexpected(ForeignSourceError{.message = "libalpm returned a null package name or version"});
    }
    if (!heldBySyncDatabase(name, connection->syncDatabases())) {
      packages.push_back(ForeignPackage{.name = name, .version = version});
    }
  }
  std::ranges::sort(packages, {}, &ForeignPackage::name);
  const auto duplicates = std::ranges::unique(packages, {}, &ForeignPackage::name);
  packages.erase(duplicates.begin(), duplicates.end());
  return packages;
}

}  // namespace holonight_packages_backends
