#include "change_index.h"
#include "holonight_packages_advisor/advisor.h"
#include "rules.h"

#include <algorithm>
#include <exception>
#include <string>

namespace holonight_packages_advisor {
namespace {

// The ordering key of a finding: actions by level, info below every action.
int rank(const Finding& finding) { return finding.severity == Severity::Info ? -1 : static_cast<int>(finding.level); }

template <typename Rule>
void runGuarded(std::string_view rule_id, const Rule& rule, const RuleContext& context, RuleOutput& out) {
  // A rule that throws loses only its own findings; the others are kept and a note says which rule failed (REQ-F-036).
  try {
    rule(context, out);
  } catch (const std::exception&) {
    out.coverage({.source = "engine", .text = "The rule " + std::string(rule_id) + " could not be evaluated."});
  }
}

void finish(AdvisorReport& report) {
  std::ranges::stable_sort(report.findings,
                           [](const Finding& left, const Finding& right) { return rank(left) > rank(right); });
  report.overall = Level::None;
  for (Finding& finding : report.findings) {
    if (finding.severity == Severity::Info) {
      finding.level = Level::None;
    } else {
      report.overall = std::max(report.overall, finding.level);
    }
    finding.title = (report.phase == Phase::Pre ? "Expected: " : "Detected: ") + finding.title;
  }
  // REQ-F-007: the level name, or the "No action" form that says whether every source could be inspected.
  if (report.overall != Level::None) {
    report.headline = std::string(levelName(report.overall));
  } else {
    report.headline = report.partial() ? "No action detected" : "No action needed";
  }
}

}  // namespace

AdvisorReport advise(Phase phase, std::span<const Change> changes, const HostFacts& host, const Baseline* baseline,
                     const ExecutionFacts* execution, std::span<const ExtraRule> extra_rules) {
  const ChangeIndex index(changes, host);
  const RuleContext context{
      .phase = phase,
      .changes = changes,
      .host = &host,
      .baseline = phase == Phase::Post ? baseline : nullptr,
      .execution = phase == Phase::Post ? execution : nullptr,
      .index = &index,
  };
  RuleOutput out;
  for (const RuleSpec& rule : kRules) {
    if (runsIn(rule.phases, phase)) {
      runGuarded(rule.id, rule.run, context, out);
    }
  }
  for (const ExtraRule& rule : extra_rules) {
    if (rule) {
      runGuarded("extra", rule, context, out);
    }
  }

  AdvisorReport report;
  report.phase = phase;
  report.findings = std::move(out.findings());
  report.tasks = std::move(out.tasks());
  report.coverage = host.coverage;
  report.restart_services = std::move(out.restartServices());
  report.failed_services = std::move(out.failedServices());
  report.affected_processes = std::move(out.affectedProcesses());
  if (phase == Phase::Post) {
    if (baseline == nullptr) {
      report.coverage.push_back({.source = "baseline", .text = "The state before the update was not captured."});
    } else {
      // The baseline was scanned before the transaction; its notes say so, so they never read as a repeat of the
      // post-scan's notes (VM gate 2026-12-01).
      for (const CoverageNote& note : baseline->coverage) {
        report.coverage.push_back({.source = note.source, .text = "Before the update: " + note.text});
      }
    }
    if (execution == nullptr || !execution->reported) {
      report.coverage.push_back(
          {.source = "execution", .text = "The helper did not report .pacnew files or hook failures."});
    }
  }
  report.coverage.insert(report.coverage.end(), out.coverage().begin(), out.coverage().end());
  finish(report);
  return report;
}

}  // namespace holonight_packages_advisor
