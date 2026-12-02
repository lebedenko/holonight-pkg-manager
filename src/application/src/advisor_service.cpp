#include "holonight_packages_application/advisor_service.h"

#include "holonight_packages_advisor/advisor.h"

#include <utility>

namespace holonight_packages_application {

namespace advisor = holonight_packages_advisor;
using holonight_packages_platform::CollectPurpose;

AdvisorPort::~AdvisorPort() = default;

AdvisorService::AdvisorService(WorkRunner& runner,
                               std::shared_ptr<const holonight_packages_platform::HostFactsCollector> collector,
                               holonight_packages_platform::HookFileReader hook_reader)
    : runner_(&runner), collector_(std::move(collector)), hook_reader_(std::move(hook_reader)) {}

AdvisorService::~AdvisorService() {
  *alive_ = false;
  for (Activity* activity : {&pre_, &baseline_activity_, &post_}) {
    activity->stop.request_stop();
  }
}

void AdvisorService::abandon(Activity& activity) {
  ++activity.generation;
  activity.stop.request_stop();
  activity.stop = std::stop_source{};
}

void AdvisorService::startPreReport(ChangeSet changes, ReportDone done) {
  abandon(pre_);
  struct Job {
    ChangeSet changes;
    advisor::AdvisorReport report;
  };
  auto job = std::make_shared<Job>(Job{.changes = std::move(changes), .report = {}});
  runner_->run(
      [job, collector = collector_, stop = pre_.stop.get_token()] {
        const auto host = collector->collect(CollectPurpose::PreReport, job->changes, stop);
        job->report = advisor::advise(advisor::Phase::Pre, job->changes, host);
      },
      [this, alive = std::weak_ptr<bool>(alive_), generation = pre_.generation, job, done = std::move(done)] {
        if (alive.expired() || generation != pre_.generation) {
          return;  // abandoned, or a newer pre-report started (REQ-F-044)
        }
        done(std::move(job->report));
      });
}

void AdvisorService::abandonPreReport() { abandon(pre_); }

void AdvisorService::captureBaseline(ChangeSet changes, BaselineDone done) {
  abandon(baseline_activity_);
  baseline_.reset();
  struct Job {
    ChangeSet changes;
    advisor::Baseline baseline;
  };
  auto job = std::make_shared<Job>(Job{.changes = std::move(changes), .baseline = {}});
  runner_->run(
      [job, collector = collector_, stop = baseline_activity_.stop.get_token()] {
        auto host = collector->collect(CollectPurpose::Baseline, job->changes, stop);
        job->baseline = advisor::Baseline{
            .failed_units = std::move(host.systemd.failed),
            .failed_queried = std::move(host.systemd.failed_queried),
            .processes = std::move(host.processes),
            .old_packages = std::make_shared<const std::vector<advisor::PackageFacts>>(std::move(host.packages)),
            .coverage = std::move(host.coverage),
        };
      },
      [this, alive = std::weak_ptr<bool>(alive_), generation = baseline_activity_.generation, job,
       done = std::move(done)] {
        if (alive.expired() || generation != baseline_activity_.generation) {
          return;
        }
        baseline_ = std::move(job->baseline);
        done();
      });
}

void AdvisorService::abandonBaseline() { abandon(baseline_activity_); }

void AdvisorService::startPostReport(ChangeSet changes, holonight_packages_domain::ExecutionFacts facts,
                                     ReportDone done) {
  abandon(post_);
  struct Job {
    ChangeSet changes;
    advisor::ExecutionFacts facts;
    std::optional<advisor::Baseline> baseline;
    advisor::AdvisorReport report;
  };
  auto job = std::make_shared<Job>(Job{
      .changes = std::move(changes),
      .facts = toAdvisorFacts(facts),
      .baseline = std::exchange(baseline_, std::nullopt),
      .report = {},
  });
  runner_->run(
      [job, collector = collector_, reader = hook_reader_, stop = post_.stop.get_token()] {
        const auto host = collector->collect(CollectPurpose::PostReport, job->changes, stop);
        holonight_packages_platform::classifyFailedHooks(job->facts, reader);
        job->report = advisor::advise(advisor::Phase::Post, job->changes, host,
                                      job->baseline ? &*job->baseline : nullptr, &job->facts);
      },
      [this, alive = std::weak_ptr<bool>(alive_), generation = post_.generation, job, done = std::move(done)] {
        if (alive.expired() || generation != post_.generation) {
          return;
        }
        done(std::move(job->report));
      });
}

void AdvisorService::abandonPostReport() { abandon(post_); }

}  // namespace holonight_packages_application
