// aur-bulk-update T-042, T-043 (REQ-F-001..004, REQ-F-013, REQ-F-033, REQ-F-045): the batch checklist, the toolchain
// offer, the "Update all AUR packages" action and the batch indicator, in the compiled module and both styles. No
// pointer or focus input (REQ-C-008).
#include "runtime_batches.h"

#include <QQuickItem>
#include <QTest>

#include <string>
#include <vector>

namespace {

using holonight_packages_domain::AurClassification;
using holonight_packages_domain::AurEntry;
using holonight_packages_domain::AurStatus;
using holonight_packages_domain::BatchBeginReply;
using holonight_packages_domain::BatchState;
using holonight_packages_domain::CandidateSummary;
using holonight_packages_domain::InstallReason;
using holonight_packages_domain::MemberState;
using holonight_packages_domain::PlanAction;
using holonight_runtime_testing::RuntimeBatches;
using holonight_runtime_testing::visualObject;

AurEntry aurEntry(const std::string& name, AurClassification classification) {
  return {
      .name = name,
      .classification = classification,
      .installed_version = "0.9-1",
      .aur_version = "1.0-1",
      .package_base = name,
      .maintainer = "someone",
      .out_of_date = {},
      .last_lookup_at = 1'764'400'000,
      .last_error = {},
  };
}

class RuntimeBatchChecklist : public RuntimeBatches {
 protected:
  // The Updates page with the AUR group of `entries`.
  void updatesWith(std::vector<AurEntry> entries, unsigned count) {
    loadBatches(QStringLiteral("updates"), AurStatus{.link_templates = {}, .entries = std::move(entries)});
    updateStatus().setValues(true, 0, QStringLiteral("ready"));
    updateStatus().setExternalUpdates({{QStringLiteral("aur"), count}});
    QCoreApplication::processEvents();
  }
};

// REQ-F-002: a split package is one row that names every package it updates.
TEST_F(RuntimeBatchChecklist, TheSplitRowListsBothNames) {
  loadBatches(QStringLiteral("updates"));
  checklist({candidate("foo", {"foo", "foo-libs"}), candidate("bar")});

  EXPECT_TRUE(popupOpen("batchDialog"));
  ASSERT_NE(shown("batchMember_foo"), nullptr);
  EXPECT_TRUE(showsLabel("batchMember_foo", QStringLiteral("foo, foo-libs")));
  EXPECT_TRUE(showsLabel("batchMember_foo", QStringLiteral("0.9-1 → 1.0-1")));
  auto* plain = inside("batchMember_bar", "batchMemberPackages");  // one package: no second line of names
  ASSERT_NE(plain, nullptr);
  EXPECT_FALSE(plain->isVisible());
}

// REQ-F-003, REQ-F-004: every row starts checked; the count follows an uncheck and shows no size.
TEST_F(RuntimeBatchChecklist, TheCountChangesWithAnUncheck) {
  loadBatches(QStringLiteral("updates"));
  checklist({candidate("foo", {"foo", "foo-libs"}), candidate("bar")});

  EXPECT_EQ(textOf("batchChecklistCount"), QStringLiteral("2 packages, 3 package files"));
  toggle(inside("batchMember_bar", "batchMemberSelect"));
  EXPECT_EQ(textOf("batchChecklistCount"), QStringLiteral("1 packages, 2 package files"));
  ASSERT_TRUE(press("batchStartButton"));
  EXPECT_EQ(batches_.callsStartingWith("Begin foo"), 1U);
  EXPECT_EQ(batches_.callsStartingWith("Begin foo bar"), 0U);  // the unchecked row is not sent
}

// REQ-F-045: above 16 package files Start is disabled and the limit is named.
TEST_F(RuntimeBatchChecklist, StartIsDisabledAboveSixteenFiles) {
  loadBatches(QStringLiteral("updates"));
  checklist({
      candidate("big", {"a", "b", "c", "d", "e", "f", "g", "h", "i"}),
      candidate("large", {"j", "k", "l", "m", "n", "o", "p", "q"}),
  });

  ASSERT_NE(shown("batchStartButton"), nullptr);
  EXPECT_FALSE(find("batchStartButton")->isEnabled());
  EXPECT_EQ(textOf("batchLimitText"), QString::fromLatin1(BatchController::kLimitText));
  toggle(inside("batchMember_large", "batchMemberSelect"));
  EXPECT_TRUE(find("batchStartButton")->isEnabled());
  EXPECT_TRUE(textOf("batchLimitText").isEmpty());
}

// REQ-F-013: one toolchain offer for the batch, before any review, naming each missing tool once.
TEST_F(RuntimeBatchChecklist, TheToolchainOfferShowsOnceInBothStyles) {
  loadBatches(QStringLiteral("updates"));
  checklist({candidate("foo"), candidate("bar")});
  batches_.begin_replies.emplace_back(BatchBeginReply{.result = {}, .batch = kBatch, .toolchain_missing = {"git"}});
  batches_.get_replies.emplace_back(holonight_packages_domain::BatchGetReply{
      .result = {},
      .batch = batchOf(BatchState::Created, {member("foo", MemberState::Queued), member("bar", MemberState::Queued)}),
  });
  ASSERT_TRUE(press("batchStartButton"));

  ASSERT_EQ(batch_->state(), QStringLiteral("toolchainOffer"));
  EXPECT_TRUE(popupOpen("batchDialog"));
  ASSERT_NE(shown("buildToolchainList"), nullptr);
  EXPECT_TRUE(showsLabel("buildToolchainList", QStringLiteral("git")));
  EXPECT_EQ(batches_.callsStartingWith("Plan"), 0U);  // no pre-check before the tools

  ASSERT_TRUE(press("buildToolchainInstallButton"));
  ASSERT_EQ(service_.prepareCalls(), 1U);
  const auto& request = service_.calls().back().request;
  EXPECT_EQ(request.action, PlanAction::Install);
  EXPECT_EQ(request.names, std::vector<std::string>{"git"});
  EXPECT_EQ(request.reason, InstallReason::Explicit);
  EXPECT_EQ(transactions_.title(), QStringLiteral("Install build tools"));
}

// REQ-F-001: two AUR updates show "Update all AUR packages" on the AUR group; zero updates show none.
TEST_F(RuntimeBatchChecklist, TheActionShowsOnlyWithUpdatesInBothStyles) {
  updatesWith({aurEntry("one", AurClassification::AurUpdate), aurEntry("two", AurClassification::AurUpdate)}, 2U);
  auto* group = shown("externalUpdateGroup_aur");
  ASSERT_NE(group, nullptr);
  auto* bulk = visualObject(*group, QStringLiteral("externalUpdateBulkButton"));
  ASSERT_NE(bulk, nullptr);
  EXPECT_TRUE(bulk->isVisible());
  EXPECT_EQ(bulk->property("text").toString(), QStringLiteral("Update all AUR packages"));

  batches_.candidate_replies.emplace_back(std::vector<CandidateSummary>{candidate("one"), candidate("two")});
  ASSERT_TRUE(click(bulk));
  deliver();
  EXPECT_EQ(batches_.callsStartingWith("ListCandidates"), 1U);
  EXPECT_EQ(batch_->state(), QStringLiteral("checklist"));
  EXPECT_TRUE(popupOpen("batchDialog"));
  EXPECT_FALSE(bulk->isEnabled());  // one batch at a time

  external_.setStatus(AurStatus{
      .link_templates = {},
      .entries = {aurEntry("one", AurClassification::UpToDate), aurEntry("dev-git", AurClassification::Development)},
  });
  QCoreApplication::processEvents();
  auto* after = shown("externalUpdateGroup_aur");
  ASSERT_NE(after, nullptr);
  EXPECT_EQ(visualObject(*after, QStringLiteral("externalUpdateBulkButton")), nullptr);
}

// REQ-F-033: a batch that builds when the GUI starts is shown again; hidden, the indicator brings it back.
TEST_F(RuntimeBatchChecklist, ABuildingBatchShowsTheIndicatorWhenHidden) {
  reattached(batchOf(BatchState::Building, {member("one", MemberState::Building), member("two", MemberState::Approved)},
                     "one"));
  ASSERT_EQ(batch_->state(), QStringLiteral("building"));
  EXPECT_TRUE(popupOpen("batchDialog"));
  EXPECT_EQ(find("batchIndicator"), nullptr);

  ASSERT_TRUE(press("batchHideButton"));
  EXPECT_FALSE(popupOpen("batchDialog"));
  auto* indicator = shown("batchIndicator");
  ASSERT_NE(indicator, nullptr);
  EXPECT_TRUE(indicator->property("text").toString().startsWith(QStringLiteral("AUR updates: ")));
  ASSERT_TRUE(press("batchIndicator"));
  EXPECT_TRUE(popupOpen("batchDialog"));
  EXPECT_EQ(batches_.callsStartingWith("Cancel"), 0U);  // hiding never ends the batch
}

}  // namespace
