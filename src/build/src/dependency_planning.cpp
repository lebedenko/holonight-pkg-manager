#include "holonight_packages_build/dependency_planning.h"

#include <algorithm>
#include <array>

namespace holonight_packages_build {
namespace {

using holonight_packages_domain::DependencyClass;
using holonight_packages_domain::DependencyEntry;
using holonight_packages_domain::DependencyKind;
using holonight_packages_domain::DependencyOracle;

std::vector<std::string> sortedUnique(std::vector<std::string> names) {
  std::ranges::sort(names);
  names.erase(std::ranges::unique(names).begin(), names.end());
  return names;
}

bool satisfiedLocally(const DependencyEntry& entry, const std::set<std::string>& self, const DependencyOracle& oracle) {
  return self.contains(entry.name) || oracle.installedSatisfier(entry.text).has_value() ||
         oracle.syncSatisfier(entry.text).has_value();
}

}  // namespace

ParsedDependency parseDependency(std::string_view text) {
  const auto position = text.find_first_of("<>=");
  if (position == std::string_view::npos) {
    return ParsedDependency{.name = std::string(text), .op = {}, .version = {}};
  }
  std::size_t length = 1;
  if (position + 1 < text.size() && text[position + 1] == '=' && text[position] != '=') {
    length = 2;
  }
  return ParsedDependency{
      .name = std::string(text.substr(0, position)),
      .op = std::string(text.substr(position, length)),
      .version = std::string(text.substr(position + length)),
  };
}

std::set<std::string> selfNames(const Srcinfo& srcinfo, std::string_view arch) {
  std::set<std::string> names;
  for (const SrcinfoSection& package : srcinfo.packages) {
    names.insert(package.name);
    for (const std::string& provided : srcinfo.packageValues(package, "provides", arch)) {
      names.insert(parseDependency(provided).name);
    }
  }
  return names;
}

std::vector<std::string> namesNeedingAurLookup(const std::vector<DependencyEntry>& entries,
                                               const std::set<std::string>& self, const DependencyOracle& oracle) {
  std::vector<std::string> names;
  for (const DependencyEntry& entry : entries) {
    if (!satisfiedLocally(entry, self, oracle)) {
      names.push_back(entry.name);
    }
  }
  return sortedUnique(std::move(names));
}

BuildDependencyPlan planDependencies(std::vector<DependencyEntry> entries, const std::set<std::string>& self,
                                     const DependencyOracle& oracle, const std::set<std::string>& aurNames) {
  BuildDependencyPlan plan;
  for (DependencyEntry& entry : entries) {
    entry.repository.clear();
    entry.target.clear();
    if (self.contains(entry.name)) {
      entry.klass = DependencyClass::Self;
    } else if (oracle.installedSatisfier(entry.text)) {
      entry.klass = DependencyClass::Installed;
    } else if (const auto sync = oracle.syncSatisfier(entry.text)) {
      entry.klass = DependencyClass::Sync;
      entry.target = sync->package;
      entry.repository = sync->repository;
      if (sync->compatible) {
        plan.install_targets.push_back(sync->package);
      } else {
        entry.klass = DependencyClass::NotFound;
        plan.unsatisfied.push_back(entry.text + " (" + sync->repository + ")");
      }
    } else {
      entry.klass = aurNames.contains(entry.name) ? DependencyClass::AurOnly : DependencyClass::NotFound;
      plan.unsatisfied.push_back(entry.name);
    }
  }
  plan.entries = std::move(entries);
  plan.install_targets = sortedUnique(std::move(plan.install_targets));
  plan.unsatisfied = sortedUnique(std::move(plan.unsatisfied));
  return plan;
}

std::vector<std::string> buildOnlyNames(const std::vector<DependencyEntry>& entries) {
  std::set<std::string> runtime;
  for (const DependencyEntry& entry : entries) {
    if (entry.kind == DependencyKind::Depends) {
      runtime.insert(entry.name);
      if (!entry.target.empty()) {
        runtime.insert(entry.target);
      }
    }
  }
  std::vector<std::string> names;
  for (const DependencyEntry& entry : entries) {
    if (entry.klass == DependencyClass::Sync && entry.kind != DependencyKind::Depends &&
        !runtime.contains(entry.name) && !runtime.contains(entry.target)) {
      names.push_back(entry.target);
    }
  }
  return sortedUnique(std::move(names));
}

}  // namespace holonight_packages_build
