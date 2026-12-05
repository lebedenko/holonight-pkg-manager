#include "PackageSettings.h"

#include "holonight/config/document.h"

#include <cstdlib>
#include <variant>

namespace packaged_config {
namespace {

std::optional<std::string> nonEmpty(const EnvLookup& env, std::string_view name) {
  auto value = env(name);
  if (!value.has_value() || value->empty()) {
    return std::nullopt;
  }
  return value;
}

}  // namespace

std::optional<std::filesystem::path> configPath(const EnvLookup& env) {
  if (const auto file = nonEmpty(env, "HOLONIGHT_PACKAGES_FILE")) {
    return std::filesystem::path(*file);
  }
  if (const auto xdg = nonEmpty(env, "XDG_CONFIG_HOME")) {
    return std::filesystem::path(*xdg) / "holonight" / "packages.toml";
  }
  if (const auto home = nonEmpty(env, "HOME")) {
    return std::filesystem::path(*home) / ".config" / "holonight" / "packages.toml";
  }
  return std::nullopt;
}

EnvLookup processEnvironment() {
  return [](std::string_view name) -> std::optional<std::string> {
    const std::string key(name);
    // NOLINTNEXTLINE(concurrency-mt-unsafe): read once at startup.
    const char* value = std::getenv(key.c_str());
    if (value == nullptr) {
      return std::nullopt;
    }
    return std::string(value);
  };
}

bool aurEnabled(const std::optional<std::filesystem::path>& path, std::string* warning) {
  if (!path.has_value()) {
    return true;
  }
  const auto document = HoloNight::Config::readDocument(*path);
  if (!document) {
    if (warning != nullptr) {
      *warning = "Cannot read " + path->string() + "; the AUR stays enabled.";
    }
    return true;
  }
  const auto value = document.value->value({"aur", "enabled"});
  if (!value.has_value()) {
    return true;
  }
  if (const auto* enabled = std::get_if<bool>(&*value)) {
    return *enabled;
  }
  if (warning != nullptr) {
    *warning = "[aur] enabled in " + path->string() + " must be true or false; the AUR stays enabled.";
  }
  return true;
}

}  // namespace packaged_config
