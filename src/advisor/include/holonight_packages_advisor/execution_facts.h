#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace holonight_packages_advisor {

enum class HookKind : std::uint8_t { Generic, InitramfsOrBootloader };

struct FailedHook {
  std::string name;
  std::string file_path;
  HookKind kind = HookKind::Generic;
  bool classified = false;  // false: the hook file could not be read, so the kind is unknown
};

struct FailedScriptlet {
  std::string package;
  std::string operation;
};

// The advisor's mirror of the helper's facts, after hook classification (DESIGN 4.1).
struct ExecutionFacts {
  bool reported = false;  // false: the helper sent no facts (an older helper, or the signal was lost)
  bool commit_started = false;
  std::vector<std::string> pacnew;
  std::vector<std::string> pacsave;
  std::vector<FailedHook> failed_hooks;
  std::vector<FailedScriptlet> failed_scriptlets;
};

}  // namespace holonight_packages_advisor
