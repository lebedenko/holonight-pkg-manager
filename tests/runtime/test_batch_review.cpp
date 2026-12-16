// aur-bulk-update T-044 (REQ-F-015, REQ-F-016, REQ-F-019, REQ-F-020, REQ-F-023): the trust notice, the review of each
// package with "N of M", Back, and the summary, in the compiled module and both styles. No pointer or focus input.
#include "runtime_batches.h"

#include <QQuickItem>
#include <QTest>

#include <string>
#include <vector>

namespace {

using holonight_packages_domain::BatchState;
using holonight_packages_domain::MemberState;
using holonight_runtime_testing::kFixtureNotice;
using holonight_runtime_testing::RuntimeBatches;

class RuntimeBatchReview : public RuntimeBatches {
 protected:
  static std::vector<holonight_packages_domain::MemberSummary> three() {
    return {
        member("one", MemberState::Pending),
        member("two", MemberState::Pending),
        member("three", MemberState::Pending),
    };
  }
};

// REQ-F-023: the descriptor's notice is shown once before the first review; nothing is pre-checked before it.
TEST_F(RuntimeBatchReview, TheNoticeShowsBeforeTheFirstReview) {
  loadBatches(QStringLiteral("updates"));
  toNotice(three());

  EXPECT_TRUE(popupOpen("batchDialog"));
  EXPECT_EQ(textOf("buildTrustNotice"), QString::fromLatin1(kFixtureNotice));
  EXPECT_EQ(batches_.callsStartingWith("Plan"), 0U);
  ASSERT_NE(shown("buildContinueButton"), nullptr);
}

// REQ-F-015: the counter runs over the packages to review, one at a time.
TEST_F(RuntimeBatchReview, TheCounterRunsOneOfThreeToThreeOfThree) {
  loadBatches(QStringLiteral("updates"));
  toReview(three());

  EXPECT_EQ(textOf("batchReviewCounter"), QStringLiteral("1 of 3"));
  EXPECT_EQ(textOf("batchReviewPackage"), QStringLiteral("one"));
  ASSERT_TRUE(press("batchApproveButton"));
  EXPECT_EQ(textOf("batchReviewCounter"), QStringLiteral("2 of 3"));
  EXPECT_EQ(textOf("batchReviewPackage"), QStringLiteral("two"));
  ASSERT_TRUE(press("batchApproveButton"));
  EXPECT_EQ(textOf("batchReviewCounter"), QStringLiteral("3 of 3"));
  EXPECT_EQ(textOf("batchReviewPackage"), QStringLiteral("three"));
  EXPECT_EQ(batches_.callsStartingWith("Decide " + std::string(kBatch) + " one approve"), 1U);
  EXPECT_EQ(batches_.callsStartingWith("Decide " + std::string(kBatch) + " two approve"), 1U);
}

// REQ-F-019: Back shows the previous package with its present decision; Next goes on without deciding again.
TEST_F(RuntimeBatchReview, BackShowsTheApprovedFirstMember) {
  loadBatches(QStringLiteral("updates"));
  toReview(three());
  ASSERT_TRUE(press("batchApproveButton"));
  ASSERT_EQ(textOf("batchReviewPackage"), QStringLiteral("two"));

  queueReview("one");
  ASSERT_TRUE(press("batchBackButton"));
  EXPECT_EQ(textOf("batchReviewPackage"), QStringLiteral("one"));
  EXPECT_EQ(textOf("batchReviewCounter"), QStringLiteral("1 of 3"));
  EXPECT_EQ(textOf("batchReviewDecision"), QStringLiteral("You approved this commit."));
  ASSERT_NE(shown("batchNextButton"), nullptr);

  queueReview("two");
  ASSERT_TRUE(press("batchNextButton"));
  EXPECT_EQ(textOf("batchReviewPackage"), QStringLiteral("two"));
  EXPECT_EQ(batches_.callsStartingWith("Decide"), 1U);
}

// REQ-F-020, DESIGN 8: the summary lists the approved, the dropped and the refused packages with their reasons.
TEST_F(RuntimeBatchReview, TheSummaryListsApprovedDroppedAndRefusedWithReasons) {
  const std::string refusal = "needs bar >= 2, which this batch is updating; update bar first, then three";
  loadBatches(QStringLiteral("updates"));
  toReview({
      member("one", MemberState::Pending),
      member("two", MemberState::Pending),
      member("three", MemberState::Refused, refusal),
  });
  EXPECT_EQ(textOf("batchReviewCounter"), QStringLiteral("1 of 2"));
  ASSERT_TRUE(press("batchApproveButton"));
  ASSERT_TRUE(press("batchDropButton"));
  ASSERT_EQ(batch_->state(), QStringLiteral("summary"));

  batches_.emitBatch(batchOf(BatchState::Reviewing, {
                                                        member("one", MemberState::Approved),
                                                        member("two", MemberState::Dropped, "dropped by the user"),
                                                        member("three", MemberState::Refused, refusal),
                                                    }));
  deliver();
  ASSERT_EQ(batch_->state(), QStringLiteral("summary"));
  EXPECT_TRUE(showsLabel("batchSummaryApproved", QStringLiteral("one")));
  EXPECT_TRUE(showsLabel("batchSummaryApproved", QStringLiteral("Approved: 1")));
  EXPECT_TRUE(showsLabel("batchSummaryDropped", QStringLiteral("dropped by the user")));
  EXPECT_TRUE(showsLabel("batchSummaryRefused", QString::fromStdString(refusal)));
  ASSERT_NE(shown("batchContinueButton"), nullptr);
}

}  // namespace
