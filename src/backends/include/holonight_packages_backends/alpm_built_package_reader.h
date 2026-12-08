#pragma once

#include "holonight_packages_domain/build_ports.h"

#include <filesystem>

namespace holonight_packages_backends {

// aur-build-workflow T-020, DESIGN 4.4: reads the .PKGINFO of a package file that this user's build produced. A built
// package is never signed, so no signature level is checked here; the helper reads the staged copy again before it
// installs anything (layering rule B-006 names this file).
class AlpmBuiltPackageReader final : public holonight_packages_domain::BuiltPackageReader {
 public:
  // Reading a file needs a handle but no database: the handle is opened over the configured root and database path,
  // read-only (no lock is taken).
  AlpmBuiltPackageReader(std::filesystem::path database_root, std::filesystem::path database_path);

  [[nodiscard]] std::expected<holonight_packages_domain::BuiltPackageInfo, std::string> read(
      const std::filesystem::path& file) const override;

 private:
  std::filesystem::path database_root_;
  std::filesystem::path database_path_;
};

}  // namespace holonight_packages_backends
