#pragma once

#include "holonight_packages_domain/execution_facts.h"

#include <optional>
#include <string>

namespace holonight_packages_transaction {

// Turns the ordered libalpm event and log stream of one execution into ExecutionFacts (deterministic-advisor DESIGN
// D-5, SPIKES S-1). It never sees message text: an error-level log call between a hook's run start and done marks that
// hook failed, and one between a package operation's start and done marks that operation failed (libalpm runs the
// install script inside the operation and has no scriptlet bracket of its own). An error outside every bracket is not
// attributed. Libalpm-free; the adapter in the drivers feeds it from the event and log callbacks, which run on one
// thread in the order libalpm made them.
class ExecutionFactsRecorder {
 public:
  void hookRunStarted(std::string name, std::string file_path);
  void hookRunDone();
  void packageOperationStarted(std::string package, std::string operation);
  void packageOperationDone();
  void errorLogged();
  // `path` is libalpm's event string: the absolute path without the suffix (SPIKES S-1, result 4).
  void pacnewCreated(const std::string& path);
  void pacsaveCreated(const std::string& path);
  void commitStarted();

  [[nodiscard]] const holonight_packages_domain::ExecutionFacts& facts() const noexcept { return facts_; }
  [[nodiscard]] bool anyFailure() const noexcept {
    return !facts_.failed_hooks.empty() || !facts_.failed_scriptlets.empty();
  }

 private:
  struct OpenHook {
    holonight_packages_domain::FailedHookFact hook;
    bool failed = false;
  };
  struct OpenOperation {
    holonight_packages_domain::FailedScriptletFact operation;
    bool failed = false;
  };

  holonight_packages_domain::ExecutionFacts facts_;
  std::optional<OpenHook> hook_;
  std::optional<OpenOperation> operation_;
};

}  // namespace holonight_packages_transaction
