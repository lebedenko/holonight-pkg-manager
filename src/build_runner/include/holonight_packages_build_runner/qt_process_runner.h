#pragma once

#include "holonight_packages_build/process_runner.h"

#include <atomic>
#include <chrono>

namespace holonight_packages_build_runner {

// The production ProcessRunner over Qt's process class (the one production file that starts processes, rule B-002). The
// child gets exactly the spec's environment (nothing is inherited), /dev/null as stdin, and is stopped with SIGTERM,
// then SIGKILL after `kill_grace`.
class QtProcessRunner final : public holonight_packages_build::ProcessRunner {
 public:
  explicit QtProcessRunner(std::chrono::milliseconds kill_grace = std::chrono::seconds(5));

  [[nodiscard]] holonight_packages_build::ProcessResult run(
      const holonight_packages_build::ProcessSpec& spec, const holonight_packages_build::RunOptions& options) override;
  [[nodiscard]] std::shared_ptr<holonight_packages_build::RunningProcess> start(
      const holonight_packages_build::ProcessSpec& spec, holonight_packages_build::ProcessEvents events) override;
  void interrupt() override;

 private:
  std::chrono::milliseconds kill_grace_;
  std::atomic<bool> interrupt_requested_{false};
};

}  // namespace holonight_packages_build_runner
