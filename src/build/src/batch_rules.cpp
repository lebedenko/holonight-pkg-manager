#include "holonight_packages_build/batch_rules.h"

#include "holonight_packages_build/dependency_planning.h"

#include <algorithm>
#include <ranges>

namespace holonight_packages_build {
namespace {

using holonight_packages_domain::AurClassification;
using holonight_packages_domain::BuildReason;
using holonight_packages_domain::Candidate;

// A version rule as pacman reads it: "<", "<=", "=", ">=" or ">" against the installed version.
bool ruleMet(const ParsedDependency& rule, std::string_view installed,
             const holonight_packages_domain::VersionCompare& compare) {
  const int order = compare(installed, rule.version);
  if (rule.op == "<") {
    return order < 0;
  }
  if (rule.op == "<=") {
    return order <= 0;
  }
  if (rule.op == "=") {
    return order == 0;
  }
  if (rule.op == ">=") {
    return order >= 0;
  }
  return order > 0;  // ">"
}

}  // namespace

std::vector<Candidate> buildCandidates(const holonight_packages_domain::AurStatus& status,
                                       const InstalledOfBase& installedOfBase, const std::set<std::string>& waiting) {
  std::map<std::string, Candidate> rows;
  for (const auto& entry : status.entries) {
    if (entry.classification != AurClassification::AurUpdate ||
        holonight_packages_domain::isDevelopmentName(entry.name)) {
      continue;
    }
    const std::string pkgbase = entry.package_base.empty() ? entry.name : entry.package_base;
    if (rows.contains(pkgbase)) {
      continue;
    }
    std::vector<std::string> installed = installedOfBase(pkgbase);
    if (installed.empty()) {
      continue;  // REQ-F-007: only installed packages
    }
    std::ranges::sort(installed);
    Candidate row{
        .pkgbase = pkgbase,
        .pkgnames = std::move(installed),
        .installed_version = entry.installed_version,
        .aur_version = entry.aur_version,
        .disabled = waiting.contains(pkgbase),
        .reason = waiting.contains(pkgbase) ? BuildReason::ArtifactWaiting : BuildReason::None,
    };
    rows.emplace(pkgbase, std::move(row));
  }
  std::vector<Candidate> result;
  result.reserve(rows.size());
  for (auto& row : rows | std::views::values) {
    result.push_back(std::move(row));
  }
  return result;
}

BuildReason selectionLimit(const std::vector<Candidate>& selected, const BuildLimits& limits) {
  std::size_t files = 0;
  for (const Candidate& row : selected) {
    files += row.pkgnames.size();
  }
  return selected.size() > limits.batch_members_max || files > limits.batch_files_max ? BuildReason::BatchTooLarge
                                                                                      : BuildReason::None;
}

std::optional<MemberRefusal> memberDependencyRefusal(
    std::string_view pkgbase, const std::vector<holonight_packages_domain::DependencyEntry>& entries,
    const std::vector<BatchPeer>& peers, const holonight_packages_domain::VersionCompare& compare) {
  for (const auto& entry : entries) {
    const ParsedDependency rule = parseDependency(entry.text);
    for (const BatchPeer& peer : peers) {
      if (peer.pkgbase == pkgbase) {
        continue;
      }
      const bool namesPeer = rule.name == peer.pkgbase || std::ranges::contains(peer.pkgnames, rule.name);
      if (!namesPeer || rule.op.empty()) {
        continue;  // with no version rule the installed peer meets it
      }
      const auto installed = peer.installed.find(rule.name);
      if (installed != peer.installed.end() && ruleMet(rule, installed->second, compare)) {
        continue;
      }
      std::string needed = rule.name;
      needed.append(" ").append(rule.op).append(" ").append(rule.version);
      return MemberRefusal{
          .reason = BuildReason::BatchDependency,
          .arguments = {.name = std::string(pkgbase), .repository = {}, .names = {rule.name}, .detail = needed},
          .other = rule.name,
      };
    }
  }
  return std::nullopt;
}

}  // namespace holonight_packages_build
