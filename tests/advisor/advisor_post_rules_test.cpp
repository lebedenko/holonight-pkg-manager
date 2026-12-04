// deterministic-advisor REQ-F-021..027: the post-transaction rules.
#include "advisor_fixtures.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <memory>

namespace {

using namespace holonight_advisor_testing;  // NOLINT(google-build-using-namespace)
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::Not;

ExecutionFacts reported() {
  return ExecutionFacts{
      .reported = true,
      .commit_started = true,
      .pacnew = {},
      .pacsave = {},
      .failed_hooks = {},
      .failed_scriptlets = {},
  };
}

AdvisorReport post(const std::vector<Change>& changes, const HostFacts& host, const Baseline& baseline,
                   const ExecutionFacts& facts) {
  return advise(Phase::Post, changes, host, &baseline, &facts);
}

TEST(AdvisorP1, PacnewAndPacsaveBecomeCopyableTasks) {
  ExecutionFacts facts = reported();
  facts.pacnew = {"/etc/a.conf.pacnew", "/etc/b.conf.pacnew"};
  facts.pacsave = {"/etc/c.conf.pacsave"};
  const auto report = post({}, hostRunning(), Baseline{}, facts);
  ASSERT_EQ(report.tasks.size(), 3U);
  EXPECT_EQ(report.tasks[0].kind, "pacnew");
  EXPECT_EQ(report.tasks[0].copy_text, "/etc/a.conf.pacnew");
  EXPECT_THAT(report.tasks[0].text, HasSubstr("/etc/a.conf"));
  EXPECT_EQ(report.tasks[2].kind, "pacsave");
  EXPECT_THAT(report.findings, IsEmpty());
  EXPECT_EQ(report.overall, Level::None);
}

TEST(AdvisorP2, AFailedHookNeedsManualInterventionAndIsNamed) {
  ExecutionFacts facts = reported();
  facts.failed_hooks = {
      {
          .name = "50-x.hook",
          .file_path = "/etc/pacman.d/hooks/50-x.hook",
          .kind = HookKind::Generic,
          .classified = true,
      },
  };
  const auto report = post({}, hostRunning(), Baseline{}, facts);
  ASSERT_THAT(ruleIds(report), ElementsAre("P2"));
  EXPECT_EQ(report.overall, Level::ManualIntervention);
  EXPECT_EQ(evidence(report.findings[0], "Hook"), "50-x.hook");
  EXPECT_THAT(report.findings[0].explanation, Not(HasSubstr("do not reboot until fixed")));
}

TEST(AdvisorP2, AFailedInitramfsHookSaysDoNotRebootUntilFixed) {
  ExecutionFacts facts = reported();
  facts.failed_hooks = {
      {
          .name = "90-mkinitcpio-install.hook",
          .file_path = "/usr/share/libalpm/hooks/x.hook",
          .kind = HookKind::InitramfsOrBootloader,
          .classified = true,
      },
  };
  const auto report = post({}, hostRunning(), Baseline{}, facts);
  ASSERT_THAT(ruleIds(report), ElementsAre("P2"));
  EXPECT_THAT(report.findings[0].explanation, HasSubstr("do not reboot until fixed"));
}

TEST(AdvisorP2, AnUnclassifiedHookHasNoRebootSentenceAndANote) {
  ExecutionFacts facts = reported();
  facts.failed_hooks = {{.name = "gone.hook", .file_path = "", .kind = HookKind::Generic, .classified = false}};
  const auto report = post({}, hostRunning(), Baseline{}, facts);
  ASSERT_THAT(ruleIds(report), ElementsAre("P2"));
  EXPECT_THAT(report.findings[0].explanation, Not(HasSubstr("do not reboot until fixed")));
  EXPECT_EQ(report.coverage.back().source, "hooks");
}

TEST(AdvisorP2, AFailedScriptletNamesItsPackageAndNoFailureGivesNoFinding) {
  ExecutionFacts facts = reported();
  facts.failed_scriptlets = {{.package = "example", .operation = "install"}};
  const auto report = post({}, hostRunning(), Baseline{}, facts);
  ASSERT_THAT(ruleIds(report), ElementsAre("P2"));
  EXPECT_EQ(evidence(report.findings[0], "Package"), "example");
  EXPECT_THAT(post({}, hostRunning(), Baseline{}, reported()).findings, IsEmpty());
}

TEST(AdvisorP3, ANewlyFailedUnitIsAFindingAndAPreExistingOneIsListedSeparately) {
  Baseline baseline;
  baseline.failed_queried = {Scope::System};
  baseline.failed_units = {{.name = "a.service", .scope = Scope::System, .active_state = "failed", .sub_state = ""}};
  HostFacts host = hostRunning();
  host.systemd.failed = {
      {.name = "a.service", .scope = Scope::System, .active_state = "failed", .sub_state = ""},
      {.name = "b.service", .scope = Scope::System, .active_state = "failed", .sub_state = ""},
  };
  const auto report = post({}, host, baseline, reported());
  ASSERT_THAT(ruleIds(report), ElementsAre("P3"));
  EXPECT_EQ(report.findings[0].level, Level::RestartServices);
  EXPECT_EQ(evidence(report.findings[0], "Newly failed"), "b.service (system)");
  EXPECT_THAT(report.failed_services, ElementsAre(ServiceTarget{.scope = Scope::System, .unit = "b.service"}));
  EXPECT_EQ(evidence(report.findings[0], "Already failed before the update"), "a.service (system)");
}

TEST(AdvisorP3, TheSameFailedUnitsBeforeAndAfterGiveNoFinding) {
  Baseline baseline;
  baseline.failed_queried = {Scope::User};
  baseline.failed_units = {{.name = "a.service", .scope = Scope::User, .active_state = "failed", .sub_state = ""}};
  HostFacts host = hostRunning();
  host.systemd.failed = baseline.failed_units;
  EXPECT_THAT(post({}, host, baseline, reported()).findings, IsEmpty());
}

TEST(AdvisorP3, OnlyManagersWithAKnownBaselineCanRaiseTheLevel) {
  HostFacts host = hostRunning();
  Baseline baseline;
  baseline.failed_queried = {Scope::User};
  host.systemd.failed = {{.name = "system.service", .scope = Scope::System, .active_state = "failed", .sub_state = ""}};
  const auto unknown = post({}, host, baseline, reported());
  ASSERT_EQ(unknown.findings.size(), 1U);
  EXPECT_EQ(unknown.overall, Level::None);
  EXPECT_EQ(evidence(unknown.findings[0], "Failed"), "system.service (system)");
  host.systemd.failed.push_back(
      {.name = "user.service", .scope = Scope::User, .active_state = "failed", .sub_state = ""});
  const auto mixed = post({}, host, baseline, reported());
  ASSERT_EQ(mixed.findings.size(), 2U);
  EXPECT_EQ(mixed.overall, Level::RestartServices);
  EXPECT_EQ(evidence(mixed.findings[0], "Newly failed"), "user.service (user)");
}

TEST(AdvisorP4, OnlyOldFilesOfActuallyChangedPackagesCanMatch) {
  Baseline baseline;
  baseline.processes = processTable({}, false);
  baseline.old_packages = std::make_shared<const std::vector<PackageFacts>>(std::vector{
      package("libfoo", "1-1", {"usr/lib/libfoo.so.1"}),
      package("unchanged", "1-1", {"usr/lib/unchanged.so"}),
  });
  HostFacts host = hostRunning();
  host.packages = {package("libfoo", "2-1", {"usr/lib/libfoo.so.2"})};
  host.processes = processTable(
      {{.pid = 42, .name = "kate", .mapped = {}, .deleted = {"usr/lib/libfoo.so.2", "usr/lib/unchanged.so"}}}, false);
  EXPECT_THAT(ruleIds(post({upgrade("libfoo")}, host, baseline, reported())), IsEmpty());

  host.processes = processTable({{.pid = 42, .name = "kate", .mapped = {}, .deleted = {"usr/lib/libfoo.so.1"}}}, false);
  EXPECT_THAT(ruleIds(post({}, host, baseline, reported())), IsEmpty());
  const auto report = post({upgrade("libfoo")}, host, baseline, reported());
  ASSERT_THAT(ruleIds(report), ElementsAre("P4"));
  EXPECT_EQ(evidence(report.findings[0], "Process"), "kate (42)");
  EXPECT_EQ(evidence(report.findings[0], "Replaced file"), "/usr/lib/libfoo.so.1");
  ASSERT_EQ(report.affected_processes.size(), 1U);
  EXPECT_EQ(report.affected_processes[0].pid, 42);
  EXPECT_EQ(report.affected_processes[0].file, "/usr/lib/libfoo.so.1");
  EXPECT_THAT(ruleIds(post({removal("libfoo")}, host, baseline, reported())), ElementsAre("P4"));

  baseline.processes = host.processes;
  EXPECT_THAT(ruleIds(post({upgrade("libfoo")}, host, baseline, reported())), IsEmpty());
  baseline.old_packages.reset();
  EXPECT_TRUE(post({upgrade("libfoo")}, host, baseline, reported()).partial());
}

TEST(AdvisorP5, AMissingModuleDirectoryOfTheRunningKernelRecommendsAReboot) {
  HostFacts host = hostRunning();
  host.kernel.module_directory = holonight_packages_advisor::ModuleDirectoryState::Missing;
  const auto report = post({}, host, Baseline{}, reported());
  ASSERT_THAT(ruleIds(report), ElementsAre("P5"));
  EXPECT_EQ(evidence(report.findings[0], "Missing directory"), "/usr/lib/modules/7.3.6-arch1-2");
  host.kernel.module_directory = ModuleDirectoryState::Unknown;
  EXPECT_THAT(ruleIds(post({}, host, Baseline{}, reported())), IsEmpty());
  host.kernel.module_directory = ModuleDirectoryState::Present;
  EXPECT_THAT(post({}, host, Baseline{}, reported()).findings, IsEmpty());
}

TEST(AdvisorU1Post, AnActiveUnitAfterTheTransactionIsDetected) {
  HostFacts host = hostRunning();
  host.packages = {package("example", "2-1", {"usr/lib/systemd/system/example.service"})};
  host.systemd.units = {
      {.name = "example.service", .scope = Scope::System, .active_state = "active", .sub_state = "running"},
  };
  const auto report = post({upgrade("example")}, host, Baseline{}, reported());
  ASSERT_THAT(ruleIds(report), ElementsAre("U1"));
  EXPECT_TRUE(report.findings[0].title.starts_with("Detected: "));
  EXPECT_THAT(report.restart_services, ElementsAre(ServiceTarget{.scope = Scope::System, .unit = "example.service"}));
}

TEST(AdvisorPostOnly, PreRulesDoNotRunAfterTheTransaction) {
  HostFacts host = hostRunning();
  host.packages = {kernelPackage("linux", "7.3.6-arch1-2")};
  EXPECT_THAT(post({upgrade("linux"), upgrade("intel-ucode")}, host, Baseline{}, reported()).findings, IsEmpty());
}

}  // namespace
