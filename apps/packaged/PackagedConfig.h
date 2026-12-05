#pragma once

#include "PackageSettings.h"
#include "holonight_packages_application/update_check_policy.h"

#include <chrono>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Settings of holonight-packaged, read from $XDG_CONFIG_HOME/holonight/packages.toml through holonight-config.
// The file is optional; a missing file or key silently uses the defaults.
//
//   [updates]
//   check_interval_minutes = 360
//   arch_news = true            # fetch Arch News with each update check (arch-news-matching)
//
//   [aur]
//   enabled = true              # look up foreign packages and search the AUR (external-sources-aur)
namespace packaged_config {

struct Settings {
  // NOLINTNEXTLINE(readability-identifier-naming): preserve the established public data contract.
  std::chrono::minutes checkInterval{360};
  // Human-readable warnings to log once at startup (unusable or clamped values).
  std::vector<std::string> warnings;
};

// The raw interval text comes from the command line when given, else from the file. An absent file or key is not a
// warning; an unreadable file, or a present but unusable value, warns once and uses the default.
[[nodiscard]] Settings load(const std::optional<std::filesystem::path>& path,
                            const std::optional<std::string>& cliCheckIntervalMinutes,
                            const holonight_packages_application::UpdateCheckPolicy& policy);

// arch-news-matching (DESIGN 5.6, D-4): `[updates] arch_news`. A missing file or key is true; a present non-bool value,
// or a file that cannot be read, is true with a warning in `warning`. Read from the file on every call, so an edit
// applies at the next update check without a restart.
[[nodiscard]] bool archNewsEnabled(const std::optional<std::filesystem::path>& path, std::string* warning = nullptr);

}  // namespace packaged_config
