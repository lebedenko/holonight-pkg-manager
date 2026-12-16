#include "build_engine_rig.h"

#include <fstream>
#include <gmock/gmock.h>
#include <gtest/gtest.h>

namespace holonight_packages_build_runner {
namespace {

using holonight_packages_domain::BuildKind;
using holonight_packages_domain::BuildReason;
using holonight_packages_domain::BuildRecord;
using holonight_packages_domain::BuildState;
using holonight_packages_testing::BuildEngineRig;
using holonight_packages_testing::buildIdOf;
using ::testing::ElementsAre;

constexpr std::uint64_t kMiB = 1024 * 1024;

// aur-build-workflow T-031, REQ-F-031.
TEST(BuildEngineLifecycleTest, ATimeoutOf200MsFailsWithTimedOutAndStopsTheUnit) {
  BuildEngineRig rig;
  rig.limits.build_timeout = std::chrono::milliseconds(200);
  rig.recipe("tool");
  rig.unit_stall = true;
  const std::string build = rig.startBuild("tool");
  ASSERT_TRUE(rig.waitForState(build, BuildState::Failed, 5000));
  EXPECT_EQ(rig.record(build)->reason, BuildReason::TimedOut);
  EXPECT_THAT(rig.units->stops, ElementsAre("holonight-build-" + build));
  EXPECT_FALSE(std::filesystem::exists(rig.work(build)));
}

TEST(BuildEngineLifecycleTest, TheProductionTimeoutIsTwoHours) {
  EXPECT_EQ(holonight_packages_build::BuildLimits{}.build_timeout, std::chrono::hours(2));
  BuildEngineRig rig;
  rig.recipe("tool");
  rig.unit_stall = true;
  const std::string build = rig.startBuild("tool");
  EXPECT_EQ(rig.engine().buildTimeout(), std::chrono::milliseconds(std::chrono::hours(2)));
  EXPECT_TRUE(rig.engine().cancel(build).ok());
  EXPECT_FALSE(rig.engine().buildTimeout().has_value());
}

// REQ-F-032.
TEST(BuildEngineLifecycleTest, OneGibFreeRefusesTheStart) {
  BuildEngineRig rig;
  rig.free_bytes = 1024 * kMiB;
  rig.recipe("tool");
  const auto planned = rig.plan("tool");
  ASSERT_TRUE(planned.result.ok());
  ASSERT_TRUE(rig.engine().approve(planned.build->id, planned.build->commit).ok());
  const auto started = rig.engine().start(planned.build->id);
  EXPECT_EQ(started.reason, BuildReason::DiskSpace);
  EXPECT_EQ(started.text, "Not enough disk space for the build");
  EXPECT_TRUE(rig.processes->starts.empty());
}

TEST(BuildEngineLifecycleTest, ANoSpaceLineFailsWithDiskSpace) {
  BuildEngineRig rig;
  rig.recipe("tool");
  rig.unit_chunks = {"tar: tool/data: Cannot write: No space left on device\n"};
  rig.unit_exit = 4;
  const std::string build = rig.startBuild("tool");
  ASSERT_TRUE(rig.waitForState(build, BuildState::Failed));
  EXPECT_EQ(rig.record(build)->reason, BuildReason::DiskSpace);
}

// REQ-F-034.
TEST(BuildEngineLifecycleTest, FiftyOneMibOfLogFailsWithLogTooLarge) {
  BuildEngineRig rig;
  rig.recipe("tool");
  const std::string line = std::string(1023, 'x') + "\n";
  std::string chunk;
  chunk.reserve(kMiB);
  for (std::size_t index = 0; index < kMiB / line.size(); ++index) {
    chunk += line;
  }
  rig.unit_chunks.assign(51, chunk);
  rig.unit_stall = true;
  const std::string build = rig.startBuild("tool");
  ASSERT_TRUE(rig.waitForState(build, BuildState::Failed, 60000));
  EXPECT_EQ(rig.record(build)->reason, BuildReason::LogTooLarge);
  EXPECT_THAT(rig.units->stops, ElementsAre("holonight-build-" + build));
  EXPECT_LE(std::filesystem::file_size(rig.store->logPath(build)), rig.limits.log_file_max);
  EXPECT_FALSE(std::filesystem::exists(rig.work(build)));
}

// REQ-F-045.
TEST(BuildEngineLifecycleTest, CancelStopsTheUnitOnceAndRemovesTheWorkDirectory) {
  BuildEngineRig rig;
  rig.recipe("tool");
  rig.unit_stall = true;
  const std::string build = rig.startBuild("tool");
  ASSERT_FALSE(build.empty());
  ASSERT_TRUE(std::filesystem::exists(rig.work(build)));
  // A stopped makepkg leaves its package directory without read and write permission (VM gate, 2026-12-08).
  const auto pkgdir = rig.work(build) / "box" / "build" / "tool" / "pkg";
  std::filesystem::create_directories(pkgdir / "tool" / "usr");
  std::ofstream(pkgdir / "tool" / "usr" / "file") << "x";
  std::filesystem::permissions(pkgdir, std::filesystem::perms::owner_exec | std::filesystem::perms::group_exec |
                                           std::filesystem::perms::others_exec);
  EXPECT_TRUE(rig.engine().cancel(build).ok());
  QTest::qWait(50);  // a late finished event changes nothing
  EXPECT_THAT(rig.units->stops, ElementsAre("holonight-build-" + build));
  EXPECT_EQ(rig.processes->started.front()->terminations, 1);
  EXPECT_FALSE(std::filesystem::exists(rig.work(build)));
  EXPECT_EQ(rig.record(build)->state, BuildState::Cancelled);
  // The cancel was persisted after the unit was confirmed inactive.
  ASSERT_FALSE(rig.states.empty());
  EXPECT_EQ(rig.states.back().state, BuildState::Cancelled);
  EXPECT_EQ(rig.engine().cancel(build).reason, BuildReason::WrongState);
}

TEST(BuildEngineLifecycleTest, WorkCleanupLeavesSymlinkTargetsUntouched) {
  BuildEngineRig rig;
  rig.recipe("tool");
  rig.unit_stall = true;
  const std::string build = rig.startBuild("tool");
  ASSERT_FALSE(build.empty());

  const auto target = rig.cache / "outside-work";
  std::filesystem::create_directory(target);
  std::ofstream(target / "keep") << "x";
  const auto targetMode = std::filesystem::perms::owner_read | std::filesystem::perms::owner_exec;
  std::filesystem::permissions(target, targetMode);

  const auto pkgdir = rig.work(build) / "box" / "build" / "tool" / "pkg";
  std::filesystem::create_directories(pkgdir);
  std::filesystem::create_directory_symlink(target, pkgdir / "link");
  std::filesystem::permissions(pkgdir, std::filesystem::perms::owner_exec | std::filesystem::perms::group_exec |
                                           std::filesystem::perms::others_exec);

  const auto cancelled = rig.engine().cancel(build);
  const auto modeAfterCleanup = std::filesystem::status(target).permissions();
  std::filesystem::permissions(target, std::filesystem::perms::owner_all, std::filesystem::perm_options::add);
  EXPECT_TRUE(cancelled.ok());
  EXPECT_FALSE(std::filesystem::exists(rig.work(build)));
  EXPECT_EQ(modeAfterCleanup, targetMode);
  EXPECT_TRUE(std::filesystem::is_regular_file(target / "keep"));
}

BuildRecord kept(int number, BuildState state, const std::string& pkgbase) {
  BuildRecord record;
  record.id = buildIdOf(number);
  record.pkgbase = pkgbase;
  record.pkgname = pkgbase;
  record.kind = BuildKind::Install;
  record.state = state;
  record.started_at = 1'760'000'000 - 100 + number;
  record.last_activity_at = record.started_at;
  return record;
}

// T-032, REQ-F-046.
TEST(BuildEngineLifecycleTest, ARestartFailsABuildingRecordStopsTheUnitAndOffersCleanup) {
  BuildEngineRig rig;
  BuildRecord building = kept(1, BuildState::Building, "tool");
  building.unit = "holonight-build-" + building.id;
  building.build_only = {"cmake"};
  ASSERT_TRUE(rig.store->saveBuild(building).has_value());
  std::filesystem::create_directories(rig.work(building.id) / "box" / "src");
  rig.units->running.insert(building.unit);

  rig.engine().recover();
  const auto record = rig.record(building.id);
  ASSERT_TRUE(record.has_value());
  EXPECT_EQ(record->state, BuildState::Failed);
  EXPECT_EQ(record->reason, BuildReason::ServiceRestarted);
  EXPECT_THAT(record->build_only, ElementsAre("cmake"));  // the cleanup offer of REQ-F-044
  EXPECT_THAT(rig.units->stops, ElementsAre(building.unit));
  EXPECT_FALSE(std::filesystem::exists(rig.work(building.id)));
  EXPECT_EQ(rig.store->loadBuild(building.id)->state, BuildState::Failed);
}

TEST(BuildEngineLifecycleTest, RestartCancelsPlanningAndReviewingRecordsAndRemovesTheirDirectories) {
  BuildEngineRig rig;
  const BuildRecord planning = kept(1, BuildState::Planning, "alpha");
  const BuildRecord reviewing = kept(2, BuildState::Reviewing, "beta");
  BuildRecord installing = kept(3, BuildState::Installing, "gamma");
  ASSERT_TRUE(rig.store->saveBuild(planning).has_value());
  ASSERT_TRUE(rig.store->saveBuild(reviewing).has_value());
  rig.keepWithArtifact(installing);
  for (const auto& build : {planning.id, reviewing.id, buildIdOf(77)}) {
    std::filesystem::create_directories(rig.work(build) / "repo");
  }
  std::filesystem::create_directories(rig.cache / "builds" / "not-a-build");

  rig.engine().recover();
  EXPECT_EQ(rig.record(planning.id)->state, BuildState::Cancelled);
  EXPECT_EQ(rig.record(planning.id)->reason, BuildReason::ServiceRestarted);
  EXPECT_EQ(rig.record(reviewing.id)->state, BuildState::Cancelled);
  EXPECT_EQ(rig.record(installing.id)->state, BuildState::Ready);
  EXPECT_EQ(rig.record(installing.id)->reason, BuildReason::InstallOutcomeUnknown);
  for (const auto& build : {planning.id, reviewing.id, buildIdOf(77)}) {
    EXPECT_FALSE(std::filesystem::exists(rig.work(build))) << build;
  }
  EXPECT_TRUE(std::filesystem::exists(rig.cache / "builds" / "not-a-build"));  // only build ids are removed
  EXPECT_TRUE(rig.units->stops.empty());
}

TEST(BuildEngineLifecycleTest, FailedStopKeepsTheBuildingRecordAndWorkThroughRecovery) {
  BuildEngineRig rig;
  auto building = kept(1, BuildState::Building, "tool");
  building.unit = "holonight-build-" + building.id;
  ASSERT_TRUE(rig.store->saveBuild(building));
  std::filesystem::create_directories(rig.work(building.id));
  rig.units->running.insert(building.unit);
  rig.units->stop_works = false;

  rig.engine().recover();
  EXPECT_EQ(rig.record(building.id)->state, BuildState::Building);
  EXPECT_TRUE(std::filesystem::exists(rig.work(building.id)));
  EXPECT_FALSE(rig.engine().cancel(building.id).ok());
  rig.units->stop_works = true;
  EXPECT_TRUE(rig.engine().cancel(building.id).ok());
  EXPECT_FALSE(std::filesystem::exists(rig.work(building.id)));
}

TEST(BuildEngineLifecycleTest, AFailedBuildingWriteDoesNotLaunchTheSandbox) {
  BuildEngineRig rig;
  rig.recipe("tool");
  const auto planned = rig.plan("tool");
  ASSERT_TRUE(planned.result.ok());
  ASSERT_TRUE(rig.engine().approve(planned.build->id, planned.build->commit).ok());
  rig.store->setBeforeRename([] { return false; });

  EXPECT_EQ(rig.engine().start(planned.build->id).reason, BuildReason::DiskSpace);
  EXPECT_TRUE(rig.processes->starts.empty());
  EXPECT_EQ(rig.record(planned.build->id)->state, BuildState::Reviewing);
  EXPECT_EQ(rig.states.back().state, BuildState::Reviewing);
}

TEST(BuildEngineLifecycleTest, InstallSlotAndCallerSurviveRefusalsAndRecoverOnDisconnect) {
  BuildEngineRig rig;
  const auto ready = kept(1, BuildState::Ready, "tool");
  const auto other = kept(2, BuildState::Ready, "other");
  rig.keepWithArtifact(ready);
  rig.keepWithArtifact(other);
  auto& engine = rig.engine();
  rig.store->setBeforeRename([] { return false; });
  auto failed = engine.beginInstall(ready.id, {"tool"}, ":1.1");
  EXPECT_EQ(failed.result.reason, BuildReason::DiskSpace);
  EXPECT_TRUE(failed.files.empty());
  EXPECT_EQ(rig.record(ready.id)->state, BuildState::Ready);
  rig.store->setBeforeRename({});
  ASSERT_TRUE(engine.beginInstall(ready.id, {"tool"}, ":1.1").result.ok());
  EXPECT_EQ(engine.beginInstall(other.id, {"other"}, ":1.2").result.reason, BuildReason::Busy);
  EXPECT_EQ(rig.plan("another").result.reason, BuildReason::Busy);
  EXPECT_FALSE(engine.endInstall(ready.id, true, BuildReason::None, ":1.2").ok());
  engine.installCallerLeft(":1.2");
  EXPECT_EQ(rig.record(ready.id)->state, BuildState::Installing);
  engine.installCallerLeft(":1.1");
  EXPECT_EQ(rig.record(ready.id)->state, BuildState::Ready);
  EXPECT_EQ(rig.record(ready.id)->reason, BuildReason::InstallOutcomeUnknown);
  EXPECT_TRUE(rig.artifacts->load(ready.id));
}

TEST(BuildEngineLifecycleTest, PendingAurLookupReservesTheSlotAgainstPlanAndInstall) {
  BuildEngineRig rig;
  rig.recipe("tool");
  const auto ready = kept(2, BuildState::Ready, "other");
  rig.keepWithArtifact(ready);
  auto& engine = rig.engine();
  std::optional<PlanReply> planned;
  engine.plan("tool", BuildKind::Install, [&](PlanReply reply) { planned = std::move(reply); });
  ASSERT_FALSE(planned);
  EXPECT_EQ(engine.beginInstall(ready.id, {"other"}).result.reason, BuildReason::Busy);
  std::optional<PlanReply> overlapping;
  engine.plan("other", BuildKind::Install, [&](PlanReply reply) { overlapping = std::move(reply); });
  ASSERT_TRUE(overlapping);
  EXPECT_EQ(overlapping->result.reason, BuildReason::Busy);
  ASSERT_TRUE(QTest::qWaitFor([&] { return planned.has_value(); }, 5000));
  EXPECT_TRUE(planned->result.ok());
}

// D-17, REQ-F-063.
TEST(BuildEngineLifecycleTest, AReviewWithNoCallForAnHourIsCancelled) {
  EXPECT_EQ(holonight_packages_build::BuildLimits{}.review_idle_timeout, std::chrono::hours(1));
  BuildEngineRig rig;
  rig.limits.review_idle_timeout = std::chrono::milliseconds(300);
  rig.recipe("tool");
  const auto planned = rig.plan("tool");
  ASSERT_TRUE(planned.result.ok());
  // A call inside the window keeps the review open.
  QTest::qWait(150);
  ASSERT_TRUE(rig.engine().reviewFiles(planned.build->id).result.ok());
  QTest::qWait(200);
  EXPECT_EQ(rig.record(planned.build->id)->state, BuildState::Reviewing);
  ASSERT_TRUE(rig.waitForState(planned.build->id, BuildState::Cancelled, 5000));
  EXPECT_EQ(rig.record(planned.build->id)->reason, BuildReason::TimedOut);
  EXPECT_FALSE(std::filesystem::exists(rig.work(planned.build->id)));
  EXPECT_FALSE(rig.store->latestApproval("tool").has_value());
  EXPECT_TRUE(rig.plan("tool").result.ok());  // no longer busy
}

// T-039, REQ-F-064.
TEST(BuildEngineLifecycleTest, OneJournalLinePerStateChangeWithIdAndReason) {
  BuildEngineRig rig;
  rig.limits.build_timeout = std::chrono::milliseconds(200);
  rig.recipe("tool");
  rig.unit_stall = true;
  EXPECT_EQ(rig.plan("../etc").result.reason, BuildReason::InvalidName);
  const std::string build = rig.startBuild("tool");  // plan, approve (no state change), start
  ASSERT_TRUE(rig.waitForState(build, BuildState::Failed, 5000));

  std::vector<std::string> lines;
  lines.reserve(rig.journal->entries.size());
  for (const auto& entry : rig.journal->entries) {
    lines.push_back(holonight_packages_domain::buildJournalLine(entry));
  }
  EXPECT_THAT(lines, ElementsAre("build - pkgbase=- state=- outcome=refused reason=invalid_name",
                                 "build " + build + " pkgbase=tool state=planning outcome=ok reason=-",
                                 "build " + build + " pkgbase=tool state=reviewing outcome=ok reason=-",
                                 "build " + build + " pkgbase=tool state=building outcome=ok reason=-",
                                 "build " + build + " pkgbase=tool state=failed outcome=failed reason=timed_out"));
}

// aur-bulk-update T-016, REQ-F-035, REQ-F-036: a parked member is cancelled with its reason, without a unit stop.
TEST(BuildEngineLifecycleTest, AParkedMemberIsCancelledWithItsReason) {
  BuildEngineRig rig;
  rig.recipe("tool");
  rig.installed->install("tool");
  std::optional<PlanReply> planned;
  rig.engine().plan(
      "tool", BuildKind::Update, [&](PlanReply reply) { planned = std::move(reply); }, BatchTag{buildIdOf(900)});
  ASSERT_TRUE(QTest::qWaitFor([&] { return planned.has_value(); }, 30000));
  ASSERT_TRUE(planned->result.ok());
  const std::string build = planned->build->id;
  ASSERT_TRUE(std::filesystem::exists(rig.work(build)));
  EXPECT_TRUE(rig.engine().cancel(build, BuildReason::SkippedByUser).ok());
  EXPECT_FALSE(std::filesystem::exists(rig.work(build)));
  EXPECT_EQ(rig.record(build)->state, BuildState::Cancelled);
  EXPECT_EQ(rig.record(build)->reason, BuildReason::SkippedByUser);
  EXPECT_TRUE(rig.units->stops.empty());
}

// aur-bulk-update T-016, REQ-F-043, REQ-F-044: the cleanup filter over any recorded names.
TEST(BuildEngineLifecycleTest, CleanupOfKeepsOnlyUnrequiredDependenciesOutsideTheToolchain) {
  BuildEngineRig rig;
  rig.installed->install("cmake", "3.0-1", true);
  rig.installed->install("ninja", "1.0-1", true);
  rig.installed->packages["ninja"].required_by = {"app"};
  rig.installed->install("meson", "1.0-1", false);  // explicit
  rig.installed->install("make", "4.0-1", true);    // a base-devel member
  EXPECT_THAT(rig.engine().cleanupOf({"cmake", "ninja", "meson", "make", "gone", "cmake"}), ElementsAre("cmake"));
}

}  // namespace
}  // namespace holonight_packages_build_runner
