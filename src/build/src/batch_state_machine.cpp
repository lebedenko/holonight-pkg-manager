#include "holonight_packages_build/batch_state_machine.h"

#include <algorithm>
#include <array>
#include <utility>

namespace holonight_packages_build {
namespace {

using holonight_packages_domain::BatchMember;
using holonight_packages_domain::BatchRecord;
using holonight_packages_domain::BatchState;
using holonight_packages_domain::BuildReason;
using holonight_packages_domain::MemberState;

// DESIGN 4.2, batch table. Ended is final.
constexpr std::array<std::pair<BatchState, BatchState>, 15> kBatchAllowed{
    {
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
    },
};

// DESIGN 4.2, member table. A decision changes only through Pending (pending <-> approved, pending <-> dropped). A
// member that has not built when the batch is cancelled or ends early becomes Cancelled, and so does a built member
// whose artifact is discarded or expires.
constexpr std::array<std::pair<MemberState, MemberState>, 21> kMemberAllowed{
    {
        {MemberState::Queued, MemberState::Checking},      {MemberState::Queued, MemberState::Cancelled},
        {MemberState::Checking, MemberState::Refused},     {MemberState::Checking, MemberState::Pending},
        {MemberState::Checking, MemberState::Cancelled},   {MemberState::Pending, MemberState::Approved},
        {MemberState::Pending, MemberState::Dropped},      {MemberState::Pending, MemberState::Cancelled},
        {MemberState::Approved, MemberState::Pending},     {MemberState::Dropped, MemberState::Pending},
        {MemberState::Approved, MemberState::Building},    {MemberState::Approved, MemberState::Failed},
        {MemberState::Approved, MemberState::Cancelled},   {MemberState::Building, MemberState::Built},
        {MemberState::Building, MemberState::Failed},      {MemberState::Building, MemberState::Skipped},
        {MemberState::Building, MemberState::Cancelled},   {MemberState::Built, MemberState::Installing},
        {MemberState::Installing, MemberState::Installed}, {MemberState::Installing, MemberState::Built},
        {MemberState::Built, MemberState::Cancelled},
    },
};

}  // namespace

bool allowedBatchTransition(BatchState from, BatchState next) noexcept {
  return std::ranges::find(kBatchAllowed, std::pair{from, next}) != kBatchAllowed.end();
}

bool allowedMemberTransition(MemberState from, MemberState next) noexcept {
  return std::ranges::find(kMemberAllowed, std::pair{from, next}) != kMemberAllowed.end();
}

bool batchHoldsSlot(BatchState state) noexcept {
  return state == BatchState::Created || state == BatchState::Planning || state == BatchState::Reviewing ||
         state == BatchState::AwaitingDependencies || state == BatchState::Building || state == BatchState::Installing;
}

std::expected<void, BuildReason> transitionBatch(BatchRecord& record, BatchState next, BuildReason reason,
                                                 std::int64_t now) {
  if (!allowedBatchTransition(record.state, next)) {
    return std::unexpected(BuildReason::WrongState);
  }
  record.state = next;
  record.reason = reason;
  record.last_activity_at = now;
  if (next == BatchState::Ended && record.ended_at == 0) {
    record.ended_at = now;
  }
  return {};
}

std::expected<void, BuildReason> transitionMember(BatchMember& member, MemberState next, BuildReason reason) {
  if (!allowedMemberTransition(member.state, next)) {
    return std::unexpected(BuildReason::WrongState);
  }
  member.reason_text.clear();
  member.state = next;
  member.reason = reason;
  if (reason != BuildReason::BatchDependency) {
    member.reason_arg.clear();
  }
  return {};
}

}  // namespace holonight_packages_build
