#include "change_index.h"
#include "rules.h"

#include <cstddef>
#include <string>

namespace holonight_packages_advisor {
namespace {

// The escalation threshold (OQ-A6, DESIGN 8.2): at least this many inspected processes, and at least 9 in 10 of them
// affected, means the whole session runs old code.
inline constexpr std::size_t kLogOutMinimumProcesses = 10;
inline constexpr std::size_t kLogOutShareNumerator = 9;
inline constexpr std::size_t kLogOutShareDenominator = 10;
inline constexpr std::size_t kEvidenceRows = 20;

}  // namespace

// L1 (REQ-F-017, REQ-F-018): the user's running processes map files of a changed package and keep the old code.
void ruleL1(const RuleContext& context, RuleOutput& out) {
  const ProcessTable& table = context.host->processes;
  const auto owners = context.index->ownerOfPath();
  if (!table.mapped_collected || owners.empty()) {
    return;
  }
  std::vector<EvidenceRow> rows;
  std::size_t affected = 0;
  for (const ProcessEntry& process : table.processes) {
    for (const std::uint32_t path_id : process.mapped) {
      if (path_id >= owners.size() || owners[path_id] < 0) {
        continue;
      }
      ++affected;
      if (rows.size() < kEvidenceRows) {
        rows.push_back({.label = "Process", .value = process.name + " (" + std::to_string(process.pid) + ")"});
        rows.push_back({.label = "Mapped file", .value = "/" + table.paths[path_id]});
      }
      break;
    }
  }
  if (affected == 0) {
    return;
  }
  const std::size_t inspected = table.processes.size();
  const bool session =
      inspected >= kLogOutMinimumProcesses && affected * kLogOutShareDenominator >= inspected * kLogOutShareNumerator;
  if (rows.size() / 2 < affected) {
    rows.push_back({.label = "More processes", .value = std::to_string(affected - (rows.size() / 2))});
  }
  out.finding({
      .rule_id = "L1",
      .severity = Severity::Action,
      .level = session ? Level::LogOut : Level::RestartApplication,
      .title = session ? "almost every running application uses files that change"
                       : std::to_string(affected) + " running application(s) use files that change",
      .explanation = session ? "Nearly all of your processes keep the old libraries until they restart; logging out "
                               "and back in restarts them together."
                             : "These applications keep the old files until they are restarted.",
      .evidence = std::move(rows),
  });
}

}  // namespace holonight_packages_advisor
