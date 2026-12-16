#pragma once

// aur-bulk-update DESIGN 10.1, T-042..T-047: the workspace with the batch view-model over a scripted
// FakeBatchesClient, the build rig's FakeBuildsClient (a member's review and log) and the real TransactionController
// over a FakeTransactionService, on top of the 4b build fixture (MockPackageSource and the real presentation and
// filter models). Replies are delivered by the test; buttons are activated by emitting their signals. No pointer or
// focus input (REQ-C-008).
#include "BatchController.h"
#include "fake_batches_client.h"
#include "runtime_builds.h"

#include <QQuickItem>
#include <QTest>

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace holonight_runtime_testing {

class RuntimeBatches : public RuntimeBuilds {
 protected:
  static constexpr const char* kBatch = "fedcba9876543210fedcba9876543210";

  // The workspace on `page` with the batch view-model. It lists the open batches when it is made: queue a List reply
  // first to reattach one.
  void loadBatches(const QString& page, const holonight_packages_domain::AurStatus& status = {}) {
    batch_ = std::make_unique<BatchController>(batches_, pipeline_, transactions_,
                                               [] { return std::string(kFixtureNotice); });
    batch_->setAurStatus(status);
    extra_properties_.insert(QStringLiteral("batchController"), QVariant::fromValue(batch_.get()));
    loadBuilds(page, status);
  }

  void deliver() override {
    for (int round = 0; round < 20 && (batches_.pending() > 0 || pipeline_.pending() > 0 || round == 0); ++round) {
      batches_.deliver();
      RuntimeBuilds::deliver();
    }
  }

  // The QML is dropped before the controller it refers to is destroyed.
  void TearDown() override {
    RuntimeBuilds::TearDown();
    view()->setSource(QUrl());
    batch_.reset();
  }

  static holonight_packages_domain::CandidateSummary candidate(const std::string& pkgbase,
                                                               std::vector<std::string> pkgnames = {}) {
    if (pkgnames.empty()) {
      pkgnames = {pkgbase};
    }
    return {
        .candidate =
            {
                .pkgbase = pkgbase,
                .pkgnames = std::move(pkgnames),
                .installed_version = "0.9-1",
                .aur_version = "1.0-1",
                .disabled = false,
                .reason = {},
            },
        .reason_text = {},
    };
  }

  static std::string buildOf(const std::string& pkgbase) { return std::string(31, 'a') + pkgbase.front(); }

  static holonight_packages_domain::MemberSummary member(const std::string& pkgbase,
                                                         holonight_packages_domain::MemberState state,
                                                         std::string reason_text = {}) {
    return {
        .pkgbase = pkgbase,
        .pkgnames = {pkgbase},
        .build = buildOf(pkgbase),
        .state = state,
        .reason = {},
        .reason_text = std::move(reason_text),
        .installed_version = "0.9-1",
        .new_version = "1.0-1",
    };
  }

  static holonight_packages_domain::BatchSummary batchOf(holonight_packages_domain::BatchState state,
                                                         std::vector<holonight_packages_domain::MemberSummary> members,
                                                         std::string current = {}) {
    return {
        .id = kBatch,
        .state = state,
        .reason = {},
        .reason_text = {},
        .current = std::move(current),
        .created_at = 1,
        .ended_at = 0,
        .members = std::move(members),
        .build_only = {},
    };
  }

  // The plan and files of a member's review (its text is the fake's empty default).
  void queueReview(const std::string& pkgbase) {
    holonight_packages_domain::BuildPlanReply planned;
    planned.summary = summary(pkgbase, holonight_packages_domain::BuildState::Reviewing);
    planned.summary.id = buildOf(pkgbase);
    pipeline_.review_plan_replies.emplace_back(planned);
    pipeline_.review_files_replies.emplace_back(
        holonight_packages_domain::BuildReviewFilesReply{.result = {}, .files = {file("PKGBUILD")}});
  }

  // The checklist with `rows`.
  void checklist(std::vector<holonight_packages_domain::CandidateSummary> rows) {
    batches_.candidate_replies.emplace_back(std::move(rows));
    ASSERT_TRUE(batch_->openChecklist());
    deliver();
    ASSERT_EQ(batch_->state(), QStringLiteral("checklist"));
  }

  // From the checklist of `members` to the trust notice (Begin with no missing tool).
  void toNotice(const std::vector<holonight_packages_domain::MemberSummary>& members) {
    std::vector<holonight_packages_domain::CandidateSummary> rows;
    rows.reserve(members.size());
    for (const auto& entry : members) {
      rows.push_back(candidate(entry.pkgbase));
    }
    checklist(std::move(rows));
    batches_.begin_replies.emplace_back(
        holonight_packages_domain::BatchBeginReply{.result = {}, .batch = kBatch, .toolchain_missing = {}});
    batches_.get_replies.emplace_back(holonight_packages_domain::BatchGetReply{
        .result = {},
        .batch = batchOf(holonight_packages_domain::BatchState::Created, members),
    });
    ASSERT_TRUE(press("batchStartButton"));
    ASSERT_EQ(batch_->state(), QStringLiteral("notice"));
  }

  // Through the notice and the pre-checks to the review of the first pending member.
  void toReview(const std::vector<holonight_packages_domain::MemberSummary>& members) {
    toNotice(members);
    batches_.get_replies.emplace_back(holonight_packages_domain::BatchGetReply{
        .result = {},
        .batch = batchOf(holonight_packages_domain::BatchState::Planning, members),
    });
    ASSERT_TRUE(press("buildContinueButton"));
    ASSERT_EQ(batch_->state(), QStringLiteral("preparing"));
    for (const auto& entry : members) {
      if (entry.state == holonight_packages_domain::MemberState::Pending) {
        queueReview(entry.pkgbase);
      }
    }
    batches_.emitBatch(batchOf(holonight_packages_domain::BatchState::Reviewing, members));
    deliver();
    ASSERT_EQ(batch_->state(), QStringLiteral("reviewing"));
  }

  // A batch adopted at start in `state`.
  void reattached(const holonight_packages_domain::BatchSummary& batch,
                  const QString& page = QStringLiteral("updates")) {
    batches_.list_replies.emplace_back(std::vector{batch});
    loadBatches(page);
  }

  // Checks a check box the way its toggle does, without pointer input.
  static void toggle(QQuickItem* box) {
    ASSERT_NE(box, nullptr);
    ASSERT_TRUE(QMetaObject::invokeMethod(box, "toggle"));
    ASSERT_TRUE(QMetaObject::invokeMethod(box, "toggled"));
    QCoreApplication::processEvents();
  }

  // A visible item `name` inside the visible item `container`.
  QQuickItem* inside(const char* container, const char* name) {
    auto* root = shown(container);
    return root == nullptr ? nullptr : visualObject(*root, QString::fromLatin1(name));
  }

  holonight_packages_testing::FakeBatchesClient batches_;
  std::unique_ptr<BatchController> batch_;
};

}  // namespace holonight_runtime_testing
