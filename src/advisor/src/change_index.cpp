#include "change_index.h"

namespace holonight_packages_advisor {

ChangeIndex::ChangeIndex(std::span<const Change> changes, const HostFacts& host) : changes_(changes) {
  for (const PackageFacts& package : host.packages) {
    installed_.emplace(package.name, &package);
  }
  std::unordered_map<std::string_view, std::int32_t> owner_of_file;
  for (std::size_t i = 0; i < changes.size(); ++i) {
    const Change& change = changes[i];
    by_name_.emplace(change.name, &change);
    const PackageFacts* package = installed(change.name);
    if (package == nullptr) {
      continue;  // not installed: no local file list (REQ-F-020)
    }
    for (const std::string& provide : package->provides) {
      by_provide_.emplace(provide, &change);
    }
    for (const std::string& file : package->files) {
      owner_of_file.emplace(file, static_cast<std::int32_t>(i));
    }
  }
  if (host.processes.mapped_collected) {
    owner_of_path_.reserve(host.processes.paths.size());
    for (const std::string& path : host.processes.paths) {
      const auto found = owner_of_file.find(path);
      owner_of_path_.push_back(found == owner_of_file.end() ? -1 : found->second);
    }
  }
}

const PackageFacts* ChangeIndex::installed(std::string_view name) const {
  const auto found = installed_.find(name);
  return found == installed_.end() ? nullptr : found->second;
}

const Change* ChangeIndex::change(std::string_view name) const {
  const auto found = by_name_.find(name);
  return found == by_name_.end() ? nullptr : found->second;
}

const Change* ChangeIndex::changeProviding(std::string_view name) const {
  if (const Change* direct = change(name)) {
    return direct;
  }
  const auto found = by_provide_.find(name);
  return found == by_provide_.end() ? nullptr : found->second;
}

}  // namespace holonight_packages_advisor
