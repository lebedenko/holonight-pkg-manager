#pragma once

#include "holonight_packages_build/build_limits.h"
#include "holonight_packages_build/build_reasons.h"
#include "holonight_packages_domain/aur_status.h"
#include "holonight_packages_domain/batch_types.h"
#include "holonight_packages_domain/build_types.h"

#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

// The pure rules of a batch update (aur-bulk-update DESIGN 3.2, 4.4 and 5.3).
namespace holonight_packages_build {

// The installed packages of a pkgbase, from the local database (InstallStateSource::installedOfBase in production).
using InstalledOfBase = std::function<std::vector<std::string>(std::string_view pkgbase)>;

// The checklist rows (REQ-F-002 to REQ-F-007): one row per pkgbase that has an installed package classified
// AurUpdate, sorted by pkgbase. Development packages are never rows (REQ-F-005): Phase 4a never compares them, and a
// development name is skipped even if it were classified otherwise. A pkgbase with no installed package has no row
// (REQ-F-007). A pkgbase in `waiting` (a ready-to-install artifact of an earlier build) is a disabled row with the
// reason ArtifactWaiting (REQ-F-006).
[[nodiscard]] std::vector<holonight_packages_domain::Candidate> buildCandidates(
    const holonight_packages_domain::AurStatus& status, const InstalledOfBase& installedOfBase,
    const std::set<std::string>& waiting);

// REQ-F-045: BatchTooLarge when the selection holds more pkgbases than `limits.batch_members_max` or more package
// files than `limits.batch_files_max`, None otherwise.
[[nodiscard]] holonight_packages_domain::BuildReason selectionLimit(
    const std::vector<holonight_packages_domain::Candidate>& selected, const BuildLimits& limits);

// One other member of the batch, as the dependency rule sees it.
struct BatchPeer {
  std::string pkgbase;
  std::vector<std::string> pkgnames;             // installed outputs
  std::map<std::string, std::string> installed;  // pkgname -> installed version
};

struct MemberRefusal {
  holonight_packages_domain::BuildReason reason = holonight_packages_domain::BuildReason::None;
  ReasonArguments arguments;
  std::string other;  // the batch member that the reason names (BatchMember::reason_arg)
};

// REQ-F-010, REQ-F-011: a dependency of `pkgbase` on another batch member is met only by the installed version. The
// first dependency entry (in `entries` order) that names a pkgname or the pkgbase of a peer and has a version rule
// that the installed version does not meet refuses the member with BatchDependency, for example "needs bar >= 2, which
// this batch is updating; update bar first, then foo". nullopt when no entry does: any other unsatisfied entry keeps
// the ordinary dependency result.
[[nodiscard]] std::optional<MemberRefusal> memberDependencyRefusal(
    std::string_view pkgbase, const std::vector<holonight_packages_domain::DependencyEntry>& entries,
    const std::vector<BatchPeer>& peers, const holonight_packages_domain::VersionCompare& compare);

}  // namespace holonight_packages_build
