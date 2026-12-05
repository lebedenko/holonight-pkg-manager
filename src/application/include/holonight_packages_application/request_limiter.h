#pragma once

#include "holonight_packages_application/update_check_ports.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <expected>
#include <memory>
#include <mutex>
#include <optional>

namespace holonight_packages_application {

struct LimiterRefusal {
  std::int64_t retry_at = 0;  // Unix seconds
  bool backoff = false;       // true: a 429/503 back-off runs; false: the daily budget is spent
};

// external-sources-aur (DESIGN 5.3, REQ-NF-002, REQ-F-051): the outbound request budget of one remote source and its
// back-off after HTTP 429 or 503. Qt-free and thread-safe. The count is kept in memory only, so a restart of the
// service resets it (R-8).
class RequestLimiter {
 public:
  static constexpr std::size_t kDailyBudget = 1000;
  static constexpr std::chrono::hours kBudgetWindow{24};
  static constexpr std::chrono::minutes kDefaultBackoff{15};
  static constexpr std::chrono::seconds kMinRetryAfter{1};
  static constexpr std::chrono::hours kMaxRetryAfter{24};

  explicit RequestLimiter(std::shared_ptr<Clock> clock);

  // Counts one outbound request on success.
  [[nodiscard]] std::expected<void, LimiterRefusal> tryAcquire();
  // HTTP 429 or 503. `retry_after` is the integer Retry-After value, clamped to 1 s .. 24 h; nullopt (absent, or an
  // HTTP-date) means the 15-minute default. Returns the end of the back-off in Unix seconds.
  std::int64_t onRateLimited(std::optional<std::chrono::seconds> retry_after);

 private:
  std::shared_ptr<Clock> clock_;
  std::mutex mutex_;
  std::deque<std::chrono::system_clock::time_point> starts_;  // of the last 24 h, oldest first
  std::optional<std::chrono::system_clock::time_point> backoff_until_;
};

}  // namespace holonight_packages_application
