// aur-bulk-update T-045 (REQ-F-033, REQ-F-035, REQ-F-036): the unattended builds after a reattach, with the log of the
// package that builds, Skip and Cancel batch, in the compiled module and both styles. No pointer or focus input.
#include "runtime_batches.h"

#include <QQuickItem>
#include <QTest>

#include <string>

namespace {

using holonight_packages_domain::BatchState;
using holonight_packages_domain::BuildAttachReply;
using holonight_packages_domain::MemberState;
using holonight_runtime_testing::RuntimeBatches;

class RuntimeBatchProgress : public RuntimeBatches {
 protected:
  // A batch that builds "one", with "two" waiting, adopted at start with two log lines.
  void building() {
    BuildAttachReply attached;
    attached.next_seq = 3;
    attached.live = true;
    attached.lines = {{.sequence = 1, .text = "==> Making package: one"}, {.sequence = 2, .text = "compiling"}};
    pipeline_.attach_replies.emplace_back(attached);
    reattached(batchOf(BatchState::Building,
                       {member("one", MemberState::Building), member("two", MemberState::Approved)}, "one"));
    ASSERT_EQ(batch_->state(), QStringLiteral("building"));
  }
};

// Without an open batch the GUI starts with no batch dialog.
TEST_F(RuntimeBatchProgress, NoOpenBatchShowsNoDialog) {
  loadBatches(QStringLiteral("updates"));
  EXPECT_FALSE(popupOpen("batchDialog"));
}

// REQ-F-033: the batch is shown again with every package, the one that builds and its log from the start.
TEST_F(RuntimeBatchProgress, TheReattachedBatchShowsProgressAndLog) {
  building();
  EXPECT_TRUE(popupOpen("batchDialog"));
  EXPECT_EQ(textOf("batchTitle"), QStringLiteral("Building one"));
  EXPECT_TRUE(showsLabel("batchMember_one", QStringLiteral("Building")));
  EXPECT_TRUE(showsLabel("batchMember_two", QStringLiteral("Approved")));
  EXPECT_EQ(pipeline_.callsStartingWith("Attach " + buildOf("one")), 1U);
  EXPECT_EQ(batch_->log()->count(), 2);
  ASSERT_NE(shown("batchSkipButton"), nullptr);
  EXPECT_TRUE(find("batchSkipButton")->isEnabled());
}

// REQ-F-036: Cancel batch asks inside the page, then cancels; the packages not built show the reason.
TEST_F(RuntimeBatchProgress, TheCancelControlAndTheCancelledReasonShow) {
  building();
  ASSERT_TRUE(press("batchCancelBatchButton"));
  ASSERT_NE(shown("batchCancelConfirmation"), nullptr);
  EXPECT_EQ(batches_.callsStartingWith("Cancel"), 0U);  // no call before the confirmation
  EXPECT_TRUE(service_.calls().empty());

  ASSERT_TRUE(press("batchConfirmCancelButton"));
  EXPECT_EQ(batches_.callsStartingWith("Cancel " + std::string(kBatch)), 1U);
  batches_.emitBatch(batchOf(BatchState::Built, {
                                                    member("one", MemberState::Built),
                                                    member("two", MemberState::Cancelled, "batch cancelled"),
                                                }));
  deliver();
  ASSERT_EQ(batch_->state(), QStringLiteral("built"));
  EXPECT_TRUE(showsLabel("batchInstallNotBuilt", QStringLiteral("batch cancelled")));
  ASSERT_NE(shown("batchInstallButton"), nullptr);  // what was built can still be installed
}

// REQ-F-035: Skip this package acts on the package that builds now; the service's reason is shown.
TEST_F(RuntimeBatchProgress, TheSkipControlShowsTheSkippedReason) {
  building();
  ASSERT_TRUE(press("batchSkipButton"));
  EXPECT_EQ(batches_.callsStartingWith("Skip " + std::string(kBatch)), 1U);
  batches_.emitBatch(batchOf(
      BatchState::Building,
      {member("one", MemberState::Skipped, "skipped by the user"), member("two", MemberState::Building)}, "two"));
  deliver();
  EXPECT_TRUE(showsLabel("batchMember_one", QStringLiteral("skipped by the user")));
  EXPECT_EQ(textOf("batchTitle"), QStringLiteral("Building two"));
}

}  // namespace
