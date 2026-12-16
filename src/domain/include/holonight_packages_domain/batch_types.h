#pragma once

#include "holonight_packages_domain/build_types.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The data of a batch update of AUR packages (aur-bulk-update DESIGN 4.1). Qt-free; the wire names below are the
// values of the Batches D-Bus interface and of the JSON batch record.
namespace holonight_packages_domain {

// 32 lowercase hex characters, random (128 bit): the SPEC's "Batch ID".
using BatchRef = std::string;

enum class BatchState : std::uint8_t {
  Created,
  Planning,
  Reviewing,
  AwaitingDependencies,
  Building,
  Built,
  Installing,
  Ended,
};

enum class MemberState : std::uint8_t {
  Queued,
  Checking,
  Refused,
  Pending,
  Approved,
  Dropped,
  Building,
  Built,
  Failed,
  Skipped,
  Cancelled,
  Installing,
  Installed,
};

[[nodiscard]] std::string_view batchStateName(BatchState state) noexcept;
[[nodiscard]] std::optional<BatchState> parseBatchState(std::string_view name) noexcept;
[[nodiscard]] std::string_view memberStateName(MemberState state) noexcept;
[[nodiscard]] std::optional<MemberState> parseMemberState(std::string_view name) noexcept;

inline constexpr std::size_t kBatchReasonTextBytes = 1024;

struct BatchMember {
  std::string pkgbase;
  std::vector<std::string> pkgnames;  // installed outputs that the update rebuilds (REQ-F-002, REQ-F-039)
  std::string installed_version;
  std::string new_version;  // the .SRCINFO version once known
  BuildRef build;           // the member's build record; empty until the pre-check made one
  MemberState state = MemberState::Queued;
  BuildReason reason = BuildReason::None;  // set for refused, dropped, failed, skipped and cancelled members
  std::string reason_arg;                  // the other package of the batch-dependency reason, "" otherwise

  std::string reason_text;  // sanitized refusal, absent from older records

  bool operator==(const BatchMember&) const = default;
};

// One file per batch (DESIGN 4.3).
struct BatchRecord {
  BatchRef id;
  BatchState state = BatchState::Created;
  BuildReason reason = BuildReason::None;
  std::int64_t created_at = 0;  // Unix seconds
  std::int64_t ended_at = 0;
  std::int64_t last_activity_at = 0;
  std::vector<BatchMember> members;              // in checklist order; never reordered (REQ-F-011, REQ-F-029)
  std::vector<std::string> build_only;           // union of the members' build-only packages (REQ-F-028)
  std::vector<std::string> toolchain_installed;  // the toolchain plan's names; never offered for cleanup
  std::string current;                           // pkgbase of the member that builds now, "" otherwise
  bool cleanup_dismissed = false;                // the cleanup offer was answered or dismissed (DESIGN 4.3)

  bool operator==(const BatchRecord&) const = default;
};

// One checklist row (REQ-F-002 to REQ-F-006).
struct Candidate {
  std::string pkgbase;
  std::vector<std::string> pkgnames;  // installed outputs
  std::string installed_version;
  std::string aur_version;
  bool disabled = false;
  BuildReason reason = BuildReason::None;  // ArtifactWaiting when disabled

  bool operator==(const Candidate&) const = default;
};

// The wire view of a member and of a batch (DESIGN 5.1): the record with the reason texts, without the private parts.
struct MemberSummary {
  std::string pkgbase;
  std::vector<std::string> pkgnames;
  BuildRef build;
  MemberState state = MemberState::Queued;
  BuildReason reason = BuildReason::None;
  std::string reason_text;
  std::string installed_version;
  std::string new_version;

  bool operator==(const MemberSummary&) const = default;
};

struct BatchSummary {
  BatchRef id;
  BatchState state = BatchState::Created;
  BuildReason reason = BuildReason::None;
  std::string reason_text;
  std::string current;
  std::int64_t created_at = 0;
  std::int64_t ended_at = 0;
  std::vector<MemberSummary> members;
  std::vector<std::string> build_only;

  bool operator==(const BatchSummary&) const = default;
};

// A checklist row with the text of its disabled reason.
struct CandidateSummary {
  Candidate candidate;
  std::string reason_text;

  bool operator==(const CandidateSummary&) const = default;
};

// One package that plan (a) must install and the pkgbases that need it (REQ-F-024, REQ-F-025).
struct MissingDependency {
  std::string name;
  std::vector<std::string> members;

  bool operator==(const MissingDependency&) const = default;
};

}  // namespace holonight_packages_domain
