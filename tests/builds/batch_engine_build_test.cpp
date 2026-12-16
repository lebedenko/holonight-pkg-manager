#include "batch_engine_rig.h"

#include <QElapsedTimer>

#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <regex>

namespace holonight_packages_build_runner {
namespace {

using holonight_packages_domain::BatchState;
using holonight_packages_domain::BuildReason;
using holonight_packages_domain::MemberState;
using holonight_packages_testing::BatchEngineRig;
using ::testing::ElementsAre;
using ::testing::IsEmpty;

// The missing official dependencies installed as plan (a) would install them.
void installAsDependencies(BatchEngineRig& rig, const std::vector<std::string>& names) {
  for (const std::string& name : names) {
    rig.build.oracle->installed[name] = {.package = name, .repository = {}};
    rig.build.installed->install(name, "1.0-1", true);
  }
}

// aur-bulk-update T-021, REQ-F-027.
TEST(BatchEngineBuildTest, NothingMissingStartsTheFirstBuildWithZeroPlanACalls) {
  BatchEngineRig rig;
  rig.member("one");
  rig.member("two");
  const std::string batch = rig.planned({"one", "two"});
  rig.approveAll(batch);
  const auto reply = rig.engine().continueReview(batch);
  ASSERT_TRUE(reply.result.ok());
  EXPECT_THAT(reply.missing, IsEmpty());
  EXPECT_EQ(rig.record(batch).state, BatchState::Building);
  ASSERT_TRUE(rig.waitFor(batch, BatchState::Built));
  EXPECT_THAT(rig.build.unit_bases, ElementsAre("one", "two"));
}

// REQ-F-028.
TEST(BatchEngineBuildTest, TwoBuildOnlyPackagesAreRecordedUnderTheBatch) {
  BatchEngineRig rig;
  rig.build.oracle->sync["cmake"] = {.package = "cmake", .repository = "extra"};
  rig.build.oracle->sync["ninja"] = {.package = "ninja", .repository = "extra"};
  rig.member("one", {"makedepends = cmake"});
  rig.member("two", {"makedepends = ninja", "makedepends = cmake"});
  const std::string batch = rig.planned({"one", "two"});
  rig.approveAll(batch);
  ASSERT_EQ(rig.engine().continueReview(batch).missing.size(), 2U);
  installAsDependencies(rig, {"cmake", "ninja"});
  ASSERT_TRUE(rig.engine().startBuilds(batch).ok());
  EXPECT_THAT(rig.record(batch).build_only, ElementsAre("cmake", "ninja"));
  ASSERT_TRUE(rig.waitFor(batch, BatchState::Built));
  EXPECT_THAT(rig.record(batch).build_only, ElementsAre("cmake", "ninja"));
}

TEST(BatchEngineBuildTest, AnEarlierInstalledPackageIsNotRecorded) {
  BatchEngineRig rig;
  rig.build.oracle->sync["cmake"] = {.package = "cmake", .repository = "extra"};
  installAsDependencies(rig, {"meson"});
  rig.member("one", {"makedepends = cmake", "makedepends = meson"});
  const std::string batch = rig.planned({"one"});
  rig.approveAll(batch);
  ASSERT_EQ(rig.engine().continueReview(batch).missing.size(), 1U);
  installAsDependencies(rig, {"cmake"});
  ASSERT_TRUE(rig.engine().startBuilds(batch).ok());
  EXPECT_THAT(rig.record(batch).build_only, ElementsAre("cmake"));
}

TEST(BatchEngineBuildTest, AStillMissingDependencyKeepsTheBatchWaiting) {
  BatchEngineRig rig;
  rig.build.oracle->sync["cmake"] = {.package = "cmake", .repository = "extra"};
  rig.member("one", {"makedepends = cmake"});
  const std::string batch = rig.planned({"one"});
  rig.approveAll(batch);
  ASSERT_EQ(rig.engine().continueReview(batch).missing.size(), 1U);
  const auto refused = rig.engine().startBuilds(batch);
  EXPECT_EQ(refused.reason, BuildReason::DependenciesMissing);
  EXPECT_EQ(rig.record(batch).state, BatchState::AwaitingDependencies);
  QTest::qWait(50);
  EXPECT_TRUE(rig.build.processes->starts.empty());
}

// T-022, REQ-F-029, REQ-F-030.
TEST(BatchEngineBuildTest, ThreeUnitsStartInChecklistOrderWithoutOverlap) {
  BatchEngineRig rig;
  rig.member("cc");
  rig.member("aa");
  rig.member("bb");
  const std::string batch = rig.built({"cc", "aa", "bb"});
  EXPECT_EQ(rig.record(batch).state, BatchState::Built);
  EXPECT_THAT(rig.build.unit_bases, ElementsAre("cc", "aa", "bb"));
  EXPECT_EQ(rig.build.overlaps, 0);
}

TEST(BatchEngineBuildTest, ABuildOf200MsNeverOverlapsTheNext) {
  BatchEngineRig rig;
  rig.build.unit_delay_ms = 200;
  rig.member("one");
  rig.member("two");
  QElapsedTimer timer;
  timer.start();
  const std::string batch = rig.built({"one", "two"});
  EXPECT_GE(timer.elapsed(), 400);
  EXPECT_EQ(rig.record(batch).state, BatchState::Built);
  EXPECT_EQ(rig.build.overlaps, 0);
}

// No step between the first and the last start needs the helper: the batch stays building throughout.
TEST(BatchEngineBuildTest, NoHelperCallBetweenTheFirstAndTheLastBuildStart) {
  BatchEngineRig rig;
  rig.member("one");
  rig.member("two");
  rig.member("three");
  std::vector<std::size_t> marks;
  rig.build.on_unit = [&](const std::string&) { marks.push_back(rig.changes.size()); };
  rig.built({"one", "two", "three"});
  ASSERT_EQ(marks.size(), 3U);
  for (std::size_t index = marks.front(); index < marks.back(); ++index) {
    EXPECT_EQ(rig.changes[index].state, BatchState::Building);
  }
}

// REQ-F-032.
TEST(BatchEngineBuildTest, FreeSpaceFallingTo1GiBRefusesTheSecondMember) {
  BatchEngineRig rig;
  rig.member("one");
  rig.member("two");
  rig.build.on_unit = [&](const std::string&) { rig.build.free_bytes = std::uint64_t{1024} * 1024 * 1024; };
  const std::string batch = rig.built({"one", "two"});
  EXPECT_EQ(rig.record(batch).state, BatchState::Built);
  EXPECT_EQ(rig.memberOf(batch, "one").state, MemberState::Built);
  EXPECT_EQ(rig.memberOf(batch, "two").state, MemberState::Failed);
  EXPECT_EQ(rig.memberOf(batch, "two").reason, BuildReason::DiskSpace);
  EXPECT_THAT(rig.build.unit_bases, ElementsAre("one"));
}

TEST(BatchEngineBuildTest, EveryBuildHasTheSameUnitProperties) {
  BatchEngineRig rig;
  rig.member("one");
  rig.member("two");
  const std::string batch = rig.built({"one", "two"});
  ASSERT_EQ(rig.build.processes->starts.size(), 2U);
  const std::regex buildId("[0-9a-f]{32}");
  std::vector<std::vector<std::string>> properties;
  for (const auto& spec : rig.build.processes->starts) {
    std::vector<std::string> own;
    for (const std::string& argument : spec.arguments) {
      if (argument.starts_with("--property=")) {
        own.push_back(std::regex_replace(argument, buildId, "ID"));
      }
    }
    properties.push_back(std::move(own));
  }
  EXPECT_FALSE(properties.front().empty());
  EXPECT_EQ(properties.front(), properties.back());
  static_cast<void>(batch);
}

TEST(BatchEngineBuildTest, AFailedMiddleBuildDropsOnlyItsMemberAndKeepsItsLog) {
  BatchEngineRig rig;
  rig.member("one");
  rig.member("two");
  rig.member("three");
  rig.build.failing = {"two"};
  const std::string batch = rig.built({"one", "two", "three"});
  EXPECT_EQ(rig.record(batch).state, BatchState::Built);
  EXPECT_EQ(rig.memberOf(batch, "one").state, MemberState::Built);
  EXPECT_EQ(rig.memberOf(batch, "two").state, MemberState::Failed);
  EXPECT_EQ(rig.memberOf(batch, "two").reason, BuildReason::BuildFailed);
  EXPECT_EQ(rig.memberOf(batch, "three").state, MemberState::Built);
  EXPECT_TRUE(std::filesystem::exists(rig.build.store->logPath(rig.memberOf(batch, "two").build)));
}

TEST(BatchEngineBuildTest, ARefusedStartDropsTheMemberAndStartsTheNext) {
  BatchEngineRig rig;
  rig.build.oracle->sync["libx"] = {.package = "libx", .repository = "extra"};
  rig.member("one");
  rig.member("two", {"depends = libx"});
  rig.member("three");
  const std::string batch = rig.planned({"one", "two", "three"});
  rig.approveAll(batch);
  ASSERT_EQ(rig.engine().continueReview(batch).missing.size(), 1U);
  installAsDependencies(rig, {"libx"});
  ASSERT_TRUE(rig.engine().startBuilds(batch).ok());
  // libx goes away while the first member builds.
  rig.build.on_unit = [&](const std::string& pkgbase) {
    if (pkgbase == "one") {
      rig.build.oracle->installed.erase("libx");
    }
  };
  ASSERT_TRUE(rig.waitWhile(batch, BatchState::Building));
  EXPECT_EQ(rig.memberOf(batch, "two").state, MemberState::Failed);
  EXPECT_EQ(rig.memberOf(batch, "two").reason, BuildReason::DependenciesMissing);
  EXPECT_FALSE(std::filesystem::exists(rig.build.work(rig.memberOf(batch, "two").build)));
  EXPECT_THAT(rig.build.unit_bases, ElementsAre("one", "three"));
}

// REQ-NF-004: the artifact limit applies per build.
TEST(BatchEngineBuildTest, ASecondMemberOverTheStoreLimitIsDroppedAndTheThirdBuilds) {
  BatchEngineRig rig;
  rig.build.artifacts = std::make_shared<holonight_packages_persistence::ArtifactStore>(
      rig.build.cache / "artifacts", holonight_packages_persistence::ArtifactStoreLimits{.total_max = 2000});
  rig.member("one");
  rig.member("two");
  rig.member("three");
  rig.build.packages_of["two"].front().content = std::string(5000, 'x');
  const std::string batch = rig.built({"one", "two", "three"});
  EXPECT_EQ(rig.memberOf(batch, "two").state, MemberState::Failed);
  EXPECT_EQ(rig.memberOf(batch, "two").reason, BuildReason::ArtifactStoreFull);
  EXPECT_EQ(rig.memberOf(batch, "one").state, MemberState::Built);
  EXPECT_EQ(rig.memberOf(batch, "three").state, MemberState::Built)
      << holonight_packages_domain::buildReasonName(rig.memberOf(batch, "three").reason);
}

// T-023, REQ-F-034: one change leaves Building, and its member states give the counts the shell notifies.
TEST(BatchEngineBuildTest, OneBuildPhaseEndWithTheCountsTwoAndOne) {
  BatchEngineRig rig;
  rig.member("one");
  rig.member("two");
  rig.member("three");
  rig.build.failing = {"three"};
  const std::string batch = rig.built({"one", "two", "three"});
  QTest::qWait(50);
  EXPECT_THAT(rig.phaseEnds(batch), ElementsAre(std::make_pair(std::size_t{2}, std::size_t{1})));
}

TEST(BatchEngineBuildTest, EveryBuildFailingEndsTheBatchWithNothingBuilt) {
  BatchEngineRig rig;
  rig.member("one");
  rig.build.failing = {"one"};
  const std::string batch = rig.built({"one"});
  EXPECT_EQ(rig.record(batch).state, BatchState::Ended);
  EXPECT_EQ(rig.record(batch).reason, BuildReason::NothingBuilt);
  EXPECT_FALSE(rig.engine().running());
}

TEST(BatchEngineBuildTest, FailedWriteBeforeStartAfterCompletionOrAtFinalizationStopsLoop) {
  for (int failure : {1, 2, 3}) {
    SCOPED_TRACE(failure);
    BatchEngineRig rig;
    rig.member("one");
    rig.member("two");
    std::vector<std::string> bases = {"one"};
    if (failure != 3) {
      bases.push_back("two");
    }
    const auto batch = rig.planned(bases);
    rig.approveAll(batch);
    ASSERT_TRUE(rig.engine().continueReview(batch).result.ok());
    rig.store->setBeforeRename([failure, count = 0]() mutable { return ++count != failure; });
    ASSERT_TRUE(rig.waitFor(batch, BatchState::Ended, 3000));
    EXPECT_EQ(rig.record(batch).reason, BuildReason::DiskSpace);
    EXPECT_EQ(rig.build.unit_bases.size(), failure == 1 ? 0U : 1U);
    EXPECT_EQ(rig.memberOf(batch, "one").state, failure == 1 ? MemberState::Cancelled : MemberState::Built);
    EXPECT_EQ(std::ranges::count(rig.changes, BatchState::Ended, &holonight_packages_domain::BatchRecord::state), 1);
  }
}

TEST(BatchEngineBuildTest, FailedReadyWriteRetainsArtifactAndStopsBatch) {
  BatchEngineRig rig;
  rig.member("one");
  rig.member("two");
  const auto batch = rig.planned({"one", "two"});
  rig.approveAll(batch);
  rig.build.store->setBeforeRename([count = 0]() mutable { return ++count != 2; });
  ASSERT_TRUE(rig.engine().continueReview(batch).result.ok());
  ASSERT_TRUE(rig.waitFor(batch, BatchState::Ended, 3000));
  EXPECT_EQ(rig.record(batch).reason, BuildReason::DiskSpace);
  EXPECT_EQ(rig.memberOf(batch, "one").state, MemberState::Built);
  EXPECT_THAT(rig.build.unit_bases, ElementsAre("one"));
}
}  // namespace
}  // namespace holonight_packages_build_runner
