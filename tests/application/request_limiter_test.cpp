// external-sources-aur REQ-NF-002, REQ-F-051 (DESIGN 5.3): the daily request budget and the 429/503 back-off.
#include "holonight_packages_application/request_limiter.h"

#include "fake_clock.h"

#include <chrono>
#include <gtest/gtest.h>
#include <memory>

namespace holonight_packages_application {
namespace {

using holonight_packages_testing::FakeClock;
using std::chrono::hours;
using std::chrono::milliseconds;
using std::chrono::minutes;
using std::chrono::seconds;

std::int64_t unixSeconds(std::chrono::system_clock::time_point time) {
  return std::chrono::duration_cast<seconds>(time.time_since_epoch()).count();
}

TEST(RequestLimiterTest, TheThousandAndFirstRequestIsRefusedWithARetryTime) {
  const auto clock = std::make_shared<FakeClock>();
  RequestLimiter limiter(clock);
  const auto first = clock->now();
  for (std::size_t index = 0; index < RequestLimiter::kDailyBudget; ++index) {
    ASSERT_TRUE(limiter.tryAcquire().has_value()) << index;
    clock->advance(seconds{30});
  }

  const auto refused = limiter.tryAcquire();
  ASSERT_FALSE(refused.has_value());
  EXPECT_FALSE(refused.error().backoff);
  EXPECT_EQ(refused.error().retry_at, unixSeconds(first + hours{24}));

  clock->set(first + hours{24} - milliseconds{1});
  EXPECT_FALSE(limiter.tryAcquire().has_value());
  clock->set(first + hours{24});
  EXPECT_TRUE(limiter.tryAcquire().has_value());
  EXPECT_FALSE(limiter.tryAcquire().has_value());  // the second oldest is 30 s younger
}

TEST(RequestLimiterTest, BackoffAndRetryAfterClamp) {
  const auto clock = std::make_shared<FakeClock>();
  RequestLimiter limiter(clock);

  limiter.onRateLimited(seconds{120});
  auto refused = limiter.tryAcquire();
  ASSERT_FALSE(refused.has_value());
  EXPECT_TRUE(refused.error().backoff);
  EXPECT_EQ(refused.error().retry_at, unixSeconds(clock->now() + seconds{120}));
  clock->advance(seconds{120});
  EXPECT_TRUE(limiter.tryAcquire().has_value());

  limiter.onRateLimited(std::nullopt);  // absent or an HTTP-date
  EXPECT_EQ(limiter.tryAcquire().error().retry_at, unixSeconds(clock->now() + minutes{15}));
  clock->advance(minutes{15});

  limiter.onRateLimited(hours{48});
  EXPECT_EQ(limiter.tryAcquire().error().retry_at, unixSeconds(clock->now() + hours{24}));
  clock->advance(hours{24});

  limiter.onRateLimited(seconds{0});
  EXPECT_EQ(limiter.tryAcquire().error().retry_at, unixSeconds(clock->now() + seconds{1}));
  limiter.onRateLimited(seconds{-5});
  EXPECT_EQ(limiter.tryAcquire().error().retry_at, unixSeconds(clock->now() + seconds{1}));
}

TEST(RequestLimiterTest, RefusalsAreNotCounted) {
  const auto clock = std::make_shared<FakeClock>();
  RequestLimiter limiter(clock);
  limiter.onRateLimited(seconds{10});
  for (int attempt = 0; attempt < 5; ++attempt) {
    EXPECT_FALSE(limiter.tryAcquire().has_value());
  }
  clock->advance(seconds{10});
  for (std::size_t index = 0; index < RequestLimiter::kDailyBudget; ++index) {
    ASSERT_TRUE(limiter.tryAcquire().has_value()) << index;
  }
}

}  // namespace
}  // namespace holonight_packages_application
