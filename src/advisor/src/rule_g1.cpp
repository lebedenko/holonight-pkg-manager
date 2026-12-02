#include "change_index.h"
#include "rules.h"

#include <algorithm>
#include <set>
#include <string>
#include <vector>

namespace holonight_packages_advisor {
namespace {

constexpr std::string_view kModulesDir = "usr/lib/modules/";

std::string normalized(std::string_view name) {
  std::string text(name);
  std::ranges::replace(text, '-', '_');
  return text;
}

// The module name of a kernel module file (".ko", ".ko.zst", ".ko.xz", ...), or empty.
std::string moduleNameOf(std::string_view file) {
  if (!file.starts_with(kModulesDir)) {
    return {};
  }
  const std::string_view base = file.substr(file.rfind('/') + 1);
  const auto suffix_at = base.find(".ko");
  if (suffix_at == std::string_view::npos || suffix_at == 0) {
    return {};
  }
  const std::string_view after = base.substr(suffix_at + 3);
  if (!after.empty() && !after.starts_with('.')) {
    return {};
  }
  return normalized(base.substr(0, suffix_at));
}

// The loaded modules a package ships as built modules or builds from a DKMS tree (REQ-F-011, REQ-F-012).
std::set<std::string> loadedModulesOf(const PackageFacts& package, const std::set<std::string>& loaded) {
  std::set<std::string> found;
  for (const std::string& file : package.files) {
    if (std::string name = moduleNameOf(file); !name.empty() && loaded.contains(name)) {
      found.insert(std::move(name));
    }
  }
  for (const DkmsTree& tree : package.dkms_trees) {
    for (const std::string& module : tree.modules) {
      if (std::string name = normalized(module); loaded.contains(name)) {
        found.insert(std::move(name));
      }
    }
  }
  return found;
}

std::string joined(const std::vector<std::string>& names) {
  std::string text;
  for (const std::string& name : names) {
    text += (text.empty() ? "" : ", ") + name;
  }
  return text;
}

}  // namespace

// G1 (REQ-F-011..014): a package that ships a loaded out-of-tree module, together with the packages it pins with an
// exact '=' dependency, is a lock group; any change in the group makes the loaded module stale. No package or vendor
// name is involved: every string comes from /proc/modules, /sys/module and the package data.
void ruleG1(const RuleContext& context, RuleOutput& out) {
  for (const PackageFacts& package : context.host->packages) {
    if (isKernelPackage(package)) {
      continue;  // in-tree modules belong to K1 and P5 (REQ-F-014)
    }
    const std::set<std::string> modules = loadedModulesOf(package, context.host->loaded_modules);
    if (modules.empty()) {
      continue;
    }
    std::vector<std::string> group{package.name};
    std::vector<const Change*> changed;
    if (const Change* own = context.index->change(package.name)) {
      changed.push_back(own);
    }
    for (const Dependency& dependency : package.depends) {
      if (dependency.op != DependencyOp::Equal) {
        continue;  // only an exact pin locks userspace to the module (REQ-F-013)
      }
      group.push_back(dependency.name);
      const Change* member = context.index->changeProviding(dependency.name);
      if (member != nullptr && std::ranges::find(changed, member) == changed.end()) {
        changed.push_back(member);
      }
    }
    if (changed.empty()) {
      continue;
    }
    Finding finding{
        .rule_id = "G1",
        .severity = Severity::Action,
        .level = Level::RebootStronglyRecommended,
        .title = "the loaded kernel module " + *modules.begin() + " will no longer match its package",
        .explanation =
            "Running applications may keep using the loaded module, but newly started applications that "
            "need it can fail until the system is restarted.",
        .evidence = {},
    };
    for (const std::string& module : modules) {
      finding.evidence.push_back({.label = "Loaded module", .value = module});
      if (const auto version = context.host->module_versions.find(module);
          version != context.host->module_versions.end()) {
        finding.evidence.push_back({.label = "Module version", .value = version->second});
      }
    }
    for (const Change* change : changed) {
      finding.evidence.push_back({.label = "Changed package", .value = change->name});
      finding.evidence.push_back({.label = "New version", .value = versionOrRemoved(*change)});
    }
    finding.evidence.push_back({.label = "Lock group", .value = joined(group)});
    out.finding(std::move(finding));
  }
}

}  // namespace holonight_packages_advisor
