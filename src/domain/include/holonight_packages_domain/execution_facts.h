#pragma once

#include <string>
#include <vector>

namespace holonight_packages_domain {

// A hook that logged an error between its start and its done event (deterministic-advisor REQ-F-030).
struct FailedHookFact {
  std::string name;       // the hook file name as libalpm reports it, for example "90-mkinitcpio-install.hook"
  std::string file_path;  // the absolute path of the hook file the helper resolved; empty when not found

  bool operator==(const FailedHookFact&) const = default;
};

// A package operation that logged an error: libalpm runs the install script inside it (SPIKES S-1).
struct FailedScriptletFact {
  std::string package;
  std::string operation;  // "install", "upgrade", "reinstall", "downgrade" or "remove"

  bool operator==(const FailedScriptletFact&) const = default;
};

// What the helper observed while a transaction ran. Facts only: no level and no advice (REQ-F-028).
struct ExecutionFacts {
  bool reported = false;             // set by the GUI decoder when the helper sent the facts
  bool commit_started = false;       // libalpm reached its commit point, so the system may have changed (DESIGN D-16)
  std::vector<std::string> pacnew;   // absolute paths with the ".pacnew" suffix
  std::vector<std::string> pacsave;  // absolute paths with the ".pacsave" suffix
  std::vector<FailedHookFact> failed_hooks;
  std::vector<FailedScriptletFact> failed_scriptlets;

  // No list entry and no commit: nothing worth sending.
  [[nodiscard]] bool empty() const noexcept {
    return !commit_started && pacnew.empty() && pacsave.empty() && failed_hooks.empty() && failed_scriptlets.empty();
  }
  bool operator==(const ExecutionFacts&) const = default;
};

}  // namespace holonight_packages_domain
