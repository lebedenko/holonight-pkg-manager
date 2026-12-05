// deterministic-advisor REQ-F-002, 035, 042, 044, REQ-C-003: the advisor's inputs and use case.
#include "holonight_packages_application/advisor_service.h"

#include "fake_clock.h"
#include "holonight_packages_application/advisor_inputs.h"
#include "holonight_packages_persistence/cache_locations.h"
#include "holonight_packages_persistence/json_aur_status_store.h"
#include "manual_work_runner.h"

#include <QDir>
#include <QDirIterator>
#include <QTemporaryDir>

#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <thread>

namespace {

using namespace holonight_packages_application;  // NOLINT(google-build-using-namespace)
namespace advisor = holonight_packages_advisor;
namespace domain = holonight_packages_domain;
namespace platform = holonight_packages_platform;
using holonight_packages_testing::ManualWorkRunner;
using ::testing::ElementsAre;
using ::testing::IsEmpty;

// ---- advisor_inputs ----

TEST(AdvisorInputs, AnInstallRemovePlanMapsByItsVersions) {
  domain::ResolvedPlan plan;
  plan.changes = {
      {
          .name = "app",
          .kind = domain::ChangeKind::Target,
          .old_version = "",
          .new_version = "1",
          .repository = "core",
          .download_bytes = 0,
      },
      {
          .name = "lib",
          .kind = domain::ChangeKind::Dependency,
          .old_version = "1",
          .new_version = "2",
          .repository = "core",
          .download_bytes = 0,
      },
      {
          .name = "old",
          .kind = domain::ChangeKind::Orphan,
          .old_version = "3",
          .new_version = "",
          .repository = "",
          .download_bytes = 0,
      },
  };
  const auto changes = changesFromPlan(plan);
  ASSERT_EQ(changes.size(), 3U);
  EXPECT_EQ(changes[0].kind, advisor::ChangeKind::Install);
  EXPECT_EQ(changes[1].kind, advisor::ChangeKind::Upgrade);
  EXPECT_EQ(changes[2].kind, advisor::ChangeKind::Remove);
}

TEST(AdvisorInputs, AnUpgradePlanMapsUpgradesReplacementsAndNewDependencies) {
  domain::ResolvedPlan plan;
  plan.action = domain::PlanAction::Upgrade;
  plan.upgrade = domain::UpgradeDetail{};
  plan.upgrade->upgrades = {{.name = "linux", .old_version = "1", .new_version = "2", .repository = "core"}};
  plan.upgrade->replacements = {
      {.old_name = "nvidia", .old_version = "5", .new_name = "nvidia-open", .new_version = "6", .repository = "extra"},
  };
  plan.upgrade->new_dependencies = {{.name = "dep", .version = "1", .repository = "core"}};
  const auto changes = changesFromPlan(plan);
  ASSERT_EQ(changes.size(), 3U);
  EXPECT_EQ(changes[0], (advisor::Change{.name = "linux",
                                         .old_version = "1",
                                         .new_version = "2",
                                         .kind = advisor::ChangeKind::Upgrade,
                                         .replaced_by = {}}));
  EXPECT_EQ(changes[1], (advisor::Change{.name = "nvidia",
                                         .old_version = "5",
                                         .new_version = "6",
                                         .kind = advisor::ChangeKind::Replace,
                                         .replaced_by = "nvidia-open"}));
  EXPECT_EQ(changes[2].kind, advisor::ChangeKind::Install);
}

TEST(AdvisorInputs, AResultsChangedListAndTheFactsAreConverted) {
  const std::vector<domain::ChangedPackage> changed{
      {.name = "a", .action = domain::ChangeAction::Install, .old_version = "", .new_version = "1"},
      {.name = "b", .action = domain::ChangeAction::Install, .old_version = "1", .new_version = "2"},
      {.name = "c", .action = domain::ChangeAction::Remove, .old_version = "1", .new_version = ""},
  };
  const auto changes = changesFromResult(changed);
  ASSERT_EQ(changes.size(), 3U);
  EXPECT_EQ(changes[0].kind, advisor::ChangeKind::Install);
  EXPECT_EQ(changes[1].kind, advisor::ChangeKind::Upgrade);
  EXPECT_EQ(changes[2].kind, advisor::ChangeKind::Remove);
  domain::ExecutionFacts facts;
  facts.reported = true;
  facts.pacnew = {"/etc/x.pacnew"};
  facts.failed_hooks = {{.name = "h.hook", .file_path = "/h/h.hook"}};
  facts.failed_scriptlets = {{.package = "p", .operation = "remove"}};
  const auto converted = toAdvisorFacts(facts);
  EXPECT_TRUE(converted.reported);
  EXPECT_THAT(converted.pacnew, ElementsAre("/etc/x.pacnew"));
  ASSERT_EQ(converted.failed_hooks.size(), 1U);
  EXPECT_FALSE(converted.failed_hooks[0].classified);
  EXPECT_EQ(converted.failed_scriptlets[0].operation, "remove");
}

// ---- AdvisorService ----

class RecordingCollector final : public platform::FactCollector {
 public:
  std::vector<std::thread::id>* threads = nullptr;
  advisor::HostFacts* script = nullptr;
  [[nodiscard]] std::string_view id() const noexcept override { return "recording"; }
  [[nodiscard]] bool wanted(platform::CollectPurpose /*purpose*/) const noexcept override { return true; }
  [[nodiscard]] std::expected<void, platform::CollectorError> collect(platform::CollectContext& context) override {
    if (threads != nullptr) {
      threads->push_back(std::this_thread::get_id());
    }
    if (script != nullptr) {
      context.host->systemd.failed = script->systemd.failed;
      context.host->processes = script->processes;
      context.host->packages = script->packages;
      context.host->kernel = script->kernel;
    }
    return {};
  }
};

std::shared_ptr<platform::HostFactsCollector> collectorWith(std::vector<std::thread::id>* threads,
                                                            advisor::HostFacts* script) {
  auto recording = std::make_unique<RecordingCollector>();
  recording->threads = threads;
  recording->script = script;
  std::vector<std::unique_ptr<platform::FactCollector>> list;
  list.push_back(std::move(recording));
  return std::make_shared<platform::HostFactsCollector>(std::move(list));
}

const ChangeSet kChanges{
    {.name = "linux", .old_version = "1", .new_version = "2", .kind = advisor::ChangeKind::Upgrade, .replaced_by = {}},
};

TEST(AdvisorService, APreReportIsDeliveredAndAnAbandonedOneIsNot) {
  ManualWorkRunner runner;
  runner.deferred = true;
  advisor::HostFacts script;
  script.kernel = {
      .release = "r",
      .running_pkgbase = "linux",
      .module_directory = holonight_packages_advisor::ModuleDirectoryState::Present,
  };
  script.packages = {
      {
          .name = "linux",
          .version = "1",
          .files = {"usr/lib/modules/r/pkgbase"},
          .depends = {},
          .provides = {},
          .dkms_trees = {},
      },
  };
  AdvisorService service(runner, collectorWith(nullptr, &script), {});
  std::optional<advisor::AdvisorReport> delivered;
  service.startPreReport(kChanges, [&](advisor::AdvisorReport report) { delivered = std::move(report); });
  service.abandonPreReport();
  runner.runPending();
  EXPECT_FALSE(delivered.has_value());
  service.startPreReport(kChanges, [&](advisor::AdvisorReport report) { delivered = std::move(report); });
  runner.runPending();
  ASSERT_TRUE(delivered.has_value());
  EXPECT_EQ(delivered->overall, advisor::Level::RebootRecommended);
}

TEST(AdvisorService, ALaterPreReportReplacesAnEarlierOne) {
  ManualWorkRunner runner;
  runner.deferred = true;
  AdvisorService service(runner, collectorWith(nullptr, nullptr), {});
  int first = 0;
  service.startPreReport(kChanges, [&](const advisor::AdvisorReport&) { ++first; });
  auto earlier_work = std::exchange(runner.work_, nullptr);
  auto earlier_done = std::exchange(runner.done_, nullptr);
  int second = 0;
  service.startPreReport(kChanges, [&](const advisor::AdvisorReport&) { ++second; });
  earlier_work();
  earlier_done();
  runner.runPending();
  EXPECT_EQ(first, 0);
  EXPECT_EQ(second, 1);
}

TEST(AdvisorService, TheBaselineHoldsTheFailedUnitsProcessesAndOldFileLists) {
  ManualWorkRunner runner;
  advisor::HostFacts script;
  script.systemd.failed = {
      {.name = "a.service", .scope = advisor::Scope::System, .active_state = "failed", .sub_state = "failed"},
  };
  script.processes.collected = true;
  script.processes.processes = {{.pid = 7, .start_ticks = 9, .name = "kate", .mapped = {}, .deleted = {}}};
  script.packages = {
      {
          .name = "linux",
          .version = "1",
          .files = {"usr/lib/modules/r/pkgbase"},
          .depends = {},
          .provides = {},
          .dkms_trees = {},
      },
  };
  AdvisorService service(runner, collectorWith(nullptr, &script), {});
  bool captured = false;
  service.captureBaseline(kChanges, [&] { captured = true; });
  ASSERT_TRUE(captured);
  ASSERT_TRUE(service.baseline().has_value());
  EXPECT_EQ(service.baseline()->failed_units, script.systemd.failed);
  ASSERT_EQ(service.baseline()->processes.processes.size(), 1U);
  EXPECT_EQ(service.baseline()->processes.processes[0].pid, 7);
  ASSERT_TRUE(service.baseline()->old_packages);
  EXPECT_EQ(service.baseline()->old_packages->at(0).name, "linux");
}

TEST(AdvisorService, ThePostReportTakesTheBaselineAndTheFacts) {
  ManualWorkRunner runner;
  advisor::HostFacts script;
  AdvisorService service(runner, collectorWith(nullptr, &script), {});
  service.captureBaseline(kChanges, [] {});
  domain::ExecutionFacts facts;
  facts.reported = true;
  facts.commit_started = true;
  facts.pacnew = {"/etc/a.pacnew"};
  std::optional<advisor::AdvisorReport> report;
  service.startPostReport({}, facts, [&](advisor::AdvisorReport done) { report = std::move(done); });
  ASSERT_TRUE(report.has_value());
  EXPECT_EQ(report->phase, advisor::Phase::Post);
  EXPECT_EQ(report->tasks.size(), 1U);
  EXPECT_THAT(report->coverage, IsEmpty());  // baseline present, facts reported
  EXPECT_FALSE(service.baseline().has_value());
}

// REQ-F-035: collection never runs on the thread that asked for it.
class ThreadWorkRunner final : public WorkRunner {
 public:
  void run(std::function<void()> work, std::function<void()> done) override {
    std::thread worker(std::move(work));
    worker.join();
    done();  // back on the calling thread
  }
};

TEST(AdvisorService, CollectorsRunOnAWorkerThreadAndNeverOnTheCallingThread) {
  ThreadWorkRunner runner;
  std::vector<std::thread::id> threads;
  AdvisorService service(runner, collectorWith(&threads, nullptr), {});
  service.startPreReport(kChanges, [](const advisor::AdvisorReport&) {});
  service.captureBaseline(kChanges, [] {});
  service.startPostReport(kChanges, {}, [](const advisor::AdvisorReport&) {});
  ASSERT_EQ(threads.size(), 3U);
  for (const auto& thread : threads) {
    EXPECT_NE(thread, std::this_thread::get_id());
  }
}

// REQ-C-003: building a pre-report and a post-report writes nothing.
TEST(AdvisorService, BuildingReportsWritesNoFile) {
  QTemporaryDir directory;
  ASSERT_TRUE(directory.isValid());
  const QString previous = QDir::currentPath();
  QDir::setCurrent(directory.path());
  ManualWorkRunner runner;
  AdvisorService service(runner, collectorWith(nullptr, nullptr), {});
  service.startPreReport(kChanges, [](const advisor::AdvisorReport&) {});
  service.captureBaseline(kChanges, [] {});
  service.startPostReport(kChanges, {}, [](const advisor::AdvisorReport&) {});
  QDir::setCurrent(previous);
  QDirIterator entries(directory.path(), QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden,
                       QDirIterator::Subdirectories);
  EXPECT_FALSE(entries.hasNext());
}

// ---- arch-news-matching (DESIGN 5.5) ----

class FakeNewsStore final : public domain::NewsCacheStore {
 public:
  std::expected<domain::NewsCacheLoad, domain::NewsStoreError> loaded = domain::NewsCacheLoad{};
  mutable int loads = 0;
  [[nodiscard]] std::expected<domain::NewsCacheLoad, domain::NewsStoreError> load() const override {
    ++loads;
    return loaded;
  }
  [[nodiscard]] std::expected<void, domain::NewsStoreError> save(const domain::NewsCache& /*cache*/) override {
    ADD_FAILURE() << "the GUI side never writes the news cache";
    return {};
  }
};

constexpr std::chrono::sys_seconds kNewsNow{std::chrono::sys_days{std::chrono::year{2026} / 12 / 3}};

std::shared_ptr<FakeNewsStore> newsStoreWith(std::vector<domain::NewsItem> items) {
  auto store = std::make_shared<FakeNewsStore>();
  domain::NewsCache cache;
  cache.checked_at = kNewsNow;
  cache.items = std::move(items);
  store->loaded = domain::NewsCacheLoad{.cache = cache, .state = domain::NewsFileState::Valid};
  return store;
}

AdvisorNewsSource newsSource(std::shared_ptr<FakeNewsStore> store) {
  return {
      .store = std::move(store),
      .clock = std::make_shared<holonight_packages_testing::FakeClock>(
          std::chrono::system_clock::time_point{kNewsNow.time_since_epoch()}),
  };
}

std::size_t newsFindingCount(const advisor::AdvisorReport& report) {
  return static_cast<std::size_t>(std::ranges::count(report.findings, std::string("N1"), &advisor::Finding::rule_id));
}

TEST(AdvisorService, TheNewsRuleRunsInThePreAndThePostReport) {
  ManualWorkRunner runner;
  advisor::HostFacts script;
  advisor::PackageFacts linux_package = {
      .name = "linux",
      .version = "1",
      .files = {},
      .depends = {},
      .provides = {},
      .dkms_trees = {},
      .install_date = 0,
  };
  linux_package.install_date = (kNewsNow - std::chrono::days{10}).time_since_epoch().count();
  script.packages = {linux_package};
  auto store = newsStoreWith({
      {
          .guid = "g",
          .title = "linux requires manual intervention",
          .link = "https://archlinux.org/news/g/",
          .published = kNewsNow - std::chrono::days{1},
      },
  });
  AdvisorService service(runner, collectorWith(nullptr, &script), {}, newsSource(store));

  std::optional<advisor::AdvisorReport> pre;
  service.startPreReport(kChanges, [&](advisor::AdvisorReport report) { pre = std::move(report); });
  ASSERT_TRUE(pre.has_value());
  EXPECT_EQ(newsFindingCount(*pre), 1U);
  EXPECT_EQ(pre->overall, advisor::Level::ManualIntervention);

  service.captureBaseline(kChanges, [] {});
  std::optional<advisor::AdvisorReport> post;
  service.startPostReport(kChanges, {}, [&](advisor::AdvisorReport report) { post = std::move(report); });
  ASSERT_TRUE(post.has_value());
  EXPECT_EQ(newsFindingCount(*post), 1U);
  EXPECT_EQ(store->loads, 2);  // once per report (D-9)
}

TEST(AdvisorService, BaselineCarriesInstallDates) {
  ManualWorkRunner runner;
  advisor::HostFacts script;
  script.packages = {
      {
          .name = "linux",
          .version = "1",
          .files = {},
          .depends = {},
          .provides = {},
          .dkms_trees = {},
          .install_date = 1764720000,
      },
  };
  AdvisorService service(runner, collectorWith(nullptr, &script), {});
  service.captureBaseline(kChanges, [] {});
  ASSERT_TRUE(service.baseline().has_value());
  EXPECT_EQ(service.baseline()->old_packages->at(0).install_date, 1764720000);
}

TEST(AdvisorService, WithoutANewsStoreThereIsNoNewsRule) {
  ManualWorkRunner runner;
  AdvisorService service(runner, collectorWith(nullptr, nullptr), {});
  std::optional<advisor::AdvisorReport> pre;
  service.startPreReport(kChanges, [&](advisor::AdvisorReport report) { pre = std::move(report); });
  ASSERT_TRUE(pre.has_value());
  for (const auto& note : pre->coverage) {
    EXPECT_NE(note.source, "news");
  }
}

// REQ-C-005: reading the news cache for a report writes nothing.
TEST(AdvisorService, NewsRuleWritesNothing) {
  QTemporaryDir directory;
  ASSERT_TRUE(directory.isValid());
  const QString previous = QDir::currentPath();
  QDir::setCurrent(directory.path());
  ManualWorkRunner runner;
  AdvisorService service(runner, collectorWith(nullptr, nullptr), {}, newsSource(newsStoreWith({})));
  service.startPreReport(kChanges, [](const advisor::AdvisorReport&) {});
  service.captureBaseline(kChanges, [] {});
  service.startPostReport(kChanges, {}, [](const advisor::AdvisorReport&) {});
  QDir::setCurrent(previous);
  QDirIterator entries(directory.path(), QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden,
                       QDirIterator::Subdirectories);
  EXPECT_FALSE(entries.hasNext());
}

}  // namespace

// ---- external-sources-aur (REQ-F-013, DESIGN 5.6) ----

namespace {

advisor::AdvisorReport preReport(AdvisorService& service, ManualWorkRunner& runner) {
  std::optional<advisor::AdvisorReport> delivered;
  service.startPreReport(kChanges, [&](advisor::AdvisorReport report) { delivered = std::move(report); });
  runner.runPending();
  EXPECT_TRUE(delivered.has_value());
  return delivered.value_or(advisor::AdvisorReport{});
}

}  // namespace

// The advisor has no input for external updates: an AUR update stored next to the snapshot changes no report.
TEST(AdvisorServiceTest, ReportsAreEqualWithAndWithoutExternalUpdates) {
  ManualWorkRunner runner;
  advisor::HostFacts script;
  script.kernel = {
      .release = "r",
      .running_pkgbase = "linux",
      .module_directory = holonight_packages_advisor::ModuleDirectoryState::Present,
  };
  AdvisorService service(runner, collectorWith(nullptr, &script), {});
  const advisor::AdvisorReport without = preReport(service, runner);

  QTemporaryDir cache;
  ASSERT_TRUE(cache.isValid());
  holonight_packages_persistence::JsonAurStatusStore store(
      std::filesystem::path(cache.path().toStdString()) /
      std::string(holonight_packages_persistence::kAurStatusFileName));
  ASSERT_TRUE(store
                  .save({
                      .link_templates = {},
                      .entries =
                          {
                              {
                                  .name = "yay",
                                  .classification = holonight_packages_domain::AurClassification::AurUpdate,
                                  .installed_version = "12.0-1",
                                  .aur_version = "12.1-1",
                                  .package_base = {},
                                  .maintainer = "jguer",
                                  .out_of_date = {},
                                  .last_lookup_at = 1'764'400'000,
                                  .last_error = {},
                              },
                          },
                  })
                  .has_value());
  const advisor::AdvisorReport with = preReport(service, runner);

  EXPECT_EQ(with.overall, without.overall);
  EXPECT_EQ(with.headline, without.headline);
  EXPECT_EQ(with.findings.size(), without.findings.size());
  EXPECT_EQ(with.tasks.size(), without.tasks.size());
  EXPECT_EQ(with.coverage.size(), without.coverage.size());
  EXPECT_EQ(with.restart_services.size(), without.restart_services.size());
}
