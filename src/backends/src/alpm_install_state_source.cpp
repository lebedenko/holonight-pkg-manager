#include "holonight_packages_backends/alpm_install_state_source.h"

#include "holonight_packages_persistence/alpm_connection_cache.h"

#include <algorithm>
#include <alpm.h>
#include <alpm_list.h>
#include <cstdlib>
#include <memory>
#include <utility>

namespace holonight_packages_backends {
namespace {

using Handle = std::unique_ptr<alpm_handle_t, holonight_packages_persistence::detail::AlpmHandleDeleter>;

Handle open(const std::filesystem::path& root, const std::filesystem::path& database) {
  alpm_errno_t error = ALPM_ERR_OK;
  return Handle(alpm_initialize(root.c_str(), database.c_str(), &error));
}

std::string baseOf(alpm_pkg_t* package) {
  const char* base = alpm_pkg_get_base(package);
  return base != nullptr ? std::string(base) : std::string(alpm_pkg_get_name(package));
}

}  // namespace

AlpmInstallStateSource::AlpmInstallStateSource(std::filesystem::path database_root, std::filesystem::path database_path)
    : database_root_(std::move(database_root)), database_path_(std::move(database_path)) {}

std::optional<holonight_packages_domain::InstallStateSource::Facts> AlpmInstallStateSource::factsOf(
    std::string_view package) const {
  const Handle handle = open(database_root_, database_path_);
  if (!handle) {
    return std::nullopt;
  }
  const std::string name(package);
  alpm_pkg_t* installed = alpm_db_get_pkg(alpm_get_localdb(handle.get()), name.c_str());
  if (installed == nullptr) {
    return std::nullopt;
  }
  Facts facts{
      .version = alpm_pkg_get_version(installed),
      .dependency_reason = alpm_pkg_get_reason(installed) == ALPM_PKG_REASON_DEPEND,
      .required_by = {},
      .base = baseOf(installed),
  };
  alpm_list_t* required = alpm_pkg_compute_requiredby(installed);
  for (alpm_list_t* item = required; item != nullptr; item = item->next) {
    facts.required_by.emplace_back(static_cast<const char*>(item->data));
  }
  alpm_list_free_inner(required, std::free);
  alpm_list_free(required);
  std::ranges::sort(facts.required_by);
  return facts;
}

std::vector<std::string> AlpmInstallStateSource::installedOfBase(std::string_view pkgbase) const {
  const Handle handle = open(database_root_, database_path_);
  if (!handle) {
    return {};
  }
  std::vector<std::string> names;
  for (alpm_list_t* item = alpm_db_get_pkgcache(alpm_get_localdb(handle.get())); item != nullptr; item = item->next) {
    auto* installed = static_cast<alpm_pkg_t*>(item->data);
    if (baseOf(installed) == pkgbase) {
      names.emplace_back(alpm_pkg_get_name(installed));
    }
  }
  std::ranges::sort(names);
  return names;
}

}  // namespace holonight_packages_backends
