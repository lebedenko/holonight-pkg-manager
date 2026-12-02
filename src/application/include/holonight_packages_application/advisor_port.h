#pragma once

#include "holonight_packages_advisor/report.h"
#include "holonight_packages_application/advisor_inputs.h"
#include "holonight_packages_domain/execution_facts.h"

#include <functional>

namespace holonight_packages_application {

// What the GUI's advisor controller asks of the advisor (deterministic-advisor DESIGN 5.6). Qt-free. Every `done` is
// called at most once, on the caller's thread, and never from inside the call that started the work. An abandoned
// activity never calls its `done`.
class AdvisorPort {
 public:
  using ReportDone = std::function<void(holonight_packages_advisor::AdvisorReport)>;
  using BaselineDone = std::function<void()>;

  AdvisorPort() = default;
  AdvisorPort(const AdvisorPort&) = delete;
  AdvisorPort& operator=(const AdvisorPort&) = delete;
  AdvisorPort(AdvisorPort&&) = delete;
  AdvisorPort& operator=(AdvisorPort&&) = delete;
  virtual ~AdvisorPort();

  virtual void startPreReport(ChangeSet changes, ReportDone done) = 0;
  virtual void abandonPreReport() = 0;  // REQ-F-044: the pending result is discarded
  virtual void captureBaseline(ChangeSet changes, BaselineDone done) = 0;
  virtual void abandonBaseline() = 0;
  virtual void startPostReport(ChangeSet changes, holonight_packages_domain::ExecutionFacts facts, ReportDone done) = 0;
  virtual void abandonPostReport() = 0;
};

}  // namespace holonight_packages_application
