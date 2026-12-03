#pragma once

#include <expected>
#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <string_view>

namespace holonight_packages_persistence {

// arch-news-matching (DESIGN D-6): the snapshot store's write sequence as a helper. Creates the directory (owner-only
// when it is created), writes a temporary file named from `temporary_prefix` in the same directory, fsyncs it, runs
// `before_rename` (fault injection; false fails the write), renames it over `file` and fsyncs the directory. On any
// failure the temporary file is removed and the previous `file` is intact.
[[nodiscard]] std::expected<void, std::string> writeFileAtomically(const std::filesystem::path& file,
                                                                   std::string_view temporary_prefix,
                                                                   std::span<const char> bytes,
                                                                   const std::function<bool()>& before_rename);

}  // namespace holonight_packages_persistence
