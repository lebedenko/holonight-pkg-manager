#pragma once

#include "holonight_packages_domain/build_types.h"

#include <cstdint>
#include <expected>

// The build state machine (aur-build-workflow DESIGN 4.2, REQ-F-063). A build starts in Planning; every other change
// is one row of the table.
namespace holonight_packages_build {

[[nodiscard]] bool allowedTransition(holonight_packages_domain::BuildState from,
                                     holonight_packages_domain::BuildState next) noexcept;

// Applies an allowed change to `record`: the state, the reason (None for a success), the end time when the build
// reaches Ready or a final state for the first time, and the activity time. A refused pair is WrongState and changes
// nothing.
[[nodiscard]] std::expected<void, holonight_packages_domain::BuildReason> transition(
    holonight_packages_domain::BuildRecord& record, holonight_packages_domain::BuildState next,
    holonight_packages_domain::BuildReason reason, std::int64_t now);

}  // namespace holonight_packages_build
