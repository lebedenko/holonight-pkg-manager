// deterministic-advisor REQ-F-009..020, REQ-NF-003: the pre-transaction rules.
#include "advisor_fixtures.h"

#include <chrono>
#include <gmock/gmock.h>
#include <gtest/gtest.h>

namespace {

using namespace holonight_advisor_testing;  // NOLINT(google-build-using-namespace)
using ::testing::ElementsAre;
using ::testing::IsEmpty;

constexpr const char* kRelease = "7.3.6-arch1-2";

// ---- K1, K2 ----

TEST(AdvisorK1, AnUpgradeOfTheRunningKernelRecommendsAReboot) {
  HostFacts host = hostRunning();
  host.packages = {kernelPackage("linux", kRelease)};
  const auto report = pre({upgrade("linux", "7.3.6.arch1-2", "7.3.7.arch1-1")}, host);
  ASSERT_THAT(ruleIds(report), ElementsAre("K1"));
  EXPECT_EQ(report.findings[0].level, Level::RebootRecommended);
  EXPECT_EQ(evidence(report.findings[0], "Running kernel"), kRelease);
  EXPECT_EQ(evidence(report.findings[0], "Installed version"), "7.3.6.arch1-2");
  EXPECT_EQ(evidence(report.findings[0], "New version"), "7.3.7.arch1-1");
}

TEST(AdvisorK1, ARemovalOfTheRunningKernelRecommendsAReboot) {
  HostFacts host = hostRunning();
  host.packages = {kernelPackage("linux", kRelease)};
  const auto report = pre({removal("linux")}, host);
  ASSERT_THAT(ruleIds(report), ElementsAre("K1"));
  EXPECT_EQ(evidence(report.findings[0], "New version"), "removed");
}

TEST(AdvisorK1, TheKernelIsFoundByItsPkgbaseFileWhenThePackageNameDiffers) {
  HostFacts host = hostRunning(kRelease, "linux");
  host.packages = {kernelPackage("linux-custom-split", kRelease)};
  EXPECT_THAT(ruleIds(pre({upgrade("linux-custom-split")}, host)), ElementsAre("K1"));
}

TEST(AdvisorK1, AnUnrelatedUpgradeOrAMissingModuleDirectoryGivesNoK1) {
  HostFacts host = hostRunning();
  host.packages = {kernelPackage("linux", kRelease), package("vim", "1", {"usr/bin/vim"})};
  EXPECT_THAT(pre({upgrade("vim")}, host).findings, IsEmpty());
  host.kernel.module_directory = holonight_packages_advisor::ModuleDirectoryState::Missing;
  EXPECT_THAT(pre({upgrade("linux")}, host).findings, IsEmpty());
}

TEST(AdvisorK2, AnotherKernelPackageIsInformationOnly) {
  HostFacts host = hostRunning();
  host.packages = {kernelPackage("linux", kRelease), kernelPackage("linux-lts", "6.12.1-1-lts")};
  const auto report = pre({upgrade("linux-lts")}, host);
  ASSERT_THAT(ruleIds(report), ElementsAre("K2"));
  EXPECT_EQ(report.findings[0].severity, Severity::Info);
  EXPECT_EQ(report.overall, Level::None);
}

// ---- G1 ----

PackageFacts nvidiaOpen() {
  return package("nvidia-open", "620.73.04-3",
                 {
                     "usr/lib/modules/" + std::string(kRelease) + "/extramodules/nvidia.ko.zst",
                     "usr/lib/modules/" + std::string(kRelease) + "/extramodules/nvidia-uvm.ko.zst",
                 },
                 {
                     {.name = "linux", .op = DependencyOp::None, .version = ""},
                     {.name = "nvidia-utils", .op = DependencyOp::Equal, .version = "620.73.04"},
                 });
}

TEST(AdvisorG1, AnUpgradeOfTheUserspaceHalfOfALockGroupIsRebootStronglyRecommended) {
  HostFacts host = hostRunning();
  host.loaded_modules = {"nvidia", "nvidia_uvm"};
  host.module_versions = {{"nvidia", "620.73.04"}};
  host.packages = {package("nvidia-utils", "620.73.04-1", {"usr/bin/nvidia-smi"}), nvidiaOpen()};
  const auto report = pre({upgrade("nvidia-utils", "620.73.04-1", "625.10-1")}, host);
  ASSERT_THAT(ruleIds(report), ElementsAre("G1"));
  const Finding& lock_finding = report.findings[0];
  EXPECT_EQ(lock_finding.level, Level::RebootStronglyRecommended);
  EXPECT_EQ(evidence(lock_finding, "Module version"), "620.73.04");
  EXPECT_EQ(evidence(lock_finding, "Changed package"), "nvidia-utils");
  EXPECT_EQ(evidence(lock_finding, "New version"), "625.10-1");
  EXPECT_EQ(evidence(lock_finding, "Lock group"), "nvidia-open, nvidia-utils");
}

TEST(AdvisorG1, ADependencyThatIsNotAnExactPinDoesNotJoinTheGroup) {
  HostFacts host = hostRunning();
  host.loaded_modules = {"nvidia"};
  PackageFacts module = nvidiaOpen();
  module.depends[1].op = DependencyOp::GreaterEqual;
  host.packages = {package("nvidia-utils", "620.73.04-1", {"usr/bin/nvidia-smi"}), module};
  EXPECT_THAT(pre({upgrade("nvidia-utils")}, host).findings, IsEmpty());
}

TEST(AdvisorG1, AModulePackageWhoseModuleIsNotLoadedGivesNoFinding) {
  HostFacts host = hostRunning();
  host.loaded_modules = {"snd_hda_intel"};
  host.packages = {nvidiaOpen()};
  EXPECT_THAT(pre({upgrade("nvidia-open")}, host).findings, IsEmpty());
}

TEST(AdvisorG1, ALoadedModuleFromADkmsTreeIsRecognised) {
  HostFacts host = hostRunning();
  host.loaded_modules = {"example"};
  PackageFacts dkms = package("example-dkms", "1.0-1", {"usr/src/example-1.0/dkms.conf"});
  dkms.dkms_trees = {{.directory = "usr/src/example-1.0", .modules = {"example"}}};
  host.packages = {dkms};
  EXPECT_THAT(ruleIds(pre({upgrade("example-dkms")}, host)), ElementsAre("G1"));
  host.loaded_modules = {"other"};
  EXPECT_THAT(pre({upgrade("example-dkms")}, host).findings, IsEmpty());
}

TEST(AdvisorG1, InTreeModulesOfTheKernelPackageGiveOnlyK1) {
  HostFacts host = hostRunning();
  host.loaded_modules = {"amdgpu"};
  host.packages = {kernelPackage("linux", kRelease)};
  EXPECT_THAT(ruleIds(pre({upgrade("linux")}, host)), ElementsAre("K1"));
}

TEST(AdvisorG1, WithoutAModuleVersionFileTheVersionRowIsOmitted) {
  HostFacts host = hostRunning();
  host.loaded_modules = {"nvidia"};
  host.packages = {nvidiaOpen()};
  const auto report = pre({upgrade("nvidia-open")}, host);
  ASSERT_THAT(ruleIds(report), ElementsAre("G1"));
  EXPECT_EQ(evidence(report.findings[0], "Module version"), "<absent>");
}

// ---- B1, NoSafeRestart ----

TEST(AdvisorB1, MicrocodeAndFirmwareRecommendAReboot) {
  for (const char* name : {"intel-ucode", "amd-ucode", "linux-firmware-amdgpu", "linux-firmware"}) {
    const auto report = pre({upgrade(name)}, hostRunning());
    EXPECT_THAT(ruleIds(report), ElementsAre("B1")) << name;
    EXPECT_EQ(report.overall, Level::RebootRecommended) << name;
  }
}

TEST(AdvisorB1, SimilarNamesDoNotMatch) {
  EXPECT_THAT(pre({upgrade("vim")}, hostRunning()).findings, IsEmpty());
  EXPECT_THAT(pre({upgrade("intel-ucode-extra")}, hostRunning()).findings, IsEmpty());
}

TEST(AdvisorNoSafeRestart, TheMessageBusRecommendsAReboot) {
  EXPECT_THAT(ruleIds(pre({upgrade("dbus-broker")}, hostRunning())), ElementsAre("NoSafeRestart"));
  EXPECT_THAT(ruleIds(pre({upgrade("dbus")}, hostRunning())), ElementsAre("NoSafeRestart"));
  EXPECT_THAT(pre({upgrade("dbus-broker-units")}, hostRunning()).findings, IsEmpty());
}

// ---- L1 ----

std::vector<ProcessSpec> sessionOf(std::size_t total, std::size_t affected) {
  std::vector<ProcessSpec> specs;
  specs.reserve(total);
  for (std::size_t i = 0; i < total; ++i) {
    specs.push_back({
        .pid = static_cast<std::int32_t>(100 + i),
        .name = "p" + std::to_string(i),
        .mapped = {i < affected ? "usr/lib/libc.so.6" : "usr/lib/libother.so"},
        .deleted = {},
    });
  }
  return specs;
}

AdvisorReport l1Report(std::size_t total, std::size_t affected) {
  HostFacts host = hostRunning();
  host.packages = {package("libchanged", "1-1", {"usr/lib/libc.so.6"})};
  host.processes = processTable(sessionOf(total, affected));
  return pre({upgrade("libchanged")}, host);
}

TEST(AdvisorL1, AProcessMappingAChangedFileNeedsARestartAndIsNamed) {
  const auto report = l1Report(50, 1);
  ASSERT_THAT(ruleIds(report), ElementsAre("L1"));
  EXPECT_EQ(report.findings[0].level, Level::RestartApplication);
  EXPECT_EQ(evidence(report.findings[0], "Process"), "p0 (100)");
  EXPECT_EQ(evidence(report.findings[0], "Mapped file"), "/usr/lib/libc.so.6");
}

TEST(AdvisorL1, NoProcessMappingAChangedFileGivesNoFinding) { EXPECT_THAT(l1Report(5, 0).findings, IsEmpty()); }

TEST(AdvisorL1, EscalationToLogOutFollowsTheThreshold) {
  EXPECT_EQ(l1Report(10, 9).findings.at(0).level, Level::LogOut);              // 9 of 10
  EXPECT_EQ(l1Report(10, 10).findings.at(0).level, Level::LogOut);             // every process
  EXPECT_EQ(l1Report(10, 8).findings.at(0).level, Level::RestartApplication);  // 8 of 10
  EXPECT_EQ(l1Report(9, 9).findings.at(0).level, Level::RestartApplication);   // below the minimum
  EXPECT_EQ(l1Report(50, 1).findings.at(0).level, Level::RestartApplication);  // one of fifty
}

// ---- U1 ----

TEST(AdvisorU1, AnActiveUnitOfAChangedPackageNeedsARestart) {
  HostFacts host = hostRunning();
  host.packages = {package("example", "1-1", {"usr/lib/systemd/system/example.service"})};
  host.systemd.units = {
      {.name = "example.service", .scope = Scope::System, .active_state = "active", .sub_state = "running"},
  };
  const auto report = pre({upgrade("example")}, host);
  ASSERT_THAT(ruleIds(report), ElementsAre("U1"));
  EXPECT_EQ(report.findings[0].level, Level::RestartServices);
  EXPECT_EQ(evidence(report.findings[0], "Unit"), "example.service");
  EXPECT_EQ(evidence(report.findings[0], "Manager"), "system");
}

TEST(AdvisorU1, AnInactiveUnitOrAUnitOfTheOtherManagerGivesNoFinding) {
  HostFacts host = hostRunning();
  host.packages = {package("example", "1-1", {"usr/lib/systemd/system/example.service"})};
  host.systemd.units = {
      {.name = "example.service", .scope = Scope::System, .active_state = "inactive", .sub_state = "dead"},
      {.name = "example.service", .scope = Scope::User, .active_state = "active", .sub_state = "running"},
  };
  EXPECT_THAT(pre({upgrade("example")}, host).findings, IsEmpty());
}

TEST(AdvisorU1, AnInstanceOfATemplateUnitMatches) {
  HostFacts host = hostRunning();
  host.packages = {package("agetty", "1-1", {"usr/lib/systemd/system/getty@.service"})};
  host.systemd.units = {
      {.name = "getty@tty1.service", .scope = Scope::System, .active_state = "active", .sub_state = "running"},
  };
  EXPECT_THAT(ruleIds(pre({upgrade("agetty")}, host)), ElementsAre("U1"));
}

// ---- REQ-F-020, REQ-NF-003 ----

TEST(AdvisorLocalDatabaseOnly, AnInstalledPackagesOwnListIsUsedForUpgrades) {
  HostFacts host = hostRunning();
  host.packages = {package("tool", "1-1", {"usr/bin/tool"})};
  host.processes = processTable({{.pid = 1, .name = "tool", .mapped = {"usr/bin/tool"}}});
  EXPECT_THAT(ruleIds(pre({upgrade("tool")}, host)), ElementsAre("L1"));
  EXPECT_THAT(pre({install("tool2")}, host).findings, IsEmpty());
}

// A host-sized fixture (about 400 processes, 20 000 map entries) and a full-upgrade-sized change set (300 packages,
// 150 000 files) stay far inside the one-second budget (REQ-NF-001), because the index is set-based.
TEST(AdvisorScale, AFullUpgradeSizedReportStaysInsideTheBudget) {
  HostFacts host = hostRunning();
  std::vector<Change> changes;
  for (int pkg = 0; pkg < 300; ++pkg) {
    std::vector<std::string> files;
    files.reserve(500);
    for (int file = 0; file < 500; ++file) {
      files.push_back("usr/lib/pkg" + std::to_string(pkg) + "/file" + std::to_string(file));
    }
    host.packages.push_back(package("pkg" + std::to_string(pkg), "1-1", std::move(files)));
    changes.push_back(upgrade("pkg" + std::to_string(pkg)));
  }
  std::vector<ProcessSpec> specs;
  for (int i = 0; i < 400; ++i) {
    ProcessSpec spec{.pid = i + 1, .name = "p", .mapped = {}, .deleted = {}};
    for (int map = 0; map < 50; ++map) {
      spec.mapped.push_back("usr/lib/pkg" + std::to_string((i + map) % 300) + "/file" + std::to_string(map));
    }
    specs.push_back(std::move(spec));
  }
  host.processes = processTable(specs);
  const auto start = std::chrono::steady_clock::now();
  const auto report = pre(changes, host);
  const auto elapsed = std::chrono::steady_clock::now() - start;
  EXPECT_THAT(ruleIds(report), ElementsAre("L1"));
  EXPECT_LT(elapsed, std::chrono::milliseconds(1000));
}

}  // namespace
