#include "holonight_packages_build/batch_state_machine.h"

#include <gtest/gtest.h>
#include <set>
#include <utility>

namespace holonight_packages_build {
namespace {

using holonight_packages_domain::BatchMember;
using holonight_packages_domain::BatchRecord;
using holonight_packages_domain::BatchState;
using holonight_packages_domain::BuildReason;
using holonight_packages_domain::MemberState;

// aur-bulk-update T-010, DESIGN 4.2, REQ-NF-002, REQ-F-021, REQ-F-037: every row of the tables is allowed and every
// other pair is refused.
TEST(BatchStateMachineTest, TheBatchTableIsExact) {
  const std::set<std::pair<BatchState, BatchState>> allowed{
      {BatchState::Created, BatchState::Planning},
      {BatchState::Created, BatchState::Ended},
      {BatchState::Planning, BatchState::Reviewing},
      {BatchState::Planning, BatchState::Ended},
      {BatchState::Reviewing, BatchState::AwaitingDependencies},
      {BatchState::Reviewing, BatchState::Building},
      {BatchState::Reviewing, BatchState::Ended},
      {BatchState::AwaitingDependencies, BatchState::Building},
      {BatchState::AwaitingDependencies, BatchState::Ended},
      {BatchState::Building, BatchState::Built},
      {BatchState::Building, BatchState::Ended},
      {BatchState::Built, BatchState::Installing},
      {BatchState::Built, BatchState::Ended},
      {BatchState::Installing, BatchState::Built},
      {BatchState::Installing, BatchState::Ended},
  };
  for (int from = 0; from <= static_cast<int>(BatchState::Ended); ++from) {
    for (int next = 0; next <= static_cast<int>(BatchState::Ended); ++next) {
      const std::pair pair{static_cast<BatchState>(from), static_cast<BatchState>(next)};
      EXPECT_EQ(allowedBatchTransition(pair.first, pair.second), allowed.contains(pair)) << from << " -> " << next;
    }
  }
}

TEST(BatchStateMachineTest, TheMemberTableIsExact) {
  const std::set<std::pair<MemberState, MemberState>> allowed{
      {MemberState::Queued, MemberState::Checking},    {MemberState::Queued, MemberState::Cancelled},
      {MemberState::Checking, MemberState::Refused},   {MemberState::Checking, MemberState::Pending},
      {MemberState::Checking, MemberState::Cancelled}, {MemberState::Pending, MemberState::Approved},
      {MemberState::Pending, MemberState::Dropped},    {MemberState::Pending, MemberState::Cancelled},
      {MemberState::Approved, MemberState::Pending},   {MemberState::Dropped, MemberState::Pending},
      {MemberState::Approved, MemberState::Building},  {MemberState::Approved, MemberState::Failed},
      {MemberState::Approved, MemberState::Cancelled}, {MemberState::Building, MemberState::Built},
      {MemberState::Building, MemberState::Failed},    {MemberState::Building, MemberState::Skipped},
      {MemberState::Building, MemberState::Cancelled}, {MemberState::Built, MemberState::Installing},
      {MemberState::Built, MemberState::Cancelled},    {MemberState::Installing, MemberState::Installed},
      {MemberState::Installing, MemberState::Built},
  };
  for (int from = 0; from <= static_cast<int>(MemberState::Installed); ++from) {
    for (int next = 0; next <= static_cast<int>(MemberState::Installed); ++next) {
      const std::pair pair{static_cast<MemberState>(from), static_cast<MemberState>(next)};
      EXPECT_EQ(allowedMemberTransition(pair.first, pair.second), allowed.contains(pair)) << from << " -> " << next;
    }
  }
}

TEST(BatchStateMachineTest, TheRunningStatesHoldTheSlot) {
  const std::set<BatchState> holding{
      BatchState::Created,  BatchState::Planning,   BatchState::Reviewing, BatchState::AwaitingDependencies,
      BatchState::Building, BatchState::Installing,
  };
  for (int value = 0; value <= static_cast<int>(BatchState::Ended); ++value) {
    const auto state = static_cast<BatchState>(value);
    EXPECT_EQ(batchHoldsSlot(state), holding.contains(state)) << value;
  }
}

TEST(BatchStateMachineTest, TransitionsSetTheReasonAndTheEndTimeOnce) {
  BatchRecord record;
  ASSERT_TRUE(transitionBatch(record, BatchState::Planning, BuildReason::None, 10).has_value());
  EXPECT_EQ(record.last_activity_at, 10);
  EXPECT_EQ(transitionBatch(record, BatchState::Built, BuildReason::None, 11).error(), BuildReason::WrongState);
  EXPECT_EQ(record.state, BatchState::Planning);
  ASSERT_TRUE(transitionBatch(record, BatchState::Ended, BuildReason::NothingToDo, 12).has_value());
  EXPECT_EQ(record.ended_at, 12);
  EXPECT_EQ(record.reason, BuildReason::NothingToDo);
  EXPECT_FALSE(transitionBatch(record, BatchState::Planning, BuildReason::None, 13).has_value());

  BatchMember member{
      .pkgbase = "foo",
      .pkgnames = {"foo"},
      .installed_version = {},
      .new_version = {},
      .build = {},
      .state = MemberState::Checking,
      .reason = BuildReason::None,
      .reason_arg = "bar",
      .reason_text = "obsolete",
  };
  ASSERT_TRUE(transitionMember(member, MemberState::Refused, BuildReason::BatchDependency).has_value());
  EXPECT_TRUE(member.reason_text.empty());
  EXPECT_EQ(member.reason_arg, "bar");
  EXPECT_EQ(transitionMember(member, MemberState::Pending, BuildReason::None).error(), BuildReason::WrongState);
}

}  // namespace
}  // namespace holonight_packages_build
