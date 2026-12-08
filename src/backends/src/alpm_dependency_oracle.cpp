#include "holonight_packages_backends/alpm_dependency_oracle.h"

#include "holonight_packages_persistence/alpm_connection_cache.h"
#include "pacman_settings.h"

#include <alpm.h>
#include <alpm_list.h>
#include <set>
#include <utility>

namespace holonight_packages_backends {

using holonight_packages_domain::SatisfierInfo;

struct AlpmDependencyOracle::LocalHandle {
  std::unique_ptr<alpm_handle_t, holonight_packages_persistence::detail::AlpmHandleDeleter> handle;
};

namespace {

std::string dependencyName(std::string_view dependency) {
  return std::string(dependency.substr(0, dependency.find_first_of("<>=")));
}

bool satisfies(alpm_pkg_t* package, const std::string& dependency) {
  alpm_list_t* single = alpm_list_add(nullptr, package);
  const bool matches = alpm_find_satisfier(single, dependency.c_str()) != nullptr;
  alpm_list_free(single);
  return matches;
}

}  // namespace

AlpmDependencyOracle::AlpmDependencyOracle(std::filesystem::path database_root, std::filesystem::path database_path,
                                           std::string architecture, std::filesystem::path pacman_conf)
    : database_root_(std::move(database_root)),
      database_path_(std::move(database_path)),
      architecture_(std::move(architecture)),
      pacman_conf_(std::move(pacman_conf)) {}

AlpmDependencyOracle::~AlpmDependencyOracle() = default;

void AlpmDependencyOracle::refresh() { local_.reset(); }

alpm_handle_t* AlpmDependencyOracle::localHandle() const {
  if (!local_) {
    alpm_errno_t error = ALPM_ERR_OK;
    local_ = std::make_unique<LocalHandle>();
    local_->handle.reset(alpm_initialize(database_root_.c_str(), database_path_.c_str(), &error));
    if (const auto settings = loadPacmanSettings(pacman_conf_, architecture_); local_->handle && settings) {
      for (const auto& repo : settings->repositories.repositories) {
        const int level = repo.sig_level_explicit ? static_cast<int>(repo.sig_level) : 0;
        if (alpm_register_syncdb(local_->handle.get(), repo.name.c_str(), level) == nullptr) {
          alpm_unregister_all_syncdbs(local_->handle.get());
          break;
        }
      }
    }
  }
  return local_->handle.get();
}

std::optional<SatisfierInfo> AlpmDependencyOracle::installedSatisfier(std::string_view dependency) const {
  alpm_handle_t* handle = localHandle();
  if (handle == nullptr) {
    return std::nullopt;
  }
  const std::string text(dependency);
  alpm_pkg_t* found = alpm_find_satisfier(alpm_db_get_pkgcache(alpm_get_localdb(handle)), text.c_str());
  if (found == nullptr) {
    return std::nullopt;
  }
  return SatisfierInfo{.package = alpm_pkg_get_name(found), .repository = {}};
}

std::optional<SatisfierInfo> AlpmDependencyOracle::syncSatisfier(std::string_view dependency) const {
  alpm_handle_t* handle = localHandle();
  if (handle == nullptr) {
    return std::nullopt;
  }
  const std::string text(dependency);
  const auto candidate = [&](const std::string& name) -> std::optional<SatisfierInfo> {
    for (const auto* db = alpm_get_syncdbs(handle); db != nullptr; db = db->next) {
      auto* database = static_cast<alpm_db_t*>(db->data);
      if (auto* package = alpm_db_get_pkg(database, name.c_str()); package != nullptr) {
        return SatisfierInfo{
            .package = name,
            .repository = alpm_db_get_name(database),
            .compatible = satisfies(package, text),
        };
      }
      if (alpm_errno(handle) != ALPM_ERR_PKG_NOT_FOUND) {
        return SatisfierInfo{.package = name, .repository = alpm_db_get_name(database), .compatible = false};
      }
    }
    return std::nullopt;
  };
  if (auto exact = candidate(dependencyName(dependency))) {
    return exact;
  }
  for (const auto* db = alpm_get_syncdbs(handle); db != nullptr; db = db->next) {
    auto* database = static_cast<alpm_db_t*>(db->data);
    if (auto* provider = alpm_find_satisfier(alpm_db_get_pkgcache(database), text.c_str()); provider != nullptr) {
      return candidate(alpm_pkg_get_name(provider));
    }
  }
  return std::nullopt;
}

std::optional<std::string> AlpmDependencyOracle::syncRepositoryOf(std::string_view package) const {
  alpm_handle_t* handle = localHandle();
  if (handle == nullptr) {
    return std::nullopt;
  }
  const std::string name(package);
  for (const auto* db = alpm_get_syncdbs(handle); db != nullptr; db = db->next) {
    auto* database = static_cast<alpm_db_t*>(db->data);
    if (alpm_db_get_pkg(database, name.c_str()) != nullptr) {
      return std::string(alpm_db_get_name(database));
    }
  }
  return std::nullopt;
}

std::vector<std::string> AlpmDependencyOracle::groupOrMetaMembers(std::string_view name) const {
  alpm_handle_t* handle = localHandle();
  if (handle == nullptr) {
    return {};
  }
  const std::string text(name);
  std::vector<std::string> members;
  std::set<std::string> seen;
  for (const auto* db = alpm_get_syncdbs(handle); db != nullptr; db = db->next) {
    auto* database = static_cast<alpm_db_t*>(db->data);
    alpm_group_t* group = alpm_db_get_group(database, text.c_str());
    if (group == nullptr) {
      continue;
    }
    for (alpm_list_t* item = group->packages; item != nullptr; item = item->next) {
      std::string member = alpm_pkg_get_name(static_cast<alpm_pkg_t*>(item->data));
      if (seen.insert(member).second) {
        members.push_back(std::move(member));
      }
    }
  }
  if (!members.empty()) {
    return members;
  }
  for (const auto* db = alpm_get_syncdbs(handle); db != nullptr; db = db->next) {
    auto* database = static_cast<alpm_db_t*>(db->data);
    alpm_pkg_t* meta = alpm_db_get_pkg(database, text.c_str());
    if (meta == nullptr) {
      continue;
    }
    for (alpm_list_t* item = alpm_pkg_get_depends(meta); item != nullptr; item = item->next) {
      char* dependency = alpm_dep_compute_string(static_cast<alpm_depend_t*>(item->data));
      if (dependency != nullptr) {
        members.emplace_back(dependency);
        std::free(dependency);  // NOLINT(cppcoreguidelines-no-malloc,hicpp-no-malloc): libalpm allocates with malloc
      }
    }
    break;
  }
  return members;
}

bool AlpmDependencyOracle::isInstalled(std::string_view package) const {
  alpm_handle_t* handle = localHandle();
  if (handle == nullptr) {
    return false;
  }
  const std::string name(package);
  return alpm_db_get_pkg(alpm_get_localdb(handle), name.c_str()) != nullptr;
}

}  // namespace holonight_packages_backends
