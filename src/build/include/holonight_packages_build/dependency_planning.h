#pragma once

#include "holonight_packages_build/srcinfo.h"
#include "holonight_packages_domain/build_ports.h"
#include "holonight_packages_domain/build_types.h"

#include <set>
#include <string>
#include <string_view>
#include <vector>

// Dependency classification of a build (aur-build-workflow DESIGN 4.3, REQ-F-008 to REQ-F-012).
namespace holonight_packages_build {

struct ParsedDependency {
  std::string name;
  std::string op;  // "", "<", "<=", "=", ">=" or ">"
  std::string version;

  bool operator==(const ParsedDependency&) const = default;
};

// Splits "name", the operator and the version. Anything after the operator is the version, unchanged.
[[nodiscard]] ParsedDependency parseDependency(std::string_view text);

// The names this recipe builds: every pkgname and every provides of an output on `arch`, without versions. A
// dependency on one of them is Self (a split package that needs its sibling).
[[nodiscard]] std::set<std::string> selfNames(const Srcinfo& srcinfo, std::string_view arch);

// The names to ask the AUR about, in one batch: those that are neither Self nor satisfied by the local or the sync
// databases. Sorted, without duplicates.
[[nodiscard]] std::vector<std::string> namesNeedingAurLookup(
    const std::vector<holonight_packages_domain::DependencyEntry>& entries, const std::set<std::string>& self,
    const holonight_packages_domain::DependencyOracle& oracle);

struct BuildDependencyPlan {
  std::vector<holonight_packages_domain::DependencyEntry> entries;  // every entry, classified
  std::vector<std::string> install_targets;  // the sync packages to install before the build, sorted, unique
  std::vector<std::string> unsatisfied;      // names of AurOnly and NotFound entries, sorted, unique (REQ-F-009)

  [[nodiscard]] bool satisfiable() const { return unsatisfied.empty(); }
};

// Classifies every entry in this order: Self, Installed, Sync, then AurOnly when `aurNames` (the exact names the one
// AUR lookup returned) holds the name, else NotFound. It asks nothing else: no AUR record is followed to a second
// lookup (REQ-F-010).
[[nodiscard]] BuildDependencyPlan planDependencies(std::vector<holonight_packages_domain::DependencyEntry> entries,
                                                   const std::set<std::string>& self,
                                                   const holonight_packages_domain::DependencyOracle& oracle,
                                                   const std::set<std::string>& aurNames);

// REQ-F-012: the target of every Sync entry of kind makedepends or checkdepends whose name is not also a depends
// entry. Sorted, unique. Runtime dependencies are never build-only.
[[nodiscard]] std::vector<std::string> buildOnlyNames(
    const std::vector<holonight_packages_domain::DependencyEntry>& entries);

}  // namespace holonight_packages_build
