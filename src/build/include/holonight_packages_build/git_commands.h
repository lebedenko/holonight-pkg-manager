#pragma once

#include "holonight_packages_build/build_limits.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

// Every git invocation of the build workflow (aur-build-workflow DESIGN 5.3). The runner clears the environment and
// sets exactly `environment`; `arguments` starts with the program.
namespace holonight_packages_build {

inline constexpr std::string_view kProductionAurBase = "https://aur.archlinux.org/";

struct GitCommand {
  std::vector<std::string> arguments;
  std::vector<std::string> environment;  // "NAME=value"

  bool operator==(const GitCommand&) const = default;
};

struct GitContext {
  std::string base{kProductionAurBase};  // the AUR base URL: production, or the validated Phase 4a override
  std::filesystem::path home;            // an empty directory used as HOME
  BuildLimits limits;
};

// `<base>/<pkgbase>.git`, with exactly one '/' between them. `pkgbase` must have passed the package-name rule.
[[nodiscard]] std::string repositoryUrl(std::string_view base, std::string_view pkgbase);

// The full clone of DESIGN 5.3 into `repo`: no checkout, no tags, a single branch, no submodules.
[[nodiscard]] GitCommand cloneCommand(const GitContext& context, std::string_view pkgbase,
                                      const std::filesystem::path& repo);
// rev-parse of HEAD^{commit}.
[[nodiscard]] GitCommand pinCommand(const GitContext& context, const std::filesystem::path& repo);
// cat-file -e <baseline>^{commit}: success when the baseline is present.
[[nodiscard]] GitCommand baselineCommand(const GitContext& context, const std::filesystem::path& repo,
                                         std::string_view baseline);
[[nodiscard]] GitCommand lsTreeCommand(const GitContext& context, const std::filesystem::path& repo,
                                       std::string_view commit);
// cat-file blob <object>: blobs are read by object id, never by path.
[[nodiscard]] GitCommand blobCommand(const GitContext& context, const std::filesystem::path& repo,
                                     std::string_view object);
[[nodiscard]] GitCommand rawDiffCommand(const GitContext& context, const std::filesystem::path& repo,
                                        std::string_view baseline, std::string_view commit);
[[nodiscard]] GitCommand fileDiffCommand(const GitContext& context, const std::filesystem::path& repo,
                                         std::string_view baseline, std::string_view commit, std::string_view path);
// Checks out `commit` into the work tree `source`, which has no .git of its own.
[[nodiscard]] GitCommand exportCommand(const GitContext& context, const std::filesystem::path& repo,
                                       const std::filesystem::path& source, std::string_view commit);
// Must print nothing after the export (REQ-F-018).
[[nodiscard]] GitCommand statusCommand(const GitContext& context, const std::filesystem::path& repo,
                                       const std::filesystem::path& source);
// Must print the approved commit after the export.
[[nodiscard]] GitCommand headCommand(const GitContext& context, const std::filesystem::path& repo,
                                     const std::filesystem::path& source);

}  // namespace holonight_packages_build
