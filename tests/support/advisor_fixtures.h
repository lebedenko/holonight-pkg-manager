#pragma once

// Builders for the deterministic advisor's inputs (deterministic-advisor DESIGN 12.1). Plain C++: the advisor tests
// link nothing but the advisor and GTest.
#include "holonight_packages_advisor/advisor.h"

#include <algorithm>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace holonight_advisor_testing {

using namespace holonight_packages_advisor;  // NOLINT(google-build-using-namespace): test vocabulary

inline PackageFacts package(std::string name, std::string version, std::vector<std::string> files,
                            std::vector<Dependency> depends = {}, std::vector<std::string> provides = {}) {
  return PackageFacts{
      .name = std::move(name),
      .version = std::move(version),
      .files = std::move(files),
      .depends = std::move(depends),
      .provides = std::move(provides),
      .dkms_trees = {},
  };
}

inline Change upgrade(std::string name, std::string from = "1-1", std::string target = "2-1") {
  return Change{
      .name = std::move(name),
      .old_version = std::move(from),
      .new_version = std::move(target),
      .kind = ChangeKind::Upgrade,
      .replaced_by = {},
  };
}
inline Change install(std::string name, std::string version = "1-1") {
  return Change{
      .name = std::move(name),
      .old_version = {},
      .new_version = std::move(version),
      .kind = ChangeKind::Install,
      .replaced_by = {},
  };
}
inline Change removal(std::string name, std::string version = "1-1") {
  return Change{
      .name = std::move(name),
      .old_version = std::move(version),
      .new_version = {},
      .kind = ChangeKind::Remove,
      .replaced_by = {},
  };
}

struct ProcessSpec {
  std::int32_t pid = 0;
  std::string name;
  std::vector<std::string> mapped;
  std::vector<std::string> deleted;
  std::uint64_t start_ticks = 1;
};

// An interned process table, as the process collector builds it.
inline ProcessTable processTable(const std::vector<ProcessSpec>& specs, bool mapped = true) {
  ProcessTable table;
  table.collected = true;
  table.mapped_collected = mapped;
  std::map<std::string, std::uint32_t> ids;
  for (const auto& spec : specs) {
    for (const auto* list : {&spec.mapped, &spec.deleted}) {
      for (const auto& path : *list) {
        ids.emplace(path, 0);
      }
    }
  }
  for (auto& [path, path_id] : ids) {
    path_id = static_cast<std::uint32_t>(table.paths.size());
    table.paths.push_back(path);
  }
  for (const auto& spec : specs) {
    ProcessEntry entry{
        .pid = spec.pid,
        .start_ticks = spec.start_ticks,
        .name = spec.name,
        .mapped = {},
        .deleted = {},
    };
    for (const auto& path : spec.mapped) {
      entry.mapped.push_back(ids.at(path));
    }
    for (const auto& path : spec.deleted) {
      entry.deleted.push_back(ids.at(path));
    }
    table.processes.push_back(std::move(entry));
  }
  return table;
}

// A host running kernel `release` from package `pkgbase`, whose module directory is present.
inline HostFacts hostRunning(const std::string& release = "7.3.6-arch1-2", const std::string& pkgbase = "linux") {
  HostFacts host;
  host.kernel =
      KernelFacts{.release = release, .running_pkgbase = pkgbase, .module_directory = ModuleDirectoryState::Present};
  return host;
}

inline PackageFacts kernelPackage(const std::string& name, const std::string& release, std::string version = "1-1") {
  return package(name, std::move(version),
                 {
                     "usr/lib/modules/" + release + "/pkgbase",
                     "usr/lib/modules/" + release + "/vmlinuz",
                     "usr/lib/modules/" + release + "/kernel/drivers/gpu/drm/amd/amdgpu/amdgpu.ko.zst",
                 });
}

inline std::vector<std::string> ruleIds(const AdvisorReport& report) {
  std::vector<std::string> ids;
  ids.reserve(report.findings.size());
  for (const auto& finding : report.findings) {
    ids.push_back(finding.rule_id);
  }
  return ids;
}

inline const Finding* findingOf(const AdvisorReport& report, const std::string& rule) {
  const auto found = std::ranges::find(report.findings, rule, &Finding::rule_id);
  return found == report.findings.end() ? nullptr : &*found;
}

inline std::string evidence(const Finding& finding, const std::string& label) {
  const auto found = std::ranges::find(finding.evidence, label, &EvidenceRow::label);
  return found == finding.evidence.end() ? std::string("<absent>") : found->value;
}

inline AdvisorReport pre(const std::vector<Change>& changes, const HostFacts& host) {
  return advise(Phase::Pre, changes, host);
}

}  // namespace holonight_advisor_testing
