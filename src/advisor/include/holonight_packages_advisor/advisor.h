#pragma once

#include "holonight_packages_advisor/baseline.h"
#include "holonight_packages_advisor/change.h"
#include "holonight_packages_advisor/execution_facts.h"
#include "holonight_packages_advisor/host_facts.h"
#include "holonight_packages_advisor/report.h"

#include <functional>
#include <span>
#include <vector>

namespace holonight_packages_advisor {

class ChangeIndex;  // built once per report (REQ-NF-003); see src/change_index.h

struct RuleContext {
  Phase phase;
  std::span<const Change> changes;
  const HostFacts* host;            // never null
  const Baseline* baseline;         // Post only; may be null
  const ExecutionFacts* execution;  // Post only; may be null
  const ChangeIndex* index;         // never null
};

// What a rule may do: append findings, tasks and coverage notes.
class RuleOutput {
 public:
  void finding(Finding finding) { findings_.push_back(std::move(finding)); }
  void task(Task task) { tasks_.push_back(std::move(task)); }
  void coverage(CoverageNote note) { coverage_.push_back(std::move(note)); }

  [[nodiscard]] std::vector<Finding>& findings() noexcept { return findings_; }
  [[nodiscard]] std::vector<Task>& tasks() noexcept { return tasks_; }
  [[nodiscard]] std::vector<CoverageNote>& coverage() noexcept { return coverage_; }

  [[nodiscard]] std::vector<ServiceTarget>& restartServices() noexcept { return restart_services_; }

  [[nodiscard]] std::vector<ServiceTarget>& failedServices() noexcept { return failed_services_; }

  [[nodiscard]] std::vector<ProcessTarget>& affectedProcesses() noexcept { return affected_processes_; }

 private:
  std::vector<ProcessTarget> affected_processes_;
  std::vector<ServiceTarget> failed_services_;
  std::vector<ServiceTarget> restart_services_;
  std::vector<Finding> findings_;
  std::vector<Task> tasks_;
  std::vector<CoverageNote> coverage_;
};

// A rule from outside the table, run after it; Phase 5b adds the Arch News rule here (REQ-F-008).
using ExtraRule = std::function<void(const RuleContext&, RuleOutput&)>;

// The deterministic advisor (deterministic-advisor SPEC). Pure: no file, process, D-Bus, clock or network access
// (REQ-F-001). `baseline` and `execution` are used in Phase::Post and may be null.
[[nodiscard]] AdvisorReport advise(Phase phase, std::span<const Change> changes, const HostFacts& host,
                                   const Baseline* baseline = nullptr, const ExecutionFacts* execution = nullptr,
                                   std::span<const ExtraRule> extra_rules = {});

}  // namespace holonight_packages_advisor
