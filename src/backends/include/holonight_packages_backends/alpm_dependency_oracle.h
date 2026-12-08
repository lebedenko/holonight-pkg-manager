#pragma once

#include "holonight_packages_domain/build_ports.h"

#include <filesystem>
#include <memory>
#include <string>

struct _alpm_handle_t;

namespace holonight_packages_backends {

// Uses the helper's configured repository order and a read-only database handle on the build thread.
class AlpmDependencyOracle final : public holonight_packages_domain::DependencyOracle {
 public:
  AlpmDependencyOracle(std::filesystem::path database_root, std::filesystem::path database_path,
                       std::string architecture, std::filesystem::path pacman_conf);
  ~AlpmDependencyOracle() override;

  AlpmDependencyOracle(const AlpmDependencyOracle&) = delete;
  AlpmDependencyOracle& operator=(const AlpmDependencyOracle&) = delete;
  AlpmDependencyOracle(AlpmDependencyOracle&&) = delete;
  AlpmDependencyOracle& operator=(AlpmDependencyOracle&&) = delete;

  // Drops the local database handle, so the next question reads the local database again.
  void refresh() override;

  [[nodiscard]] std::optional<holonight_packages_domain::SatisfierInfo> installedSatisfier(
      std::string_view dependency) const override;
  [[nodiscard]] std::optional<holonight_packages_domain::SatisfierInfo> syncSatisfier(
      std::string_view dependency) const override;
  [[nodiscard]] std::optional<std::string> syncRepositoryOf(std::string_view package) const override;
  [[nodiscard]] std::vector<std::string> groupOrMetaMembers(std::string_view name) const override;
  [[nodiscard]] bool isInstalled(std::string_view package) const override;
  [[nodiscard]] std::string hostArchitecture() const override { return architecture_; }

 private:
  struct LocalHandle;
  [[nodiscard]] _alpm_handle_t* localHandle() const;

  std::filesystem::path database_root_;
  std::filesystem::path database_path_;
  std::string architecture_;
  std::filesystem::path pacman_conf_;
  mutable std::unique_ptr<LocalHandle> local_;
};

}  // namespace holonight_packages_backends
