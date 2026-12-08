#include "holonight_packages_build_runner/qt_process_runner.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QTest>

#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <optional>
#include <string>

namespace holonight_packages_build_runner {
namespace {

using holonight_packages_build::ProcessEvents;
using holonight_packages_build::ProcessOutcome;
using holonight_packages_build::ProcessResult;
using holonight_packages_build::ProcessSpec;
using holonight_packages_build::RunOptions;
using ::testing::HasSubstr;
using namespace std::chrono_literals;

// Ignores SIGTERM after saying so: only SIGKILL ends it.
constexpr const char* kStubborn = "trap 'echo got-term' TERM; echo ready; while :; do sleep 0.02; done";

ProcessSpec shell(const char* script) {
  return ProcessSpec{
      .arguments = {"/bin/sh", "-c", script},
      .environment = {"PATH=/usr/bin"},
      .working_directory = {},
      .merge_channels = false,
  };
}

// aur-build-workflow T-024, REQ-F-001, REQ-C-001.
TEST(QtProcessRunnerTest, KillSendsTermThenKillAndClearsTheEnvironment) {
  ::setenv("HOLONIGHT_LEAK_CANARY", "leaked", 1);  // NOLINT(concurrency-mt-unsafe): single-threaded test setup
  QtProcessRunner runner(300ms);
  const ProcessResult env = runner.run(
      ProcessSpec{
          .arguments = {"/usr/bin/env"},
          .environment = {"ONLY=this"},
          .working_directory = {},
          .merge_channels = false,
      },
      RunOptions{});
  ASSERT_TRUE(env.succeeded()) << env.errors;
  EXPECT_EQ(env.output, "ONLY=this\n");

  // Asynchronous: terminate() sends SIGTERM (the trap prints), then SIGKILL after the grace time.
  std::string output;
  std::optional<ProcessResult> finished;
  auto process = runner.start(shell(kStubborn), ProcessEvents{
                                                    .output = [&](std::string_view chunk) { output += chunk; },
                                                    .finished = [&](const ProcessResult& result) { finished = result; },
                                                });
  ASSERT_TRUE(QTest::qWaitFor([&] { return output.contains("ready"); }, 5000));
  QElapsedTimer elapsed;
  elapsed.start();
  process->terminate();
  ASSERT_TRUE(QTest::qWaitFor([&] { return finished.has_value(); }, 5000));
  EXPECT_GE(elapsed.elapsed(), 250);
  EXPECT_THAT(output, HasSubstr("got-term"));
  EXPECT_EQ(finished->outcome, ProcessOutcome::Interrupted);
  EXPECT_FALSE(process->running());

  // Blocking: the timeout stops it the same way.
  elapsed.restart();
  const ProcessResult timed = runner.run(
      shell(kStubborn), RunOptions{.timeout = 200ms, .output_limit = 1024, .error_limit = 1024, .on_output = {}});
  EXPECT_EQ(timed.outcome, ProcessOutcome::TimedOut);
  EXPECT_THAT(timed.output, HasSubstr("got-term"));
  EXPECT_GE(elapsed.elapsed(), 450);
}

// The build unit runs with merged channels (SandboxRunner). Reading the absent error channel of a merged process
// dereferenced a null read buffer on the first output chunk (VM gate, 2026-12-08).
TEST(QtProcessRunnerTest, StartWithMergedChannelsForwardsBothStreams) {
  QtProcessRunner runner(200ms);
  std::string output;
  std::optional<ProcessResult> finished;
  ProcessSpec spec = shell("echo out; echo err >&2; sleep 0.05; echo late");
  spec.merge_channels = true;
  auto process = runner.start(spec, ProcessEvents{
                                        .output = [&](std::string_view chunk) { output += chunk; },
                                        .finished = [&](const ProcessResult& result) { finished = result; },
                                    });
  ASSERT_TRUE(QTest::qWaitFor([&] { return finished.has_value(); }, 5000));
  EXPECT_EQ(finished->outcome, ProcessOutcome::Exited);
  EXPECT_EQ(finished->exit_code, 0);
  EXPECT_THAT(output, HasSubstr("out\n"));
  EXPECT_THAT(output, HasSubstr("err\n"));
  EXPECT_THAT(output, HasSubstr("late\n"));
}

TEST(QtProcessRunnerTest, OutputLimitInterruptAndStartFailure) {
  QtProcessRunner runner(200ms);
  const ProcessResult limited =
      runner.run(shell("yes x"), RunOptions{.timeout = 5s, .output_limit = 1000, .error_limit = 1024, .on_output = {}});
  EXPECT_EQ(limited.outcome, ProcessOutcome::OutputLimit);
  EXPECT_EQ(limited.output.size(), 1000U);

  std::size_t streamed = 0;
  const ProcessResult refused = runner.run(shell("yes x"), RunOptions{
                                                               .timeout = 5s,
                                                               .output_limit = 1000,
                                                               .error_limit = 1024,
                                                               .on_output =
                                                                   [&](std::string_view chunk) {
                                                                     streamed += chunk.size();
                                                                     return streamed < 5000;
                                                                   },
                                                           });
  EXPECT_EQ(refused.outcome, ProcessOutcome::OutputLimit);
  EXPECT_TRUE(refused.output.empty());

  const ProcessResult missing = runner.run(
      ProcessSpec{
          .arguments = {"/nonexistent/program"},
          .environment = {},
          .working_directory = {},
          .merge_channels = false,
      },
      RunOptions{});
  EXPECT_EQ(missing.outcome, ProcessOutcome::FailedToStart);

  const ProcessResult failed = runner.run(shell("echo oops >&2; exit 3"), RunOptions{});
  EXPECT_EQ(failed.outcome, ProcessOutcome::Exited);
  EXPECT_EQ(failed.exit_code, 3);
  EXPECT_EQ(failed.errors, "oops\n");

  runner.interrupt();  // before a run: does not affect the next run
  EXPECT_TRUE(runner.run(shell("exit 0"), RunOptions{}).succeeded());
}

}  // namespace
}  // namespace holonight_packages_build_runner
