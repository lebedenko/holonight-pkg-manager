// aur-bulk-update T-029, T-032 (DESIGN 5.3): BatchesService over a BuildHost without D-Bus; the engines run on the
// "build" thread against the engine rig.
#include "BatchesService.h"
#include "BuildHost.h"
#include "batch_engine_rig.h"
#include "holonight_packages_persistence/json_batch_store.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <optional>
#include <string>
#include <vector>

namespace holonight_packages_testing {
namespace {

using holonight_packages_domain::BatchState;
using holonight_packages_domain::BuildReason;
using ::testing::ElementsAre;

constexpr int kWaitMs = 30000;

class BatchesServiceTest : public ::testing::Test {
 protected:
  void start(bool with_batches = true) {
    BatchHostOptions batches;
    if (with_batches) {
      batches.store = std::make_shared<holonight_packages_persistence::JsonBatchStore>(rig_.state);
      batches.candidates = candidates_;
      batches.compare = numericVersionCompare;
    }
    host_ = std::make_unique<BuildHost>(rig_.options(), std::move(batches));
    host_->recover();
    service_ = std::make_unique<BatchesService>(host_.get());
  }

  void TearDown() override {
    service_.reset();
    host_.reset();
  }

  void member(const std::string& pkgbase) {
    rig_.recipe(pkgbase);
    rig_.installed->install(pkgbase, "0.9-1");
    candidates_->rows.push_back({
        .pkgbase = pkgbase,
        .pkgnames = {pkgbase},
        .installed_version = "0.9-1",
        .aur_version = "1.0-1",
        .disabled = false,
        .reason = BuildReason::None,
    });
  }

  batches_wire::BeginData begin(const QStringList& names) {
    std::optional<batches_wire::BeginData> reply;
    EXPECT_FALSE(service_->begin(names, [&](batches_wire::BeginData data) { reply = std::move(data); }));
    EXPECT_TRUE(QTest::qWaitFor([&] { return reply.has_value(); }, kWaitMs));
    return reply.value_or(batches_wire::BeginData{});
  }

  BuildEngineRig rig_;
  std::shared_ptr<FakeCandidateSource> candidates_ = std::make_shared<FakeCandidateSource>();
  std::unique_ptr<BuildHost> host_;
  std::unique_ptr<BatchesService> service_;
};

TEST_F(BatchesServiceTest, AMalformedIdIsAnInvalidArgument) {
  start();
  const auto ignore = [](const BatchesService::Result&) {};
  for (const QString& bad : {QString(), QStringLiteral("../x"), QString(31, u'a'), QString(32, u'A')}) {
    EXPECT_TRUE(service_->plan(bad, ignore).has_value());
    EXPECT_TRUE(service_->skip(bad, ignore).has_value());
    EXPECT_TRUE(service_->cancel(bad, ignore).has_value());
    EXPECT_TRUE(service_->discard(bad, ignore).has_value());
    EXPECT_FALSE(service_->get(bad).has_value());
  }
  const QString valid(32, u'a');
  EXPECT_TRUE(service_->end(valid, QStringLiteral("cancelled"), ignore).has_value());
  EXPECT_TRUE(service_->endInstall(valid, QStringLiteral("maybe"), {}, ignore).has_value());
  EXPECT_TRUE(service_->decide(valid, QStringLiteral("tool"), QStringLiteral("approve"), QString(), ignore));
  EXPECT_TRUE(service_->begin({QStringLiteral("a/b")}, [](const batches_wire::BeginData&) {}).has_value());
}

TEST_F(BatchesServiceTest, ListAndGetAnswerFromTheSnapshot) {
  member("one");
  start();
  const auto begun = begin({QStringLiteral("one")});
  ASSERT_TRUE(begun.result.ok()) << begun.result.text;
  // The snapshot has the created batch at once, without a build-thread call.
  const auto listed = service_->list();
  ASSERT_EQ(listed.size(), 1U);
  EXPECT_EQ(listed.front().id, begun.batch);
  EXPECT_EQ(listed.front().state, BatchState::Created);
  const auto got = service_->get(QString::fromStdString(begun.batch));
  ASSERT_TRUE(got.has_value());
  EXPECT_TRUE(got->result.ok());
  EXPECT_EQ(got->batch.members.front().pkgbase, "one");
  EXPECT_EQ(service_->get(QString(32, u'f'))->result.reason, BuildReason::UnknownBuild);
}

TEST_F(BatchesServiceTest, AHostWithoutABatchStoreAnswersBuildUnavailable) {
  member("one");
  start(false);
  EXPECT_EQ(begin({QStringLiteral("one")}).result.reason, BuildReason::BuildUnavailable);
  std::optional<std::vector<holonight_packages_domain::CandidateSummary>> rows;
  service_->listCandidates([&](auto answer) { rows = std::move(answer); });
  EXPECT_TRUE(rows.has_value() && rows->empty());
  EXPECT_TRUE(service_->list().empty());
}

TEST_F(BatchesServiceTest, CandidatesCarryTheReasonText) {
  member("one");
  candidates_->rows.push_back({
      .pkgbase = "waiting",
      .pkgnames = {"waiting"},
      .installed_version = "1",
      .aur_version = "2",
      .disabled = true,
      .reason = BuildReason::ArtifactWaiting,
  });
  start();
  std::optional<std::vector<holonight_packages_domain::CandidateSummary>> rows;
  service_->listCandidates([&](auto answer) { rows = std::move(answer); });
  ASSERT_TRUE(QTest::qWaitFor([&] { return rows.has_value(); }, kWaitMs));
  ASSERT_EQ(rows->size(), 2U);
  EXPECT_TRUE(rows->front().reason_text.empty());
  EXPECT_FALSE(rows->back().reason_text.empty());
  std::vector<std::string> names;
  for (const auto& row : *rows) {
    names.push_back(row.candidate.pkgbase);
  }
  EXPECT_THAT(names, ElementsAre("one", "waiting"));
}

}  // namespace
}  // namespace holonight_packages_testing
