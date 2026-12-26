#include "TransactionController.h"
#include "fake_package_list_refresh.h"
#include "fake_transaction_service.h"
#include "manifest.h"

#include <QLocale>
#include <QMetaEnum>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <gtest/gtest.h>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace holonight_packages_domain;
using holonight_packages_testing::FakePackageListRefresh;
using holonight_packages_testing::FakeTransactionService;
using State = TransactionController::State;

ResolvedPlan installPlan() {
  ResolvedPlan plan;
  plan.action = PlanAction::Install;
  plan.changes = {
      PlannedChange{
          .name = "app",
          .kind = ChangeKind::Target,
          .old_version = "",
          .new_version = "1-1",
          .repository = "extra",
      },
      PlannedChange{
          .name = "lib",
          .kind = ChangeKind::Dependency,
          .old_version = "",
          .new_version = "2-1",
          .repository = "core",
      },
  };
  plan.hooks = {HookPreview{.name = "ldconfig", .conditional = true}};
  return plan;
}

ResolvedPlan removePlan() {
  ResolvedPlan plan;
  plan.action = PlanAction::Remove;
  plan.changes = {
      PlannedChange{
          .name = "app",
          .kind = ChangeKind::Target,
          .old_version = "1-1",
          .new_version = "",
          .repository = "",
      },
      PlannedChange{
          .name = "lib",
          .kind = ChangeKind::Orphan,
          .old_version = "2-1",
          .new_version = "",
          .repository = "",
      },
      PlannedChange{
          .name = "util",
          .kind = ChangeKind::Orphan,
          .old_version = "3-1",
          .new_version = "",
          .repository = "",
      },
  };
  return plan;
}

class ControllerFixture : public testing::Test {
 public:
  ControllerFixture() : controller(service, refresh) {}

  void toPreviewed(const ResolvedPlan& plan, bool remove = false) {
    ASSERT_TRUE(remove ? controller.requestRemove(QStringLiteral("app"))
                       : controller.requestInstall(QStringLiteral("app")));
    ASSERT_TRUE(service.completePrepare(FakeTransactionService::previewOf("plan-1", plan)));
    ASSERT_EQ(controller.state(), State::Previewed);
  }
  void toExecuting() {
    toPreviewed(installPlan());
    controller.confirm();
    service.emitProgress("plan-1",
                         ProgressUpdate{.phase = ProgressPhase::Downloading, .current = 3, .total = 10, .item = "foo"});
    ASSERT_EQ(controller.state(), State::Executing);
  }

  FakeTransactionService service;
  FakePackageListRefresh refresh;
  TransactionController controller;
};

class TransactionControllerPreview : public ControllerFixture {};
class TransactionControllerResult : public ControllerFixture {};
class TransactionIsolation : public ControllerFixture {};

// ---- install-provider-choice T-025, T-026, T-028 ----

using ChoiceKind = NeedsDecisionChoice::Kind;

FakeTransactionService::PrepareReply decisionReply(std::vector<NeedsDecisionChoice> choices) {
  return std::unexpected(ServiceError{
      .kind = ServiceError::Kind::Refused,
      .failure =
          TransactionFailure{.code = TransactionErrorCode::NeedsDecision, .names = {}, .choices = std::move(choices)},
  });
}

NeedsDecisionChoice providerOf(std::string subject, std::vector<std::string> candidates) {
  return {.kind = ChoiceKind::Provider, .subject = std::move(subject), .candidates = std::move(candidates)};
}

NeedsDecisionChoice multimediaBackend() {
  return providerOf("qt6-multimedia-backend", {"qt6-multimedia-ffmpeg", "qt6-multimedia-gstreamer"});
}

class TransactionControllerTest : public ControllerFixture {
 public:
  TransactionControllerTest() { service.setVersion(std::uint32_t{6}); }

  void toChoosing(std::vector<NeedsDecisionChoice> choices) {
    ASSERT_TRUE(controller.requestInstall(QStringLiteral("okular")));
    ASSERT_TRUE(service.completePrepare(decisionReply(std::move(choices))));
    service.completeProbes();
    ASSERT_EQ(controller.state(), State::ChoosingProvider);
  }
  void refuseWith(std::vector<NeedsDecisionChoice> choices) {
    ASSERT_TRUE(controller.requestInstall(QStringLiteral("okular")));
    ASSERT_TRUE(service.completePrepare(decisionReply(std::move(choices))));
    service.completeProbes();
    ASSERT_EQ(controller.state(), State::Refused);
  }
  [[nodiscard]] static QStringList candidateNames(const QVariant& group) {
    QStringList names;
    for (const QVariant& candidate : group.toMap().value(QStringLiteral("candidates")).toList()) {
      names.push_back(candidate.toMap().value(QStringLiteral("name")).toString());
    }
    return names;
  }
  [[nodiscard]] static QString detailOf(const QVariant& group, qsizetype index) {
    return group.toMap()
        .value(QStringLiteral("candidates"))
        .toList()
        .at(index)
        .toMap()
        .value(QStringLiteral("detail"))
        .toString();
  }
  void previewWithTotals(PlanTotals totals, bool remove = false) {
    toPreviewed(remove ? removePlan() : installPlan(), remove);
    ASSERT_TRUE(service.completeTotals(totals));
  }
};

TEST_F(TransactionControllerTest, FirstGroupInHelperOrderWithFirstPreselected) {
  toChoosing({multimediaBackend(), providerOf("pager", {"less", "most"})});
  EXPECT_EQ(controller.page(), TransactionController::Page::Choice);
  EXPECT_EQ(controller.actions(), (QStringList{QStringLiteral("continue"), QStringLiteral("cancel")}));
  const QVariantList groups = controller.providerGroups();
  ASSERT_EQ(groups.size(), 1);
  EXPECT_EQ(groups.at(0).toMap().value(QStringLiteral("subject")).toString(), QStringLiteral("qt6-multimedia-backend"));
  // The first candidate of each group is the helper's first, the one pacman would take (the page checks it).
  EXPECT_EQ(candidateNames(groups.at(0)),
            (QStringList{QStringLiteral("qt6-multimedia-ffmpeg"), QStringLiteral("qt6-multimedia-gstreamer")}));
  EXPECT_TRUE(controller.closable());
  EXPECT_FALSE(controller.allowAction());
}

TEST_F(TransactionControllerTest, CandidateMetadataOnlyWhereTheCatalogListsIt) {
  controller.setCandidateLookup([](std::string_view name) -> std::optional<SyncPackage> {
    if (name != "qt6-multimedia-ffmpeg") {
      return std::nullopt;
    }
    SyncPackage package;
    package.name = "qt6-multimedia-ffmpeg";
    package.repository = "extra";
    package.version = "6.8.1-1";
    package.description = "FFMPEG backend for qtmultimedia";
    return package;
  });
  toChoosing({multimediaBackend()});
  const QVariant group = controller.providerGroups().front();
  EXPECT_EQ(detailOf(group, 0), QStringLiteral("extra 6.8.1-1 \u2014 FFMPEG backend for qtmultimedia"));
  EXPECT_TRUE(detailOf(group, 1).isEmpty());

  controller.dismiss();
  controller.setCandidateLookup({});  // no lookup: names only
  toChoosing({multimediaBackend()});
  EXPECT_TRUE(detailOf(controller.providerGroups().front(), 0).isEmpty());
}

TEST_F(TransactionControllerTest, ContinueProvidersSendsTheAccumulatedMap) {
  toChoosing({multimediaBackend(), providerOf("pager", {"less", "most"})});
  controller.continueProviders({QStringLiteral("qt6-multimedia-gstreamer"), QStringLiteral("extra")});  // wrong size
  controller.continueProviders({QStringLiteral("not-a-candidate")});
  EXPECT_EQ(service.prepareCalls(), 1U);
  controller.continueProviders({QStringLiteral("qt6-multimedia-gstreamer")});
  EXPECT_EQ(controller.state(), State::Preparing);
  EXPECT_TRUE(controller.providerGroups().isEmpty());
  ASSERT_TRUE(service.completePrepare(decisionReply({providerOf("pager", {"less", "most"})})));
  service.completeProbes();
  ASSERT_EQ(controller.state(), State::ChoosingProvider);
  ASSERT_EQ(controller.providerGroups().size(), 1);
  EXPECT_EQ(candidateNames(controller.providerGroups().front()),
            (QStringList{QStringLiteral("less"), QStringLiteral("most")}));
  controller.continueProviders({QStringLiteral("most")});
  ASSERT_EQ(service.prepareCalls(), 3U);
  const std::map<std::string, std::string> expected{
      {"pager", "most"},
      {"qt6-multimedia-backend", "qt6-multimedia-gstreamer"},
  };
  EXPECT_EQ(service.calls().back().request.providers, expected);
  EXPECT_EQ(service.calls().back().request.names, std::vector<std::string>{"okular"});
}

TEST_F(TransactionControllerTest, CancelOnFirstPageRecordsNoRequest) {
  toChoosing({multimediaBackend()});
  const auto calls = service.calls().size();
  controller.dismiss();
  EXPECT_EQ(controller.state(), State::Idle);
  EXPECT_EQ(controller.page(), TransactionController::Page::None);
  EXPECT_EQ(service.calls().size(), calls);
  EXPECT_TRUE(controller.providerGroups().isEmpty());
}

TEST_F(TransactionControllerTest, ConflictRefusalNamesBothPackages) {
  refuseWith({{.kind = ChoiceKind::Conflict, .subject = "pipewire-jack", .candidates = {"pipewire-jack", "jack2"}}});
  EXPECT_EQ(controller.message(),
            QStringLiteral("pipewire-jack conflicts with installed jack2. Use pacman for it. Nothing was changed."));
  EXPECT_EQ(controller.page(), TransactionController::Page::Result);
}

TEST_F(TransactionControllerTest, ReplacementRefusalUsesTheReplacementForm) {
  refuseWith({{.kind = ChoiceKind::Replace, .subject = "old-tool", .candidates = {"old-tool", "new-tool"}}});
  EXPECT_EQ(controller.message(),
            QStringLiteral("new-tool replaces installed old-tool. Use pacman for it. Nothing was changed."));
}

TEST_F(TransactionControllerTest, MixedProviderAndConflictShowsTheMixedFormAndNoPage) {
  refuseWith({
      {.kind = ChoiceKind::Conflict, .subject = "pipewire-jack", .candidates = {"pipewire-jack", "jack2"}},
      multimediaBackend(),
  });
  EXPECT_EQ(controller.message(),
            QStringLiteral("The change needs several decisions: pipewire-jack conflicts with installed jack2; "
                           "qt6-multimedia-backend has several providers (qt6-multimedia-ffmpeg, "
                           "qt6-multimedia-gstreamer). Use pacman for it. Nothing was changed."));
  EXPECT_EQ(service.probeCalls(), 0U);
  EXPECT_TRUE(controller.providerGroups().isEmpty());
}

TEST_F(TransactionControllerTest, VersionFiveProviderShowsTheProviderFormNotAPage) {
  service.setVersion(std::uint32_t{5});
  refuseWith({multimediaBackend()});
  EXPECT_EQ(controller.message(),
            QStringLiteral("qt6-multimedia-backend can be provided by more than one package: qt6-multimedia-ffmpeg, "
                           "qt6-multimedia-gstreamer. Use pacman for it. Nothing was changed."));
  EXPECT_EQ(controller.page(), TransactionController::Page::Result);
}

// T-027: the build and batch plans go through requestPlan, which never offers a choice page or sends providers.
TEST_F(TransactionControllerTest, PlanRequestsRefuseAProviderQuestionWithoutAPage) {
  using holonight_packages_application::HelperPlanEnd;
  using holonight_packages_application::HelperPlanPurpose;
  std::optional<HelperPlanEnd> ended;
  ASSERT_TRUE(controller.requestPlan(
      PlanRequest{.action = PlanAction::Install, .names = {"cmake"}, .reason = InstallReason::Dependency},
      HelperPlanPurpose::Dependencies, [&ended](HelperPlanEnd end) { ended = end; }));
  ASSERT_TRUE(service.completePrepare(decisionReply({multimediaBackend()})));
  EXPECT_EQ(controller.state(), State::Refused);
  EXPECT_EQ(service.probeCalls(), 0U);
  EXPECT_EQ(controller.message(),
            QStringLiteral("qt6-multimedia-backend can be provided by more than one package: qt6-multimedia-ffmpeg, "
                           "qt6-multimedia-gstreamer. Use pacman for it. Nothing was changed."));
  controller.dismiss();
  EXPECT_EQ(ended, std::optional{HelperPlanEnd::Refused});
  ASSERT_TRUE(controller.lastFailure().has_value());
  EXPECT_EQ(controller.lastFailure()->code, TransactionErrorCode::NeedsDecision);
  for (const auto& call : service.calls()) {
    EXPECT_TRUE(call.request.providers.empty());
  }
}

TEST_F(TransactionControllerTest, TotalsLinesShowDownloadAndSignedDiskUsage) {
  toPreviewed(installPlan());
  EXPECT_TRUE(controller.totalsDownloadText().isEmpty());  // pending: both lines hidden
  EXPECT_TRUE(controller.totalsDiskText().isEmpty());
  QSignalSpy changed(&controller, &TransactionController::changed);
  ASSERT_TRUE(service.completeTotals(PlanTotals{.download_bytes = 1048576, .installed_size_change = 2048}));
  EXPECT_GE(changed.count(), 1);
  EXPECT_EQ(controller.totalsDownloadText(),
            QStringLiteral("Download: ") + QLocale::system().formattedDataSize(1048576));
  EXPECT_EQ(controller.totalsDiskText(), QStringLiteral("Disk usage: +") + QLocale::system().formattedDataSize(2048));
  EXPECT_TRUE(controller.confirmEnabled());
  controller.dismiss();

  previewWithTotals(PlanTotals{.download_bytes = 0, .installed_size_change = -2048}, true);
  EXPECT_TRUE(controller.totalsDownloadText().isEmpty());  // a removal downloads nothing and says nothing
  EXPECT_EQ(controller.totalsDiskText(),
            QStringLiteral("Disk usage: \u2212") + QLocale::system().formattedDataSize(2048));
}

TEST_F(TransactionControllerTest, ZeroDownloadForInstallSaysNothingToDownload) {
  previewWithTotals(PlanTotals{.download_bytes = 0, .installed_size_change = 4096});
  EXPECT_EQ(controller.totalsDownloadText(), QStringLiteral("Nothing to download"));
}

TEST_F(TransactionControllerTest, ZeroChangeHasNoSign) {
  previewWithTotals(PlanTotals{.download_bytes = 10, .installed_size_change = 0});
  EXPECT_EQ(controller.totalsDiskText(), QStringLiteral("Disk usage: ") + QLocale::system().formattedDataSize(0));
}

TEST_F(TransactionControllerTest, PlanNotFoundBusErrorAndRejectedOmitBothLines) {
  for (const auto& error : {
           FakeTransactionService::refusalError(TransactionErrorCode::PlanNotFound),
           ServiceError{.kind = ServiceError::Kind::NoReply, .failure = {}},
           ServiceError{.kind = ServiceError::Kind::Rejected, .failure = {}},
       }) {
    toPreviewed(installPlan());
    ASSERT_TRUE(service.completeTotals(std::unexpected(error)));
    EXPECT_TRUE(controller.totalsDownloadText().isEmpty());
    EXPECT_TRUE(controller.totalsDiskText().isEmpty());
    EXPECT_TRUE(controller.confirmEnabled());
    controller.dismiss();
  }
  // A reply that arrives after the dialog closed is ignored.
  toPreviewed(installPlan());
  controller.dismiss();
  ASSERT_TRUE(service.completeTotals(PlanTotals{.download_bytes = 1, .installed_size_change = 1}));
  EXPECT_EQ(controller.state(), State::Idle);
  EXPECT_TRUE(controller.totalsDownloadText().isEmpty());
}

TEST_F(TransactionControllerPreview, StateEnumMirrorsTwelveStatesAndSixPages) {
  const QMetaEnum meta = QMetaEnum::fromType<TransactionController::State>();
  EXPECT_EQ(meta.keyCount(), 12);
  const QMetaEnum pages = QMetaEnum::fromType<TransactionController::Page>();
  EXPECT_EQ(pages.keyCount(), 6);
}

TEST_F(TransactionControllerPreview, RequestInstallEntersPreparingWithOnePrepareCall) {
  EXPECT_TRUE(controller.requestInstall(QStringLiteral("app")));
  EXPECT_EQ(controller.state(), State::Preparing);
  EXPECT_EQ(controller.page(), TransactionController::Page::Preparing);
  EXPECT_EQ(service.prepareCalls(), 1U);
  EXPECT_EQ(controller.actionKind(), QStringLiteral("install"));
  EXPECT_EQ(controller.packageName(), QStringLiteral("app"));
  EXPECT_FALSE(controller.allowAction());
  EXPECT_FALSE(controller.closable());
}

TEST_F(TransactionControllerPreview, RemoveRequestUsesRemove) {
  EXPECT_TRUE(controller.requestRemove(QStringLiteral("app")));
  EXPECT_EQ(service.calls().front().request.action, PlanAction::Remove);
  EXPECT_EQ(controller.actionKind(), QStringLiteral("remove"));
}

TEST_F(TransactionControllerPreview, AnInstallPreviewListsRowsHooksAndTheExpiry) {
  toPreviewed(installPlan());
  EXPECT_EQ(controller.page(), TransactionController::Page::Confirm);
  EXPECT_EQ(controller.previewRows()->rowCount(), 2);
  EXPECT_EQ(controller.hookRows()->rowCount(), 1);
  EXPECT_EQ(controller.confirmLabel(), QStringLiteral("Install"));
  EXPECT_TRUE(controller.confirmEnabled());
  EXPECT_EQ(controller.actions(), (QStringList{QStringLiteral("confirm"), QStringLiteral("cancel")}));
  EXPECT_EQ(controller.title(), QStringLiteral("Install app"));
  EXPECT_FALSE(controller.expiresText().isEmpty());
}

TEST_F(TransactionControllerPreview, RemoveWithOrphansLabelsTheConfirmButtonWithTheCount) {
  toPreviewed(removePlan(), true);
  EXPECT_EQ(controller.confirmLabel(), QStringLiteral("Remove 3 packages"));
  EXPECT_EQ(controller.previewRows()->rowCount(), 3);
}

TEST_F(TransactionControllerPreview, RemoveOfASinglePackageLabelsItSingular) {
  ResolvedPlan plan = removePlan();
  plan.changes.resize(1);
  toPreviewed(plan, true);
  EXPECT_EQ(controller.confirmLabel(), QStringLiteral("Remove 1 package"));
}

TEST_F(TransactionControllerPreview, ConfirmExecutesAndTheProgressPropertiesFollowTheEvents) {
  toExecuting();
  EXPECT_EQ(controller.page(), TransactionController::Page::Progress);
  EXPECT_EQ(controller.phaseLabel(), QStringLiteral("Downloading"));
  EXPECT_EQ(controller.currentItem(), QStringLiteral("foo"));
  EXPECT_DOUBLE_EQ(controller.progressValue(), 0.3);
  EXPECT_FALSE(controller.progressIndeterminate());
  EXPECT_TRUE(controller.cancelEnabled());
  EXPECT_FALSE(controller.closable());
  EXPECT_FALSE(controller.allowAction());

  service.emitProgress("plan-1",
                       ProgressUpdate{.phase = ProgressPhase::Resolving, .current = 0, .total = 0, .item = ""});
  EXPECT_TRUE(controller.progressIndeterminate());
  EXPECT_DOUBLE_EQ(controller.progressValue(), 0.0);
}

TEST_F(TransactionControllerPreview, AuthorizingShowsTheAuthorizationLabelAndAnIndeterminateBar) {
  toPreviewed(installPlan());
  controller.confirm();
  EXPECT_EQ(controller.state(), State::Authorizing);
  EXPECT_FALSE(controller.phaseLabel().isEmpty());
  EXPECT_TRUE(controller.progressIndeterminate());
  EXPECT_TRUE(controller.cancelEnabled());
}

TEST_F(TransactionControllerPreview, HooksDisableCancelAndCancelRunShowsCancelling) {
  toExecuting();
  controller.cancelRun();
  EXPECT_FALSE(controller.cancelEnabled());
  EXPECT_EQ(controller.cancelLabel(), QStringLiteral("Cancelling"));
  EXPECT_EQ(service.cancelCalls(), 1U);
}

TEST_F(TransactionControllerPreview, HooksTurnTheCancelControlOff) {
  toExecuting();
  service.emitProgress("plan-1", ProgressUpdate{.phase = ProgressPhase::Hooks, .current = 0, .total = 0, .item = ""});
  EXPECT_FALSE(controller.cancelEnabled());
  EXPECT_EQ(controller.cancelLabel(), QStringLiteral("Cancel"));
}

TEST_F(TransactionControllerPreview, DismissingAPreviewCancelsThePlanAndReturnsToIdle) {
  toPreviewed(installPlan());
  controller.dismiss();
  EXPECT_EQ(controller.state(), State::Idle);
  EXPECT_FALSE(controller.dialogOpen());
  EXPECT_EQ(controller.openDialogCount(), 0);
  EXPECT_TRUE(controller.allowAction());
  EXPECT_EQ(service.cancelCalls(), 1U);
}

TEST_F(TransactionControllerPreview, AChangeEmitsTheCoarseChangedSignal) {
  QSignalSpy spy(&controller, &TransactionController::changed);
  ASSERT_TRUE(controller.requestInstall(QStringLiteral("app")));
  EXPECT_GE(spy.count(), 1);
}

TEST_F(TransactionControllerPreview, ASecondRequestWhileBusyIsIgnored) {
  ASSERT_TRUE(controller.requestInstall(QStringLiteral("app")));
  EXPECT_FALSE(controller.requestRemove(QStringLiteral("other")));
  EXPECT_EQ(service.prepareCalls(), 1U);
}

TEST_F(TransactionControllerPreview, CloseDecisionsAreForwardedFromTheFlow) {
  toExecuting();
  EXPECT_EQ(controller.handleCloseRequest(), holonight_packages_application::CloseDecision::DeferUntilCancelReply);
  QSignalSpy ready(&controller, &TransactionController::closeReady);
  service.completeCancel({});
  EXPECT_EQ(ready.count(), 1);
}

// ---- Result side (T-015) ------------------------------------------------------------------------------------------

TEST_F(TransactionControllerResult, SuccessShowsTheChangedRowsAndCloseOnly) {
  toPreviewed(installPlan());
  controller.confirm();
  service.completeExecute(ExecutionResult::succeeded({
      ChangedPackage{.name = "app", .action = ChangeAction::Install, .old_version = "", .new_version = "1-1"},
      ChangedPackage{.name = "lib", .action = ChangeAction::Install, .old_version = "", .new_version = "2-1"},
  }));
  EXPECT_EQ(controller.state(), State::Succeeded);
  EXPECT_EQ(controller.page(), TransactionController::Page::Result);
  EXPECT_EQ(controller.resultRows()->rowCount(), 2);
  EXPECT_EQ(controller.actions(), QStringList{QStringLiteral("close")});
  EXPECT_FALSE(controller.hasHookWarning());
  EXPECT_FALSE(controller.message().isEmpty());
  EXPECT_TRUE(controller.closable());
  EXPECT_TRUE(controller.allowAction());
}

TEST_F(TransactionControllerResult, SuccessWithAHookFailureCarriesTheWarningNoteAndKeepsTheRows) {
  toPreviewed(installPlan());
  controller.confirm();
  ExecutionResult result = ExecutionResult::succeeded(
      {ChangedPackage{.name = "app", .action = ChangeAction::Install, .old_version = "", .new_version = "1-1"}});
  result.warnings = {WarningToken::HookFailed};
  service.completeExecute(result);
  EXPECT_TRUE(controller.hasHookWarning());
  EXPECT_TRUE(controller.noticeText().contains(QStringLiteral("hook")));
  EXPECT_EQ(controller.resultRows()->rowCount(), 1);
}

TEST_F(TransactionControllerResult, FailureShowsTheTableMessageAndTheChangedList) {
  toPreviewed(installPlan());
  controller.confirm();
  service.completeExecute(FakeTransactionService::failed(
      TransactionErrorCode::TransactionFailed,
      {ChangedPackage{.name = "app", .action = ChangeAction::Install, .old_version = "", .new_version = "1-1"}}));
  EXPECT_EQ(controller.state(), State::Failed);
  EXPECT_TRUE(controller.message().contains(QStringLiteral("changed before the failure")));
  EXPECT_EQ(controller.resultRows()->rowCount(), 1);
}

TEST_F(TransactionControllerResult, FailureWithNoChangesShowsNoRowsAndTheNothingChangedWording) {
  toPreviewed(installPlan());
  controller.confirm();
  service.completeExecute(FakeTransactionService::failed(TransactionErrorCode::DiskSpace));
  EXPECT_EQ(controller.resultRows()->rowCount(), 0);
  EXPECT_TRUE(controller.message().contains(QStringLiteral("disk space")));
}

TEST_F(TransactionControllerResult, CancelledShowsNoRowsEvenIfTheReplyHasSome) {
  toPreviewed(installPlan());
  controller.confirm();
  ExecutionResult result = ExecutionResult::cancelled();
  result.changed = {
      ChangedPackage{.name = "x", .action = ChangeAction::Install, .old_version = "", .new_version = "1"},
  };
  service.completeExecute(result);
  EXPECT_EQ(controller.state(), State::Cancelled);
  EXPECT_EQ(controller.resultRows()->rowCount(), 0);
  EXPECT_TRUE(controller.message().contains(QStringLiteral("Nothing was changed")));
}

TEST_F(TransactionControllerResult, ActionsAreExactlyCloseForEveryCodeExceptTheRetryable) {
  for (std::size_t index = 0; index < kTransactionErrorCodeCount; ++index) {
    const auto code = static_cast<TransactionErrorCode>(index);
    FakeTransactionService local_service;
    FakePackageListRefresh local_refresh;
    TransactionController local(local_service, local_refresh);
    ASSERT_TRUE(local.requestInstall(QStringLiteral("app")));
    local_service.completePrepare(FakeTransactionService::refusal(code, {"app"}));
    EXPECT_EQ(local.state(), State::Refused);
    const bool retry = code == TransactionErrorCode::Busy || code == TransactionErrorCode::PlanNotFound ||
                       code == TransactionErrorCode::PlanExpired || code == TransactionErrorCode::SyncDatabaseChanged;
    const bool partial = code == TransactionErrorCode::PartialUpgradeRequired;  // system-upgrade REQ-F-089
    QStringList expected{QStringLiteral("close")};
    if (partial) {
      expected.prepend(QStringLiteral("updateSystem"));
    } else if (retry) {
      expected.prepend(QStringLiteral("tryAgain"));
    }
    EXPECT_EQ(local.actions(), expected) << index;
    EXPECT_FALSE(local.message().isEmpty());
  }
}

// GUI REQ-F-022 as amended by system-upgrade REQ-F-089.
TEST_F(TransactionControllerResult, PartialUpgradeRequiredOffersUpdateSystemAndNamesThePackages) {
  ASSERT_TRUE(controller.requestInstall(QStringLiteral("app")));
  service.completePrepare(FakeTransactionService::refusal(TransactionErrorCode::PartialUpgradeRequired, {"glibc"}));
  EXPECT_EQ(controller.actions(), (QStringList{QStringLiteral("updateSystem"), QStringLiteral("close")}));
  EXPECT_TRUE(controller.message().contains(QStringLiteral("glibc")));
  EXPECT_TRUE(controller.message().contains(QStringLiteral("Update system")));
}

TEST_F(TransactionControllerResult, TryAgainAfterBusyRecordsOnePrepare) {
  ASSERT_TRUE(controller.requestInstall(QStringLiteral("app")));
  service.completePrepare(FakeTransactionService::refusal(TransactionErrorCode::Busy));
  controller.tryAgain();
  EXPECT_EQ(controller.state(), State::Preparing);
  EXPECT_EQ(service.prepareCalls(), 2U);
}

TEST_F(TransactionControllerResult, NotAuthorizedReturnsToThePreviewWithTheNote) {
  toPreviewed(installPlan());
  QSignalSpy preview_reset(controller.previewRows(), &TransactionRowModel::modelReset);
  controller.confirm();
  service.completeExecute(FakeTransactionService::failed(TransactionErrorCode::NotAuthorized));
  EXPECT_EQ(controller.state(), State::Previewed);
  EXPECT_TRUE(controller.noticeText().contains(QStringLiteral("Authorization was not granted")));
  EXPECT_EQ(preview_reset.count(), 0);
  EXPECT_TRUE(controller.confirmEnabled());
}

TEST_F(TransactionControllerResult, UnknownOffersOnlyClose) {
  toPreviewed(installPlan());
  controller.confirm();
  service.completeExecute(std::unexpected(ServiceError{.kind = ServiceError::Kind::NoReply, .failure = {}}));
  EXPECT_EQ(controller.state(), State::Unknown);
  EXPECT_EQ(controller.actions(), QStringList{QStringLiteral("close")});
  EXPECT_TRUE(controller.message().contains(QStringLiteral("Installed list")));
}

TEST_F(TransactionControllerResult, HelperUnavailableOffersOnlyClose) {
  ASSERT_TRUE(controller.requestInstall(QStringLiteral("app")));
  service.completePrepare(std::unexpected(ServiceError{.kind = ServiceError::Kind::HelperUnavailable, .failure = {}}));
  EXPECT_EQ(controller.state(), State::HelperUnavailable);
  EXPECT_EQ(controller.actions(), QStringList{QStringLiteral("close")});
}

TEST_F(TransactionControllerResult, PackageNamesWithMarkupAppearLiterally) {
  ASSERT_TRUE(controller.requestInstall(QStringLiteral("<b>x</b>")));
  service.completePrepare(FakeTransactionService::refusal(TransactionErrorCode::PackageNotFound, {"<b>x</b>"}));
  EXPECT_TRUE(controller.message().contains(QStringLiteral("<b>x</b>")));
  EXPECT_EQ(controller.packageName(), QStringLiteral("<b>x</b>"));
  EXPECT_TRUE(controller.title().contains(QStringLiteral("<b>x</b>")));
}

TEST_F(TransactionControllerResult, TheCloseUnavailableNoticeShowsAfterHooks) {
  toExecuting();
  service.emitProgress("plan-1", ProgressUpdate{.phase = ProgressPhase::Hooks, .current = 0, .total = 0, .item = ""});
  EXPECT_EQ(controller.handleCloseRequest(), holonight_packages_application::CloseDecision::Ignore);
  EXPECT_TRUE(controller.noticeText().contains(QStringLiteral("Closing is unavailable")));
}

// ---- Nothing is written to disk (REQ-NF-002) ----------------------------------------------------------------------

TEST_F(TransactionIsolation, AFullInstallAndAFullRemoveWriteNothingToTheIsolatedDirectories) {
  QTemporaryDir isolation;
  ASSERT_TRUE(isolation.isValid());
  const QByteArray saved_home = qgetenv("HOME");
  qputenv("HOME", isolation.path().toUtf8());
  for (const char* name : {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_CACHE_HOME"}) {
    qputenv(name, (isolation.path() + QLatin1Char('/') + QLatin1String(name)).toUtf8());
  }
  const auto before = holonight_packages_testing::manifestOf(isolation.path().toStdString());

  toPreviewed(installPlan());
  controller.confirm();
  service.emitProgress("plan-1",
                       ProgressUpdate{.phase = ProgressPhase::Installing, .current = 1, .total = 1, .item = "app"});
  service.completeExecute(ExecutionResult::succeeded(
      {ChangedPackage{.name = "app", .action = ChangeAction::Install, .old_version = "", .new_version = "1-1"}}));
  controller.dismiss();
  toPreviewed(removePlan(), true);
  controller.confirm();
  service.completeExecute(ExecutionResult::succeeded(
      {ChangedPackage{.name = "app", .action = ChangeAction::Remove, .old_version = "1-1", .new_version = ""}}));
  controller.dismiss();

  const auto after = holonight_packages_testing::manifestOf(isolation.path().toStdString());
  EXPECT_EQ(before, after);
  qputenv("HOME", saved_home);
}

}  // namespace
