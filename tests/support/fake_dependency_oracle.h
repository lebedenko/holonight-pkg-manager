#pragma once

#include "holonight_packages_domain/build_ports.h"

#include <map>
#include <string>
#include <utility>
#include <vector>

namespace holonight_packages_testing {

// A scripted DependencyOracle. Satisfiers are keyed by the dependency text as asked ("cmake>=3.20"), or by its bare
// name when no exact text entry exists. Every question is recorded.
class FakeDependencyOracle final : public holonight_packages_domain::DependencyOracle {
 public:
  using Info = holonight_packages_domain::SatisfierInfo;

  std::map<std::string, Info> installed;
  std::map<std::string, Info> sync;
  std::map<std::string, std::vector<std::string>> members;
  std::string arch = "x86_64";
  mutable std::vector<std::string> asked;

  [[nodiscard]] std::optional<Info> installedSatisfier(std::string_view dependency) const override {
    asked.emplace_back("installed:" + std::string(dependency));
    return find(installed, dependency);
  }
  [[nodiscard]] std::optional<Info> syncSatisfier(std::string_view dependency) const override {
    asked.emplace_back("sync:" + std::string(dependency));
    return find(sync, dependency);
  }
  [[nodiscard]] std::optional<std::string> syncRepositoryOf(std::string_view package) const override {
    const auto found = sync.find(std::string(package));
    return found != sync.end() ? std::optional<std::string>(found->second.repository) : std::nullopt;
  }
  [[nodiscard]] std::vector<std::string> groupOrMetaMembers(std::string_view name) const override {
    const auto found = members.find(std::string(name));
    return found != members.end() ? found->second : std::vector<std::string>{};
  }
  [[nodiscard]] bool isInstalled(std::string_view package) const override {
    return installed.contains(std::string(package));
  }
  [[nodiscard]] std::string hostArchitecture() const override { return arch; }

 private:
  static std::optional<Info> find(const std::map<std::string, Info>& table, std::string_view dependency) {
    if (const auto exact = table.find(std::string(dependency)); exact != table.end()) {
      return exact->second;
    }
    const std::string name(dependency.substr(0, dependency.find_first_of("<>=")));
    if (const auto bare = table.find(name); bare != table.end()) {
      return bare->second;
    }
    return std::nullopt;
  }
};

}  // namespace holonight_packages_testing
