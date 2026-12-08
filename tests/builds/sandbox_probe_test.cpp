#include "holonight_packages_build_runner/sandbox_probe.h"

#include "fake_clock.h"
#include "fake_process_runner.h"
#include "fake_user_unit_manager.h"

#include <QTemporaryDir>

#include <filesystem>
#include <fstream>
#include <gmock/gmock.h>
#include <gtest/gtest.h>

namespace holonight_packages_build_runner {
namespace {

using holonight_packages_build::ProcessOutcome;
using holonight_packages_build::ProcessResult;
using holonight_packages_build::ProcessSpec;
using holonight_packages_build::RunOptions;
using holonight_packages_build::SandboxFailure;
using holonight_packages_domain::BuildReason;
using holonight_packages_testing::FakeClock;
using holonight_packages_testing::FakeProcessRunner;
using holonight_packages_testing::FakeUserUnitManager;
using ::testing::Contains;
using ::testing::HasSubstr;
using namespace std::chrono_literals;

ProcessResult exited(int code, std::string errors = {}) {
  return ProcessResult{.outcome = ProcessOutcome::Exited, .exit_code = code, .output = {}, .errors = std::move(errors)};
}

SandboxFailure rejected(std::string property) {
  return SandboxFailure{.reason = BuildReason::SandboxPropertyRejected, .property = std::move(property)};
}

class SandboxProbeTest : public ::testing::Test {
 protected:
  QTemporaryDir temp_;
  std::filesystem::path root_ = std::filesystem::path(temp_.path().toStdString());
  std::shared_ptr<FakeProcessRunner> processes_ = std::make_shared<FakeProcessRunner>();
  std::shared_ptr<FakeUserUnitManager> units_ = std::make_shared<FakeUserUnitManager>();
  std::shared_ptr<FakeClock> clock_ = std::make_shared<FakeClock>();

  SandboxProbe probe(const ProcessResult& answer) {
    processes_->on_run = [answer](const ProcessSpec& spec, const RunOptions&) -> std::optional<ProcessResult> {
      EXPECT_EQ(spec.arguments.front(), "/usr/bin/systemd-run");
      return answer;
    };
    std::filesystem::create_directories(root_ / "tmp");
    return SandboxProbe(processes_, units_, clock_,
                        ProbeConfig{
                            .work = root_ / "cache" / "builds",
                            .canary = root_ / "home" / ".cache" / "holonight-packages" / "probe-canary",
                            .host_tmp = root_ / "tmp",
                            .cpu_count = 4,
                            .limits = {},
                            .client = SandboxClient{.environment = {"PATH=/usr/bin"}},
                            .new_probe_id = [] { return std::string("0a1b2c3d"); },
                        });
  }
};

// aur-build-workflow T-026, REQ-F-029.
TEST_F(SandboxProbeTest, ARejectedProtectHomeRefusesAndNamesIt) {
  SandboxProbe seen = probe(exited(11));
  EXPECT_EQ(seen.check(), rejected("ProtectHome"));
  ASSERT_EQ(processes_->runs.size(), 1U);
  const auto& arguments = processes_->runs.front().arguments;
  EXPECT_THAT(arguments, Contains("--unit=holonight-probe-0a1b2c3d"));
  EXPECT_THAT(arguments, Contains("--property=ProtectHome=tmpfs"));
  EXPECT_THAT(arguments, Contains(HasSubstr("CANARY=" + (root_ / "home").string())));

  SandboxProbe unknown = probe(exited(1, "Unknown assignment: ProtectHome=tmpfs\n"));
  EXPECT_EQ(unknown.check(), rejected("ProtectHome"));
  // The probe leaves neither its box nor the canary behind.
  EXPECT_FALSE(std::filesystem::exists(root_ / "cache" / "builds" / "probe-0a1b2c3d"));
  EXPECT_FALSE(std::filesystem::exists(root_ / "home" / ".cache" / "holonight-packages" / "probe-canary"));
}

TEST_F(SandboxProbeTest, NoNamespacesRefusesWithZeroStarts) {
  SandboxProbe noNamespaces = probe(exited(226));
  EXPECT_EQ(noNamespaces.check(),
            (SandboxFailure{.reason = BuildReason::SandboxNamespacesUnavailable, .property = {}}));
  EXPECT_TRUE(processes_->starts.empty());
  // The answer is cached for 10 minutes, then asked again.
  EXPECT_TRUE(noNamespaces.check().has_value());
  EXPECT_EQ(noNamespaces.runs(), 1);
  clock_->advance(std::chrono::minutes(11));
  EXPECT_TRUE(noNamespaces.check().has_value());
  EXPECT_EQ(noNamespaces.runs(), 2);

  SandboxProbe noBus = probe(exited(1, "Failed to connect to bus: No medium found\n"));
  EXPECT_EQ(noBus.check(), (SandboxFailure{.reason = BuildReason::SandboxUnavailable, .property = {}}));
  SandboxProbe missing =
      probe(ProcessResult{.outcome = ProcessOutcome::FailedToStart, .exit_code = -1, .output = {}, .errors = {}});
  EXPECT_EQ(missing.check(), (SandboxFailure{.reason = BuildReason::SandboxUnavailable, .property = {}}));
  EXPECT_TRUE(processes_->starts.empty());
}

TEST_F(SandboxProbeTest, AFailedCgroupLimitNamesTheProperty) {
  EXPECT_EQ(probe(exited(15)).check(), rejected("MemoryMax"));
  EXPECT_EQ(probe(exited(16)).check(), rejected("TasksMax"));
  EXPECT_EQ(probe(exited(17)).check(), rejected("CPUQuota"));
  EXPECT_EQ(probe(exited(18)).check(),
            (SandboxFailure{.reason = BuildReason::SandboxLimitsUnverifiable, .property = {}}));
  EXPECT_THAT(processes_->runs.back().arguments, Contains(HasSubstr("EXPECT_CPU=300000 100000")));
}

TEST_F(SandboxProbeTest, AVisibleSessionProcessListNamesPrivatePids) {
  EXPECT_EQ(probe(exited(19)).check(), rejected("PrivatePIDs"));
}

TEST_F(SandboxProbeTest, APassingProbeWithAHostMarkerNamesPrivateTmpAndATimeoutStopsTheUnit) {
  SandboxProbe passing = probe(exited(0));
  EXPECT_FALSE(passing.check().has_value());

  processes_->on_run = [this](const ProcessSpec&, const RunOptions&) -> std::optional<ProcessResult> {
    std::ofstream(root_ / "tmp" / "holonight-probe-marker") << "";  // the unit wrote into the host /tmp
    return exited(0);
  };
  SandboxProbe leaking(processes_, units_, clock_,
                       ProbeConfig{
                           .work = root_ / "cache" / "builds",
                           .canary = root_ / "home" / "probe-canary",
                           .host_tmp = root_ / "tmp",
                           .cpu_count = 1,
                           .limits = {},
                           .client = {},
                           .new_probe_id = [] { return std::string("0a1b2c3e"); },
                       });
  EXPECT_EQ(leaking.check(), rejected("PrivateTmp"));
  EXPECT_FALSE(std::filesystem::exists(root_ / "tmp" / "holonight-probe-marker"));

  SandboxProbe stalled =
      probe(ProcessResult{.outcome = ProcessOutcome::TimedOut, .exit_code = -1, .output = {}, .errors = {}});
  EXPECT_EQ(stalled.check(), (SandboxFailure{.reason = BuildReason::SandboxUnavailable, .property = {}}));
  EXPECT_THAT(units_->stops, Contains("holonight-probe-0a1b2c3d"));
}

}  // namespace
}  // namespace holonight_packages_build_runner
