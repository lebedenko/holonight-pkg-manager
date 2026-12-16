#include "batch_engine_rig.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

namespace holonight_packages_build_runner {
namespace {

using holonight_packages_domain::BatchState;
using holonight_packages_domain::BuildReason;
using holonight_packages_domain::BuildState;
using holonight_packages_domain::MemberState;
using holonight_packages_testing::BatchEngineRig;
using ::testing::Contains;
using ::testing::ElementsAre;

std::size_t approvalFiles(const BatchEngineRig& rig) {
  std::size_t count = 0;
  std::error_code error;
  for (auto it = std::filesystem::recursive_directory_iterator(rig.build.state / "approvals", error);
       !error && it != std::filesystem::recursive_directory_iterator(); it.increment(error)) {
    count += it->is_regular_file() ? 1 : 0;
  }
  return count;
}

// Planned, approved, continued: returns when `units` units have started.
std::string buildingUntil(BatchEngineRig& rig, const std::vector<std::string>& pkgbases, std::size_t units) {
  const std::string batch = rig.planned(pkgbases);
  rig.approveAll(batch);
  EXPECT_TRUE(rig.engine().continueReview(batch).result.ok());
  EXPECT_TRUE(QTest::qWaitFor([&] { return rig.build.unit_bases.size() >= units; }, 30000));
  return batch;
}

// aur-bulk-update T-023, REQ-F-035.
TEST(BatchEngineLifecycleTest, SkipStopsOnceRemovesTheWorkDirAndStartsTheNext) {
  BatchEngineRig rig;
  rig.member("one");
  rig.member("two");
  rig.build.stalling = {"one"};
  const std::string batch = buildingUntil(rig, {"one", "two"}, 1);
  const std::string skipped = rig.memberOf(batch, "one").build;
  ASSERT_TRUE(rig.engine().skip(batch).ok());
  ASSERT_TRUE(rig.waitWhile(batch, BatchState::Building));
  EXPECT_THAT(rig.build.units->stops, ElementsAre("holonight-build-" + skipped));
  EXPECT_FALSE(std::filesystem::exists(rig.build.work(skipped)));
  EXPECT_EQ(rig.memberOf(batch, "one").state, MemberState::Skipped);
  EXPECT_EQ(rig.memberOf(batch, "two").state, MemberState::Built);
  EXPECT_EQ(rig.record(batch).state, BatchState::Built);
  EXPECT_EQ(rig.engine().skip(batch).reason, BuildReason::WrongState);
}

// REQ-F-036.
TEST(BatchEngineLifecycleTest, CancelDuringTheSecondOfThreeOffersOnlyTheFirst) {
  BatchEngineRig rig;
  rig.member("one");
  rig.member("two");
  rig.member("three");
  rig.build.stalling = {"two"};
  const std::string batch = buildingUntil(rig, {"one", "two", "three"}, 2);
  ASSERT_TRUE(rig.engine().cancel(batch).ok());
  ASSERT_TRUE(rig.waitWhile(batch, BatchState::Building));
  QTest::qWait(50);
  EXPECT_EQ(rig.record(batch).state, BatchState::Built);
  EXPECT_EQ(rig.memberOf(batch, "one").state, MemberState::Built);
  EXPECT_EQ(rig.memberOf(batch, "two").state, MemberState::Cancelled);
  EXPECT_EQ(rig.memberOf(batch, "two").reason, BuildReason::BatchCancelled);
  EXPECT_EQ(rig.memberOf(batch, "three").state, MemberState::Cancelled);
  EXPECT_FALSE(std::filesystem::exists(rig.build.work(rig.memberOf(batch, "three").build)));
  EXPECT_THAT(rig.build.unit_bases, ElementsAre("one", "two"));
  EXPECT_THAT(rig.phaseEnds(batch), ElementsAre(std::make_pair(std::size_t{1}, std::size_t{2})));
}

// T-024, REQ-F-014.
TEST(BatchEngineLifecycleTest, AFailedToolchainKeepsItsPackagesAndStartsNoUnit) {
  BatchEngineRig rig;
  rig.member("one");
  rig.build.oracle->installed.erase("git");
  const auto begun = rig.engine().begin({"one"});
  ASSERT_THAT(begun.toolchain_missing, ElementsAre("git"));
  ASSERT_TRUE(rig.engine().end(begun.batch, BuildReason::ToolchainFailed).ok());
  const auto record = rig.record(begun.batch);
  EXPECT_EQ(record.state, BatchState::Ended);
  EXPECT_EQ(record.reason, BuildReason::ToolchainFailed);
  EXPECT_THAT(record.toolchain_installed, ElementsAre("git"));
  EXPECT_EQ(record.members.front().state, MemberState::Cancelled);
  EXPECT_TRUE(rig.build.processes->runs.empty());
  EXPECT_TRUE(rig.build.processes->starts.empty());
  EXPECT_FALSE(rig.engine().running());
}

// REQ-F-022.
TEST(BatchEngineLifecycleTest, A200MsTimeoutEndsTheBatchAndKeepsTheApproval) {
  BatchEngineRig rig;
  rig.build.limits.review_idle_timeout = std::chrono::milliseconds(200);
  rig.member("one");
  rig.member("two");
  const std::string batch = rig.planned({"one", "two"});
  const auto plan = rig.build.engine().reviewPlan(rig.memberOf(batch, "one").build);
  ASSERT_TRUE(rig.engine().decide(batch, "one", BatchDecision::Approve, plan.build->commit).ok());
  ASSERT_TRUE(rig.waitFor(batch, BatchState::Ended, 2000));
  EXPECT_EQ(rig.record(batch).reason, BuildReason::ReviewTimedOut);
  EXPECT_EQ(approvalFiles(rig), 1U);
  for (const auto& member : rig.record(batch).members) {
    EXPECT_EQ(member.state, MemberState::Cancelled);
    EXPECT_FALSE(std::filesystem::exists(rig.build.work(member.build)));
  }
  EXPECT_FALSE(rig.build.engine().busy());
}

TEST(BatchEngineLifecycleTest, AnActionEvery100MsKeepsTheBatch) {
  BatchEngineRig rig;
  rig.build.limits.review_idle_timeout = std::chrono::milliseconds(250);
  rig.member("one");
  const std::string batch = rig.planned({"one"});
  for (int step = 0; step < 6; ++step) {
    QTest::qWait(100);
    rig.engine().touch(batch);
  }
  EXPECT_EQ(rig.record(batch).state, BatchState::Reviewing);
}

TEST(BatchEngineLifecycleTest, TheProductionTimeoutIsOneHour) {
  BatchEngineRig rig;
  rig.member("one");
  const std::string batch = rig.planned({"one"});
  EXPECT_EQ(rig.engine().idleTimeout(), std::chrono::milliseconds(std::chrono::hours(1)));
  static_cast<void>(batch);
}

// REQ-F-026: what a partly applied plan (a) installed is recorded before the batch ends.
TEST(BatchEngineLifecycleTest, AFailedPlanARecordsTheBuildOnlyNamesBeforeItEnds) {
  BatchEngineRig rig;
  rig.build.oracle->sync["cmake"] = {.package = "cmake", .repository = "extra"};
  rig.member("one", {"makedepends = cmake"});
  const std::string batch = rig.planned({"one"});
  rig.approveAll(batch);
  ASSERT_EQ(rig.engine().continueReview(batch).missing.size(), 1U);
  rig.build.installed->install("cmake", "1-1", true);
  ASSERT_TRUE(rig.engine().end(batch, BuildReason::DependenciesFailed).ok());
  const auto record = rig.record(batch);
  EXPECT_EQ(record.state, BatchState::Ended);
  EXPECT_EQ(record.reason, BuildReason::DependenciesFailed);
  EXPECT_THAT(record.build_only, ElementsAre("cmake"));
  EXPECT_THAT(rig.engine().cleanup(batch), ElementsAre("cmake"));
  EXPECT_TRUE(rig.build.processes->starts.empty());
}

// T-025, REQ-F-037.
TEST(BatchEngineLifecycleTest, ARestartDuringTheSecondOfThreeEndsTheBatchAndStartsNothing) {
  BatchEngineRig rig;
  rig.member("one");
  rig.member("two");
  rig.member("three");
  rig.build.stalling = {"two"};
  const std::string batch = buildingUntil(rig, {"one", "two", "three"}, 2);
  rig.restart();
  QTest::qWait(100);
  const auto record = rig.record(batch);
  EXPECT_EQ(record.state, BatchState::Ended);
  EXPECT_EQ(record.reason, BuildReason::ServiceRestarted);
  EXPECT_EQ(rig.memberOf(batch, "one").state, MemberState::Built);
  EXPECT_EQ(rig.memberOf(batch, "two").state, MemberState::Failed);
  EXPECT_EQ(rig.memberOf(batch, "three").state, MemberState::Cancelled);
  EXPECT_EQ(rig.build.unit_bases.size(), 2U);
  EXPECT_FALSE(rig.engine().running());
}

TEST(BatchEngineLifecycleTest, TheArtifactOfTheFirstMemberKeepsItsHash) {
  BatchEngineRig rig;
  rig.member("one");
  rig.member("two");
  rig.build.stalling = {"two"};
  const std::string batch = buildingUntil(rig, {"one", "two"}, 2);
  rig.restart();
  const std::string first = rig.memberOf(batch, "one").build;
  const auto artifact = rig.build.artifacts->load(first);
  ASSERT_TRUE(artifact.has_value());
  ASSERT_EQ(artifact->files.size(), 1U);
  EXPECT_EQ(artifact->files.front().sha256, holonight_packages_testing::BuildEngineRig::sha256("package one"));
  EXPECT_EQ(rig.build.record(first)->state, BuildState::Ready);
}

// REQ-NF-002: whatever step the service dies after, the restart reads the state that step wrote.
TEST(BatchEngineLifecycleTest, AKillAfterEachStepRestartsWithTheWrittenState) {
  {
    BatchEngineRig rig;
    rig.member("one");
    const auto begun = rig.engine().begin({"one"});
    EXPECT_EQ(rig.record(begun.batch).state, BatchState::Created);
    rig.restart();
    EXPECT_EQ(rig.record(begun.batch).state, BatchState::Ended);
    EXPECT_EQ(rig.record(begun.batch).reason, BuildReason::ServiceRestarted);
  }
  {
    BatchEngineRig rig;
    rig.member("one");
    const std::string batch = rig.planned({"one"});
    EXPECT_EQ(rig.record(batch).state, BatchState::Reviewing);
    rig.restart();
    EXPECT_EQ(rig.record(batch).state, BatchState::Ended);
    EXPECT_EQ(rig.memberOf(batch, "one").state, MemberState::Cancelled);
  }
  {
    BatchEngineRig rig;
    rig.member("one");
    const std::string batch = rig.built({"one"});
    EXPECT_EQ(rig.record(batch).state, BatchState::Built);
    rig.restart();
    EXPECT_EQ(rig.record(batch).state, BatchState::Built);
    EXPECT_EQ(rig.memberOf(batch, "one").state, MemberState::Built);
  }
  {
    BatchEngineRig rig;
    rig.member("one");
    const std::string batch = rig.built({"one"});
    ASSERT_TRUE(rig.engine().beginInstall(batch, {"one"}, ":1.5").result.ok());
    rig.restart();
    EXPECT_EQ(rig.record(batch).state, BatchState::Built);
    EXPECT_EQ(rig.memberOf(batch, "one").reason, BuildReason::InstallOutcomeUnknown);
  }
}

// REQ-NF-003.
TEST(BatchEngineLifecycleTest, OneJournalLinePerMemberChangeWithBatchIdAndReason) {
  BatchEngineRig rig;
  rig.member("one");
  rig.member("two");
  rig.build.failing = {"two"};
  const std::string batch = rig.built({"one", "two"});
  for (const std::string& line : rig.journal) {
    EXPECT_TRUE(line.starts_with("batch " + batch + " ")) << line;
  }
  EXPECT_THAT(rig.journal, Contains("batch " + batch + " pkgbase=two state=failed outcome=failed reason=build_failed"));
  const auto linesOf = [&](const std::string& pkgbase) {
    return std::ranges::count_if(rig.journal,
                                 [&](const std::string& line) { return line.contains(" pkgbase=" + pkgbase + " "); });
  };
  // checking, pending, approved, building, built
  EXPECT_EQ(linesOf("one"), 5);
  EXPECT_EQ(linesOf("two"), 5);
}

TEST(BatchEngineLifecycleTest, PersistentFailureCompletesPlanningOnceAndReservesSlot) {
  BatchEngineRig rig;
  rig.member("one");
  const auto batch = rig.engine().begin({"one"}).batch;
  int calls = 0;
  rig.engine().plan(batch, [&](const EngineResult& reply) {
    ++calls;
    EXPECT_EQ(reply.reason, BuildReason::DiskSpace);
  });
  rig.store->setBeforeRename([] { return false; });
  ASSERT_TRUE(QTest::qWaitFor([&] { return calls == 1; }, 2000));
  EXPECT_EQ(rig.record(batch).reason, BuildReason::DiskSpace);
  EXPECT_TRUE(rig.engine().running());
  EXPECT_FALSE(rig.engine().idleTimeout());
  EXPECT_FALSE(rig.engine().begin({"one"}).result.ok());
  rig.store->setBeforeRename({});
  ASSERT_TRUE(rig.waitFor(batch, BatchState::Ended, 3000));
  EXPECT_EQ(rig.record(batch).reason, BuildReason::DiskSpace);
  EXPECT_EQ(calls, 1);
  EXPECT_TRUE(rig.engine().begin({"one"}).result.ok());
}

TEST(BatchEngineLifecycleTest, FailedMemberCancellationRetainsSlotUntilReleased) {
  BatchEngineRig rig;
  rig.member("one");
  rig.member("two");
  rig.build.stalling = {"one"};
  const auto batch = buildingUntil(rig, {"one", "two"}, 1);
  rig.build.store->setBeforeRename([] { return false; });
  EXPECT_EQ(rig.engine().cancel(batch).reason, BuildReason::DiskSpace);
  QTest::qWait(100);
  EXPECT_TRUE(rig.engine().running());
  rig.build.store->setBeforeRename({});
  ASSERT_TRUE(rig.waitFor(batch, BatchState::Ended, 3000));
  EXPECT_EQ(rig.record(batch).reason, BuildReason::DiskSpace);
  EXPECT_THAT(rig.build.unit_bases, ElementsAre("one"));
  EXPECT_EQ(approvalFiles(rig), 2U);
  EXPECT_TRUE(rig.engine().begin({"two"}).result.ok());
}
}  // namespace
}  // namespace holonight_packages_build_runner
