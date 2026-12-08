#pragma once

#include "holonight_packages_domain/build_ports.h"

#include <filesystem>

namespace holonight_packages_backends {

// aur-build-workflow T-020: local database facts for the cleanup offer (REQ-F-012) and the installed siblings of a
// pkgbase (REQ-F-042). Every call reads the local database through a fresh handle, so it sees the latest install.
class AlpmInstallStateSource final : public holonight_packages_domain::InstallStateSource {
 public:
  AlpmInstallStateSource(std::filesystem::path database_root, std::filesystem::path database_path);

  [[nodiscard]] std::optional<Facts> factsOf(std::string_view package) const override;
  [[nodiscard]] std::vector<std::string> installedOfBase(std::string_view pkgbase) const override;

 private:
  std::filesystem::path database_root_;
  std::filesystem::path database_path_;
};

}  // namespace holonight_packages_backends
