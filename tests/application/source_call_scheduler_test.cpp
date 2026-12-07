// external-sources-aur REQ-F-003, REQ-F-008, REQ-F-027 (DESIGN 5.3): spacing and superseding of interactive calls.
#include "holonight_packages_application/source_call_scheduler.h"

#include "fake_clock.h"

#include <chrono>
#include <gtest/gtest.h>
#include <memory>
#include <string>
#include <vector>

namespace holonight_packages_application {
namespace {

using holonight_packages_testing::FakeClock;
using std::chrono::milliseconds;
using Kind = SourceCallScheduler::Kind;

constexpr milliseconds kSpacing{1000};

struct Log {
  std::vector<std::pair<std::string, std::chrono::system_clock::time_point>> started;
  std::vector<std::string> superseded;
};

class SourceSchedulerTest : public ::testing::Test {
 protected:
  void submit(const std::string& label, Kind kind = Kind::Search, const std::string& source = "aur",
              bool remote = true) {
    scheduler_.submit(
        source, kind, remote, kSpacing,
        [this, label](const TransportAdmission& admission) {
          log_.started.emplace_back(label, clock_->now());
          if (admission) {
            admission(now());
          }
        },
        [this, label] { log_.superseded.push_back(label); });
  }
  [[nodiscard]] std::vector<std::string> startedLabels() const {
    std::vector<std::string> labels;
    labels.reserve(log_.started.size());
    for (const auto& [label, time] : log_.started) {
      labels.push_back(label);
    }
    return labels;
  }

  std::shared_ptr<FakeClock> clock_ = std::make_shared<FakeClock>();
  [[nodiscard]] auto now() const -> std::chrono::steady_clock::time_point {
    return std::chrono::steady_clock::time_point{clock_->now().time_since_epoch()};
  }

  SourceCallScheduler scheduler_{[this] { return now(); }, [this] { return clock_->makeTimer(); }};
  Log log_;
};

TEST_F(SourceSchedulerTest, TheFirstCallStartsAtOnce) {
  submit("A");
  EXPECT_EQ(startedLabels(), std::vector<std::string>{"A"});
}

TEST_F(SourceSchedulerTest, TheSecondStartIsAtLeastOneSecondAfterTheFirst) {
  submit("A");
  clock_->advance(milliseconds{100});
  submit("B");
  EXPECT_EQ(startedLabels(), std::vector<std::string>{"A"});

  clock_->advance(milliseconds{899});
  EXPECT_EQ(startedLabels(), std::vector<std::string>{"A"});
  clock_->advance(milliseconds{1});

  ASSERT_EQ(startedLabels(), (std::vector<std::string>{"A", "B"}));
  EXPECT_GE(log_.started[1].second - log_.started[0].second, kSpacing);
  EXPECT_TRUE(log_.superseded.empty());
}

// A, B and C arrive inside the spacing window after an earlier start: only C is sent.
TEST_F(SourceSchedulerTest, ABAndCLeaveOnlyCAndSupersedeTheOthers) {
  submit("first");
  clock_->advance(milliseconds{100});
  submit("A");
  clock_->advance(milliseconds{100});
  submit("B");
  clock_->advance(milliseconds{100});
  submit("C");

  clock_->advance(kSpacing);

  EXPECT_EQ(startedLabels(), (std::vector<std::string>{"first", "C"}));
  EXPECT_EQ(log_.superseded, (std::vector<std::string>{"A", "B"}));
}

TEST_F(SourceSchedulerTest, DispatchWaitsForAdmissionAndSpacesFromTheAcknowledgedStart) {
  TransportAdmission acknowledge;
  scheduler_.submit("aur", Kind::Search, true, kSpacing,
                    [&](TransportAdmission callback) { acknowledge = std::move(callback); }, {});
  submit("old", Kind::Search);
  submit("latest", Kind::Search);
  clock_->advance(kSpacing * 3);
  EXPECT_TRUE(startedLabels().empty());
  ASSERT_TRUE(acknowledge);
  acknowledge(now());
  clock_->advance(kSpacing - milliseconds{1});
  EXPECT_TRUE(startedLabels().empty());
  clock_->advance(milliseconds{1});
  EXPECT_EQ(startedLabels(), (std::vector<std::string>{"latest"}));
  EXPECT_EQ(log_.superseded, (std::vector<std::string>{"old"}));
}

TEST_F(SourceSchedulerTest, RefusalDoesNotStartASpacingWindow) {
  TransportAdmission acknowledge;
  scheduler_.submit("aur", Kind::Search, true, kSpacing,
                    [&](TransportAdmission callback) { acknowledge = std::move(callback); }, {});
  submit("details", Kind::Details);
  EXPECT_TRUE(startedLabels().empty());
  ASSERT_TRUE(acknowledge);
  acknowledge(std::nullopt);
  EXPECT_EQ(startedLabels(), (std::vector<std::string>{"details"}));
}

TEST_F(SourceSchedulerTest, ALocalSourceIsNeverSpaced) {
  for (const char* label : {"a", "b", "c"}) {
    submit(label, Kind::Search, "repositories", false);
  }
  EXPECT_EQ(startedLabels(), (std::vector<std::string>{"a", "b", "c"}));
  EXPECT_TRUE(log_.superseded.empty());
  EXPECT_FALSE(clock_->nextDue().has_value());
}

TEST_F(SourceSchedulerTest, ASearchDoesNotSupersedeDetailsButSharesTheSpacing) {
  submit("search-1");
  submit("details", Kind::Details);
  submit("search-2");

  clock_->advance(kSpacing);
  EXPECT_EQ(startedLabels(), (std::vector<std::string>{"search-1", "details"}));
  clock_->advance(kSpacing);

  EXPECT_EQ(startedLabels(), (std::vector<std::string>{"search-1", "details", "search-2"}));
  EXPECT_TRUE(log_.superseded.empty());
  EXPECT_GE(log_.started[2].second - log_.started[1].second, kSpacing);
}

TEST_F(SourceSchedulerTest, TheOlderPendingSubmissionStartsFirst) {
  submit("first");
  submit("search", Kind::Search);
  submit("details", Kind::Details);

  clock_->advance(kSpacing * 2);

  EXPECT_EQ(startedLabels(), (std::vector<std::string>{"first", "search", "details"}));
}

TEST_F(SourceSchedulerTest, SourcesAreSpacedIndependently) {
  submit("aur-1", Kind::Search, "aur");
  submit("fake-1", Kind::Search, "fake");
  EXPECT_EQ(startedLabels(), (std::vector<std::string>{"aur-1", "fake-1"}));
}

TEST_F(SourceSchedulerTest, AfterTheWindowACallStartsAtOnce) {
  submit("A");
  clock_->advance(kSpacing * 3);
  submit("B");
  EXPECT_EQ(startedLabels(), (std::vector<std::string>{"A", "B"}));
}

}  // namespace
}  // namespace holonight_packages_application
