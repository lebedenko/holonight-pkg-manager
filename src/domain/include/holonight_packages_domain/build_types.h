#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The data of the AUR build workflow (aur-build-workflow DESIGN 4.1). Qt-free; the wire names below are the values of
// the Builds D-Bus interface and of the JSON records.
namespace holonight_packages_domain {

// 32 lowercase hex characters, random (128 bit): the SPEC's "Build ID".
using BuildRef = std::string;

enum class BuildKind : std::uint8_t { Install, Update, Rebuild };
enum class BuildState : std::uint8_t { Planning, Reviewing, Building, Ready, Installing, Installed, Failed, Cancelled };
enum class ReviewKind : std::uint8_t { Full, Diff, FullBaselineMissing };
enum class DependencyKind : std::uint8_t { Depends, Makedepends, Checkdepends };
// Self: built by this recipe (a pkgname or a provides of one of its outputs).
enum class DependencyClass : std::uint8_t { Installed, Sync, AurOnly, NotFound, Self };
enum class OutputKind : std::uint8_t { Regular, Debug };

// The refusal and failure codes of DESIGN 8. None is the empty wire value.
enum class BuildReason : std::uint8_t {
  None,
  AurDisabled,
  BuildUnavailable,
  InvalidName,
  NotFound,
  InRepository,
  AlreadyInstalled,
  NotForeign,
  ToolchainMissing,
  BadSrcinfo,
  ArchUnsupported,
  UnsatisfiedDependencies,
  ReviewTooLarge,
  Busy,
  ArtifactWaiting,
  ArtifactStoreFull,
  DiskSpace,
  SandboxUnavailable,
  SandboxPropertyRejected,
  SandboxNamespacesUnavailable,
  SandboxLimitsUnverifiable,
  NoApproval,
  CommitMismatch,
  WorktreeMismatch,
  DependenciesMissing,
  CloneFailed,
  SourceDownloadFailed,
  BuildFailed,
  TimedOut,
  LogTooLarge,
  PackageInvalid,
  ServiceRestarted,
  InstallOutcomeUnknown,
  Discarded,
  Expired,
  WrongState,
  UnknownBuild,
  NotText,
  // Batch updates (aur-bulk-update DESIGN 8), appended so that the ordinals above stay.
  BatchRunning,
  BatchMember,
  BatchTooLarge,
  NotCandidate,
  BatchDependency,
  NoInstalledOutput,
  SkippedByUser,
  BatchCancelled,
  DroppedByUser,
  ReviewTimedOut,
  ToolchainDeclined,
  ToolchainFailed,
  DependenciesDeclined,
  DependenciesFailed,
  NoApprovedMembers,
  NothingToDo,
  NothingBuilt,
  UndecidedMembers,
  Installed,
  Cancelled,
};
inline constexpr std::size_t kBuildReasonCount = 58;

[[nodiscard]] std::string_view buildKindName(BuildKind kind) noexcept;
[[nodiscard]] std::optional<BuildKind> parseBuildKind(std::string_view name) noexcept;
[[nodiscard]] std::string_view buildStateName(BuildState state) noexcept;
[[nodiscard]] std::optional<BuildState> parseBuildState(std::string_view name) noexcept;
[[nodiscard]] std::string_view reviewKindName(ReviewKind kind) noexcept;
[[nodiscard]] std::optional<ReviewKind> parseReviewKind(std::string_view name) noexcept;
[[nodiscard]] std::string_view dependencyKindName(DependencyKind kind) noexcept;
[[nodiscard]] std::optional<DependencyKind> parseDependencyKind(std::string_view name) noexcept;
[[nodiscard]] std::string_view dependencyClassName(DependencyClass klass) noexcept;
[[nodiscard]] std::optional<DependencyClass> parseDependencyClass(std::string_view name) noexcept;
[[nodiscard]] std::string_view outputKindName(OutputKind kind) noexcept;
[[nodiscard]] std::optional<OutputKind> parseOutputKind(std::string_view name) noexcept;
[[nodiscard]] std::string_view buildReasonName(BuildReason reason) noexcept;
[[nodiscard]] std::optional<BuildReason> parseBuildReason(std::string_view name) noexcept;

// Final states: no transition leaves them (DESIGN 4.2).
[[nodiscard]] bool isFinalBuildState(BuildState state) noexcept;
// Planning, reviewing, building or installing (REQ-F-033).
[[nodiscard]] bool isActiveBuildState(BuildState state) noexcept;

// REQ-F-004: the Arch package-name pattern for a pkgbase or pkgname that may reach a URL or a path: lowercase letters,
// digits and "@._+-", starting with a letter or a digit, at most 255 characters.
[[nodiscard]] bool isValidBuildPackageName(std::string_view name) noexcept;
// 32 lowercase hex characters.
[[nodiscard]] bool isValidBuildRef(std::string_view ref) noexcept;
// A full git object id: 40 or 64 lowercase hex characters.
[[nodiscard]] bool isValidCommitId(std::string_view commit) noexcept;

struct DependencyEntry {
  std::string text;  // as written in .SRCINFO, for example "cmake>=3.20"
  std::string name;  // "cmake"
  DependencyKind kind = DependencyKind::Depends;
  DependencyClass klass = DependencyClass::NotFound;
  std::string repository;  // sync repository of the chosen package; empty otherwise
  std::string target;      // package name that the dependency plan installs for a Sync entry; empty otherwise

  bool operator==(const DependencyEntry&) const = default;
};

// One file per build (DESIGN 4.5).
struct BuildRecord {
  BuildRef id;
  std::string pkgbase;
  std::string pkgname;
  BuildKind kind = BuildKind::Install;
  BuildState state = BuildState::Planning;
  BuildReason reason = BuildReason::None;  // None unless failed, cancelled or refused after the record exists
  std::string commit;                      // pinned commit
  std::string baseline;                    // previous approved commit for a diff, else empty
  bool approved = false;
  std::int64_t started_at = 0;  // Unix seconds
  std::int64_t ended_at = 0;
  std::int64_t last_activity_at = 0;
  std::string unit;  // "holonight-build-<id>" once a unit was started, else empty
  std::uint32_t log_lines = 0;
  std::vector<DependencyEntry> dependencies;
  std::vector<std::string> build_only;  // build-only targets that were missing at plan time (REQ-F-012)
  std::vector<std::string> outputs;     // pkgnames from .SRCINFO (and "<pkgbase>-debug" after a build)
  std::string batch;                    // the batch this build belongs to; empty for a single build

  bool operator==(const BuildRecord&) const = default;
};

struct ApprovalRecord {
  std::string pkgbase;
  std::string commit;
  std::int64_t approved_at = 0;
  BuildRef build;
  ReviewKind review = ReviewKind::Full;

  bool operator==(const ApprovalRecord&) const = default;
};

struct ArtifactFile {
  std::string file_name;
  std::string pkgname;
  std::string pkgbase;
  std::string version;
  std::string arch;
  std::string sha256;
  OutputKind kind = OutputKind::Regular;
  std::uint64_t size = 0;

  bool operator==(const ArtifactFile&) const = default;
};

struct ArtifactRecord {
  BuildRef build;
  std::string pkgbase;
  std::string commit;
  std::int64_t created_at = 0;
  std::vector<ArtifactFile> files;

  bool operator==(const ArtifactRecord&) const = default;
};

// The reply types of the Builds interface (DESIGN 5.1), shared by the engine, the service and the GUI.

// result: the reason (None for success) and its display text from the service.
struct BuildResult {
  BuildReason reason = BuildReason::None;
  std::string text;

  [[nodiscard]] bool ok() const { return reason == BuildReason::None; }
  bool operator==(const BuildResult&) const = default;
};

// summary: a BuildRecord without its private parts, with the reason text.
struct BuildSummary {
  BuildRef id;
  std::string pkgbase;
  std::string pkgname;
  BuildKind kind = BuildKind::Install;
  BuildState state = BuildState::Planning;
  BuildReason reason = BuildReason::None;
  std::string reason_text;
  std::string commit;
  bool approved = false;
  std::int64_t started_at = 0;
  std::int64_t ended_at = 0;
  std::string batch;  // not on the Builds wire

  bool operator==(const BuildSummary&) const = default;
};

// output: one package of the recipe; size is 0 before the build.
struct BuildOutput {
  std::string pkgname;
  std::string version;
  std::string arch;
  OutputKind kind = OutputKind::Regular;
  bool preselected = false;
  bool installed = false;
  std::uint64_t size = 0;

  bool operator==(const BuildOutput&) const = default;
};

// file: one entry of the review listing.
struct ReviewFileInfo {
  std::string path;
  std::string kind;    // "text", "binary", "symlink", "submodule" or "other"
  std::string change;  // "added", "modified", "deleted" or "unchanged"
  std::uint64_t size = 0;
  std::string sha256;  // "binary" and a hashed "other"
  std::string detail;  // the target of a "symlink"

  bool operator==(const ReviewFileInfo&) const = default;
};

struct BuildLogLine {
  std::uint64_t sequence = 0;
  std::string text;

  bool operator==(const BuildLogLine&) const = default;
};

}  // namespace holonight_packages_domain
