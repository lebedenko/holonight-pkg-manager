#include "holonight_packages_platform/hook_classifier.h"

#include "text_files.h"

#include <algorithm>
#include <array>
#include <sstream>

namespace holonight_packages_platform {
namespace {

using holonight_packages_advisor::HookKind;

// Targets that make a hook act on the boot image or the boot entries (DESIGN D-11).
constexpr std::array<std::string_view, 3> kBootTargetPrefixes{"boot/", "usr/lib/initcpio/", "usr/lib/dracut/"};

// KNOWN FRAGILITY (deterministic-advisor SPEC REQ-F-023, REQ-C-006): this irreducible list of initramfs and boot
// loader commands catches hooks whose targets do not show what they build. It is the only definition and is not
// revised in Phase 5a (SPEC R-4).
inline constexpr std::array<std::string_view, 5> kBootExecWords{
    "mkinitcpio", "dracut", "kernel-install", "bootctl", "grub-mkconfig",
};

bool bootTarget(std::string_view target) {
  if (target.starts_with('!')) {
    return false;  // an exclusion is not something the hook acts on
  }
  if (target.starts_with("usr/lib/modules/") && target.contains("vmlinuz")) {
    return true;
  }
  return std::ranges::any_of(kBootTargetPrefixes,
                             [target](std::string_view prefix) { return target.starts_with(prefix); });
}

}  // namespace

HookFile parseHookFile(std::string_view text) {
  HookFile hook;
  std::istringstream lines{std::string(text)};
  for (std::string line; std::getline(lines, line);) {
    const std::string_view entry = trimmed(line);
    const auto equals = entry.find('=');
    if (equals == std::string_view::npos) {
      continue;
    }
    const std::string_view key = trimmed(entry.substr(0, equals));
    const std::string_view value = trimmed(entry.substr(equals + 1));
    if (key == "Target") {
      hook.targets.emplace_back(value);
    } else if (key == "Exec") {
      hook.exec = std::string(value);
    }
  }
  return hook;
}

HookKind classifyHookFile(const HookFile& hook) {
  if (std::ranges::any_of(hook.targets, bootTarget)) {
    return HookKind::InitramfsOrBootloader;
  }
  const bool boot_command =
      std::ranges::any_of(kBootExecWords, [&hook](std::string_view word) { return hook.exec.contains(word); });
  return boot_command ? HookKind::InitramfsOrBootloader : HookKind::Generic;
}

std::optional<HookKind> classifyHook(const std::filesystem::path& hook_file, const HookFileReader& read) {
  if (hook_file.empty() || !read) {
    return std::nullopt;
  }
  const auto text = read(hook_file);
  if (!text) {
    return std::nullopt;
  }
  return classifyHookFile(parseHookFile(*text));
}

std::optional<std::string> readHookFile(const std::filesystem::path& path) {
  if (!path.is_absolute() || path.extension() != ".hook") {
    return std::nullopt;
  }
  return readText(path);
}

void classifyFailedHooks(holonight_packages_advisor::ExecutionFacts& facts, const HookFileReader& read) {
  for (auto& hook : facts.failed_hooks) {
    const auto kind = classifyHook(hook.file_path, read);
    hook.classified = kind.has_value();
    hook.kind = kind.value_or(HookKind::Generic);
  }
}

}  // namespace holonight_packages_platform
