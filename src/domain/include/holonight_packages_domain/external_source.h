#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace holonight_packages_domain {

// external-sources-aur (DESIGN 4.1): the generic description of a package source and of its records. Every field that
// the application uses for a decision, filter, sort, marker or badge is typed here; extras are display only
// (REQ-F-007).
enum class SourceTrust : std::uint8_t { Distribution, Community };  // wire: "distribution", "community"

struct SourceDescriptor {
  std::string id;     // "repositories", "aur"; tests add "fake"
  std::string label;  // "Repositories", "AUR"
  bool available = true;
  std::string unavailable_reason;  // non-empty when !available
  SourceTrust trust = SourceTrust::Distribution;
  bool remote = false;  // a capability of the source, never inferred from the id (REQ-F-008)
  bool has_details = false;
  bool can_install = false;
  std::string trust_notice;  // shown while the source is selected; empty: none (REQ-F-039)
  std::string updates_note;  // note of the Updates group; empty: the source has no group (REQ-F-012)
  std::string install_note;  // shown instead of an install action when !can_install (REQ-F-040)

  bool operator==(const SourceDescriptor&) const = default;
};

enum class RecordStatus : std::uint8_t { Available, Unavailable };  // wire: "available", "unavailable"

struct RecordLink {  // the consumer opens a link only when its URL is https (REQ-F-038)
  std::string label;
  std::string url;

  bool operator==(const RecordLink&) const = default;
};

struct RecordExtra {  // display only: no code branches on a key or a value (REQ-F-007)
  std::string key;
  std::string label;
  std::string value;

  bool operator==(const RecordExtra&) const = default;
};

struct ExternalRecord {  // the typed common fields (glossary)
  std::string name;
  std::string id;  // the source-local key for Details; the AUR uses the package name
  std::string version;
  std::string description;
  RecordStatus status = RecordStatus::Available;
  bool out_of_date = false;
  bool orphan = false;
  bool installed = false;  // set by the source when it knows; AUR search records leave it false (OQ-A5)
  SourceTrust trust = SourceTrust::Community;
  double rank = 0.0;  // source-defined ordering weight, higher first (AUR: Popularity)
  std::vector<RecordLink> links;

  bool operator==(const ExternalRecord&) const = default;
};

struct ExternalSearchResult {
  std::vector<ExternalRecord> records;
  std::uint32_t dropped = 0;  // records of a valid response that lacked a required field (REQ-F-050)
};

struct ExternalDetails {
  ExternalRecord record;
  std::vector<RecordExtra> extras;
};

enum class SourceErrorCode : std::uint8_t {
  UnknownSource,
  LocalSource,  // the source is served in process by the GUI (repositories)
  Disabled,
  Unavailable,
  InvalidArgument,
  NoDetails,
  NotFound,
  Superseded,
  RateLimited,
  Network,
  BadResponse,
  Remote,  // the source answered with its own error text
};

struct SourceError {
  SourceErrorCode code = SourceErrorCode::Unavailable;
  std::string message;                   // shown to the user (DESIGN 8)
  std::optional<std::int64_t> retry_at;  // Unix seconds, RateLimited only

  bool operator==(const SourceError&) const = default;
};

// The one ordering used by sources and by the GUI result model: rank descending, then name ascending, then id
// ascending (REQ-F-036).
void sortRecordsByRank(std::vector<ExternalRecord>& records);

}  // namespace holonight_packages_domain
