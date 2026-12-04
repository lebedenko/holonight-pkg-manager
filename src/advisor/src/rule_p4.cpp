#include "rules.h"

#include <algorithm>
#include <string_view>
#include <unordered_set>

namespace holonight_packages_advisor {
namespace {

inline constexpr std::size_t kEvidenceRows = 20;

bool wasDeletedBefore(const Baseline& baseline, const ProcessEntry& process, std::string_view path) {
  for (const ProcessEntry& old : baseline.processes.processes) {
    if (old.pid != process.pid || old.start_ticks != process.start_ticks) {
      continue;
    }
    for (const std::uint32_t path_id : old.deleted) {
      if (path_id < baseline.processes.paths.size() && baseline.processes.paths[path_id] == path) {
        return true;
      }
    }
  }
  return false;
}

}  // namespace

// P4 (REQ-F-025): only files owned before the transaction by packages that actually changed can match.
void ruleP4(const RuleContext& context, RuleOutput& out) {
  std::unordered_set<std::string_view> files;
  const auto* old_packages = context.baseline == nullptr ? nullptr : context.baseline->old_packages.get();
  for (const Change& change : context.changes) {
    if (!changesInstalledPackage(change.kind)) {
      continue;
    }
    if (old_packages != nullptr) {
      const auto package = std::ranges::find(*old_packages, change.name, &PackageFacts::name);
      if (package != old_packages->end()) {
        files.insert(package->files.begin(), package->files.end());
        continue;
      }
    }
    out.coverage({.source = "packages", .text = "The old file list for " + change.name + " is unavailable."});
  }
  const ProcessTable& table = context.host->processes;
  const auto* baseline = context.baseline;
  if (!table.collected || files.empty() || baseline == nullptr || !baseline->processes.collected) {
    return;
  }
  std::vector<EvidenceRow> rows;
  std::size_t affected = 0;
  for (const ProcessEntry& process : table.processes) {
    for (const std::uint32_t path_id : process.deleted) {
      if (path_id >= table.paths.size() || !files.contains(table.paths[path_id]) ||
          wasDeletedBefore(*baseline, process, table.paths[path_id])) {
        continue;
      }
      ++affected;
      out.affectedProcesses().push_back({
          .pid = process.pid,
          .start_ticks = process.start_ticks,
          .name = process.name,
          .file = "/" + table.paths[path_id],
      });
      if (rows.size() < kEvidenceRows) {
        rows.push_back({.label = "Process", .value = process.name + " (" + std::to_string(process.pid) + ")"});
        rows.push_back({.label = "Replaced file", .value = "/" + table.paths[path_id]});
      }
      break;
    }
  }
  if (affected == 0) {
    return;
  }
  out.finding({
      .rule_id = "P4",
      .severity = Severity::Action,
      .level = Level::RestartApplication,
      .title = std::to_string(affected) + " process(es) still use replaced files",
      .explanation = "These processes still use files the update replaced.",
      .evidence = std::move(rows),
  });
}

}  // namespace holonight_packages_advisor
