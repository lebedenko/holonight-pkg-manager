#pragma once

#include "holonight_packages_domain/batch_types.h"
#include "holonight_packages_domain/build_types.h"

#include <cstdint>
#include <expected>

// The batch and member state machines (aur-bulk-update DESIGN 4.2). A batch starts in Created and a member in Queued;
// every other change is one row of a table. The engine writes the record before the step a change announces starts
// (REQ-NF-002).
namespace holonight_packages_build {

[[nodiscard]] bool allowedBatchTransition(holonight_packages_domain::BatchState from,
                                          holonight_packages_domain::BatchState next) noexcept;
[[nodiscard]] bool allowedMemberTransition(holonight_packages_domain::MemberState from,
                                           holonight_packages_domain::MemberState next) noexcept;

// The states that hold the build slot (REQ-F-031): Created (its toolchain offer is open), Planning, Reviewing,
// AwaitingDependencies, Building and Installing. A Built batch does not; its members block their pkgbase through
// ArtifactWaiting.
[[nodiscard]] bool batchHoldsSlot(holonight_packages_domain::BatchState state) noexcept;

// Applies an allowed change to `record`: the state, the reason, the activity time and, at Ended, the end time. A
// refused pair is WrongState and changes nothing.
[[nodiscard]] std::expected<void, holonight_packages_domain::BuildReason> transitionBatch(
    holonight_packages_domain::BatchRecord& record, holonight_packages_domain::BatchState next,
    holonight_packages_domain::BuildReason reason, std::int64_t now);

// Applies an allowed change to `member`: the state and the reason (None clears it). A refused pair is WrongState and
// changes nothing.
[[nodiscard]] std::expected<void, holonight_packages_domain::BuildReason> transitionMember(
    holonight_packages_domain::BatchMember& member, holonight_packages_domain::MemberState next,
    holonight_packages_domain::BuildReason reason);

}  // namespace holonight_packages_build
