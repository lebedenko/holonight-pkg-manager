#pragma once

#include "holonight_packages_domain/foreign_package_source.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace holonight_packages_domain {

// external-sources-aur (DESIGN 4.1): the AUR status of the foreign packages, and its pure classification. No
// network, no file and no libalpm: the version comparison is injected (the libalpm one in production, REQ-F-018).
enum class AurClassification : std::uint8_t { AurUpdate, UpToDate, InstalledNewer, Development, NotFound };

// <0, 0, >0 for left older, equal, newer, as libalpm's version comparison.
using VersionCompare = std::function<int(std::string_view left, std::string_view right)>;

struct AurRecord {  // what the lookup needs from one RPC record
  std::string name;
  std::string package_base;
  std::string version;
  std::optional<std::string> maintainer;    // absent: orphan
  std::optional<std::int64_t> out_of_date;  // Unix seconds; absent: not flagged
};

struct AurEntry {  // one foreign package in aur-status.json
  std::string name;
  std::optional<AurClassification> classification;  // absent: unknown (no successful lookup reached it yet)
  std::string installed_version;                    // the version the classification was made for
  std::string aur_version;                          // empty for NotFound and unknown
  std::string package_base;                         // empty when equal to name
  std::optional<std::string> maintainer;            // at most kMaxMaintainerBytes; absent: orphan or not found
  std::optional<std::int64_t> out_of_date;
  std::int64_t last_lookup_at = 0;  // Unix seconds of the last successful lookup of this entry; 0: never
  std::string last_error;           // non-empty: the last lookup failed and the entry is stale (REQ-F-019)

  bool operator==(const AurEntry&) const = default;
};

struct AurLinkTemplate {  // "{name}" and "{base}" are placeholders, substituted by the reader
  std::string label;
  std::string url;

  bool operator==(const AurLinkTemplate&) const = default;
};

struct AurStatus {
  std::vector<AurLinkTemplate> link_templates;
  std::vector<AurEntry> entries;  // sorted by name, names unique

  bool operator==(const AurStatus&) const = default;
};

// The single documented name list of development (VCS) packages (SPEC glossary, REQ-F-015).
inline constexpr std::array<std::string_view, 7> kDevelopmentSuffixes{
    "-git", "-svn", "-hg", "-bzr", "-fossil", "-cvs", "-darcs",
};
inline constexpr std::size_t kMaxStatusEntries = 4000;  // foreign packages beyond this are not looked up
inline constexpr std::size_t kMaxMaintainerBytes = 64;  // the AUR user name limit (REQ-NF-003)
inline constexpr std::size_t kMaxErrorBytes = 160;      // as the news lastError (REQ-NF-003)
inline constexpr std::string_view kAurSourceId = "aur";

[[nodiscard]] bool isDevelopmentName(std::string_view name);

// `text` cut to at most `max_bytes` bytes without splitting a UTF-8 sequence.
[[nodiscard]] std::string truncateUtf8(std::string_view text, std::size_t max_bytes);

// REQ-F-014..018. `record` is the record whose name equals `installed_name`, or nullptr when no record does.
[[nodiscard]] AurClassification classify(std::string_view installed_name, std::string_view installed_version,
                                         const AurRecord* record, const VersionCompare& compare);

struct LookupBatch {
  std::vector<std::string> names;                             // the names sent in this request
  std::variant<std::vector<AurRecord>, std::string> outcome;  // the records, or the failure text
};

// REQ-F-014..021. Names in a successful batch are reclassified and lose their stale text. Names in a failed batch keep
// their previous entry and get the failure text (a name without one gets an unknown entry). Names in no batch keep
// their previous entry. Entries of packages that are no longer installed are dropped only when at least one batch
// succeeded. The link templates are kept.
[[nodiscard]] AurStatus applyLookup(const AurStatus& previous, std::span<const ForeignPackage> foreign,
                                    std::span<const LookupBatch> batches, std::int64_t now,
                                    const VersionCompare& compare);

// REQ-F-054, no request: entries whose installed version changed are reclassified against the stored AUR version, and
// entries of packages that are no longer installed are dropped. nullopt when nothing changed.
[[nodiscard]] std::optional<AurStatus> reclassify(const AurStatus& status, std::span<const ForeignPackage> foreign,
                                                  const VersionCompare& compare);

// REQ-F-011: {"aur": n} with n the AurUpdate entries; the map is empty when n is 0.
[[nodiscard]] std::map<std::string, std::uint32_t> externalUpdateCounts(const AurStatus& status);

}  // namespace holonight_packages_domain
