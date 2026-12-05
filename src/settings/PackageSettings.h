#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace packaged_config {

using EnvLookup = std::function<std::optional<std::string>(std::string_view name)>;

// HOLONIGHT_PACKAGES_FILE (non-empty) replaces the path; otherwise $XDG_CONFIG_HOME/holonight/packages.toml, else
// $HOME/.config/holonight/packages.toml. nullopt when no variable is usable.
[[nodiscard]] std::optional<std::filesystem::path> configPath(const EnvLookup& env);

[[nodiscard]] EnvLookup processEnvironment();

// external-sources-aur (DESIGN 5.6, REQ-F-029): `[aur] enabled`. A missing file, key or table is true. A present
// non-bool value, or an unreadable file, is true with a warning in `warning`. Read from the file on every call.
[[nodiscard]] bool aurEnabled(const std::optional<std::filesystem::path>& path, std::string* warning = nullptr);

}  // namespace packaged_config
