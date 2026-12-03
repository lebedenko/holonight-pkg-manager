#pragma once

#include "holonight_packages_application/advisor_port.h"

#include <chrono>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace holonight_advisor_testing {

// An AdvisorPort that holds every `done` until the test releases it (deterministic-advisor DESIGN 12.1), and records
// what was asked, so a test can block the advisor and check that nothing waits for it.
class FakeAdvisorPort final : public holonight_packages_application::AdvisorPort {
 public:
  std::vector<holonight_packages_application::ChangeSet> pre_requests;
  std::vector<holonight_packages_application::ChangeSet> baseline_requests;
  std::vector<std::pair<holonight_packages_application::ChangeSet, holonight_packages_domain::ExecutionFacts>>
      post_requests;
  int pre_abandoned = 0;
  int baseline_abandoned = 0;
  std::vector<std::string>* log = nullptr;  // records "pre", "baseline", "post" in call order when set

  void startPreReport(holonight_packages_application::ChangeSet changes, ReportDone done) override {
    record("pre");
    pre_requests.push_back(std::move(changes));
    pre_done_ = std::move(done);
  }
  void abandonPreReport() override {
    ++pre_abandoned;
    pre_done_ = nullptr;
  }
  void captureBaseline(holonight_packages_application::ChangeSet changes, BaselineDone done) override {
    record("baseline");
    baseline_requests.push_back(std::move(changes));
    baseline_done_ = std::move(done);
  }
  void abandonBaseline() override {
    ++baseline_abandoned;
    baseline_done_ = nullptr;
  }
  void startPostReport(holonight_packages_application::ChangeSet changes,
                       holonight_packages_domain::ExecutionFacts facts, ReportDone done) override {
    record("post");
    post_requests.emplace_back(std::move(changes), std::move(facts));
    post_done_ = std::move(done);
  }
  void abandonPostReport() override { post_done_ = nullptr; }

  bool releasePre(holonight_packages_advisor::AdvisorReport report) { return release(pre_done_, std::move(report)); }
  bool releasePost(holonight_packages_advisor::AdvisorReport report) { return release(post_done_, std::move(report)); }
  bool releaseBaseline() {
    auto done = std::exchange(baseline_done_, nullptr);
    if (!done) {
      return false;
    }
    done();
    return true;
  }
  [[nodiscard]] bool prePending() const { return static_cast<bool>(pre_done_); }
  [[nodiscard]] bool postPending() const { return static_cast<bool>(post_done_); }

 private:
  void record(const char* what) const {
    if (log != nullptr) {
      log->emplace_back(what);
    }
  }
  static bool release(ReportDone& slot, holonight_packages_advisor::AdvisorReport report) {
    auto done = std::exchange(slot, nullptr);
    if (!done) {
      return false;
    }
    done(std::move(report));
    return true;
  }

  ReportDone pre_done_;
  ReportDone post_done_;
  BaselineDone baseline_done_;
};

// A ready report with the given findings (rule ids and levels), for view tests.
inline holonight_packages_advisor::AdvisorReport reportWith(
    std::vector<std::pair<std::string, holonight_packages_advisor::Level>> findings,
    std::vector<std::string> coverage = {},
    holonight_packages_advisor::Phase phase = holonight_packages_advisor::Phase::Pre) {
  holonight_packages_advisor::AdvisorReport report;
  report.phase = phase;
  for (auto& [rule_id, level] : findings) {
    report.findings.push_back({
        .rule_id = rule_id,
        .severity = holonight_packages_advisor::Severity::Action,
        .level = level,
        .title = (phase == holonight_packages_advisor::Phase::Pre ? "Expected: " : "Detected: ") + rule_id,
        .explanation = "explanation of " + rule_id,
        .evidence = {{.label = "Evidence", .value = rule_id}},
    });
    report.overall = std::max(report.overall, level);
  }
  for (auto& text : coverage) {
    report.coverage.push_back({.source = "test", .text = std::move(text)});
  }
  if (report.overall != holonight_packages_advisor::Level::None) {
    report.headline = std::string(holonight_packages_advisor::levelName(report.overall));
  } else {
    report.headline = report.coverage.empty() ? "No action needed" : "No action detected";
  }
  return report;
}

// arch-news-matching: attaches an Arch News reference to the report's first finding.
inline holonight_packages_advisor::AdvisorReport withNews(holonight_packages_advisor::AdvisorReport report,
                                                          std::string link, std::chrono::sys_seconds published) {
  report.findings.front().news =
      holonight_packages_advisor::NewsRef{.link = std::move(link), .published = published, .packages = {"glibc"}};
  return report;
}

}  // namespace holonight_advisor_testing
