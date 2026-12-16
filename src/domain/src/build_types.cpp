#include "holonight_packages_domain/build_types.h"

#include "holonight_packages_domain/transaction_request.h"

#include <algorithm>
#include <array>
#include <utility>

namespace holonight_packages_domain {
namespace {

template <typename Enum, std::size_t Count>
using NameTable = std::array<std::pair<Enum, std::string_view>, Count>;

constexpr NameTable<BuildKind, 3> kBuildKinds{
    {
        {BuildKind::Install, "install"},
        {BuildKind::Update, "update"},
        {BuildKind::Rebuild, "rebuild"},
    },
};

constexpr NameTable<BuildState, 8> kBuildStates{
    {
        {BuildState::Planning, "planning"},
        {BuildState::Reviewing, "reviewing"},
        {BuildState::Building, "building"},
        {BuildState::Ready, "ready"},
        {BuildState::Installing, "installing"},
        {BuildState::Installed, "installed"},
        {BuildState::Failed, "failed"},
        {BuildState::Cancelled, "cancelled"},
    },
};

constexpr NameTable<ReviewKind, 3> kReviewKinds{
    {
        {ReviewKind::Full, "full"},
        {ReviewKind::Diff, "diff"},
        {ReviewKind::FullBaselineMissing, "full_baseline_missing"},
    },
};

constexpr NameTable<DependencyKind, 3> kDependencyKinds{
    {
        {DependencyKind::Depends, "depends"},
        {DependencyKind::Makedepends, "makedepends"},
        {DependencyKind::Checkdepends, "checkdepends"},
    },
};

constexpr NameTable<DependencyClass, 5> kDependencyClasses{
    {
        {DependencyClass::Installed, "installed"},
        {DependencyClass::Sync, "sync"},
        {DependencyClass::AurOnly, "aur_only"},
        {DependencyClass::NotFound, "not_found"},
        {DependencyClass::Self, "self"},
    },
};

constexpr NameTable<OutputKind, 2> kOutputKinds{
    {
        {OutputKind::Regular, "regular"},
        {OutputKind::Debug, "debug"},
    },
};

constexpr NameTable<BuildReason, kBuildReasonCount> kBuildReasons{
    {
        {BuildReason::None, ""},
        {BuildReason::AurDisabled, "aur_disabled"},
        {BuildReason::BuildUnavailable, "build_unavailable"},
        {BuildReason::InvalidName, "invalid_name"},
        {BuildReason::NotFound, "not_found"},
        {BuildReason::InRepository, "in_repository"},
        {BuildReason::AlreadyInstalled, "already_installed"},
        {BuildReason::NotForeign, "not_foreign"},
        {BuildReason::ToolchainMissing, "toolchain_missing"},
        {BuildReason::BadSrcinfo, "bad_srcinfo"},
        {BuildReason::ArchUnsupported, "arch_unsupported"},
        {BuildReason::UnsatisfiedDependencies, "unsatisfied_dependencies"},
        {BuildReason::ReviewTooLarge, "review_too_large"},
        {BuildReason::Busy, "busy"},
        {BuildReason::ArtifactWaiting, "artifact_waiting"},
        {BuildReason::ArtifactStoreFull, "artifact_store_full"},
        {BuildReason::DiskSpace, "disk_space"},
        {BuildReason::SandboxUnavailable, "sandbox_unavailable"},
        {BuildReason::SandboxPropertyRejected, "sandbox_property_rejected"},
        {BuildReason::SandboxNamespacesUnavailable, "sandbox_namespaces_unavailable"},
        {BuildReason::SandboxLimitsUnverifiable, "sandbox_limits_unverifiable"},
        {BuildReason::NoApproval, "no_approval"},
        {BuildReason::CommitMismatch, "commit_mismatch"},
        {BuildReason::WorktreeMismatch, "worktree_mismatch"},
        {BuildReason::DependenciesMissing, "dependencies_missing"},
        {BuildReason::CloneFailed, "clone_failed"},
        {BuildReason::SourceDownloadFailed, "source_download_failed"},
        {BuildReason::BuildFailed, "build_failed"},
        {BuildReason::TimedOut, "timed_out"},
        {BuildReason::LogTooLarge, "log_too_large"},
        {BuildReason::PackageInvalid, "package_invalid"},
        {BuildReason::ServiceRestarted, "service_restarted"},
        {BuildReason::InstallOutcomeUnknown, "install_outcome_unknown"},
        {BuildReason::Discarded, "discarded"},
        {BuildReason::Expired, "expired"},
        {BuildReason::WrongState, "wrong_state"},
        {BuildReason::UnknownBuild, "unknown_build"},
        {BuildReason::NotText, "not_text"},
        {BuildReason::BatchRunning, "batch_running"},
        {BuildReason::BatchMember, "batch_member"},
        {BuildReason::BatchTooLarge, "batch_too_large"},
        {BuildReason::NotCandidate, "not_candidate"},
        {BuildReason::BatchDependency, "batch_dependency"},
        {BuildReason::NoInstalledOutput, "no_installed_output"},
        {BuildReason::SkippedByUser, "skipped_by_user"},
        {BuildReason::BatchCancelled, "batch_cancelled"},
        {BuildReason::DroppedByUser, "dropped_by_user"},
        {BuildReason::ReviewTimedOut, "review_timed_out"},
        {BuildReason::ToolchainDeclined, "toolchain_declined"},
        {BuildReason::ToolchainFailed, "toolchain_failed"},
        {BuildReason::DependenciesDeclined, "dependencies_declined"},
        {BuildReason::DependenciesFailed, "dependencies_failed"},
        {BuildReason::NoApprovedMembers, "no_approved_members"},
        {BuildReason::NothingToDo, "nothing_to_do"},
        {BuildReason::NothingBuilt, "nothing_built"},
        {BuildReason::UndecidedMembers, "undecided_members"},
        {BuildReason::Installed, "installed"},
        {BuildReason::Cancelled, "cancelled"},
    },
};

template <typename Enum, std::size_t Count>
std::string_view nameIn(const NameTable<Enum, Count>& table, Enum value) noexcept {
  const auto* found = std::ranges::find(table, value, &std::pair<Enum, std::string_view>::first);
  return found != table.end() ? found->second : std::string_view{};
}

template <typename Enum, std::size_t Count>
std::optional<Enum> parseIn(const NameTable<Enum, Count>& table, std::string_view name) noexcept {
  const auto* found = std::ranges::find(table, name, &std::pair<Enum, std::string_view>::second);
  return found != table.end() ? std::optional<Enum>(found->first) : std::nullopt;
}

bool isLowerHexText(std::string_view text) noexcept {
  return std::ranges::all_of(
      text, [](char symbol) { return (symbol >= '0' && symbol <= '9') || (symbol >= 'a' && symbol <= 'f'); });
}

}  // namespace

std::string_view buildKindName(BuildKind kind) noexcept { return nameIn(kBuildKinds, kind); }
std::optional<BuildKind> parseBuildKind(std::string_view name) noexcept { return parseIn(kBuildKinds, name); }
std::string_view buildStateName(BuildState state) noexcept { return nameIn(kBuildStates, state); }
std::optional<BuildState> parseBuildState(std::string_view name) noexcept { return parseIn(kBuildStates, name); }
std::string_view reviewKindName(ReviewKind kind) noexcept { return nameIn(kReviewKinds, kind); }
std::optional<ReviewKind> parseReviewKind(std::string_view name) noexcept { return parseIn(kReviewKinds, name); }
std::string_view dependencyKindName(DependencyKind kind) noexcept { return nameIn(kDependencyKinds, kind); }
std::optional<DependencyKind> parseDependencyKind(std::string_view name) noexcept {
  return parseIn(kDependencyKinds, name);
}
std::string_view dependencyClassName(DependencyClass klass) noexcept { return nameIn(kDependencyClasses, klass); }
std::optional<DependencyClass> parseDependencyClass(std::string_view name) noexcept {
  return parseIn(kDependencyClasses, name);
}
std::string_view outputKindName(OutputKind kind) noexcept { return nameIn(kOutputKinds, kind); }
std::optional<OutputKind> parseOutputKind(std::string_view name) noexcept { return parseIn(kOutputKinds, name); }
std::string_view buildReasonName(BuildReason reason) noexcept { return nameIn(kBuildReasons, reason); }
std::optional<BuildReason> parseBuildReason(std::string_view name) noexcept { return parseIn(kBuildReasons, name); }

bool isFinalBuildState(BuildState state) noexcept {
  return state == BuildState::Installed || state == BuildState::Failed || state == BuildState::Cancelled;
}

bool isActiveBuildState(BuildState state) noexcept {
  return state == BuildState::Planning || state == BuildState::Reviewing || state == BuildState::Building ||
         state == BuildState::Installing;
}

bool isValidBuildPackageName(std::string_view name) noexcept {
  if (!isValidPackageName(name)) {
    return false;
  }
  const char first = name.front();
  return (first >= 'a' && first <= 'z') || (first >= '0' && first <= '9');
}

bool isValidBuildRef(std::string_view ref) noexcept { return ref.size() == kBuildIdLength && isLowerHexText(ref); }

bool isValidCommitId(std::string_view commit) noexcept {
  return (commit.size() == 40 || commit.size() == 64) && isLowerHexText(commit);
}

}  // namespace holonight_packages_domain
