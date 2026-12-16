#include "batch_engine_rig.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

namespace holonight_packages_build_runner {
namespace {

using holonight_packages_domain::BatchState;
using holonight_packages_domain::BuildReason;
using holonight_packages_domain::BuildRecord;
using holonight_packages_domain::BuildState;
using holonight_packages_domain::Candidate;
using holonight_packages_domain::MemberState;
using holonight_packages_testing::BatchEngineRig;
using holonight_packages_testing::buildIdOf;
using ::testing::ElementsAre;
using ::testing::IsEmpty;

std::vector<MemberState> statesOf(const holonight_packages_domain::BatchRecord& record) {
  std::vector<MemberState> states;
  states.reserve(record.members.size());
  for (const auto& member : record.members) {
    states.push_back(member.state);
  }
  return states;
}

// aur-bulk-update T-017, REQ-F-005, REQ-F-007, REQ-F-045.
TEST(BatchEnginePlanTest, ANonCandidateOrADisabledRowIsRefusedWithoutAClone) {
  BatchEngineRig rig;
  rig.member("tool");
  rig.candidates->rows.push_back(Candidate{
      .pkgbase = "waiting",
      .pkgnames = {"waiting"},
      .installed_version = "1",
      .aur_version = "2",
      .disabled = true,
      .reason = BuildReason::ArtifactWaiting,
  });
  for (const std::vector<std::string>& selection :
       {std::vector<std::string>{"nope"}, {"waiting"}, {"tool", "nope"}, {"tool", "tool"}, {"../x"}, {}}) {
    const auto reply = rig.engine().begin(selection);
    EXPECT_EQ(reply.result.reason, BuildReason::NotCandidate);
    EXPECT_TRUE(reply.batch.empty());
  }
  EXPECT_TRUE(rig.build.processes->runs.empty());
  EXPECT_TRUE(rig.engine().list().empty());
}

TEST(BatchEnginePlanTest, SeventeenPackageFilesAreRefusedAndWriteNoRecord) {
  BatchEngineRig rig;
  std::vector<std::string> names;
  names.reserve(17);
  for (int index = 0; index < 17; ++index) {
    names.push_back("split" + std::to_string(index));
  }
  rig.candidates->rows.push_back(Candidate{
      .pkgbase = "split",
      .pkgnames = names,
      .installed_version = "1",
      .aur_version = "2",
      .disabled = false,
      .reason = BuildReason::None,
  });
  EXPECT_EQ(rig.engine().begin({"split"}).result.reason, BuildReason::BatchTooLarge);
  EXPECT_TRUE(rig.engine().list().empty());
  EXPECT_FALSE(std::filesystem::exists(rig.build.state / "batches"));
}

// REQ-F-031.
TEST(BatchEnginePlanTest, ASingleBuildRefusesBusyAndASecondBatchRefusesBatchRunning) {
  BatchEngineRig rig;
  rig.member("tool");
  BuildRecord single;
  single.id = buildIdOf(5);
  single.pkgbase = "other";
  single.pkgname = "other";
  single.state = BuildState::Planning;
  ASSERT_TRUE(rig.build.store->saveBuild(single).has_value());
  EXPECT_EQ(rig.engine().begin({"tool"}).result.reason, BuildReason::Busy);
  single.state = BuildState::Cancelled;
  ASSERT_TRUE(rig.build.store->saveBuild(single).has_value());

  ASSERT_TRUE(rig.engine().begin({"tool"}).result.ok());
  EXPECT_EQ(rig.engine().begin({"tool"}).result.reason, BuildReason::BatchRunning);
  EXPECT_TRUE(rig.engine().running());
}

// REQ-F-013.
TEST(BatchEnginePlanTest, BeginWritesCreatedWithQueuedMembersInOrderAndTheMissingToolchain) {
  BatchEngineRig rig;
  rig.member("zeta");
  rig.member("alpha");
  rig.build.oracle->installed.erase("git");
  const auto reply = rig.engine().begin({"zeta", "alpha"});
  ASSERT_TRUE(reply.result.ok());
  EXPECT_THAT(reply.toolchain_missing, ElementsAre("git"));
  const auto record = rig.record(reply.batch);
  EXPECT_EQ(record.id, reply.batch);
  EXPECT_EQ(record.state, BatchState::Created);
  ASSERT_EQ(record.members.size(), 2U);
  EXPECT_EQ(record.members[0].pkgbase, "zeta");
  EXPECT_EQ(record.members[1].pkgbase, "alpha");
  EXPECT_THAT(statesOf(record), ElementsAre(MemberState::Queued, MemberState::Queued));
  // The pre-checks wait for the toolchain.
  EXPECT_EQ(rig.plan(reply.batch).reason, BuildReason::ToolchainMissing);
  EXPECT_EQ(rig.record(reply.batch).state, BatchState::Created);
  EXPECT_TRUE(rig.build.processes->runs.empty());
}

TEST(BatchEnginePlanTest, AurDisabledRefusesBegin) {
  BatchEngineRig rig;
  rig.member("tool");
  rig.build.aur_enabled = false;
  EXPECT_EQ(rig.engine().begin({"tool"}).result.reason, BuildReason::AurDisabled);
}

// T-018, REQ-F-008, REQ-F-009, REQ-F-012.
TEST(BatchEnginePlanTest, FourMembersFailingFourChecksYieldFourReasonsAndNoReview) {
  BatchEngineRig rig;
  rig.member("inrepo");
  rig.build.oracle->sync["inrepo"] = {.package = "inrepo", .repository = "extra"};
  rig.member("gone");
  rig.build.aur.records.erase("gone");
  rig.member("needy", {"depends = nowhere"});
  rig.member("renamed", {}, {"renamed-ng"}, {"renamed"});
  rig.build.aur.add("renamed", "renamed");
  const std::string batch = rig.planned({"inrepo", "gone", "needy", "renamed"});
  const auto record = rig.record(batch);
  EXPECT_EQ(record.state, BatchState::Ended);
  EXPECT_EQ(record.reason, BuildReason::NothingToDo);
  EXPECT_THAT(statesOf(record),
              ElementsAre(MemberState::Refused, MemberState::Refused, MemberState::Refused, MemberState::Refused));
  rig.restart();
  const auto restored = holonight_packages_build_runner::BatchEngine::summaryOf(rig.record(batch));
  ASSERT_EQ(restored.members.size(), 4U);
  EXPECT_NE(restored.members[0].reason_text.find("extra"), std::string::npos);
  EXPECT_NE(restored.members[2].reason_text.find("nowhere"), std::string::npos);
  EXPECT_EQ(rig.memberOf(batch, "inrepo").reason, BuildReason::InRepository);
  EXPECT_EQ(rig.memberOf(batch, "gone").reason, BuildReason::NotFound);
  EXPECT_EQ(rig.memberOf(batch, "needy").reason, BuildReason::UnsatisfiedDependencies);
  EXPECT_EQ(rig.memberOf(batch, "renamed").reason, BuildReason::NoInstalledOutput);
  EXPECT_TRUE(rig.build.processes->starts.empty());
  EXPECT_FALSE(rig.engine().running());
  // No clone stays behind.
  EXPECT_TRUE(std::filesystem::is_empty(rig.build.cache / "builds") ||
              !std::filesystem::exists(rig.build.cache / "builds"));
}

TEST(BatchEnginePlanTest, APassingBatchHasNoRefusal) {
  BatchEngineRig rig;
  rig.member("one");
  rig.member("two");
  rig.member("three");
  const std::string batch = rig.planned({"one", "two", "three"});
  const auto record = rig.record(batch);
  EXPECT_EQ(record.state, BatchState::Reviewing);
  EXPECT_THAT(statesOf(record), ElementsAre(MemberState::Pending, MemberState::Pending, MemberState::Pending));
  for (const auto& member : record.members) {
    EXPECT_EQ(member.reason, BuildReason::None);
    EXPECT_EQ(member.new_version, "1.0-1");
    const auto build = rig.build.record(member.build);
    ASSERT_TRUE(build.has_value());
    EXPECT_EQ(build->state, BuildState::Reviewing);
    EXPECT_EQ(build->batch, batch);
    EXPECT_TRUE(std::filesystem::exists(rig.build.work(member.build) / "repo"));
  }
  EXPECT_TRUE(rig.build.processes->starts.empty());
}

TEST(BatchEnginePlanTest, OneRefusedMemberLeavesTwoForReview) {
  BatchEngineRig rig;
  rig.member("one");
  rig.member("needy", {"depends = nowhere"});
  rig.member("three");
  const std::string batch = rig.planned({"one", "needy", "three"});
  const auto record = rig.record(batch);
  EXPECT_EQ(record.state, BatchState::Reviewing);
  EXPECT_THAT(statesOf(record), ElementsAre(MemberState::Pending, MemberState::Refused, MemberState::Pending));
  EXPECT_FALSE(std::filesystem::exists(rig.build.work(rig.memberOf(batch, "needy").build)));
}

// T-019, REQ-F-010, REQ-F-011.
TEST(BatchEnginePlanTest, TheReasonNamesTheOtherPackageAndVersion) {
  BatchEngineRig rig;
  rig.member("bar");
  rig.member("foo", {"depends = bar>=2"});
  const std::string batch = rig.planned({"bar", "foo"});
  const auto foo = rig.memberOf(batch, "foo");
  EXPECT_EQ(foo.state, MemberState::Refused);
  EXPECT_EQ(foo.reason, BuildReason::BatchDependency);
  EXPECT_EQ(foo.reason_arg, "bar >= 2");
  EXPECT_EQ(rig.memberOf(batch, "bar").state, MemberState::Pending);
  EXPECT_EQ(rig.record(batch).state, BatchState::Reviewing);
}

TEST(BatchEnginePlanTest, AnUnmetEntryOutsideTheBatchKeepsTheOrdinaryReason) {
  BatchEngineRig rig;
  rig.member("bar");
  rig.member("foo", {"depends = bar>=2", "depends = nowhere"});
  const std::string batch = rig.planned({"bar", "foo"});
  EXPECT_EQ(rig.memberOf(batch, "foo").reason, BuildReason::UnsatisfiedDependencies);
  EXPECT_THAT(rig.memberOf(batch, "foo").reason_arg, IsEmpty());
}

TEST(BatchEnginePlanTest, AMemberNeedingABatchOnlyVersionIsDroppedWithZeroStarts) {
  BatchEngineRig rig;
  rig.member("bar");
  rig.member("foo", {"depends = bar>=2"});
  const std::string batch = rig.built({"bar", "foo"});
  EXPECT_EQ(rig.record(batch).state, BatchState::Built);
  EXPECT_THAT(rig.build.unit_bases, ElementsAre("bar"));
  EXPECT_EQ(rig.memberOf(batch, "bar").state, MemberState::Built);
}

}  // namespace
}  // namespace holonight_packages_build_runner
