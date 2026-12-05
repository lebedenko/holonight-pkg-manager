#pragma once

#include "holonight_packages_domain/aur_status.h"

#include <QByteArray>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <vector>

namespace holonight_packages_aur {

// external-sources-aur (DESIGN 5.4, OQ-A1): one record of an AUR RPC v5 response, with the typed fields of OQ-A1.
// Absent and null keys are not set; every other key of the response is ignored.
struct AurPackage {
  std::string name;
  std::string version;
  std::string package_base;  // empty when not set
  std::optional<std::string> description;
  std::optional<std::string> upstream_url;
  std::optional<std::string> maintainer;  // not set: orphan
  std::optional<std::int64_t> num_votes;
  std::optional<double> popularity;
  std::optional<std::int64_t> out_of_date;  // Unix seconds; not set: not flagged
  std::optional<std::int64_t> first_submitted;
  std::optional<std::int64_t> last_modified;
  std::vector<std::string> licenses;
  std::vector<std::string> depends;
  std::vector<std::string> make_depends;
  std::vector<std::string> opt_depends;

  bool operator==(const AurPackage&) const = default;
};

struct AurParsed {
  std::vector<AurPackage> packages;  // in response order
  std::uint32_t dropped = 0;         // records without Name or Version (REQ-F-050)
};

enum class AurResponseType : std::uint8_t { Search, MultiInfo };

struct AurParseError {
  enum class Kind : std::uint8_t {
    AurError,  // the AUR answered type "error"; text is its message, cut to 160 bytes (REQ-F-049)
    Rejected,  // the response broke the schema; text is "malformed response: <field>" (REQ-F-048)
  };
  Kind kind = Kind::Rejected;
  std::string text;
};

// Pure and strict over the bytes of a 200 response (REQ-F-048 to REQ-F-050).
[[nodiscard]] std::expected<AurParsed, AurParseError> parseAurResponse(const QByteArray& body,
                                                                       AurResponseType expected);

// The fields the lookup classification needs (DESIGN 4.1).
[[nodiscard]] holonight_packages_domain::AurRecord toAurRecord(const AurPackage& package);

}  // namespace holonight_packages_aur
