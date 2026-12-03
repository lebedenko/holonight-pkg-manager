#include "holonight_packages_backends/alpm_local_package_facts_source.h"

#include "sync_database_files.h"

#include <alpm.h>
#include <fstream>
#include <memory>
#include <set>
#include <span>
#include <string_view>
#include <utility>

namespace holonight_packages_backends {
namespace {

using holonight_packages_domain::DependencyOp;
using holonight_packages_domain::LocalDependency;
using holonight_packages_domain::LocalFactsError;
using holonight_packages_domain::LocalFactsResult;
using holonight_packages_domain::LocalPackageFacts;

struct HandleDeleter {
  void operator()(alpm_handle_t* handle) const noexcept { alpm_release(handle); }
};

DependencyOp operatorOf(alpm_depmod_t mod) {
  switch (mod) {
    case ALPM_DEP_MOD_EQ:
      return DependencyOp::Equal;
    case ALPM_DEP_MOD_GE:
      return DependencyOp::GreaterEqual;
    case ALPM_DEP_MOD_LE:
      return DependencyOp::LessEqual;
    case ALPM_DEP_MOD_GT:
      return DependencyOp::Greater;
    case ALPM_DEP_MOD_LT:
      return DependencyOp::Less;
    case ALPM_DEP_MOD_ANY:
      break;
  }
  return DependencyOp::None;
}

std::string text(const char* value) { return value != nullptr ? std::string(value) : std::string(); }

std::expected<LocalPackageFacts, LocalFactsError> factsOf(alpm_handle_t* handle, alpm_pkg_t* pkg,
                                                          const std::filesystem::path& local_directory) {
  LocalPackageFacts facts{.name = text(alpm_pkg_get_name(pkg)), .version = text(alpm_pkg_get_version(pkg))};
  facts.install_date = alpm_pkg_get_installdate(pkg);  // 0 when the entry has no %INSTALLDATE%
  const auto file_path = local_directory / (facts.name + "-" + facts.version) / "files";
  std::error_code error;
  // libalpm may return an empty file list when it cannot open the local entry.
  if (!std::filesystem::is_regular_file(file_path, error)) {
    return std::unexpected(LocalFactsError{.message = "Cannot read package file list " + file_path.string()});
  }
  std::ifstream file_list(file_path);
  if (file_list.peek() == std::char_traits<char>::eof() && !file_list.eof()) {
    return std::unexpected(LocalFactsError{.message = "Cannot read package file list " + file_path.string()});
  }
  if (const alpm_filelist_t* files = alpm_pkg_get_files(pkg); files != nullptr) {
    facts.files.reserve(files->count);
    for (const auto& file : std::span(files->files, files->count)) {
      const std::string_view path(file.name);
      if (!path.empty() && !path.ends_with('/')) {
        facts.files.emplace_back(path);
      }
    }
  }
  if (const auto read_error = alpm_errno(handle); read_error != ALPM_ERR_OK) {
    return std::unexpected(LocalFactsError{.message = facts.name + ": " + alpm_strerror(read_error)});
  }
  for (alpm_list_t* item = alpm_pkg_get_depends(pkg); item != nullptr; item = alpm_list_next(item)) {
    const auto* depend = static_cast<const alpm_depend_t*>(item->data);
    facts.depends.push_back(
        LocalDependency{.name = text(depend->name), .op = operatorOf(depend->mod), .version = text(depend->version)});
  }
  for (alpm_list_t* item = alpm_pkg_get_provides(pkg); item != nullptr; item = alpm_list_next(item)) {
    facts.provides.push_back(text(static_cast<const alpm_depend_t*>(item->data)->name));
  }
  return facts;
}

bool pinsTarget(alpm_pkg_t* pkg, const std::set<std::string, std::less<>>& targets) {
  for (alpm_list_t* item = alpm_pkg_get_depends(pkg); item != nullptr; item = alpm_list_next(item)) {
    const auto* depend = static_cast<const alpm_depend_t*>(item->data);
    if (depend->mod == ALPM_DEP_MOD_EQ && depend->name != nullptr && targets.contains(depend->name)) {
      return true;
    }
  }
  return false;
}

}  // namespace

AlpmLocalPackageFactsSource::AlpmLocalPackageFactsSource(std::filesystem::path root,
                                                         std::filesystem::path database_path)
    : root_(std::move(root)), database_path_(std::move(database_path)) {}

std::expected<LocalFactsResult, LocalFactsError> AlpmLocalPackageFactsSource::read(
    std::span<const std::string> names) const {
  if (const auto preflight = checkLocalDatabase(database_path_); !preflight) {
    return std::unexpected(LocalFactsError{.message = preflight.error()});
  }
  alpm_errno_t error = ALPM_ERR_OK;
  const std::unique_ptr<alpm_handle_t, HandleDeleter> handle(
      alpm_initialize(root_.c_str(), database_path_.c_str(), &error));
  if (!handle) {
    return std::unexpected(LocalFactsError{.message = alpm_strerror(error)});
  }
  alpm_db_t* local = alpm_get_localdb(handle.get());
  if (local == nullptr) {
    return std::unexpected(LocalFactsError{.message = alpm_strerror(alpm_errno(handle.get()))});
  }
  alpm_list_t* cache = alpm_db_get_pkgcache(local);
  if (const auto cache_error = alpm_errno(handle.get()); cache_error != ALPM_ERR_OK) {
    return std::unexpected(LocalFactsError{.message = alpm_strerror(cache_error)});
  }
  const auto local_directory = database_path_ / "local";
  LocalFactsResult result;
  std::set<std::string, std::less<>> members;      // requested names that are installed
  std::set<std::string, std::less<>> pin_targets;  // their names and provides
  for (const std::string& name : names) {
    alpm_pkg_t* pkg = alpm_db_get_pkg(local, name.c_str());
    if (pkg == nullptr) {
      const auto lookup_error = alpm_errno(handle.get());
      if (lookup_error != ALPM_ERR_PKG_NOT_FOUND) {
        return std::unexpected(LocalFactsError{.message = alpm_strerror(lookup_error)});
      }
      continue;
    }
    if (!members.insert(name).second) {
      continue;
    }
    auto facts = factsOf(handle.get(), pkg, local_directory);
    if (!facts) {
      return std::unexpected(std::move(facts.error()));
    }
    result.packages.push_back(std::move(*facts));
    pin_targets.insert(name);
    pin_targets.insert(result.packages.back().provides.begin(), result.packages.back().provides.end());
  }
  if (pin_targets.empty()) {
    return result;
  }
  for (alpm_list_t* item = cache; item != nullptr; item = alpm_list_next(item)) {
    auto* pkg = static_cast<alpm_pkg_t*>(item->data);
    if (members.contains(std::string_view(text(alpm_pkg_get_name(pkg)))) || !pinsTarget(pkg, pin_targets)) {
      continue;
    }
    auto facts = factsOf(handle.get(), pkg, local_directory);
    if (!facts) {
      return std::unexpected(std::move(facts.error()));
    }
    result.pinners.push_back(std::move(*facts));
  }
  return result;
}

}  // namespace holonight_packages_backends
