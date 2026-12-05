#pragma once

// external-sources-aur (DESIGN 11.1, REQ-F-003): the second source of the seam tests. Defined under tests/ only;
// AurSource is the only RemotePackageSource in src and apps.
#include "holonight_packages_application/remote_package_source.h"

#include <QMetaObject>
#include <QObject>
#include <QPointer>

#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace holonight_packages_testing {

class FakeRemoteSource final : public holonight_packages_application::RemotePackageSource {
 public:
  explicit FakeRemoteSource(holonight_packages_domain::SourceDescriptor descriptor,
                            holonight_packages_application::InteractivePolicy policy = {})
      : descriptor_(std::move(descriptor)), policy_(policy) {}

  void setDescriptor(holonight_packages_domain::SourceDescriptor descriptor) {
    const std::scoped_lock lock(mutex_);
    descriptor_ = std::move(descriptor);
  }
  // Every later search completes with this outcome; without one, a search waits for completeSearch().
  void answerSearches(holonight_packages_application::SearchOutcome outcome) { search_answer_ = std::move(outcome); }
  void answerDetails(holonight_packages_application::DetailsOutcome outcome) { details_answer_ = std::move(outcome); }

  // Completes the oldest waiting search.
  bool completeSearch(holonight_packages_application::SearchOutcome outcome) {
    if (waiting_searches_.empty()) {
      return false;
    }
    auto [context, done] = std::move(waiting_searches_.front());
    waiting_searches_.erase(waiting_searches_.begin());
    post(context, [done = std::move(done), outcome = std::move(outcome)] { done(outcome); });
    return true;
  }

  [[nodiscard]] const std::vector<std::string>& searches() const { return searches_; }
  [[nodiscard]] const std::vector<std::string>& detailsCalls() const { return details_calls_; }

  [[nodiscard]] holonight_packages_domain::SourceDescriptor descriptor() const override {
    const std::scoped_lock lock(mutex_);
    return descriptor_;
  }
  [[nodiscard]] holonight_packages_application::InteractivePolicy interactivePolicy() const override { return policy_; }

  void search(std::string query, QObject* reply_context,
              std::function<void(holonight_packages_application::SearchOutcome)> done,
              holonight_packages_application::TransportAdmission admission = {}) override {
    searches_.push_back(std::move(query));
    if (admission) {
      admission(std::chrono::steady_clock::now());
    }
    if (search_answer_) {
      post(reply_context, [done = std::move(done), outcome = *search_answer_] { done(outcome); });
      return;
    }
    waiting_searches_.emplace_back(QPointer<QObject>(reply_context), std::move(done));
  }

  void details(std::string record_id, QObject* reply_context,
               std::function<void(holonight_packages_application::DetailsOutcome)> done,
               holonight_packages_application::TransportAdmission admission = {}) override {
    details_calls_.push_back(std::move(record_id));
    if (admission) {
      admission(std::chrono::steady_clock::now());
    }
    if (details_answer_) {
      post(reply_context, [done = std::move(done), outcome = *details_answer_] { done(outcome); });
    }
  }

 private:
  template <typename Call>
  static void post(const QPointer<QObject>& context, Call call) {
    if (context) {
      QMetaObject::invokeMethod(context.data(), std::move(call), Qt::QueuedConnection);
    }
  }

  mutable std::mutex mutex_;
  holonight_packages_domain::SourceDescriptor descriptor_;
  holonight_packages_application::InteractivePolicy policy_;
  std::optional<holonight_packages_application::SearchOutcome> search_answer_;
  std::optional<holonight_packages_application::DetailsOutcome> details_answer_;
  std::vector<std::pair<QPointer<QObject>, std::function<void(holonight_packages_application::SearchOutcome)>>>
      waiting_searches_;
  std::vector<std::string> searches_;
  std::vector<std::string> details_calls_;
};

}  // namespace holonight_packages_testing
