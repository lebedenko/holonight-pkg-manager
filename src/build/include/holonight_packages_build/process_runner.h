#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

// aur-build-workflow DESIGN 3.2, D-3: the only way the build workflow starts a process. Production uses
// QtProcessRunner (holonight_packages_build_runner); tests use a scripted fake. The service starts only git and
// systemd-run (REQ-F-001).
namespace holonight_packages_build {

struct ProcessSpec {
  std::vector<std::string> arguments;    // the program (an absolute path) first
  std::vector<std::string> environment;  // "NAME=value": the whole environment of the child, nothing is inherited
  std::filesystem::path working_directory;
  bool merge_channels = false;  // stderr joins stdout (the build unit's log)

  bool operator==(const ProcessSpec&) const = default;
};

enum class ProcessOutcome : std::uint8_t {
  Exited,  // ended by itself; see exit_code
  FailedToStart,
  Crashed,      // ended by a signal it did not get from the runner
  TimedOut,     // the runner stopped it at the timeout
  Interrupted,  // interrupt() or terminate() stopped it
  OutputLimit,  // it wrote more than allowed, or the output sink refused more
};

struct ProcessResult {
  ProcessOutcome outcome = ProcessOutcome::Exited;
  int exit_code = -1;
  std::string output;  // collected stdout (empty when RunOptions::on_output streamed it)
  std::string errors;  // stderr, cut at RunOptions::error_limit

  [[nodiscard]] bool succeeded() const { return outcome == ProcessOutcome::Exited && exit_code == 0; }
};

struct RunOptions {
  std::chrono::milliseconds timeout{std::chrono::seconds(300)};
  std::size_t output_limit = std::size_t{1024} * 1024;  // collected stdout beyond this stops the process
  std::size_t error_limit = std::size_t{64} * 1024;     // stderr beyond this is dropped
  // When set, stdout goes here chunk by chunk instead of being collected; returning false stops the process.
  std::function<bool(std::string_view chunk)> on_output;
};

// A process started by ProcessRunner::start.
class RunningProcess {
 public:
  RunningProcess() = default;
  RunningProcess(const RunningProcess&) = delete;
  RunningProcess(RunningProcess&&) = delete;
  RunningProcess& operator=(const RunningProcess&) = delete;
  RunningProcess& operator=(RunningProcess&&) = delete;
  virtual ~RunningProcess();

  // SIGTERM, then SIGKILL after the runner's grace time; the outcome is Interrupted.
  virtual void terminate() = 0;
  [[nodiscard]] virtual bool running() const = 0;
};

struct ProcessEvents {
  std::function<void(std::string_view chunk)> output;         // stdout (with stderr when merged), in order
  std::function<void(const ProcessResult& result)> finished;  // once, after the last output
};

class ProcessRunner {
 public:
  ProcessRunner() = default;
  ProcessRunner(const ProcessRunner&) = delete;
  ProcessRunner(ProcessRunner&&) = delete;
  ProcessRunner& operator=(const ProcessRunner&) = delete;
  ProcessRunner& operator=(ProcessRunner&&) = delete;
  virtual ~ProcessRunner();

  // Runs to the end on the calling thread, at most `options.timeout`.
  [[nodiscard]] virtual ProcessResult run(const ProcessSpec& spec, const RunOptions& options) = 0;
  // Starts and returns at once; the events arrive on the calling thread's event loop, never inline.
  [[nodiscard]] virtual std::shared_ptr<RunningProcess> start(const ProcessSpec& spec, ProcessEvents events) = 0;
  // Thread-safe: stops the run() in progress (Interrupted). A later run() is not affected.
  virtual void interrupt() = 0;
};

}  // namespace holonight_packages_build
