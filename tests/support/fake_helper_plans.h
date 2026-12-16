#pragma once

#include "holonight_packages_application/build_flow.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <gtest/gtest.h>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace holonight_packages_testing {

// aur-build-workflow DESIGN 10.1, aur-bulk-update DESIGN 10.1: the helper side of the build and batch flows. Each plan
// is recorded with its `done`; finish() ends the last one. The probe answers `version` when it is set, otherwise 4 or 3
// as `local_install` says. `failure` is what lastFailure() returns inside a `done`.
class FakeHelperPlans final : public holonight_packages_application::HelperPlans {
 public:
  struct Call {
    holonight_packages_domain::PlanRequest request;
    holonight_packages_application::HelperPlanPurpose purpose;
    std::function<void(holonight_packages_application::HelperPlanEnd)> done;
  };

  bool requestPlan(const holonight_packages_domain::PlanRequest& request,
                   holonight_packages_application::HelperPlanPurpose purpose,
                   std::function<void(holonight_packages_application::HelperPlanEnd)> done) override {
    if (refuse_requests) {
      return false;
    }
    calls.push_back({.request = request, .purpose = purpose, .done = std::move(done)});
    return true;
  }
  [[nodiscard]] bool localInstallAvailable() const override { return local_install; }
  [[nodiscard]] bool localInstallUnsupported() const override { return !local_install; }
  void probeLocalInstall(std::weak_ptr<void> attempt,
                         holonight_packages_domain::TransactionService::VersionDone done) override {
    probe_attempt = std::move(attempt);
    probe_done = std::move(done);
  }
  [[nodiscard]] std::optional<holonight_packages_domain::TransactionFailure> lastFailure() const override {
    return failure;
  }

  void completeProbe() {
    ASSERT_FALSE(probe_attempt.expired());
    auto done = std::move(probe_done);
    done(version.value_or(local_install ? 4U : 3U));
  }
  [[nodiscard]] bool probePending() const { return static_cast<bool>(probe_done) && !probe_attempt.expired(); }

  // Ends the last requested plan; `failure` stays readable inside its `done`.
  void finish(holonight_packages_application::HelperPlanEnd end,
              std::optional<holonight_packages_domain::TransactionFailure> ended_by = std::nullopt) {
    ASSERT_FALSE(calls.empty());
    failure = std::move(ended_by);
    auto done = calls.back().done;
    done(end);
  }
  [[nodiscard]] std::size_t count(holonight_packages_application::HelperPlanPurpose purpose) const {
    return static_cast<std::size_t>(std::ranges::count(calls, purpose, &Call::purpose));
  }

  std::weak_ptr<void> probe_attempt;
  holonight_packages_domain::TransactionService::VersionDone probe_done;
  std::vector<Call> calls;
  std::optional<holonight_packages_domain::TransactionFailure> failure;
  std::optional<std::uint32_t> version;
  bool local_install = true;
  bool refuse_requests = false;
};

}  // namespace holonight_packages_testing
