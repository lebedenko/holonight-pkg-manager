// deterministic-advisor REQ-NF-001, REQ-NF-002, REQ-NF-004 and the live read-only check of REQ-F-013. Release only and
// not a CTest gate (`task bench:advisor`). This is the one test that reads the host's /proc, /sys, /usr/lib/modules
// and the local package database (REQ-C-004); it changes nothing.
#include "DBusSystemdPort.h"
#include "QtConcurrentWorkRunner.h"
#include "holonight_packages_advisor/advisor.h"
#include "holonight_packages_application/advisor_service.h"
#include "holonight_packages_backends/alpm_local_package_facts_source.h"
#include "holonight_packages_backends/alpm_package_source.h"
#include "holonight_packages_backends/pacman_defaults.h"
#include "holonight_packages_platform/host_facts_collector.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QTest>
#include <QTimer>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <gtest/gtest.h>
#include <iostream>
#include <sys/utsname.h>
#include <unistd.h>

namespace {

namespace advisor = holonight_packages_advisor;
namespace platform = holonight_packages_platform;
using Clock = std::chrono::steady_clock;

constexpr int kRuns = 5;

std::string release() {
  utsname host{};
  return ::uname(&host) == 0 ? std::string(std::begin(host.release), std::ranges::find(host.release, '\0'))
                             : std::string();
}

std::unique_ptr<platform::HostFactsCollector> hostCollector() {
  return platform::makeSystemCollector({
      .roots = {.proc = "/proc", .sys = "/sys", .modules = "/usr/lib/modules", .src = "/usr/src"},
      .kernel_release = release(),
      .uid = static_cast<std::uint32_t>(::getuid()),
      .packages = std::make_shared<holonight_packages_backends::AlpmLocalPackageFactsSource>(
          holonight_packages_backends::kDefaultPacmanRoot, holonight_packages_backends::kDefaultPacmanDatabasePath),
      .systemd = std::make_shared<DBusSystemdPort>(),
  });
}

// A full-upgrade-sized change set: 300 installed packages, each "upgraded".
std::vector<advisor::Change> fullUpgrade() {
  holonight_packages_backends::AlpmPackageSource source(holonight_packages_backends::kDefaultPacmanRoot,
                                                        holonight_packages_backends::kDefaultPacmanDatabasePath);
  const auto installed = source.enumerateInstalledPackages();
  std::vector<advisor::Change> changes;
  if (installed) {
    for (const auto& package : *installed) {
      if (changes.size() == 300) {
        break;
      }
      changes.push_back({
          .name = package.name,
          .old_version = package.installedVersion,
          .new_version = package.installedVersion + ".1",
          .kind = advisor::ChangeKind::Upgrade,
          .replaced_by = {},
      });
    }
  }
  return changes;
}

template <typename Work>
double medianMs(Work work) {
  std::vector<double> times;
  for (int run = 0; run < kRuns; ++run) {
    const auto start = Clock::now();
    work();
    times.push_back(std::chrono::duration<double, std::milli>(Clock::now() - start).count());
  }
  std::ranges::sort(times);
  return times[kRuns / 2];
}

TEST(AdvisorBench, AFullUpgradePreReportTakesAtMostOneSecond) {
  const auto collector = hostCollector();
  const auto changes = fullUpgrade();
  ASSERT_EQ(changes.size(), 300U);
  advisor::AdvisorReport report;
  const double median = medianMs([&] {
    const auto host = collector->collect(platform::CollectPurpose::PreReport, changes);
    report = advisor::advise(advisor::Phase::Pre, changes, host);
  });
  std::cout << "REQ-NF-001 pre-report median of " << kRuns << ": " << median << " ms; " << report.findings.size()
            << " findings, headline \"" << report.headline << "\"\n";
  EXPECT_LE(median, 1000.0);
}

TEST(AdvisorBench, TheBaselineAddsAtMostTwoHundredMilliseconds) {
  const auto collector = hostCollector();
  const auto changes = fullUpgrade();
  const double median =
      medianMs([&] { static_cast<void>(collector->collect(platform::CollectPurpose::Baseline, changes)); });
  std::cout << "REQ-NF-002 baseline median of " << kRuns << ": " << median << " ms\n";
  EXPECT_LE(median, 200.0);
}

TEST(AdvisorBench, TheEventLoopStaysResponsiveWhileAPreReportRuns) {
  QtConcurrentWorkRunner runner;
  holonight_packages_application::AdvisorService service(runner, hostCollector(), &platform::readHookFile);
  qint64 worst = 0;
  QElapsedTimer since;
  QTimer probe;
  probe.setInterval(10);
  QObject::connect(&probe, &QTimer::timeout, [&] { worst = std::max(worst, since.restart() - 10); });
  bool done = false;
  auto changes = fullUpgrade();  // built before the probe starts: only the advisor's own time on this thread counts
  since.start();
  probe.start();
  service.startPreReport(std::move(changes), [&done](const advisor::AdvisorReport&) { done = true; });
  ASSERT_TRUE(QTest::qWaitFor([&done] { return done; }, 10000));
  probe.stop();
  std::cout << "REQ-NF-004 largest event delay beyond the 10 ms timer: " << worst << " ms\n";
  EXPECT_LT(worst, 50);
}

// REQ-F-013, live and read-only: a synthetic upgrade of the installed NVIDIA module package, computed against the real
// /proc and /sys and never executed.
TEST(AdvisorLiveCheck, ASyntheticNvidiaOpenUpgradeIsRebootStronglyRecommendedWithTheLoadedVersion) {
  std::ifstream version_file("/sys/module/nvidia/version");
  std::string loaded;
  if (!(version_file >> loaded)) {
    GTEST_SKIP() << "no NVIDIA module is loaded on this host";
  }
  const std::vector<advisor::Change> changes{
      {
          .name = "nvidia-open",
          .old_version = "installed",
          .new_version = "next",
          .kind = advisor::ChangeKind::Upgrade,
          .replaced_by = {},
      },
  };
  const auto host = hostCollector()->collect(platform::CollectPurpose::PreReport, changes);
  if (host.packages.empty()) {
    GTEST_SKIP() << "nvidia-open is not installed on this host";
  }
  const auto report = advisor::advise(advisor::Phase::Pre, changes, host);
  const auto lock_finding = std::ranges::find(report.findings, std::string("G1"), &advisor::Finding::rule_id);
  ASSERT_NE(lock_finding, report.findings.end());
  EXPECT_EQ(lock_finding->level, advisor::Level::RebootStronglyRecommended);
  const auto row =
      std::ranges::find(lock_finding->evidence, std::string("Module version"), &advisor::EvidenceRow::label);
  ASSERT_NE(row, lock_finding->evidence.end());
  EXPECT_EQ(row->value, loaded);
  std::cout << "REQ-F-013 live check: " << lock_finding->title << "; module version " << row->value << "\n";
  for (const auto& evidence : lock_finding->evidence) {
    std::cout << "  " << evidence.label << ": " << evidence.value << "\n";
  }
}

}  // namespace

int main(int argc, char** argv) {
  QCoreApplication application(argc, argv);
  testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
