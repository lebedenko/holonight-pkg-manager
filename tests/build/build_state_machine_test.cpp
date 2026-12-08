#include "holonight_packages_build/build_state_machine.h"

#include <gtest/gtest.h>
#include <set>
#include <utility>

namespace holonight_packages_build {
namespace {

using holonight_packages_domain::BuildReason;
using holonight_packages_domain::BuildRecord;
using holonight_packages_domain::BuildState;

// aur-build-workflow T-016, REQ-F-063: the rows of DESIGN 4.2 are allowed, every other pair is refused.
TEST(BuildStateMachineTest, EveryAllowedAndEveryRefusedPair) {
  using S = BuildState;
  const std::set<std::pair<S, S>> allowed{
      {S::Planning, S::Reviewing},  {S::Planning, S::Failed},      {S::Planning, S::Cancelled},
      {S::Reviewing, S::Cancelled}, {S::Reviewing, S::Building},   {S::Building, S::Ready},
      {S::Building, S::Failed},     {S::Building, S::Cancelled},   {S::Ready, S::Installing},
      {S::Ready, S::Cancelled},     {S::Installing, S::Installed}, {S::Installing, S::Ready},
  };
  for (int from = 0; from <= static_cast<int>(S::Cancelled); ++from) {
    for (int to = 0; to <= static_cast<int>(S::Cancelled); ++to) {
      const auto pair = std::pair{static_cast<S>(from), static_cast<S>(to)};
      EXPECT_EQ(allowedTransition(pair.first, pair.second), allowed.contains(pair)) << from << " -> " << to;
      BuildRecord record;
      record.state = pair.first;
      const BuildRecord before = record;
      const auto result = transition(record, pair.second, BuildReason::None, 100);
      if (allowed.contains(pair)) {
        EXPECT_TRUE(result.has_value());
        EXPECT_EQ(record.state, pair.second);
      } else {
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(result.error(), BuildReason::WrongState);
        EXPECT_EQ(record, before);  // a refused pair changes nothing
      }
    }
  }
}

TEST(BuildStateMachineTest, TheEndTimeIsSetOnceAndTheReasonIsKept) {
  BuildRecord record;
  record.state = BuildState::Building;
  ASSERT_TRUE(transition(record, BuildState::Ready, BuildReason::None, 50).has_value());
  EXPECT_EQ(record.ended_at, 50);
  ASSERT_TRUE(transition(record, BuildState::Installing, BuildReason::None, 60).has_value());
  ASSERT_TRUE(transition(record, BuildState::Ready, BuildReason::None, 70).has_value());
  EXPECT_EQ(record.ended_at, 50);  // the 7-day lifetime counts from the first end
  ASSERT_TRUE(transition(record, BuildState::Cancelled, BuildReason::Expired, 80).has_value());
  EXPECT_EQ(record.reason, BuildReason::Expired);
  EXPECT_EQ(record.last_activity_at, 80);
}

}  // namespace
}  // namespace holonight_packages_build
