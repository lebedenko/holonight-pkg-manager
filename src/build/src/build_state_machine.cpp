#include "holonight_packages_build/build_state_machine.h"

#include <algorithm>
#include <array>
#include <utility>

namespace holonight_packages_build {
namespace {

using holonight_packages_domain::BuildReason;
using holonight_packages_domain::BuildRecord;
using holonight_packages_domain::BuildState;

constexpr std::array<std::pair<BuildState, BuildState>, 12> kAllowed{
    {
        {BuildState::Planning, BuildState::Reviewing},
        {BuildState::Planning, BuildState::Failed},
        {BuildState::Planning, BuildState::Cancelled},
        {BuildState::Reviewing, BuildState::Cancelled},
        {BuildState::Reviewing, BuildState::Building},
        {BuildState::Building, BuildState::Ready},
        {BuildState::Building, BuildState::Failed},
        {BuildState::Building, BuildState::Cancelled},
        {BuildState::Ready, BuildState::Installing},
        {BuildState::Ready, BuildState::Cancelled},
        {BuildState::Installing, BuildState::Installed},
        {BuildState::Installing, BuildState::Ready},
    },
};

}  // namespace

bool allowedTransition(BuildState from, BuildState next) noexcept {
  return std::ranges::find(kAllowed, std::pair{from, next}) != kAllowed.end();
}

std::expected<void, BuildReason> transition(BuildRecord& record, BuildState next, BuildReason reason,
                                            std::int64_t now) {
  if (!allowedTransition(record.state, next)) {
    return std::unexpected(BuildReason::WrongState);
  }
  record.state = next;
  record.reason = reason;
  record.last_activity_at = now;
  if ((next == BuildState::Ready || holonight_packages_domain::isFinalBuildState(next)) && record.ended_at == 0) {
    record.ended_at = now;
  }
  return {};
}

}  // namespace holonight_packages_build
