#include "holonight_packages_application/request_limiter.h"

#include <algorithm>
#include <chrono>
#include <expected>
#include <mutex>
#include <optional>
#include <utility>

namespace holonight_packages_application {
namespace {

std::int64_t unixSecondsCeil(std::chrono::system_clock::time_point time) {
  return std::chrono::ceil<std::chrono::seconds>(time.time_since_epoch()).count();
}

}  // namespace

RequestLimiter::RequestLimiter(std::shared_ptr<Clock> clock) : clock_(std::move(clock)) {}

std::expected<void, LimiterRefusal> RequestLimiter::tryAcquire() {
  const std::scoped_lock lock(mutex_);
  const auto now = clock_->now();
  if (backoff_until_ && now < *backoff_until_) {
    return std::unexpected(LimiterRefusal{.retry_at = unixSecondsCeil(*backoff_until_), .backoff = true});
  }
  backoff_until_.reset();
  while (!starts_.empty() && starts_.front() + kBudgetWindow <= now) {
    starts_.pop_front();
  }
  if (starts_.size() >= kDailyBudget) {
    return std::unexpected(LimiterRefusal{
        .retry_at = unixSecondsCeil(starts_.front() + kBudgetWindow),
        .backoff = false,
    });
  }
  starts_.push_back(now);
  return {};
}

std::int64_t RequestLimiter::onRateLimited(std::optional<std::chrono::seconds> retry_after) {
  const std::chrono::seconds delay =
      retry_after ? std::clamp<std::chrono::seconds>(*retry_after, kMinRetryAfter, kMaxRetryAfter)
                  : std::chrono::seconds{kDefaultBackoff};
  const std::scoped_lock lock(mutex_);
  backoff_until_ = clock_->now() + delay;
  return unixSecondsCeil(*backoff_until_);
}

}  // namespace holonight_packages_application
