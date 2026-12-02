#pragma once

#include "execution_facts_recorder.h"

#include <alpm.h>
#include <filesystem>
#include <string>
#include <vector>

namespace holonight_packages_transaction {

// The libalpm side of ExecutionFactsRecorder: feeds it one event. Hook run brackets, package operation brackets and the
// .pacnew/.pacsave events are used; every other event is ignored. `hookDirs` are the session's hook directories in
// libalpm's search order.
void recordExecutionEvent(ExecutionFactsRecorder& recorder, const alpm_event_t& event,
                          const std::vector<std::filesystem::path>& hookDirs);

// The hook file libalpm ran for the hook `name`: the last directory that holds it wins, as in libalpm, where a later
// directory overrides an earlier one. Empty when no directory holds it.
[[nodiscard]] std::string resolveHookFile(const std::string& name, const std::vector<std::filesystem::path>& hookDirs);

}  // namespace holonight_packages_transaction
