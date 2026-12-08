// aur-build-workflow T-036, T-037 (DESIGN 5.5): BuildsService over a BuildHost without D-Bus; the engine runs on the
// "build" thread against the engine rig.
#include "BuildHost.h"
#include "BuildsService.h"
#include "build_engine_rig.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <optional>
#include <string>
#include <vector>

namespace holonight_packages_testing {
namespace {

using holonight_packages_domain::BuildKind;
using holonight_packages_domain::BuildReason;
using holonight_packages_domain::BuildRecord;
using holonight_packages_domain::BuildState;
using ::testing::ElementsAre;
using ::testing::IsEmpty;

constexpr int kWaitMs = 15000;

class BuildsServiceTest : public ::testing::Test {
 protected:
  void start() {
    host_ = std::make_unique<BuildHost>(rig_.options());
    host_->recover();
    service_ = std::make_unique<BuildsService>(host_.get(), BuildsService::Signals{});
  }

  void TearDown() override {
    service_.reset();
    host_.reset();
  }

  std::vector<std::string> cleanup(const std::string& build) {
    std::optional<std::vector<std::string>> offered;
    EXPECT_FALSE(service_->cleanup(QString::fromStdString(build),
                                   [&](std::vector<std::string> names) { offered = std::move(names); }));
    EXPECT_TRUE(QTest::qWaitFor([&] { return offered.has_value(); }, kWaitMs));
    return offered.value_or(std::vector<std::string>{});
  }

  // A failed build whose build-only set is `build_only`.
  std::string failedWith(std::vector<std::string> build_only) {
    BuildRecord record;
    record.id = buildIdOf(7);
    record.pkgbase = "tool";
    record.pkgname = "tool";
    record.kind = BuildKind::Install;
    record.state = BuildState::Failed;
    record.reason = BuildReason::BuildFailed;
    record.build_only = std::move(build_only);
    EXPECT_TRUE(rig_.store->saveBuild(record).has_value());
    return record.id;
  }

  BuildEngineRig rig_;
  std::unique_ptr<BuildHost> host_;
  std::unique_ptr<BuildsService> service_;
};

TEST_F(BuildsServiceTest, PlanRepliesFromTheCompletion) {
  rig_.recipe("tool");
  start();
  std::optional<builds_wire::PlanReplyData> reply;
  const auto refusal = service_->plan(QStringLiteral("tool"), QStringLiteral("install"),
                                      [&](builds_wire::PlanReplyData data) { reply = std::move(data); });
  EXPECT_FALSE(refusal.has_value());
  EXPECT_FALSE(reply.has_value());  // never inside the call
  ASSERT_TRUE(QTest::qWaitFor([&] { return reply.has_value(); }, kWaitMs));
  EXPECT_TRUE(reply->result.ok()) << reply->result.text;
  EXPECT_EQ(reply->summary.state, BuildState::Reviewing);
  EXPECT_EQ(reply->summary.pkgbase, "tool");
  ASSERT_EQ(service_->list().size(), 1U);
  EXPECT_EQ(service_->list().front().id, reply->summary.id);

  // Malformed arguments are refused before the engine is asked; the sink is not called.
  bool called = false;
  const auto intent = service_->plan(QStringLiteral("tool"), QStringLiteral("upgrade"),
                                     [&](const builds_wire::PlanReplyData&) { called = true; });
  ASSERT_TRUE(intent.has_value());
  EXPECT_EQ(intent->message, QStringLiteral("invalid intent"));
  EXPECT_TRUE(service_
                  ->approve(QStringLiteral("not-an-id"), QStringLiteral("0"),
                            [&](const holonight_packages_domain::BuildResult&) { called = true; })
                  .has_value());
  EXPECT_TRUE(service_
                  ->approve(QString::fromStdString(reply->summary.id), QStringLiteral("HEAD"),
                            [&](const holonight_packages_domain::BuildResult&) { called = true; })
                  .has_value());
  QTest::qWait(20);
  EXPECT_FALSE(called);
}

// REQ-F-044.
TEST_F(BuildsServiceTest, ExplicitPackagesAndTheToolchainAreNeverInTheCleanupSet) {
  rig_.installed->install("cmake", "3.0-1", true);
  rig_.installed->install("make", "4.4-1", true);  // a base-devel member
  rig_.installed->install("git", "2.0-1", true);
  rig_.installed->install("explicit", "1.0-1", false);
  const std::string build = failedWith({"cmake", "make", "git", "explicit", "gone"});
  start();
  EXPECT_THAT(cleanup(build), ElementsAre("cmake"));
}

TEST_F(BuildsServiceTest, OnlyTheUnrequiredBuildOnlyPackageIsOffered) {
  rig_.installed->install("cmake", "3.0-1", true);
  rig_.installed->install("ninja", "1.0-1", true);
  rig_.installed->packages["ninja"].required_by = {"other"};
  const std::string build = failedWith({"cmake", "ninja"});
  start();
  EXPECT_THAT(cleanup(build), ElementsAre("cmake"));
  std::optional<bool> dismissed;
  EXPECT_FALSE(service_->dismissCleanup(QString::fromStdString(build), [&](bool done) { dismissed = done; }));
  ASSERT_TRUE(QTest::qWaitFor([&] { return dismissed.has_value(); }, kWaitMs));
  EXPECT_THAT(cleanup(build), IsEmpty());
}

TEST(LogTokenBucketTest, AdmitsTheBurstThenTheRate) {
  auto now = std::chrono::steady_clock::time_point{};
  LogTokenBucket bucket(2000.0, 2000.0, [&] { return now; });
  int admitted = 0;
  for (int line = 0; line < 2500; ++line) {
    admitted += bucket.admit() ? 1 : 0;
  }
  EXPECT_EQ(admitted, 2000);
  now += std::chrono::milliseconds(100);
  admitted = 0;
  for (int line = 0; line < 500; ++line) {
    admitted += bucket.admit() ? 1 : 0;
  }
  EXPECT_EQ(admitted, 200);
}

}  // namespace
}  // namespace holonight_packages_testing
