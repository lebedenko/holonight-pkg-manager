#pragma once

#include "holonight_packages_advisor/change.h"
#include "holonight_packages_advisor/host_facts.h"

#include <cstdint>
#include <span>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace holonight_packages_advisor {

// Lookups every rule shares, built once per report (DESIGN 8.2, REQ-NF-003). Views into the changes and host facts
// passed to advise(); it never outlives that call.
class ChangeIndex {
 public:
  ChangeIndex(std::span<const Change> changes, const HostFacts& host);

  [[nodiscard]] std::span<const Change> changes() const noexcept { return changes_; }
  // The local database entry of an installed package (a changed package or a pinner); null when absent.
  [[nodiscard]] const PackageFacts* installed(std::string_view name) const;
  // The change of a package name; null when the package does not change.
  [[nodiscard]] const Change* change(std::string_view name) const;
  // The installed changed package a name is provided by, or the changed package of that name; null otherwise.
  [[nodiscard]] const Change* changeProviding(std::string_view name) const;
  // For each id of host.processes.paths: the index into changes() of the changed package that owns the path, or -1.
  // Empty unless the process table holds mapped paths.
  [[nodiscard]] std::span<const std::int32_t> ownerOfPath() const noexcept { return owner_of_path_; }

 private:
  std::span<const Change> changes_;
  std::unordered_map<std::string_view, const PackageFacts*> installed_;
  std::unordered_map<std::string_view, const Change*> by_name_;
  std::unordered_map<std::string_view, const Change*> by_provide_;
  std::vector<std::int32_t> owner_of_path_;
};

}  // namespace holonight_packages_advisor
