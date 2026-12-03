#pragma once

#include "holonight_packages_advisor/report.h"

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace holonight_packages_advisor {

enum class DependencyOp : std::uint8_t { None, Equal, GreaterEqual, LessEqual, Greater, Less };

struct Dependency {
  std::string name;
  DependencyOp op = DependencyOp::None;
  std::string version;
};

// A DKMS source tree a package ships and the module names its dkms.conf builds (DESIGN D-15).
struct DkmsTree {
  std::string directory;  // "usr/src/<name>-<version>"
  std::vector<std::string> modules;
};

// The local database's view of one installed package (REQ-F-020).
struct PackageFacts {
  std::string name;
  std::string version;
  std::vector<std::string> files;  // relative to the root, without a leading '/'; directories omitted
  std::vector<Dependency> depends;
  std::vector<std::string> provides;
  std::vector<DkmsTree> dkms_trees;
  std::int64_t install_date = 0;  // Unix seconds from the local database; 0 = unknown (arch-news-matching D-8)
};

enum class ModuleDirectoryState : std::uint8_t { Unknown, Present, Missing };

struct KernelFacts {
  std::string release;          // uname -r; empty when unknown
  std::string running_pkgbase;  // contents of <modules>/<release>/pkgbase; empty when unreadable
  ModuleDirectoryState module_directory = ModuleDirectoryState::Unknown;
};

struct ProcessEntry {
  std::int32_t pid = 0;
  std::uint64_t start_ticks = 0;  // with the pid, identifies the process across scans
  std::string name;
  std::vector<std::uint32_t> mapped;   // ids into ProcessTable::paths; empty in a deleted-only scan
  std::vector<std::uint32_t> deleted;  // ids of paths whose map line ends in " (deleted)"
};

// Each distinct mapped path is stored once (DESIGN D-20).
struct ProcessTable {
  bool collected = false;
  bool mapped_collected = false;        // false for a deleted-only scan
  std::vector<std::string> paths;       // relative to the root, without a leading '/'
  std::vector<ProcessEntry> processes;  // only processes of the current user whose maps were read
  std::uint32_t not_inspected = 0;
};

enum class Scope : std::uint8_t { System, User };

struct UnitState {
  std::string name;
  Scope scope = Scope::System;
  std::string active_state;
  std::string sub_state;

  bool operator==(const UnitState&) const = default;
};

struct SystemdFacts {
  std::vector<UnitState> units;    // the units the changed packages ship, as the managers know them
  std::set<Scope> failed_queried;  // managers that answered, including empty results
  std::vector<UnitState> failed;   // failed units (baseline and post-report only)
};

// Read-only snapshot of the system for one report; collectors fill it, the engine never reads the system itself.
struct HostFacts {
  KernelFacts kernel;
  std::set<std::string> loaded_modules;                // names with '-' mapped to '_'
  std::map<std::string, std::string> module_versions;  // /sys/module/<m>/version, when present
  std::vector<PackageFacts> packages;  // the installed changed packages, plus installed packages pinning one of them
  ProcessTable processes;
  SystemdFacts systemd;
  std::vector<CoverageNote> coverage;  // every collector failure or limit, in collection order
};

}  // namespace holonight_packages_advisor
