#include "execution_facts_recorder.h"

#include <utility>

namespace holonight_packages_transaction {

void ExecutionFactsRecorder::hookRunStarted(std::string name, std::string file_path) {
  hookRunDone();  // a start without its done closes the previous bracket first
  hook_ = OpenHook{.hook = {.name = std::move(name), .file_path = std::move(file_path)}, .failed = false};
}

void ExecutionFactsRecorder::hookRunDone() {
  if (hook_ && hook_->failed) {
    facts_.failed_hooks.push_back(std::move(hook_->hook));
  }
  hook_.reset();
}

void ExecutionFactsRecorder::packageOperationStarted(std::string package, std::string operation) {
  packageOperationDone();
  operation_ =
      OpenOperation{.operation = {.package = std::move(package), .operation = std::move(operation)}, .failed = false};
}

void ExecutionFactsRecorder::packageOperationDone() {
  if (operation_ && operation_->failed) {
    facts_.failed_scriptlets.push_back(std::move(operation_->operation));
  }
  operation_.reset();
}

void ExecutionFactsRecorder::errorLogged() {
  // Hooks never run inside a package operation; if both were open the hook is the innermost activity.
  if (hook_) {
    hook_->failed = true;
  } else if (operation_) {
    operation_->failed = true;
  }
}

void ExecutionFactsRecorder::pacnewCreated(const std::string& path) { facts_.pacnew.push_back(path + ".pacnew"); }

void ExecutionFactsRecorder::pacsaveCreated(const std::string& path) { facts_.pacsave.push_back(path + ".pacsave"); }

void ExecutionFactsRecorder::commitStarted() { facts_.commit_started = true; }

}  // namespace holonight_packages_transaction
