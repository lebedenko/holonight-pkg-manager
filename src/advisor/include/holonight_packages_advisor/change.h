#pragma once

#include <cstdint>
#include <string>

namespace holonight_packages_advisor {

enum class ChangeKind : std::uint8_t { Install, Upgrade, Remove, Replace };

// One normalized entry of the transaction under review (deterministic-advisor REQ-F-002).
struct Change {
  std::string name;         // the installed package for Upgrade, Remove and Replace; the new one for Install
  std::string old_version;  // empty for Install
  std::string new_version;  // empty for Remove; the replacing package's version for Replace
  ChangeKind kind = ChangeKind::Install;
  std::string replaced_by;  // Replace only: the package that takes over (DESIGN D-17)

  bool operator==(const Change&) const = default;
};

}  // namespace holonight_packages_advisor
