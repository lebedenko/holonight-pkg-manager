// deterministic-advisor REQ-NF-001, REQ-NF-002, REQ-NF-004 and the live read-only check of REQ-F-013. Release only and
// not a CTest gate (`task bench:advisor`). This is the one test that reads the host's /proc, /sys, /usr/lib/modules
// and the local package database (REQ-C-004); it changes nothing.
#include "DBusSystemdPort.h"
#include "QtConcurrentWorkRunner.h"
#include "holonight_packages_advisor/advisor.h"
#include "holonight_packages_advisor/arch_news.h"
#include "holonight_packages_application/advisor_service.h"
#include "holonight_packages_application/arch_news_input.h"
#include "holonight_packages_backends/alpm_local_package_facts_source.h"
#include "holonight_packages_backends/alpm_package_source.h"
#include "holonight_packages_backends/pacman_defaults.h"
#include "holonight_packages_persistence/json_news_cache_store.h"
#include "holonight_packages_platform/host_facts_collector.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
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

// ---- arch-news-matching REQ-NF-001, REQ-NF-002: synthetic data only, so these two read nothing from the host. ----

namespace news_bench {

namespace domain = holonight_packages_domain;
using std::chrono::days;
using std::chrono::sys_seconds;

constexpr sys_seconds kNow{std::chrono::sys_days{std::chrono::year{2026} / 12 / 3}};
constexpr int kItems = 100;
constexpr int kPackages = 300;

std::string packageName(int index) { return "pkg-" + std::to_string(index); }

// 100 items of about 300 bytes, a third of them naming one of the changed packages, one in three of those manual.
domain::NewsCache cacheOf100() {
  domain::NewsCache cache;
  cache.checked_at = kNow - std::chrono::hours{1};
  cache.fetched_at = cache.checked_at;
  cache.etag = "\"bench\"";
  for (int i = 0; i < kItems; ++i) {
    std::string title = i % 3 == 0 ? packageName(i) + " update requires manual intervention" : "Unrelated news item";
    title += " " + std::string(static_cast<std::size_t>(120 - std::min<std::size_t>(120, title.size())), 'x');
    cache.items.push_back({.guid = "tag:archlinux.org,2026:/news/bench-" + std::to_string(i) + "/",
                           .title = std::move(title),
                           .link = "https://archlinux.org/news/bench-" + std::to_string(i) + "/",
                           .published = kNow - days{i * 3}});
  }
  return cache;
}

std::vector<advisor::Change> upgradeOf300() {
  std::vector<advisor::Change> changes;
  changes.reserve(kPackages);
  for (int i = 0; i < kPackages; ++i) {
    changes.push_back({.name = packageName(i),
                       .old_version = "1-1",
                       .new_version = "2-1",
                       .kind = advisor::ChangeKind::Upgrade,
                       .replaced_by = {}});
  }
  return changes;
}

advisor::HostFacts hostOf300() {
  advisor::HostFacts host;
  host.packages.reserve(kPackages);
  for (int i = 0; i < kPackages; ++i) {
    advisor::PackageFacts facts;
    facts.name = packageName(i);
    facts.version = "1-1";
    facts.install_date = (kNow - days{200}).time_since_epoch().count();
    host.packages.push_back(std::move(facts));
  }
  return host;
}

class NewsBench : public ::testing::Test {
 protected:
  void SetUp() override { ASSERT_TRUE(directory_.isValid()); }
  [[nodiscard]] std::filesystem::path file() const {
    return std::filesystem::path(directory_.path().toStdString()) / "arch-news.json";
  }

 private:
  QTemporaryDir directory_;
};

TEST_F(NewsBench, ReadAndMatch100Items) {
  holonight_packages_persistence::JsonNewsCacheStore store(file());
  ASSERT_TRUE(store.save(cacheOf100()).has_value());
  const auto changes = upgradeOf300();
  const auto host = hostOf300();

  advisor::NewsRuleInput input;
  const double read_ms = medianMs([&] { input = holonight_packages_application::buildNewsInput(store, kNow); });
  ASSERT_EQ(input.items.size(), static_cast<std::size_t>(kItems));
  advisor::AdvisorReport with_news;
  const double with_ms = medianMs([&] {
    const std::array<advisor::ExtraRule, 1> rules{advisor::makeArchNewsRule(input)};
    with_news = advisor::advise(advisor::Phase::Pre, changes, host, nullptr, nullptr, rules);
  });
  const double without_ms = medianMs([&] { (void)advisor::advise(advisor::Phase::Pre, changes, host); });
  const auto news_findings =
      std::ranges::count_if(with_news.findings, [](const auto& finding) { return finding.news.has_value(); });
  EXPECT_EQ(news_findings, 23);  // i % 3 == 0 and published after the install date 200 days ago
  const double rule_ms = std::max(0.0, with_ms - without_ms);
  std::cout << "NewsBench.ReadAndMatch100Items: read " << read_ms << " ms, rule " << rule_ms << " ms (advise with "
            << with_ms << " ms, without " << without_ms << " ms), read+rule " << read_ms + rule_ms
            << " ms, budget 1 ms (REQ-NF-001, median of " << kRuns << ")\n";
}

TEST_F(NewsBench, Write100Items) {
  holonight_packages_persistence::JsonNewsCacheStore store(file());
  const auto cache = cacheOf100();
  bool saved = true;
  const double write_ms = medianMs([&] { saved = saved && store.save(cache).has_value(); });
  EXPECT_TRUE(saved);
  std::cout << "NewsBench.Write100Items: " << write_ms << " ms for " << std::filesystem::file_size(file())
            << " bytes, budget 5 ms (REQ-NF-002, median of " << kRuns << ", includes fsync)\n";
}

}  // namespace news_bench

}  // namespace

int main(int argc, char** argv) {
  QCoreApplication application(argc, argv);
  testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
