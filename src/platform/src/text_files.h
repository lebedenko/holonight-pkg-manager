#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace holonight_packages_platform {

// The whole content of a small text file, or nullopt when it cannot be opened or read.
[[nodiscard]] std::optional<std::string> readText(const std::filesystem::path& path);
[[nodiscard]] std::string_view trimmed(std::string_view text);

}  // namespace holonight_packages_platform
