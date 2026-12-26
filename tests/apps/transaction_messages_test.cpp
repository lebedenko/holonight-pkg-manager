#include "TransactionMessages.h"

#include <QLocale>

#include <gtest/gtest.h>
#include <utility>
#include <vector>

namespace {

using namespace transaction_messages;
using holonight_packages_domain::kTransactionErrorCodeCount;
using holonight_packages_domain::PlanAction;
using holonight_packages_domain::ProgressPhase;
using holonight_packages_domain::TransactionErrorCode;

TEST(TransactionMessages, EveryTaxonomyCodeHasANonEmptyText) {
  for (std::size_t index = 0; index < kTransactionErrorCodeCount; ++index) {
    const auto code = static_cast<TransactionErrorCode>(index);
    EXPECT_FALSE(failureText(code, {"app"}, PlanAction::Install, false).isEmpty()) << index;
    EXPECT_FALSE(failureText(code, {"app"}, PlanAction::Remove, true).isEmpty()) << index;
  }
}

TEST(TransactionMessages, EveryNoteHasANonEmptyText) {
  for (std::size_t index = 0; index < kNoteCount; ++index) {
    EXPECT_FALSE(noteText(static_cast<Note>(index)).isEmpty()) << index;
  }
}

TEST(TransactionMessages, EveryPhaseHasALabel) {
  for (const auto phase : {
           ProgressPhase::Resolving,
           ProgressPhase::Downloading,
           ProgressPhase::Verifying,
           ProgressPhase::Hooks,
           ProgressPhase::Installing,
           ProgressPhase::Removing,
           ProgressPhase::Done,
       }) {
    EXPECT_FALSE(phaseLabel(phase).isEmpty());
  }
}

TEST(TransactionMessages, PackageNotFoundWordingDependsOnTheAction) {
  const QString install = failureText(TransactionErrorCode::PackageNotFound, {"zz"}, PlanAction::Install, false);
  const QString remove = failureText(TransactionErrorCode::PackageNotFound, {"zz"}, PlanAction::Remove, false);
  EXPECT_NE(install, remove);
  EXPECT_TRUE(install.contains(QStringLiteral("official repositories")));
  EXPECT_TRUE(remove.contains(QStringLiteral("not installed")));
}

TEST(TransactionMessages, TransactionFailedWordingDependsOnWhetherAnythingChanged) {
  EXPECT_NE(failureText(TransactionErrorCode::TransactionFailed, {}, PlanAction::Install, true),
            failureText(TransactionErrorCode::TransactionFailed, {}, PlanAction::Install, false));
}

TEST(TransactionMessages, PartialUpgradeRequiredNamesThePackagesAndPointsToUpdateSystem) {
  const QString text =
      failureText(TransactionErrorCode::PartialUpgradeRequired, {"glibc", "zlib"}, PlanAction::Install, false);
  EXPECT_TRUE(text.contains(QStringLiteral("glibc, zlib")));
  EXPECT_TRUE(text.contains(QStringLiteral("Update system")));  // system-upgrade REQ-F-089
}

TEST(TransactionMessages, BusyReadsAnotherPackageOperationIsRunning) {
  EXPECT_TRUE(failureText(TransactionErrorCode::Busy, {}, PlanAction::Install, false)
                  .contains(QStringLiteral("Another package operation is running")));
}

TEST(TransactionMessages, NamesAreInsertedAsPlainTextWithoutInterpretation) {
  const QString text = failureText(TransactionErrorCode::PackageIgnored, {"<b>x</b>"}, PlanAction::Install, false);
  EXPECT_TRUE(text.contains(QStringLiteral("<b>x</b>")));
}

TEST(TransactionMessages, RemoveConfirmLabelPluralises) {
  EXPECT_EQ(removeConfirmLabel(1), QStringLiteral("Remove 1 package"));
  EXPECT_EQ(removeConfirmLabel(3), QStringLiteral("Remove 3 packages"));
}

// ---- install-provider-choice T-023: the decision forms (DESIGN 8) ----

using holonight_packages_domain::NeedsDecisionChoice;
using holonight_packages_domain::TransactionFailure;
using ChoiceKind = NeedsDecisionChoice::Kind;

TransactionFailure decision(std::vector<NeedsDecisionChoice> choices) {
  return TransactionFailure{.code = TransactionErrorCode::NeedsDecision, .names = {}, .choices = std::move(choices)};
}

NeedsDecisionChoice conflictChoice() {
  return {.kind = ChoiceKind::Conflict, .subject = "pipewire-jack", .candidates = {"pipewire-jack", "jack2"}};
}
NeedsDecisionChoice replaceChoice() {
  return {.kind = ChoiceKind::Replace, .subject = "old-tool", .candidates = {"old-tool", "new-tool"}};
}
NeedsDecisionChoice providerChoice() {
  return {
      .kind = ChoiceKind::Provider,
      .subject = "qt6-multimedia-backend",
      .candidates = {"qt6-multimedia-ffmpeg", "qt6-multimedia-gstreamer"},
  };
}

TEST(TransactionMessages, ConflictFormIsExact) {
  EXPECT_EQ(failureText(decision({conflictChoice()}), PlanAction::Install, true),
            QStringLiteral("pipewire-jack conflicts with installed jack2. Use pacman for it. Nothing was changed."));
}

TEST(TransactionMessages, ReplacementProviderAndMixedFormsAreExact) {
  EXPECT_EQ(failureText(decision({replaceChoice()}), PlanAction::Install, true),
            QStringLiteral("new-tool replaces installed old-tool. Use pacman for it. Nothing was changed."));
  EXPECT_EQ(failureText(decision({providerChoice()}), PlanAction::Install, true),
            QStringLiteral("qt6-multimedia-backend can be provided by more than one package: qt6-multimedia-ffmpeg, "
                           "qt6-multimedia-gstreamer. Use pacman for it. Nothing was changed."));
  EXPECT_EQ(failureText(decision({conflictChoice(), providerChoice()}), PlanAction::Install, true),
            QStringLiteral("The change needs several decisions: pipewire-jack conflicts with installed jack2; "
                           "qt6-multimedia-backend has several providers (qt6-multimedia-ffmpeg, "
                           "qt6-multimedia-gstreamer). Use pacman for it. Nothing was changed."));
  EXPECT_EQ(failureText(decision({}), PlanAction::Install, true),
            QStringLiteral("The change needs a decision that this app does not make. Use pacman for it. Nothing was "
                           "changed."));
}

TEST(TransactionMessages, EveryFormHasItsPlaceholders) {
  // Every name lands in the text once, and a name that looks like a placeholder is not substituted again.
  const NeedsDecisionChoice tricky{.kind = ChoiceKind::Conflict, .subject = "%2", .candidates = {"%2", "b%1"}};
  EXPECT_EQ(failureText(decision({tricky}), PlanAction::Install, true),
            QStringLiteral("%2 conflicts with installed b%1. Use pacman for it. Nothing was changed."));
  for (const auto& choice : {conflictChoice(), replaceChoice(), providerChoice()}) {
    const QString text = failureText(decision({choice}), PlanAction::Install, true);
    EXPECT_FALSE(text.contains(QStringLiteral("%1")) || text.contains(QStringLiteral("%2"))) << text.toStdString();
    for (const auto& name : choice.candidates) {
      EXPECT_TRUE(text.contains(QString::fromStdString(name))) << text.toStdString();
    }
  }
  // Another code keeps its own entry even with choices attached.
  TransactionFailure other = decision({conflictChoice()});
  other.code = TransactionErrorCode::Busy;
  EXPECT_EQ(failureText(other, PlanAction::Install, true),
            failureText(TransactionErrorCode::Busy, {}, PlanAction::Install, true));
}

TEST(TransactionMessages, DataSizeTextIsTheSystemFormatting) {
  EXPECT_EQ(dataSizeText(1048576), QLocale::system().formattedDataSize(1048576));
  EXPECT_EQ(dataSizeText(0), QLocale::system().formattedDataSize(0));
}

}  // namespace
