#pragma once

#include "holonight_packages_application/scratch_roots.h"

#include <filesystem>

namespace holonight_helper {

// Staging roots for PrepareLocalPlan under the helper's systemd state directory (/var/lib/holonight-package-helper):
// `local-XXXXXX` directories made by mkdtemp, owned by the helper's user (root in production), mode 0700, so neither
// the caller nor libalpm's download user can list or read the staged copies (local-package design REQ-F-049,
// DESIGN 5.6). Only entries named `local-*` directly in the state directory are ever removed, and removal never follows
// a symlink. The upgrade's `upgrade-*` roots (StateDirScratchRoots) are left alone, and the reverse holds there.
class StagingRoots final : public holonight_packages_application::ScratchRoots {
 public:
  explicit StagingRoots(std::filesystem::path state_directory);

  [[nodiscard]] std::expected<std::filesystem::path, holonight_packages_application::ScratchRootError> create()
      override;
  void remove(const std::filesystem::path& root) noexcept override;
  void removeAll() noexcept override;

 private:
  [[nodiscard]] bool ours(const std::filesystem::path& root) const;

  std::filesystem::path state_;
};

}  // namespace holonight_helper
