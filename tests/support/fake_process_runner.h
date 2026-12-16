#pragma once

#include "holonight_packages_build/process_runner.h"
#include "holonight_packages_build_runner/qt_process_runner.h"

#include <QTimer>

#include <algorithm>
#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace holonight_packages_testing {

// What a started (asynchronous) fake process does: its output chunks, then its result, unless it stalls until
// terminate().
struct FakeScript {
  std::vector<std::string> chunks;
  holonight_packages_build::ProcessResult result;
  bool stall = false;
  int delay_ms = 0;  // the result arrives this long after the start (aur-bulk-update T-022)
};

class FakeRunningProcess final : public holonight_packages_build::RunningProcess {
 public:
  explicit FakeRunningProcess(holonight_packages_build::ProcessEvents events) : events_(std::move(events)) {}

  void terminate() override {
    ++terminations;
    if (running_) {
      finish(holonight_packages_build::ProcessResult{
          .outcome = holonight_packages_build::ProcessOutcome::Interrupted,
          .exit_code = -1,
          .output = {},
          .errors = {},
      });
    }
  }
  [[nodiscard]] bool running() const override { return running_; }

  // Delivered on the event loop, as the real runner does.
  void emitLater(std::string chunk) {
    QTimer::singleShot(0, [weak = weak_, chunk = std::move(chunk)] {
      if (auto self = weak.lock(); self && self->running_ && self->events_.output) {
        self->events_.output(chunk);
      }
    });
  }
  void finishLater(holonight_packages_build::ProcessResult result, int delay_ms = 0) {
    QTimer::singleShot(delay_ms, [weak = weak_, result = std::move(result)] {
      if (auto self = weak.lock(); self && self->running_) {
        self->finish(result);
      }
    });
  }

  int terminations = 0;

 private:
  friend class FakeProcessRunner;
  void finish(const holonight_packages_build::ProcessResult& result) {
    running_ = false;
    auto callback = events_.finished;
    QTimer::singleShot(0, [callback, result] {
      if (callback) {
        callback(result);
      }
    });
  }

  holonight_packages_build::ProcessEvents events_;
  bool running_ = true;
  std::weak_ptr<FakeRunningProcess> weak_;
};

// aur-build-workflow DESIGN 10.1. Records every process. run() (git) goes to a real QtProcessRunner unless `on_run`
// answers it, so the git steps run against file:// fixtures; start() (systemd-run) is always scripted by `on_start`
// and never spawns anything.
class FakeProcessRunner final : public holonight_packages_build::ProcessRunner {
 public:
  using RunHandler = std::function<std::optional<holonight_packages_build::ProcessResult>(
      const holonight_packages_build::ProcessSpec&, const holonight_packages_build::RunOptions&)>;
  using StartHandler = std::function<FakeScript(const holonight_packages_build::ProcessSpec&)>;

  holonight_packages_build::ProcessResult run(const holonight_packages_build::ProcessSpec& spec,
                                              const holonight_packages_build::RunOptions& options) override {
    runs.push_back(spec);
    if (on_run) {
      if (auto answer = on_run(spec, options)) {
        if (options.on_output && !answer->output.empty()) {
          options.on_output(answer->output);
          answer->output.clear();
        }
        return *answer;
      }
    }
    return real_.run(spec, options);
  }

  std::shared_ptr<holonight_packages_build::RunningProcess> start(
      const holonight_packages_build::ProcessSpec& spec, holonight_packages_build::ProcessEvents events) override {
    starts.push_back(spec);
    auto process = std::make_shared<FakeRunningProcess>(std::move(events));
    process->weak_ = process;
    started.push_back(process);
    FakeScript script = on_start ? on_start(spec) : FakeScript{};
    for (std::string& chunk : script.chunks) {
      process->emitLater(std::move(chunk));
    }
    if (!script.stall) {
      process->finishLater(script.result, script.delay_ms);
    }
    return process;
  }

  void interrupt() override {
    ++interrupts;
    real_.interrupt();
  }

  // The number of recorded runs whose arguments contain `word`.
  [[nodiscard]] std::size_t runsWith(const std::string& word) const {
    return static_cast<std::size_t>(std::ranges::count_if(
        runs, [&](const auto& spec) { return std::ranges::find(spec.arguments, word) != spec.arguments.end(); }));
  }
  // Every program started, in order (run and start).
  [[nodiscard]] std::vector<std::string> programs() const {
    std::vector<std::string> names;
    names.reserve(runs.size() + starts.size());
    for (const auto& spec : runs) {
      names.push_back(spec.arguments.empty() ? std::string() : spec.arguments.front());
    }
    for (const auto& spec : starts) {
      names.push_back(spec.arguments.empty() ? std::string() : spec.arguments.front());
    }
    return names;
  }

  RunHandler on_run;
  StartHandler on_start;
  std::vector<holonight_packages_build::ProcessSpec> runs;
  std::vector<holonight_packages_build::ProcessSpec> starts;
  std::vector<std::shared_ptr<FakeRunningProcess>> started;
  std::atomic<int> interrupts{0};  // interrupt() may come from another thread

 private:
  holonight_packages_build_runner::QtProcessRunner real_{std::chrono::milliseconds(200)};
};

}  // namespace holonight_packages_testing
