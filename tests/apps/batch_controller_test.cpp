// aur-bulk-update T-040 (REQ-F-001 to REQ-F-004, REQ-F-013, REQ-F-045): BatchController over scripted Batches and
// Builds clients and the real TransactionController with a fake helper service.
#include "BatchController.h"
#include "TransactionController.h"
#include "fake_batches_client.h"
#include "fake_builds_client.h"
#include "fake_package_list_refresh.h"
#include "fake_transaction_service.h"

#include <QMetaProperty>
#include <QSignalSpy>

#include <gtest/gtest.h>
#include <memory>
#include <string>
#include <vector>

namespace {

using holonight_packages_domain::AurClassification;
using holonight_packages_domain::AurEntry;
using holonight_packages_domain::AurStatus;
using holonight_packages_domain::BatchState;
using holonight_packages_domain::BatchSummary;
using holonight_packages_domain::BuildPlanReply;
using holonight_packages_domain::CandidateSummary;
using holonight_packages_domain::MemberState;
using holonight_packages_domain::MemberSummary;
using holonight_packages_testing::FakeBatchesClient;
using holonight_packages_testing::FakeBuildsClient;
using holonight_packages_testing::FakePackageListRefresh;
using holonight_packages_testing::FakeTransactionService;

const std::string kBatch(32, 'b');

AurEntry entry(const std::string& name, AurClassification classification, const std::string& pkgbase) {
  return {
      .name = name,
      .classification = classification,
      .installed_version = "1.0-1",
      .aur_version = "1.1-1",
      .package_base = pkgbase,
      .maintainer = "someone",
      .out_of_date = {},
      .last_lookup_at = 1'764'400'000,
      .last_error = {},
  };
}

CandidateSummary candidate(const std::string& pkgbase) {
  return {
      .candidate =
          {
              .pkgbase = pkgbase,
              .pkgnames = {pkgbase},
              .installed_version = "1.0-1",
              .aur_version = "1.1-1",
              .disabled = false,
              .reason = {},
          },
      .reason_text = {},
  };
}

MemberSummary member(const std::string& pkgbase, MemberState state) {
  return {
      .pkgbase = pkgbase,
      .pkgnames = {pkgbase},
      .build = std::string(31, 'a') + pkgbase.front(),
      .state = state,
      .reason = {},
      .reason_text = {},
      .installed_version = "1.0-1",
      .new_version = "1.1-1",
  };
}

BatchSummary batchOf(BatchState state, std::vector<MemberSummary> members) {
  return {
      .id = kBatch,
      .state = state,
      .reason = {},
      .reason_text = {},
      .current = {},
      .created_at = 1,
      .ended_at = 0,
      .members = std::move(members),
      .build_only = {},
  };
}

class BatchControllerTest : public ::testing::Test {
 protected:
  // The controller lists the batches when it is made; `open` is what List answers.
  void make(std::vector<BatchSummary> open = {}) {
    batches_.list_replies.emplace_back(std::move(open));
    controller_ =
        std::make_unique<BatchController>(batches_, builds_, transactions_, [] { return std::string("AUR notice"); });
    deliver();
  }

  void deliver() {
    while (batches_.pending() > 0 || builds_.pending() > 0) {
      batches_.deliver();
      builds_.deliver();
    }
  }

  void checklist(std::vector<CandidateSummary> rows) {
    batches_.candidate_replies.emplace_back(std::move(rows));
    ASSERT_TRUE(controller_->openChecklist());
    deliver();
    ASSERT_EQ(controller_->state(), QStringLiteral("checklist"));
  }

  FakeBatchesClient batches_;
  FakeBuildsClient builds_;
  FakeTransactionService service_;
  FakePackageListRefresh refresh_;
  TransactionController transactions_{service_, refresh_};
  std::unique_ptr<BatchController> controller_;
};

// REQ-F-001: the action counts installed pkgbases with an AUR update; -git rebuilds stay out.
TEST_F(BatchControllerTest, TheCandidateCountFollowsTheAurStatusByPkgbase) {
  make();
  QSignalSpy changed(controller_.get(), &BatchController::aurStatusChanged);
  controller_->setAurStatus(AurStatus{
      .link_templates = {},
      .entries =
          {
              entry("one", AurClassification::AurUpdate, "one"),
              entry("one-libs", AurClassification::AurUpdate, "one"),
              entry("two", AurClassification::AurUpdate, "two"),
              entry("tool-git", AurClassification::Development, "tool-git"),
              entry("same", AurClassification::UpToDate, "same"),
          },
  });
  EXPECT_EQ(controller_->candidateCount(), 2);
  EXPECT_EQ(changed.count(), 1);
  controller_->setAurStatus(std::nullopt);
  EXPECT_EQ(controller_->candidateCount(), 0);
}

// REQ-F-003, REQ-F-045: Start sends the checked pkgbases in checklist order and is disabled above the limit.
TEST_F(BatchControllerTest, StartSendsTheCheckedPkgbasesAndStopsAboveTheLimit) {
  make();
  std::vector<CandidateSummary> rows;
  rows.reserve(BatchChecklistModel::kMaxPkgbases + 1);
  for (int index = 0; index < BatchChecklistModel::kMaxPkgbases + 1; ++index) {
    rows.push_back(candidate("pkg" + std::to_string(index)));
  }
  checklist(rows);
  EXPECT_FALSE(controller_->startEnabled());
  EXPECT_EQ(controller_->limitText(), QString::fromLatin1(BatchController::kLimitText));
  controller_->start();
  EXPECT_EQ(batches_.callsStartingWith("Begin"), 0U);

  for (int row = 2; row < controller_->checklist()->count(); ++row) {
    controller_->checklist()->setChecked(row, false);
  }
  EXPECT_TRUE(controller_->startEnabled());
  EXPECT_TRUE(controller_->limitText().isEmpty());
  controller_->start();
  ASSERT_FALSE(batches_.calls.empty());
  EXPECT_EQ(batches_.calls.back(), "Begin pkg0 pkg1");
}

// REQ-F-013: the review shows "N of M" over the members still to review or reviewed.
TEST_F(BatchControllerTest, TheReviewCounterReadsOneOfTwo) {
  const auto members = std::vector{
      member("one", MemberState::Pending),
      member("two", MemberState::Pending),
      member("three", MemberState::Refused),
  };
  BuildPlanReply plan;
  plan.summary.id = members.front().build;
  plan.summary.pkgbase = plan.summary.pkgname = "one";
  plan.summary.commit = std::string(40, 'c');
  builds_.review_plan_replies.emplace_back(plan);
  builds_.review_files_replies.emplace_back(holonight_packages_domain::BuildReviewFilesReply{
      .result = {},
      .files = {{.path = "PKGBUILD", .kind = "text"}},
  });
  make({batchOf(BatchState::Reviewing, members)});
  ASSERT_EQ(controller_->state(), QStringLiteral("reviewing"));
  EXPECT_EQ(controller_->counterText(), QStringLiteral("1 of 2"));
  EXPECT_EQ(controller_->reviewPackage(), QStringLiteral("one"));
  EXPECT_EQ(controller_->commit(), QString(40, QLatin1Char('c')));
  EXPECT_FALSE(controller_->canGoBack());
  EXPECT_EQ(controller_->reviewFiles()->count(), 1);
  EXPECT_EQ(controller_->reviewIndex(), 0);  // the first file opens at once
}

// DESIGN 5.4: below helper version 5 the install of a batch is disabled with its text.
TEST_F(BatchControllerTest, AnOlderHelperNamesTheUpdateOfTheHelper) {
  make({batchOf(BatchState::Built, {member("one", MemberState::Built)})});
  ASSERT_EQ(controller_->state(), QStringLiteral("built"));
  service_.setVersion(4U);
  controller_->install();
  service_.completeProbes();
  deliver();
  EXPECT_FALSE(controller_->installEnabled());
  EXPECT_EQ(controller_->installDisabledReason(), QString::fromLatin1(BatchController::kOlderHelperText));
  EXPECT_EQ(controller_->noticeText(), QString::fromLatin1(BatchController::kOlderHelperText));
  EXPECT_EQ(batches_.callsStartingWith("BeginInstall"), 0U);
}

// REQ-F-004: no property of the controller or its models carries a size or a byte count.
TEST_F(BatchControllerTest, NoPropertyCarriesASize) {
  make();
  const QMetaObject* meta = controller_->metaObject();
  for (int index = meta->propertyOffset(); index < meta->propertyCount(); ++index) {
    const QString name = QString::fromLatin1(meta->property(index).name()).toLower();
    EXPECT_FALSE(name.contains(QLatin1String("size"))) << name.toStdString();
    EXPECT_FALSE(name.contains(QLatin1String("byte"))) << name.toStdString();
  }
}

}  // namespace
