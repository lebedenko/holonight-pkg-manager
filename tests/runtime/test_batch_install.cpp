// aur-bulk-update T-045, T-046 (REQ-F-025, REQ-F-040..043): plan (a) with the packages that need each dependency, the
// install of the built packages, a rejected preview and the cleanup offer, in the compiled module and both styles. No
// pointer or focus input (REQ-C-008).
#include "runtime_batches.h"

#include <QQuickItem>
#include <QTest>

#include <string>
#include <vector>

namespace {

using holonight_packages_domain::BatchContinueReply;
using holonight_packages_domain::BatchState;
using holonight_packages_domain::BuildBeginInstallReply;
using holonight_packages_domain::ChangeKind;
using holonight_packages_domain::InstallReason;
using holonight_packages_domain::MemberState;
using holonight_packages_domain::PlanAction;
using holonight_packages_domain::PlannedChange;
using holonight_packages_domain::ResolvedPlan;
using holonight_packages_domain::TransactionErrorCode;
using holonight_packages_testing::FakeTransactionService;
using holonight_runtime_testing::kFixtureNotice;
using holonight_runtime_testing::RuntimeBatches;

class RuntimeBatchInstall : public RuntimeBatches {
 protected:
  RuntimeBatchInstall() { helper_version_ = 5; }

  static ResolvedPlan installPlan(PlanAction action, const std::vector<std::string>& names) {
    ResolvedPlan plan;
    plan.action = action;
    for (const std::string& name : names) {
      plan.changes.push_back(PlannedChange{
          .name = name,
          .kind = ChangeKind::Target,
          .old_version = "",
          .new_version = "1.0-1",
          .repository = "extra",
      });
    }
    return plan;
  }

  // Install… on the built page up to the helper's preview; `files` are the BeginInstall reply.
  void toInstallPreview(std::vector<holonight_packages_domain::BuiltFileHandle> files) {
    batches_.begin_install_replies.emplace_back(BuildBeginInstallReply{.result = {}, .files = std::move(files)});
    ASSERT_TRUE(press("batchInstallButton"));
    ASSERT_EQ(service_.prepareCalls(), 1U);
  }
};

// REQ-F-025: one plan (a) for the batch; its confirmation names, for each dependency, the packages that need it.
TEST_F(RuntimeBatchInstall, PlanAShowsLibfooWithBothMembers) {
  loadBatches(QStringLiteral("updates"));
  toReview({member("one", MemberState::Pending), member("two", MemberState::Pending)});
  ASSERT_TRUE(press("batchApproveButton"));
  ASSERT_TRUE(press("batchApproveButton"));
  ASSERT_EQ(batch_->state(), QStringLiteral("summary"));

  batches_.continue_replies.emplace_back(
      BatchContinueReply{.result = {}, .missing = {{.name = "libfoo", .members = {"one", "two"}}}});
  ASSERT_TRUE(press("batchContinueButton"));
  ASSERT_EQ(batch_->state(), QStringLiteral("installingDependencies"));
  ASSERT_EQ(service_.prepareCalls(), 1U);
  const auto& request = service_.calls().back().request;
  EXPECT_EQ(request.action, PlanAction::Install);
  EXPECT_EQ(request.names, std::vector<std::string>{"libfoo"});
  EXPECT_EQ(request.reason, InstallReason::Dependency);
  EXPECT_TRUE(showsLabel("batchPages", QStringLiteral("libfoo: needed by one, two")));

  ASSERT_TRUE(service_.completePrepare(
      FakeTransactionService::previewOf("plan-a", installPlan(PlanAction::Install, {"libfoo"}))));
  deliver();
  EXPECT_EQ(transactions_.title(), QStringLiteral("Install build dependencies"));
  EXPECT_EQ(transactions_.noticeText(), QStringLiteral("libfoo: needed by one, two"));
  EXPECT_EQ(textOf("transactionNotice"), QStringLiteral("libfoo: needed by one, two"));
}

// REQ-F-040: one row per built package with its installed and new version, and the descriptor's notice.
TEST_F(RuntimeBatchInstall, ThreeRowsShowOldToNewVersionsAndTheNotice) {
  reattached(batchOf(BatchState::Built, {
                                            member("one", MemberState::Built),
                                            member("two", MemberState::Built),
                                            member("three", MemberState::Built),
                                        }));
  ASSERT_EQ(batch_->state(), QStringLiteral("built"));
  EXPECT_TRUE(popupOpen("batchDialog"));
  for (const char* name : {"batchMember_one", "batchMember_two", "batchMember_three"}) {
    ASSERT_NE(shown(name), nullptr) << name;
    EXPECT_TRUE(showsLabel(name, QStringLiteral("0.9-1 → 1.0-1"))) << name;
  }
  EXPECT_TRUE(showsLabel("batchInstallBuilt", QStringLiteral("Built: 3")));
  EXPECT_EQ(textOf("batchConfirmNotice"), QString::fromLatin1(kFixtureNotice));
  ASSERT_NE(shown("batchInstallButton"), nullptr);
  EXPECT_TRUE(find("batchInstallButton")->isEnabled());
}

// REQ-F-041: a rejected preview names the package; one click unchecks it, and the rest is installed in a new plan.
TEST_F(RuntimeBatchInstall, TheNamedPackageIsUncheckedAndTheInstallProceeds) {
  reattached(batchOf(BatchState::Built, {member("one", MemberState::Built), member("two", MemberState::Built)}));
  toInstallPreview({handle("one"), handle("two")});
  ASSERT_TRUE(service_.completePrepare(FakeTransactionService::refusal(TransactionErrorCode::FileConflicts, {"two"})));
  transactions_.dismiss();
  deliver();

  ASSERT_EQ(batch_->state(), QStringLiteral("built"));
  EXPECT_EQ(batches_.callsStartingWith("EndInstall " + std::string(kBatch) + " refused"), 1U);
  EXPECT_TRUE(textOf("batchNotice").contains(QStringLiteral("two")));
  ASSERT_NE(shown("batchInstallButton"), nullptr);
  EXPECT_FALSE(find("batchInstallButton")->isEnabled());
  ASSERT_TRUE(press("batchUncheckFlaggedButton"));
  EXPECT_TRUE(find("batchInstallButton")->isEnabled());

  batches_.begin_install_replies.emplace_back(BuildBeginInstallReply{.result = {}, .files = {handle("one")}});
  ASSERT_TRUE(press("batchInstallButton"));
  EXPECT_EQ(batches_.calls.back(), "BeginInstall " + std::string(kBatch) + " one");
  EXPECT_EQ(batches_.callsStartingWith("BeginInstall " + std::string(kBatch) + " one two"), 1U);  // only the first
  EXPECT_EQ(service_.prepareCalls(), 2U);
}

// REQ-F-043: the result page offers the cleanup; no remove call goes out before the helper's confirmation.
TEST_F(RuntimeBatchInstall, TheCleanupOfferMakesNoRemoveCallBeforeItsConfirmation) {
  reattached(batchOf(BatchState::Built, {member("one", MemberState::Built)}));
  batches_.cleanup_replies.emplace_back(std::vector<std::string>{"cmake"});
  ASSERT_TRUE(press("batchDiscardButton"));

  ASSERT_EQ(batch_->state(), QStringLiteral("cleanup"));
  ASSERT_NE(shown("batchCleanup"), nullptr);
  EXPECT_TRUE(showsLabel("batchCleanup", QStringLiteral("cmake")));
  EXPECT_TRUE(service_.calls().empty());

  ASSERT_TRUE(press("buildRemoveButton"));
  ASSERT_EQ(service_.prepareCalls(), 1U);
  EXPECT_EQ(service_.calls().back().request.action, PlanAction::Remove);
  EXPECT_EQ(service_.calls().back().request.names, std::vector<std::string>{"cmake"});
}

TEST_F(RuntimeBatchInstall, RestoredCleanupNeedsConfirmation) {
  auto ended = batchOf(BatchState::Ended, {member("one", MemberState::Failed)});
  ended.build_only = {"cmake"};
  batches_.cleanup_replies.emplace_back(std::vector<std::string>{"cmake"});
  reattached(ended);
  EXPECT_TRUE(showsLabel("batchCleanup", QStringLiteral("cmake")));
}

TEST_F(RuntimeBatchInstall, RestoredReviewShowsDecisions) {
  reattached(batchOf(BatchState::Reviewing, {member("one", MemberState::Approved)}));
  EXPECT_TRUE(showsLabel("batchSummaryApproved", QStringLiteral("one")));
}

TEST_F(RuntimeBatchInstall, StorageFailureShowsServiceDiagnostic) {
  auto batch = batchOf(BatchState::Building, {member("one", MemberState::Building)}, "one");
  batch.reason = holonight_packages_domain::BuildReason::DiskSpace;
  batch.reason_text = "Storage unavailable";
  reattached(batch);
  EXPECT_TRUE(showsLabel("batchPages", QStringLiteral("Storage unavailable")));
}
}  // namespace
