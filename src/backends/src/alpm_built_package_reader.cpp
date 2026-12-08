#include "holonight_packages_backends/alpm_built_package_reader.h"

#include "holonight_packages_persistence/alpm_connection_cache.h"

#include <alpm.h>
#include <filesystem>
#include <memory>
#include <utility>

namespace holonight_packages_backends {

AlpmBuiltPackageReader::AlpmBuiltPackageReader(std::filesystem::path database_root, std::filesystem::path database_path)
    : database_root_(std::move(database_root)), database_path_(std::move(database_path)) {}

std::expected<holonight_packages_domain::BuiltPackageInfo, std::string> AlpmBuiltPackageReader::read(
    const std::filesystem::path& file) const {
  alpm_errno_t init_error = ALPM_ERR_OK;
  const std::unique_ptr<alpm_handle_t, holonight_packages_persistence::detail::AlpmHandleDeleter> handle(
      alpm_initialize(database_root_.c_str(), database_path_.c_str(), &init_error));
  if (!handle) {
    return std::unexpected(std::string(alpm_strerror(init_error)));
  }
  alpm_pkg_t* package = nullptr;
  // full = 0: the metadata (.PKGINFO) is enough; level 0: a built file carries no signature.
  if (alpm_pkg_load(handle.get(), file.c_str(), 0, 0, &package) != 0 || package == nullptr) {
    return std::unexpected(std::string(alpm_strerror(alpm_errno(handle.get()))));
  }
  const char* base = alpm_pkg_get_base(package);
  holonight_packages_domain::BuiltPackageInfo info{
      .name = alpm_pkg_get_name(package),
      .base = base != nullptr ? base : alpm_pkg_get_name(package),
      .version = alpm_pkg_get_version(package),
      .arch = alpm_pkg_get_arch(package) != nullptr ? alpm_pkg_get_arch(package) : "",
  };
  alpm_pkg_free(package);
  return info;
}

}  // namespace holonight_packages_backends
