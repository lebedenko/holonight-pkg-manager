#include "holonight_packages_persistence/state_locations.h"

#include <cerrno>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace holonight_packages_persistence {
namespace {

std::optional<std::string> nonEmpty(const EnvLookup& env, std::string_view name) {
  auto value = env(name);
  if (!value.has_value() || value->empty()) {
    return std::nullopt;
  }
  return value;
}

constexpr mode_t kPrivateDirectoryMode = 0700;

std::expected<void, std::string> makePrivate(const std::filesystem::path& directory) {
  if (::mkdir(directory.c_str(), kPrivateDirectoryMode) != 0 && errno != EEXIST) {
    return std::unexpected("cannot create " + directory.string() + ": " + std::strerror(errno));
  }
  struct stat status{};
  if (::lstat(directory.c_str(), &status) != 0) {
    return std::unexpected("cannot inspect " + directory.string() + ": " + std::strerror(errno));
  }
  if (!S_ISDIR(status.st_mode)) {
    return std::unexpected(directory.string() + " is not a directory");
  }
  if (status.st_uid != ::geteuid()) {
    return std::unexpected(directory.string() + " belongs to another user");
  }
  if ((status.st_mode & 07777U) != kPrivateDirectoryMode && ::chmod(directory.c_str(), kPrivateDirectoryMode) != 0) {
    return std::unexpected("cannot restrict " + directory.string() + ": " + std::strerror(errno));
  }
  return {};
}

}  // namespace

std::optional<std::filesystem::path> appStateDir(const EnvLookup& env) {
  if (const auto xdg = nonEmpty(env, "XDG_STATE_HOME")) {
    return std::filesystem::path(*xdg) / "holonight-packages";
  }
  if (const auto home = nonEmpty(env, "HOME")) {
    return std::filesystem::path(*home) / ".local" / "state" / "holonight-packages";
  }
  return std::nullopt;
}

std::optional<BuildLocations> buildLocations(const EnvLookup& env) {
  auto state = appStateDir(env);
  auto cache = appCacheDir(env);
  if (!state || !cache) {
    return std::nullopt;
  }
  return BuildLocations{.state = std::move(*state), .cache = std::move(*cache)};
}

std::expected<void, std::string> ensurePrivateDirectory(const std::filesystem::path& top,
                                                        const std::filesystem::path& directory) {
  const std::filesystem::path relative = directory.lexically_relative(top);
  if (relative.empty() || *relative.begin() == "..") {
    return std::unexpected(directory.string() + " is not inside " + top.string());
  }
  std::error_code error;
  std::filesystem::create_directories(top.parent_path(), error);
  if (error) {
    return std::unexpected("cannot create " + top.parent_path().string() + ": " + error.message());
  }
  std::filesystem::path current = top;
  if (auto made = makePrivate(current); !made) {
    return made;
  }
  for (const auto& part : relative) {
    if (part == ".") {
      continue;
    }
    current /= part;
    if (auto made = makePrivate(current); !made) {
      return made;
    }
  }
  return {};
}

}  // namespace holonight_packages_persistence
