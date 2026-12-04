#pragma once

#include "holonight_packages_advisor/baseline.h"
#include "holonight_packages_application/advisor_port.h"
#include "holonight_packages_application/update_check_ports.h"
#include "holonight_packages_application/work_runner.h"
#include "holonight_packages_domain/news_cache_store.h"
#include "holonight_packages_platform/hook_classifier.h"
#include "holonight_packages_platform/host_facts_collector.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <stop_token>

namespace holonight_packages_application {

// The advisor's use case (deterministic-advisor DESIGN 5.6, 7): collects facts and runs advise() on the runner's
// worker, and delivers on the service thread. Three generation counters keep the pre-report, the baseline and the
// post-report independent; abandoning one stops its collectors through a stop token and drops its result. Nothing is
// written anywhere (REQ-C-003): the baseline lives here until the next post-report takes it.
// arch-news-matching (DESIGN 5.5, D-9): where the reports read Arch News. A null store means no news rule at all.
struct AdvisorNewsSource {
  std::shared_ptr<const holonight_packages_domain::NewsCacheStore> store;
  std::shared_ptr<const Clock> clock;  // required when store is set
};

class AdvisorService final : public AdvisorPort {
 public:
  using ResolvePostTargets = std::function<void(holonight_packages_advisor::AdvisorReport&, const std::stop_token&)>;

  AdvisorService(WorkRunner& runner, std::shared_ptr<const holonight_packages_platform::HostFactsCollector> collector,
                 holonight_packages_platform::HookFileReader hook_reader, AdvisorNewsSource news = {},
                 ResolvePostTargets resolve_post_targets = {});
  ~AdvisorService() override;
  AdvisorService(const AdvisorService&) = delete;
  AdvisorService& operator=(const AdvisorService&) = delete;
  AdvisorService(AdvisorService&&) = delete;
  AdvisorService& operator=(AdvisorService&&) = delete;

  void startPreReport(ChangeSet changes, ReportDone done) override;
  void abandonPreReport() override;
  void captureBaseline(ChangeSet changes, BaselineDone done) override;
  void abandonBaseline() override;
  void startPostReport(ChangeSet changes, holonight_packages_domain::ExecutionFacts facts, ReportDone done) override;
  void abandonPostReport() override;

  // For tests: the baseline the next post-report takes.
  [[nodiscard]] const std::optional<holonight_packages_advisor::Baseline>& baseline() const noexcept {
    return baseline_;
  }

 private:
  struct Activity {
    std::uint64_t generation = 0;
    std::stop_source stop;
  };
  static void abandon(Activity& activity);

  WorkRunner* runner_;
  std::shared_ptr<const holonight_packages_platform::HostFactsCollector> collector_;
  holonight_packages_platform::HookFileReader hook_reader_;
  AdvisorNewsSource news_;
  ResolvePostTargets resolve_post_targets_;
  Activity pre_;
  Activity baseline_activity_;
  Activity post_;
  std::optional<holonight_packages_advisor::Baseline> baseline_;
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

}  // namespace holonight_packages_application
