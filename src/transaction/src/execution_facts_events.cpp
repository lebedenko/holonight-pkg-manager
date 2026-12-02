#include "execution_facts_events.h"

#include <ranges>
#include <system_error>

namespace holonight_packages_transaction {
namespace {

std::string_view operationName(alpm_package_operation_t operation) {
  switch (operation) {
    case ALPM_PACKAGE_INSTALL:
      return "install";
    case ALPM_PACKAGE_UPGRADE:
      return "upgrade";
    case ALPM_PACKAGE_REINSTALL:
      return "reinstall";
    case ALPM_PACKAGE_DOWNGRADE:
      return "downgrade";
    case ALPM_PACKAGE_REMOVE:
      return "remove";
  }
  return "change";
}

std::string text(const char* value) { return value != nullptr ? std::string(value) : std::string(); }

}  // namespace

std::string resolveHookFile(const std::string& name, const std::vector<std::filesystem::path>& hookDirs) {
  if (name.empty() || name.contains('/')) {
    return {};
  }
  for (const auto& dir : std::views::reverse(hookDirs)) {
    std::error_code error;
    const auto candidate = dir / name;
    if (std::filesystem::is_regular_file(candidate, error)) {
      return candidate.string();
    }
  }
  return {};
}

void recordExecutionEvent(ExecutionFactsRecorder& recorder, const alpm_event_t& event,
                          const std::vector<std::filesystem::path>& hookDirs) {
  switch (event.type) {
    case ALPM_EVENT_HOOK_RUN_START: {
      std::string name = text(event.hook_run.name);
      std::string file = resolveHookFile(name, hookDirs);
      recorder.hookRunStarted(std::move(name), std::move(file));
      break;
    }
    case ALPM_EVENT_HOOK_RUN_DONE:
      recorder.hookRunDone();
      break;
    case ALPM_EVENT_PACKAGE_OPERATION_START: {
      const auto& operation = event.package_operation;
      alpm_pkg_t* pkg = operation.newpkg != nullptr ? operation.newpkg : operation.oldpkg;
      recorder.packageOperationStarted(pkg != nullptr ? text(alpm_pkg_get_name(pkg)) : std::string(),
                                       std::string(operationName(operation.operation)));
      break;
    }
    case ALPM_EVENT_PACKAGE_OPERATION_DONE:
      recorder.packageOperationDone();
      break;
    case ALPM_EVENT_PACNEW_CREATED:
      recorder.pacnewCreated(text(event.pacnew_created.file));
      break;
    case ALPM_EVENT_PACSAVE_CREATED:
      recorder.pacsaveCreated(text(event.pacsave_created.file));
      break;
    default:
      break;
  }
}

}  // namespace holonight_packages_transaction
