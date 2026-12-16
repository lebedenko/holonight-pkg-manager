#include "batch_engine_rig.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

namespace holonight_packages_build_runner {
namespace {

using holonight_packages_domain::BatchState;
using holonight_packages_domain::BuildReason;
using holonight_packages_domain::MemberState;
using holonight_packages_testing::BatchEngineRig;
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

std::string commitOf(BatchEngineRig& rig, const std::string& batch, const std::string& pkgbase) {
  const auto plan = rig.build.engine().reviewPlan(rig.memberOf(batch, pkgbase).build);
  return plan.build ? plan.build->commit : std::string();
}

// aur-bulk-update T-020, REQ-F-024.
TEST(BatchEngineReviewTest, TwoMembersNeedingLibfooYieldOneName) {
  BatchEngineRig rig;
  rig.build.oracle->sync["libfoo"] = {.package = "libfoo", .repository = "extra"};
  rig.member("one", {"makedepends = libfoo"});
  rig.member("two", {"depends = libfoo"});
  const std::string batch = rig.planned({"one", "two"});
  rig.approveAll(batch);
  const auto reply = rig.engine().continueReview(batch);
  ASSERT_TRUE(reply.result.ok()) << reply.result.text;
  ASSERT_EQ(reply.missing.size(), 1U);
  EXPECT_EQ(reply.missing[0].name, "libfoo");
  EXPECT_THAT(reply.missing[0].members, ElementsAre("one", "two"));
  EXPECT_EQ(rig.record(batch).state, BatchState::AwaitingDependencies);
  EXPECT_TRUE(rig.build.processes->starts.empty());
}

// REQ-F-017, REQ-F-018, REQ-F-019.
TEST(BatchEngineReviewTest, ADropWritesNoApprovalAndKeepsAnExistingOne) {
  BatchEngineRig rig;
  rig.member("one");
  rig.member("two");
  const std::string batch = rig.planned({"one", "two"});
  ASSERT_TRUE(rig.engine().decide(batch, "one", BatchDecision::Approve, commitOf(rig, batch, "one")).ok());
  EXPECT_EQ(approvalFiles(rig), 1U);
  ASSERT_TRUE(rig.engine().decide(batch, "one", BatchDecision::Drop, {}).ok());
  ASSERT_TRUE(rig.engine().decide(batch, "two", BatchDecision::Drop, {}).ok());
  EXPECT_EQ(approvalFiles(rig), 1U);
  EXPECT_EQ(rig.memberOf(batch, "one").state, MemberState::Dropped);
  EXPECT_EQ(rig.memberOf(batch, "two").reason, BuildReason::DroppedByUser);
  // A decision may change while the batch reviews.
  ASSERT_TRUE(rig.engine().decide(batch, "two", BatchDecision::Approve, commitOf(rig, batch, "two")).ok());
  EXPECT_EQ(rig.memberOf(batch, "two").state, MemberState::Approved);
  EXPECT_EQ(approvalFiles(rig), 2U);
  // A wrong commit approves nothing.
  EXPECT_EQ(rig.engine().decide(batch, "one", BatchDecision::Approve, std::string(40, '0')).reason,
            BuildReason::CommitMismatch);
  EXPECT_EQ(rig.memberOf(batch, "one").state, MemberState::Dropped);
}

TEST(BatchEngineReviewTest, UndecidedMembersBlockContinue) {
  BatchEngineRig rig;
  rig.member("one");
  rig.member("two");
  const std::string batch = rig.planned({"one", "two"});
  ASSERT_TRUE(rig.engine().decide(batch, "one", BatchDecision::Approve, commitOf(rig, batch, "one")).ok());
  EXPECT_EQ(rig.engine().continueReview(batch).result.reason, BuildReason::UndecidedMembers);
  EXPECT_EQ(rig.record(batch).state, BatchState::Reviewing);
}

// REQ-F-021.
TEST(BatchEngineReviewTest, NoApprovedMemberEndsTheBatchWithoutAnyStart) {
  BatchEngineRig rig;
  rig.member("one");
  rig.member("two");
  const std::string batch = rig.planned({"one", "two"});
  ASSERT_TRUE(rig.engine().decide(batch, "one", BatchDecision::Drop, {}).ok());
  ASSERT_TRUE(rig.engine().decide(batch, "two", BatchDecision::Drop, {}).ok());
  const auto reply = rig.engine().continueReview(batch);
  EXPECT_TRUE(reply.result.ok());
  EXPECT_TRUE(reply.missing.empty());
  EXPECT_EQ(rig.record(batch).state, BatchState::Ended);
  EXPECT_EQ(rig.record(batch).reason, BuildReason::NoApprovedMembers);
  EXPECT_TRUE(rig.build.processes->starts.empty());
  EXPECT_FALSE(rig.engine().running());
  EXPECT_FALSE(rig.build.engine().busy());
}

TEST(BatchEngineReviewTest, TheCloneOfADroppedMemberIsRemovedAtContinue) {
  BatchEngineRig rig;
  rig.member("one");
  rig.member("two");
  const std::string batch = rig.planned({"one", "two"});
  const std::string dropped = rig.memberOf(batch, "two").build;
  ASSERT_TRUE(rig.engine().decide(batch, "one", BatchDecision::Approve, commitOf(rig, batch, "one")).ok());
  ASSERT_TRUE(rig.engine().decide(batch, "two", BatchDecision::Drop, {}).ok());
  EXPECT_TRUE(std::filesystem::exists(rig.build.work(dropped)));
  ASSERT_TRUE(rig.engine().continueReview(batch).result.ok());
  EXPECT_FALSE(std::filesystem::exists(rig.build.work(dropped)));
  EXPECT_EQ(rig.build.record(dropped)->reason, BuildReason::DroppedByUser);
  rig.waitWhile(batch, BatchState::Building);
  EXPECT_THAT(rig.build.unit_bases, ElementsAre("one"));
}

// REQ-F-022: a review read restarts the idle timer.
TEST(BatchEngineReviewTest, AReviewReadRestartsTheIdleTimer) {
  BatchEngineRig rig;
  rig.build.limits.review_idle_timeout = std::chrono::milliseconds(300);
  rig.member("one");
  const std::string batch = rig.planned({"one"});
  for (int step = 0; step < 4; ++step) {
    QTest::qWait(150);
    rig.engine().touch(batch);
  }
  EXPECT_EQ(rig.record(batch).state, BatchState::Reviewing);
  EXPECT_TRUE(rig.engine().idleTimeout().has_value());
}

}  // namespace
}  // namespace holonight_packages_build_runner
