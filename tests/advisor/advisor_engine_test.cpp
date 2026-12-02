// deterministic-advisor REQ-F-001..008: the engine, the report model, aggregation and wording.
#include "advisor_fixtures.h"
#include "holonight_packages_advisor/unit_files.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <stdexcept>

namespace {

using namespace holonight_advisor_testing;  // NOLINT(google-build-using-namespace)
using ::testing::ElementsAre;
using ::testing::IsEmpty;

TEST(AdvisorEngine, TheSevenLevelsAreOrderedAsSpecified) {
  EXPECT_LT(Level::None, Level::RestartApplication);
  EXPECT_LT(Level::RestartApplication, Level::RestartServices);
  EXPECT_LT(Level::RestartServices, Level::LogOut);
  EXPECT_LT(Level::LogOut, Level::RebootRecommended);
  EXPECT_LT(Level::RebootRecommended, Level::RebootStronglyRecommended);
  EXPECT_LT(Level::RebootStronglyRecommended, Level::ManualIntervention);
  EXPECT_EQ(levelName(Level::ManualIntervention), "Manual intervention required");
  EXPECT_EQ(levelName(Level::RestartServices), "Restart affected services");
}

TEST(AdvisorEngine, AReportWithoutFindingsIsNoneAndFullCoverageReadsNoActionNeeded) {
  const auto report = pre({upgrade("vim")}, hostRunning());
  EXPECT_THAT(report.findings, IsEmpty());
  EXPECT_EQ(report.overall, Level::None);
  EXPECT_FALSE(report.partial());
  EXPECT_EQ(report.headline, "No action needed");
}

TEST(AdvisorEngine, PartialCoverageWithoutFindingsReadsNoActionDetectedAndKeepsTheNote) {
  HostFacts host = hostRunning();
  host.coverage.push_back({.source = "systemd", .text = "no system bus"});
  const auto report = pre({upgrade("vim")}, host);
  EXPECT_TRUE(report.partial());
  EXPECT_EQ(report.headline, "No action detected");
  EXPECT_THAT(report.coverage, ElementsAre(CoverageNote{.source = "systemd", .text = "no system bus"}));
}

TEST(AdvisorEngine, TheOverallLevelIsTheHighestAndTheHeadlineItsName) {
  HostFacts host = hostRunning();
  host.packages = {kernelPackage("linux", "7.3.6-arch1-2")};
  host.processes = processTable({{.pid = 10, .name = "kate", .mapped = {"usr/bin/vim"}}});
  host.packages.push_back(package("vim", "1-1", {"usr/bin/vim"}));
  const auto report = pre({upgrade("linux"), upgrade("vim")}, host);
  EXPECT_THAT(ruleIds(report), ElementsAre("K1", "L1"));  // level descending
  EXPECT_EQ(report.overall, Level::RebootRecommended);
  EXPECT_EQ(report.headline, "Reboot recommended");
}

TEST(AdvisorEngine, TitlesArePrefixedExpectedBeforeAndDetectedAfter) {
  HostFacts host = hostRunning();
  host.packages = {kernelPackage("linux", "7.3.6-arch1-2")};
  EXPECT_TRUE(pre({upgrade("linux")}, host).findings.at(0).title.starts_with("Expected: "));
  host.kernel.module_directory = holonight_packages_advisor::ModuleDirectoryState::Missing;
  const auto post = advise(Phase::Post, std::vector{upgrade("linux")}, host);
  ASSERT_FALSE(post.findings.empty());
  EXPECT_TRUE(post.findings.at(0).title.starts_with("Detected: "));
}

TEST(AdvisorEngine, AnInfoFindingNeverRaisesTheLevelAndAnInfoOnlyReportReadsNoAction) {
  HostFacts host = hostRunning();
  host.packages = {kernelPackage("linux-lts", "6.12.1-1-lts")};
  const auto report = pre({upgrade("linux-lts")}, host);
  ASSERT_THAT(ruleIds(report), ElementsAre("K2"));
  EXPECT_EQ(report.findings[0].severity, Severity::Info);
  EXPECT_EQ(report.overall, Level::None);
  EXPECT_EQ(report.headline, "No action needed");
}

TEST(AdvisorEngine, TasksNeverRaiseTheLevel) {
  ExecutionFacts facts{
      .reported = true,
      .commit_started = true,
      .pacnew = {"/etc/a.pacnew", "/etc/b.pacnew"},
      .pacsave = {},
      .failed_hooks = {},
      .failed_scriptlets = {},
  };
  const Baseline baseline;
  const auto report = advise(Phase::Post, std::vector<Change>{}, hostRunning(), &baseline, &facts);
  EXPECT_EQ(report.tasks.size(), 2U);
  EXPECT_EQ(report.overall, Level::None);
}

TEST(AdvisorEngine, APostReportWithoutBaselineOrFactsNotesWhatIsMissing) {
  const auto report = advise(Phase::Post, std::vector<Change>{}, hostRunning());
  std::vector<std::string> sources;
  sources.reserve(report.coverage.size());
  for (const auto& note : report.coverage) {
    sources.push_back(note.source);
  }
  EXPECT_THAT(sources, ElementsAre("baseline", "execution"));
  EXPECT_EQ(report.headline, "No action detected");
}

// REQ-F-008: a later rule input (Phase 5b) adds a Manual intervention finding without changing the report type.
TEST(AdvisorEngine, AnExtraRuleCanAddAManualInterventionFindingWithEvidence) {
  const std::vector<ExtraRule> extra{
      [](const RuleContext&, RuleOutput& out) {
        out.finding({
            .rule_id = "News",
            .severity = Severity::Action,
            .level = Level::ManualIntervention,
            .title = "an announcement requires manual steps",
            .explanation = "",
            .evidence = {{.label = "Announcement", .value = "example"}},
        });
      },
  };
  const auto report = advise(Phase::Pre, std::vector<Change>{}, hostRunning(), nullptr, nullptr, extra);
  EXPECT_EQ(report.overall, Level::ManualIntervention);
  ASSERT_EQ(report.findings.size(), 1U);
  EXPECT_THAT(report.findings[0].evidence, ElementsAre(EvidenceRow{.label = "Announcement", .value = "example"}));
}

// REQ-F-036: a rule that throws loses only its own findings.
TEST(AdvisorEngine, ARuleThatThrowsKeepsTheOtherFindingsAndAddsANote) {
  HostFacts host = hostRunning();
  host.packages = {kernelPackage("linux", "7.3.6-arch1-2")};
  const std::vector<ExtraRule> extra{[](const RuleContext&, RuleOutput&) { throw std::runtime_error("broken"); }};
  const auto report =
      advise(Phase::Pre, std::vector{upgrade("linux"), upgrade("intel-ucode")}, host, nullptr, nullptr, extra);
  EXPECT_THAT(ruleIds(report), ElementsAre("K1", "B1"));
  ASSERT_EQ(report.coverage.size(), 1U);
  EXPECT_EQ(report.coverage[0].source, "engine");
}

// REQ-F-002: every change kind is accepted; an install of a package not in the local database matches no file rule.
TEST(AdvisorEngine, AllFourChangeKindsAreAcceptedAndANewPackageMatchesNoFileRule) {
  HostFacts host = hostRunning();
  host.loaded_modules = {"newmod"};
  host.processes = processTable({{.pid = 1, .name = "p", .mapped = {"usr/lib/libnew.so"}}});
  const Change replaced{
      .name = "old",
      .old_version = "1",
      .new_version = "2",
      .kind = ChangeKind::Replace,
      .replaced_by = "new",
  };
  const auto report = pre({install("fresh"), upgrade("u"), removal("r"), replaced}, host);
  EXPECT_THAT(report.findings, IsEmpty());
}

TEST(AdvisorEngine, ShippedUnitsAreServicesDirectlyInTheUnitDirectories) {
  const std::vector<std::string> files{
      "usr/lib/systemd/system/sshd.service",
      "usr/lib/systemd/system/sshd.socket",
      "usr/lib/systemd/user/pipewire.service",
      "usr/lib/systemd/system/getty@.service",
      "usr/lib/systemd/system/multi-user.target.wants/sshd.service",
  };
  const auto units = shippedUnits(files);
  ASSERT_EQ(units.size(), 3U);
  EXPECT_EQ(units[0], (ShippedUnit{.name = "sshd.service", .scope = Scope::System}));
  EXPECT_EQ(units[1], (ShippedUnit{.name = "pipewire.service", .scope = Scope::User}));
  EXPECT_EQ(units[2].pattern(), "getty@*.service");
  EXPECT_TRUE(units[2].matches("getty@tty1.service"));
  EXPECT_FALSE(units[2].matches("getty@.service"));
}

TEST(AdvisorEngine, BaselineNotesAreMarkedAsBeforeTheUpdate) {
  Baseline baseline;
  baseline.coverage.push_back({.source = "processes", .text = "7 processes not inspected."});
  HostFacts host = hostRunning();
  host.coverage.push_back({.source = "processes", .text = "7 processes not inspected."});
  const ExecutionFacts facts{
      .reported = true,
      .commit_started = true,
      .pacnew = {},
      .pacsave = {},
      .failed_hooks = {},
      .failed_scriptlets = {},
  };
  const auto report = advise(Phase::Post, std::vector<Change>{}, host, &baseline, &facts);
  ASSERT_EQ(report.coverage.size(), 2U);
  EXPECT_EQ(report.coverage[0].text, "7 processes not inspected.");
  EXPECT_EQ(report.coverage[1].text, "Before the update: 7 processes not inspected.");
}

}  // namespace
