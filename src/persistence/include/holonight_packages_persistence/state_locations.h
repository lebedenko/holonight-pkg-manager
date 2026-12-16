#pragma once

#include "holonight_packages_persistence/cache_locations.h"

#include <expected>
#include <filesystem>
#include <optional>
#include <string>

// aur-build-workflow DESIGN 4.5: where the build workflow keeps its files.
namespace holonight_packages_persistence {

// $XDG_STATE_HOME/holonight-packages, else $HOME/.local/state/holonight-packages. An empty variable counts as unset.
[[nodiscard]] std::optional<std::filesystem::path> appStateDir(const EnvLookup& env);

struct BuildLocations {
  std::filesystem::path state;  // appStateDir
  std::filesystem::path cache;  // appCacheDir

  [[nodiscard]] std::filesystem::path builds() const { return state / "builds"; }
  [[nodiscard]] std::filesystem::path logs() const { return state / "logs"; }
  [[nodiscard]] std::filesystem::path approvals() const { return state / "approvals"; }
  [[nodiscard]] std::filesystem::path batches() const { return state / "batches"; }  // aur-bulk-update DESIGN 4.3
  [[nodiscard]] std::filesystem::path work() const { return cache / "builds"; }
  [[nodiscard]] std::filesystem::path artifacts() const { return cache / "artifacts"; }
};

[[nodiscard]] std::optional<BuildLocations> buildLocations(const EnvLookup& env);

// Makes `directory` and every missing directory between `top` and it (top included) owner-only (0700). A directory
// that already exists must be a real directory (not a link) owned by this user; its mode is set to 0700. The parents
// of `top` are created with the default mode. `directory` must be `top` or below it.
[[nodiscard]] std::expected<void, std::string> ensurePrivateDirectory(const std::filesystem::path& top,
                                                                      const std::filesystem::path& directory);

}  // namespace holonight_packages_persistence
