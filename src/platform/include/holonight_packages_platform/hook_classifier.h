#pragma once

#include "holonight_packages_advisor/execution_facts.h"

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace holonight_packages_platform {

struct HookFile {
  std::vector<std::string> targets;
  std::string exec;
};

// The Target and Exec lines of an alpm hook file.
[[nodiscard]] HookFile parseHookFile(std::string_view text);

// The hook's kind from its targets, then its command (DESIGN D-11).
[[nodiscard]] holonight_packages_advisor::HookKind classifyHookFile(const HookFile& hook);

using HookFileReader = std::function<std::optional<std::string>(const std::filesystem::path&)>;

// nullopt: the file could not be read, so the hook is not classified (the rule then adds a coverage note).
[[nodiscard]] std::optional<holonight_packages_advisor::HookKind> classifyHook(const std::filesystem::path& hook_file,
                                                                               const HookFileReader& read);

// The production reader: reads an absolute path that ends in ".hook" and nothing else.
[[nodiscard]] std::optional<std::string> readHookFile(const std::filesystem::path& path);

// Classifies every failed hook of the facts in place.
void classifyFailedHooks(holonight_packages_advisor::ExecutionFacts& facts, const HookFileReader& read);

}  // namespace holonight_packages_platform
