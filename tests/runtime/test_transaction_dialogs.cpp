// Compiled-QML acceptance of the transaction dialogs and the Install / Remove controls, run under both styles by the
// runtime_controls_Holonight and runtime_controls_Fusion CTests. Every case names the controller call or fake-service
// reply that drives it and simulates no pointer or focus input (REQ-NF-004).
#include "AdvisorController.h"
#include "ExploreModel.h"
#include "InstalledPackagesFilterModel.h"
#include "InstalledPackagesModel.h"
#include "SnapshotFileReader.h"
#include "TransactionController.h"
#include "UpdateCheckModel.h"
#include "UpdatesModel.h"
#include "fake_advisor_port.h"
#include "fake_clock.h"
#include "fake_explore_source.h"
#include "fake_package_list_refresh.h"
#include "fake_snapshot_store.h"
#include "fake_transaction_service.h"
#include "fake_update_check_client.h"
#include "fake_update_source.h"
#include "holonight_packages_application/advisor_service.h"
#include "holonight_packages_persistence/json_news_cache_store.h"
#include "manual_work_runner.h"
#include "mock_package_source.h"

#include <QClipboard>
#include <QDateTime>
#include <QGuiApplication>
#include <QLocale>
#include <QQmlEngine>
#include <QQmlError>
#include <QQuickItem>
#include <QQuickView>
#include <QSet>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimeZone>
#include <QUrl>

#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace holonight_packages_domain;
using holonight_packages_application::MockPackageSource;
using holonight_packages_application::PackageListUseCase;
using holonight_packages_testing::FakeExploreSource;
using holonight_packages_testing::FakePackageListRefresh;
using holonight_packages_testing::FakeTransactionService;
using holonight_packages_testing::FakeUpdateSource;
using State = TransactionController::State;

ResolvedPlan installPlan() {
  ResolvedPlan plan;
  plan.action = PlanAction::Install;
  plan.changes = {
      PlannedChange{
          .name = "vim",
          .kind = ChangeKind::Target,
          .old_version = "",
          .new_version = "9.1-1",
          .repository = "extra",
      },
      PlannedChange{
          .name = "gpm",
          .kind = ChangeKind::Dependency,
          .old_version = "",
          .new_version = "1.20-1",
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
          .name = "vim",
          .kind = ChangeKind::Target,
          .old_version = "9.1-1",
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

QQuickItem* visualObject(QQuickItem& item, const QString& name) {
  if (item.objectName() == name) {
    return &item;
  }
  for (auto* child : item.childItems()) {
    if (auto* found = visualObject(*child, name)) {
      return found;
    }
  }
  return nullptr;
}

void collectObjects(QQuickItem& item, const QString& name, QList<QQuickItem*>& found) {
  if (item.objectName() == name) {
    found.push_back(&item);
  }
  for (auto* child : item.childItems()) {
    collectObjects(*child, name, found);
  }
}

int countObjects(QQuickItem& item, const QString& name) {
  int count = item.objectName() == name ? 1 : 0;
  for (auto* child : item.childItems()) {
    count += countObjects(*child, name);
  }
  return count;
}

class RuntimeTransactions : public testing::Test {
 public:
  void SetUp() override {
    source_ = std::make_shared<MockPackageSource>();
    Package vim;
    vim.name = "vim";
    vim.installedVersion = "9.1-1";
    vim.repository = "extra";
    vim.sourceType = SourceType::Official;
    vim.installReason = InstallReason::Explicit;
    EXPECT_CALL(*source_, enumerateInstalledPackages()).WillRepeatedly(testing::Return(std::vector<Package>{vim}));
    installed_ = std::make_unique<InstalledPackagesModel>(std::make_shared<PackageListUseCase>(source_));
    ASSERT_TRUE(
        QTest::qWaitFor([this] { return installed_->status() != InstalledPackagesModel::Status::Loading; }, 3000));
    updates_ = std::make_unique<UpdatesModel>(std::make_shared<FakeUpdateSource>());
    ASSERT_TRUE(QTest::qWaitFor([this] { return !updates_->loading(); }, 3000));
    explore_source_ = std::make_shared<FakeExploreSource>();
    ExploreSnapshot snapshot;
    snapshot.databasesFound = true;
    snapshot.dataAsOf = std::chrono::system_clock::now();
    snapshot.packages.push_back(SyncPackage{
        .name = "vim",
        .version = "9.1-1",
        .repository = "extra",
        .description = "Vi Improved",
        .url = "https://vim.example",
        .licenses = {"Vim"},
        .dependencies = {},
        .optionalDependencies = {},
        .downloadSizeBytes = 1,
        .installedSizeBytes = 2,
        .installedVersion = std::nullopt,
    });
    explore_snapshot_ = snapshot;
    explore_source_->enqueue(snapshot);
    explore_ = std::make_unique<ExploreModel>(explore_source_);
    ASSERT_TRUE(QTest::qWaitFor([this] { return !explore_->loading(); }, 3000));
    controller_ = std::make_unique<TransactionController>(service_, refresh_);
    check_reader_ = std::make_unique<SnapshotFileReader>(
        std::make_shared<holonight_packages_testing::FakeSnapshotStore>(), "/nonexistent/snapshot.json");
    update_check_ = std::make_unique<UpdateCheckModel>(
        &check_client_, check_reader_.get(), updates_.get(), [this] { return check_clock_.now(); },
        check_clock_.makeTimer());

    view_.engine()->addImportPath(QStringLiteral(HOLONIGHT_QML_IMPORT_PATH));
    QObject::connect(view_.engine(), &QQmlEngine::warnings, view_.engine(), [this](const QList<QQmlError>& errors) {
      for (const auto& error : errors) {
        diagnostics_.append(error.toString());
      }
    });
    view_.resize(1360, 890);
    view_.setResizeMode(QQuickView::SizeRootObjectToView);
    view_.setInitialProperties({
        {QStringLiteral("installedPackagesModel"), QVariant::fromValue(installed_.get())},
        {QStringLiteral("updatesModel"), QVariant::fromValue(updates_.get())},
        {QStringLiteral("updateCheckModel"), QVariant::fromValue(update_check_.get())},
        {QStringLiteral("exploreModel"), QVariant::fromValue(explore_.get())},
        {QStringLiteral("transactionController"), QVariant::fromValue(controller_.get())},
    });
    view_.setSource(QUrl(QStringLiteral("qrc:/HolonightPackages/workspace/WorkspaceWindow.qml")));
    ASSERT_EQ(view_.status(), QQuickView::Ready);
    view_.show();
    QCoreApplication::processEvents();
    ASSERT_NE(view_.rootObject(), nullptr);
    filter_ = view_.rootObject()->findChild<InstalledPackagesFilterModel*>();
    ASSERT_NE(filter_, nullptr);
    ASSERT_TRUE(QTest::qWaitFor([this] { return filter_->rowCount() == 1; }, 3000));
    filter_->setCurrentRow(0);
    explore_->setSearchText(QStringLiteral("vim"));
    ASSERT_TRUE(QTest::qWaitFor([this] { return explore_->matchCount() == 1; }, 3000));
    explore_->setCurrentRow(0);
    QCoreApplication::processEvents();
  }

  void TearDown() override { EXPECT_TRUE(diagnostics_.isEmpty()) << qPrintable(diagnostics_.join('\n')); }

  QQuickItem* find(const char* name) { return visualObject(*view_.contentItem(), QString::fromLatin1(name)); }
  bool enabled(const char* name) {
    auto* item = find(name);
    return item != nullptr && item->property("enabled").toBool();
  }
  bool visible(const char* name) {
    auto* item = find(name);
    return item != nullptr && item->isVisible();
  }
  QString text(const char* name) {
    auto* item = find(name);
    return item == nullptr ? QString() : item->property("rawText").toString();
  }
  static void settle() {
    QCoreApplication::processEvents();
    QCoreApplication::processEvents();
  }
  void openPreview(const ResolvedPlan& plan, bool remove) {
    ASSERT_TRUE(remove ? controller_->requestRemove(QStringLiteral("vim"))
                       : controller_->requestInstall(QStringLiteral("vim")));
    ASSERT_TRUE(service_.completePrepare(FakeTransactionService::previewOf("plan-1", plan)));
    settle();
    ASSERT_NE(find("transactionPages"), nullptr);
  }
  void execute() const {
    controller_->confirm();
    settle();
  }
  void progress(ProgressPhase phase, std::uint32_t current, std::uint32_t total, const char* item) const {
    service_.emitProgress("plan-1", ProgressUpdate{.phase = phase, .current = current, .total = total, .item = item});
    settle();
  }

  FakeTransactionService service_;
  FakePackageListRefresh refresh_;
  std::shared_ptr<MockPackageSource> source_;
  std::unique_ptr<InstalledPackagesModel> installed_;
  std::unique_ptr<UpdatesModel> updates_;
  std::shared_ptr<FakeExploreSource> explore_source_;
  ExploreSnapshot explore_snapshot_;
  std::unique_ptr<ExploreModel> explore_;
  std::unique_ptr<TransactionController> controller_;
  holonight_packages_testing::FakeClock check_clock_;
  holonight_packages_testing::FakeUpdateCheckClient check_client_;
  std::unique_ptr<SnapshotFileReader> check_reader_;
  std::unique_ptr<UpdateCheckModel> update_check_;
  QStringList diagnostics_;
  QQuickView view_;
  InstalledPackagesFilterModel* filter_ = nullptr;
};

class RuntimeTransactionDialogs : public RuntimeTransactions {};
class RuntimeTransactionScope : public RuntimeTransactions {};

// ---- Dialogs (T-022) ----------------------------------------------------------------------------------------------

TEST_F(RuntimeTransactionDialogs, ConfirmationAndResultPagesHaveActiveFocus) {
  openPreview(installPlan(), false);
  auto* dialog = view_.rootObject()->findChild<QObject*>(QStringLiteral("transactionDialog"));
  ASSERT_NE(dialog, nullptr);
  EXPECT_TRUE(QTest::qWaitFor([dialog] { return dialog->property("activeFocus").toBool(); }));

  execute();
  service_.completeExecute(ExecutionResult::succeeded({}));
  settle();
  ASSERT_TRUE(visible("transactionCloseButton"));
  EXPECT_TRUE(QTest::qWaitFor([dialog] { return dialog->property("activeFocus").toBool(); }));
}

TEST_F(RuntimeTransactionDialogs,
       ConfirmInstallShowsTwoRowsTheHookAndTheInstallLabel) {  // requestInstall + completePrepare
  openPreview(installPlan(), false);
  EXPECT_EQ(find("transactionPreviewList")->property("count").toInt(), 2);
  EXPECT_EQ(find("transactionHookList")->property("count").toInt(), 1);
  EXPECT_FALSE(text("transactionExpires").isEmpty());
  EXPECT_EQ(find("transactionConfirmButton")->property("text").toString(), QStringLiteral("Install"));
}

TEST_F(RuntimeTransactionDialogs,
       ConfirmRemoveLabelsTheButtonWithTheCount) {  // requestRemove + completePrepare(orphans)
  openPreview(removePlan(), true);
  EXPECT_EQ(find("transactionConfirmButton")->property("text").toString(), QStringLiteral("Remove 3 packages"));
}

TEST_F(RuntimeTransactionDialogs, ProgressIsDeterminateThenIndeterminate) {  // confirm + emitProgress
  openPreview(installPlan(), false);
  execute();
  EXPECT_TRUE(find("transactionProgressBar")->property("indeterminate").toBool()) << "authorizing";
  progress(ProgressPhase::Downloading, 3, 10, "foo");
  EXPECT_FALSE(find("transactionProgressBar")->property("indeterminate").toBool());
  EXPECT_DOUBLE_EQ(find("transactionProgressBar")->property("value").toDouble(), 0.3);
  EXPECT_EQ(text("transactionPhase"), QStringLiteral("Downloading"));
  EXPECT_EQ(text("transactionItem"), QStringLiteral("foo"));
  progress(ProgressPhase::Resolving, 0, 0, "");
  EXPECT_TRUE(find("transactionProgressBar")->property("indeterminate").toBool());
}

TEST_F(RuntimeTransactionDialogs, HooksDisableTheCancelControl) {  // emitProgress(Hooks)
  openPreview(installPlan(), false);
  execute();
  progress(ProgressPhase::Downloading, 1, 2, "foo");
  EXPECT_TRUE(enabled("transactionRunCancelButton"));
  progress(ProgressPhase::Hooks, 0, 0, "");
  EXPECT_FALSE(enabled("transactionRunCancelButton"));
}

TEST_F(RuntimeTransactionDialogs,
       SuccessWithAHookFailureShowsTheRowsAndTheNote) {  // completeExecute(Succeeded + HookFailed)
  openPreview(installPlan(), false);
  execute();
  ExecutionResult result = ExecutionResult::succeeded(
      {ChangedPackage{.name = "vim", .action = ChangeAction::Install, .old_version = "", .new_version = "9.1-1"}});
  result.warnings = {WarningToken::HookFailed};
  service_.completeExecute(result);
  settle();
  EXPECT_EQ(find("transactionResultList")->property("count").toInt(), 1);
  EXPECT_TRUE(text("transactionNotice").contains(QStringLiteral("hook")));
  EXPECT_TRUE(visible("transactionCloseButton"));
}

TEST_F(RuntimeTransactionDialogs, FailureCancelledAndUnknownShowTheirMessagesWithCloseOnly) {  // completeExecute(...)
  struct Case {
    ExecuteReply reply;
    const char* expected;
  };
  const std::vector<Case> cases = [] {
    std::vector<Case> list;
    list.push_back(
        {.reply = FakeTransactionService::failed(TransactionErrorCode::DiskSpace), .expected = "disk space"});
    list.push_back({.reply = ExecutionResult::cancelled(), .expected = "Nothing was changed"});
    list.push_back({
        .reply = std::unexpected(ServiceError{.kind = ServiceError::Kind::NoReply, .failure = {}}),
        .expected = "Installed list",
    });
    return list;
  }();
  for (const Case& test_case : cases) {
    openPreview(installPlan(), false);
    execute();
    service_.completeExecute(test_case.reply);
    settle();
    EXPECT_TRUE(text("transactionMessage").contains(QString::fromLatin1(test_case.expected))) << test_case.expected;
    EXPECT_TRUE(visible("transactionCloseButton"));
    EXPECT_FALSE(visible("transactionTryAgainButton"));
    controller_->dismiss();
    settle();
  }
}

TEST_F(RuntimeTransactionDialogs, HelperUnavailableOffersCloseOnly) {  // completePrepare(HelperUnavailable)
  ASSERT_TRUE(controller_->requestInstall(QStringLiteral("vim")));
  service_.completePrepare(std::unexpected(ServiceError{.kind = ServiceError::Kind::HelperUnavailable, .failure = {}}));
  settle();
  EXPECT_TRUE(text("transactionMessage").contains(QStringLiteral("not available")));
  EXPECT_TRUE(visible("transactionCloseButton"));
}

TEST_F(RuntimeTransactionDialogs, EachRefusalOffersTheRightActions) {  // completePrepare(refusal)
  for (std::size_t index = 0; index < kTransactionErrorCodeCount; ++index) {
    const auto code = static_cast<TransactionErrorCode>(index);
    ASSERT_TRUE(controller_->requestInstall(QStringLiteral("vim"))) << index;
    service_.completePrepare(FakeTransactionService::refusal(code, {"vim"}));
    settle();
    const bool retry = code == TransactionErrorCode::Busy || code == TransactionErrorCode::PlanNotFound ||
                       code == TransactionErrorCode::PlanExpired || code == TransactionErrorCode::SyncDatabaseChanged;
    EXPECT_TRUE(visible("transactionCloseButton")) << index;
    EXPECT_EQ(visible("transactionTryAgainButton"), retry) << index;
    // system-upgrade REQ-F-089: only a partial upgrade offers the system upgrade.
    EXPECT_EQ(visible("transactionUpdateSystemButton"), code == TransactionErrorCode::PartialUpgradeRequired) << index;
    EXPECT_FALSE(visible("transactionConfirmButton")) << index;
    EXPECT_FALSE(text("transactionMessage").isEmpty()) << index;
    controller_->dismiss();
    settle();
  }
}

// ---- install-provider-choice T-029, T-030: the choice page and the totals lines, in both styles ----

FakeTransactionService::PrepareReply providerQuestions() {
  using Kind = NeedsDecisionChoice::Kind;
  return std::unexpected(ServiceError{
      .kind = ServiceError::Kind::Refused,
      .failure =
          TransactionFailure{
              .code = TransactionErrorCode::NeedsDecision,
              .names = {},
              .choices =
                  {
                      {
                          .kind = Kind::Provider,
                          .subject = "vim-backend",
                          .candidates = {"vim", "vim-other"},
                      },
                      {
                          .kind = Kind::Provider,
                          .subject = "pager",
                          .candidates = {"less", "most"},
                      },
                  },
          },
  });
}

TEST_F(RuntimeTransactionDialogs, SequentialChoicePagesPreselectFirstCandidate) {
  controller_->setCandidateLookup([this](std::string_view name) { return explore_->findPackage(name); });
  service_.setVersion(std::uint32_t{6});
  ASSERT_TRUE(controller_->requestInstall(QStringLiteral("vim")));
  ASSERT_TRUE(service_.completePrepare(providerQuestions()));
  service_.completeProbes();
  settle();
  ASSERT_EQ(controller_->state(), State::ChoosingProvider);
  ASSERT_NE(find("transactionProviderGroups"), nullptr);
  EXPECT_EQ(find("transactionProviderGroups")->property("count").toInt(), 1);
  EXPECT_TRUE(visible("transactionContinueButton"));
  EXPECT_TRUE(visible("transactionCancelButton"));
  EXPECT_FALSE(visible("transactionConfirmButton"));

  QList<QQuickItem*> options;
  const bool all = QTest::qWaitFor(
      [&] {
        options.clear();
        collectObjects(*view_.contentItem(), QStringLiteral("transactionProviderOption"), options);
        return options.size() == 2;
      },
      3000);
  auto* groups = find("transactionProviderGroups");
  ASSERT_TRUE(all) << "found " << options.size() << ", list height " << groups->height() << ", content "
                   << groups->property("contentHeight").toDouble() << ", dialog height "
                   << find("transactionPages")->height();
  QStringList checked;
  for (auto* option : options) {
    if (option->property("checked").toBool()) {
      checked.push_back(option->property("text").toString());
    }
  }
  EXPECT_EQ(checked, QStringList{QStringLiteral("vim")});
  // Only the candidate the catalog lists has a detail line.
  QList<QQuickItem*> details;
  collectObjects(*view_.contentItem(), QStringLiteral("transactionProviderDetail"), details);
  int shown = 0;
  for (auto* detail : details) {
    shown += detail->isVisible() ? 1 : 0;
  }
  EXPECT_EQ(shown, 1);

  ASSERT_TRUE(QMetaObject::invokeMethod(find("transactionContinueButton"), "clicked"));
  settle();
  ASSERT_EQ(service_.prepareCalls(), 2U);
  EXPECT_EQ(service_.calls().back().request.providers, (std::map<std::string, std::string>{{"vim-backend", "vim"}}));
  auto pager = providerQuestions();
  auto& choices = pager.error().failure.choices;
  choices.erase(choices.begin());
  ASSERT_TRUE(service_.completePrepare(std::move(pager)));
  service_.completeProbes();
  settle();
  ASSERT_EQ(controller_->state(), State::ChoosingProvider);
  options.clear();
  collectObjects(*view_.contentItem(), QStringLiteral("transactionProviderOption"), options);
  ASSERT_EQ(options.size(), 2);
  for (auto* option : options) {
    EXPECT_EQ(option->property("checked").toBool(), option->property("text").toString() == QStringLiteral("less"));
  }
  // Picking the second pager and pressing Continue sends both picks (the signal, not the pointer).
  for (auto* option : options) {
    if (option->property("text").toString() == QStringLiteral("most")) {
      ASSERT_TRUE(QMetaObject::invokeMethod(option, "clicked"));
    }
  }
  settle();
  ASSERT_TRUE(QMetaObject::invokeMethod(find("transactionContinueButton"), "clicked"));
  settle();
  ASSERT_EQ(service_.prepareCalls(), 3U);
  const std::map<std::string, std::string> expected{{"pager", "most"}, {"vim-backend", "vim"}};
  EXPECT_EQ(service_.calls().back().request.providers, expected);
  EXPECT_EQ(controller_->state(), State::Preparing);
}

TEST_F(RuntimeTransactionDialogs, CancelChoiceDismissesWithoutAHelperCall) {
  service_.setVersion(std::uint32_t{6});
  ASSERT_TRUE(controller_->requestInstall(QStringLiteral("vim")));
  ASSERT_TRUE(service_.completePrepare(providerQuestions()));
  service_.completeProbes();
  settle();
  ASSERT_EQ(controller_->state(), State::ChoosingProvider);
  ASSERT_TRUE(QMetaObject::invokeMethod(find("transactionCancelButton"), "clicked"));
  settle();
  EXPECT_EQ(controller_->state(), State::Idle);
  EXPECT_EQ(service_.prepareCalls(), 1U);
  EXPECT_EQ(service_.cancelCalls(), 0U);
  EXPECT_EQ(service_.executeCalls(), 0U);
}

TEST_F(RuntimeTransactionDialogs, ConfirmShowsBothTotalsLines) {
  openPreview(installPlan(), false);
  EXPECT_FALSE(visible("transactionDownload"));  // pending
  EXPECT_FALSE(visible("transactionDiskUsage"));
  ASSERT_TRUE(service_.completeTotals(PlanTotals{.download_bytes = 1048576, .installed_size_change = 2048}));
  settle();
  EXPECT_TRUE(visible("transactionDownload"));
  EXPECT_TRUE(visible("transactionDiskUsage"));
  EXPECT_EQ(text("transactionDownload"), QStringLiteral("Download: ") + QLocale::system().formattedDataSize(1048576));
  EXPECT_EQ(text("transactionDiskUsage"), QStringLiteral("Disk usage: +") + QLocale::system().formattedDataSize(2048));
  EXPECT_TRUE(enabled("transactionConfirmButton"));
}

// ---- system-upgrade T-074: the upgrade dialogs, in both styles -----------------------------------------------------

ResolvedPlan upgradePlan(int upgrades, bool keyring) {
  ResolvedPlan plan;
  plan.action = PlanAction::Upgrade;
  UpgradeDetail detail;
  for (int index = 0; index < upgrades; ++index) {
    detail.upgrades.push_back(UpgradeEntry{
        .name = "package-" + std::to_string(index),
        .old_version = "1.0-1",
        .new_version = "1.1-1",
        .repository = "extra",
    });
  }
  detail.replacements = {
      ReplacementEntry{
          .old_name = "oldpkg",
          .old_version = "1-1",
          .new_name = "newpkg",
          .new_version = "2-1",
          .repository = "extra",
      },
  };
  detail.new_dependencies = {NewDependencyEntry{.name = "dep", .version = "1-1", .repository = "core"}};
  detail.held_back = {HeldBackEntry{.name = "kept", .installed_version = "1-1"}};
  if (keyring) {
    detail.keyring_packages = {"archlinux-keyring"};
  }
  detail.download_bytes = 123456789;
  detail.size_change_bytes = 4567890;
  plan.upgrade = detail;
  return plan;
}

TEST_F(RuntimeTransactionDialogs, TheUpdatesPageOffersUpdateSystemForAnEmptyList) {  // probeHelper + completeProbes
  EXPECT_EQ(service_.probeCalls(), 0U);
  view_.rootObject()->setProperty("currentPage", QStringLiteral("updates"));
  settle();
  ASSERT_EQ(service_.probeCalls(), 1U);
  service_.setVersion(2);
  service_.completeProbes();
  settle();
  ASSERT_TRUE(visible("updateSystemButton"));
  EXPECT_TRUE(enabled("updateSystemButton"));  // the Updates list is empty, the button is not (REQ-F-078)
}

TEST_F(RuntimeTransactionDialogs, ThePreviewOfFiveHundredUpgradesAndTheStepCounterRender) {  // requestUpgrade
  service_.setVersion(2);
  ASSERT_TRUE(controller_->requestUpgrade());
  service_.completeProbes();
  settle();
  service_.emitProgress("", ProgressUpdate{.phase = ProgressPhase::Syncing, .current = 1, .total = 2, .item = "core"});
  settle();
  EXPECT_TRUE(text("transactionMessage").contains(QStringLiteral("1 of 2")));
  EXPECT_TRUE(visible("transactionPrepareCancelButton"));
  ASSERT_TRUE(service_.completePrepare(FakeTransactionService::previewOf("plan-u", upgradePlan(500, true))));
  settle();
  auto* list = find("upgradePreviewList");
  ASSERT_NE(list, nullptr);
  EXPECT_EQ(list->property("count").toInt(), 503);
  EXPECT_TRUE(visible("upgradeKeyringNotice"));
  EXPECT_FALSE(text("upgradeDownloadSize").isEmpty());
  EXPECT_EQ(find("transactionConfirmButton")->property("text").toString(), QStringLiteral("Update"));

  controller_->confirm();
  settle();
  service_.emitProgress("plan-u", ProgressUpdate{.phase = ProgressPhase::Promoting});
  service_.emitProgress("plan-u", ProgressUpdate{.phase = ProgressPhase::KeyringStep, .current = 1, .total = 2});
  settle();
  EXPECT_TRUE(text("transactionStep").contains(QStringLiteral("1 of 2")));
  EXPECT_FALSE(enabled("transactionRunCancelButton"));
  service_.emitProgress("plan-u", ProgressUpdate{.phase = ProgressPhase::MainStep, .current = 2, .total = 2});
  service_.emitProgress(
      "plan-u", ProgressUpdate{.phase = ProgressPhase::Installing, .current = 3, .total = 500, .item = "package-3"});
  settle();
  EXPECT_TRUE(text("transactionStep").contains(QStringLiteral("2 of 2")));
  service_.completeExecute(ExecutionResult::succeeded({
      ChangedPackage{
          .name = "archlinux-keyring",
          .action = ChangeAction::Install,
          .old_version = "1",
          .new_version = "2",
      },
  }));
  settle();
  EXPECT_TRUE(text("transactionMessage").contains(QStringLiteral("keyring")));
  EXPECT_TRUE(visible("transactionCloseButton"));
}

TEST_F(RuntimeTransactionDialogs, LongUpgradePreviewsKeepActionsInsideASmallWindow) {
  view_.resize(720, 480);
  for (const bool keyring : {false, true}) {
    service_.setVersion(2);
    ASSERT_TRUE(controller_->requestUpgrade());
    service_.completeProbes();
    ASSERT_TRUE(service_.completePrepare(FakeTransactionService::previewOf("plan-u", upgradePlan(500, keyring))));
    settle();
    auto* list = qobject_cast<QQuickItem*>(find("upgradePreviewList"));
    ASSERT_NE(list, nullptr);
    EXPECT_GT(list->height(), 0);
    EXPECT_GT(list->property("contentHeight").toReal(), list->height());
    for (const auto* name :
         {"transactionConfirmButton", "transactionCancelButton", "upgradeDownloadSize", "transactionExpires"}) {
      auto* item = qobject_cast<QQuickItem*>(find(name));
      ASSERT_NE(item, nullptr);
      const auto bounds = item->mapRectToScene(item->boundingRect());
      EXPECT_GE(bounds.top(), 0) << name;
      EXPECT_LE(bounds.bottom(), 480) << name;
    }
    controller_->dismiss();
    settle();
  }
}

// ---- Busy state, scope, close and idle behaviour (T-023) ----------------------------------------------------------

TEST_F(RuntimeTransactionScope, InstallAndRemoveAreDisabledInTheFourBusyStatesAndEnabledOtherwise) {
  // Idle: enabled.
  EXPECT_TRUE(enabled("packageDetailRemoveButton"));
  EXPECT_TRUE(enabled("packageDetailInstallButton"));

  ASSERT_TRUE(controller_->requestInstall(QStringLiteral("other")));  // preparing
  settle();
  EXPECT_EQ(controller_->state(), State::Preparing);
  EXPECT_FALSE(enabled("packageDetailRemoveButton"));
  EXPECT_FALSE(enabled("packageDetailInstallButton"));

  service_.completePrepare(FakeTransactionService::previewOf("plan-1", installPlan()));  // previewed
  settle();
  EXPECT_EQ(controller_->state(), State::Previewed);
  EXPECT_FALSE(enabled("packageDetailRemoveButton"));
  EXPECT_FALSE(enabled("packageDetailInstallButton"));

  controller_->confirm();  // authorizing
  settle();
  EXPECT_EQ(controller_->state(), State::Authorizing);
  EXPECT_FALSE(enabled("packageDetailRemoveButton"));
  EXPECT_FALSE(enabled("packageDetailInstallButton"));

  progress(ProgressPhase::Downloading, 1, 2, "x");  // executing
  EXPECT_EQ(controller_->state(), State::Executing);
  EXPECT_FALSE(enabled("packageDetailRemoveButton"));
  EXPECT_FALSE(enabled("packageDetailInstallButton"));

  service_.completeExecute(ExecutionResult::succeeded());  // terminal: enabled again
  settle();
  EXPECT_EQ(controller_->state(), State::Succeeded);
  EXPECT_TRUE(enabled("packageDetailRemoveButton"));
  EXPECT_TRUE(enabled("packageDetailInstallButton"));
}

TEST_F(RuntimeTransactionScope, OnlyTheInstalledPanelHasRemoveAndOnlyTheExplorePanelHasInstall) {
  EXPECT_EQ(countObjects(*view_.contentItem(), QStringLiteral("packageDetailRemoveButton")), 1);
  EXPECT_EQ(countObjects(*view_.contentItem(), QStringLiteral("packageDetailInstallButton")), 1);
  auto* remove = find("packageDetailRemoveButton");
  auto* install = find("packageDetailInstallButton");
  ASSERT_NE(remove, nullptr);
  ASSERT_NE(install, nullptr);
  auto isInside = [](QQuickItem* item, const QString& panel_name) {
    for (QQuickItem* parent = item; parent != nullptr; parent = parent->parentItem()) {
      if (parent->objectName() == panel_name) {
        return true;
      }
    }
    return false;
  };
  EXPECT_TRUE(isInside(remove, QStringLiteral("installedPage")));
  EXPECT_TRUE(isInside(install, QStringLiteral("explorePage")));
  EXPECT_FALSE(isInside(remove, QStringLiteral("updatesPage")));
  EXPECT_FALSE(isInside(install, QStringLiteral("updatesPage")));
}

TEST_F(RuntimeTransactionScope,
       TheCloseUnavailableNoticeShowsAfterTheCommitPoint) {  // emitProgress(Hooks) + handleCloseRequest
  openPreview(installPlan(), false);
  execute();
  progress(ProgressPhase::Hooks, 0, 0, "");
  EXPECT_EQ(controller_->handleCloseRequest(), holonight_packages_application::CloseDecision::Ignore);
  settle();
  EXPECT_TRUE(text("transactionNotice").contains(QStringLiteral("Closing is unavailable")));
  EXPECT_EQ(service_.cancelCalls(), 0U);
}

TEST_F(RuntimeTransactionScope, OpeningThePagesMakesNoTransactionCall) {
  for (const char* page : {"installed", "updates", "explore", "installed"}) {
    view_.rootObject()->setProperty("currentPage", QString::fromLatin1(page));
    settle();
  }
  EXPECT_TRUE(service_.calls().empty());
  EXPECT_EQ(controller_->state(), State::Idle);
  EXPECT_EQ(refresh_.count(), 0);
}

TEST_F(RuntimeTransactionScope, ActivatingInstallAndRemoveRequestsPlansForTheSelectedPackages) {
  ASSERT_TRUE(QMetaObject::invokeMethod(find("packageDetailRemoveButton"), "clicked"));
  settle();
  ASSERT_EQ(service_.prepareCalls(), 1U);
  EXPECT_EQ(service_.calls().front().request.action, PlanAction::Remove);
  EXPECT_EQ(service_.calls().front().request.names, std::vector<std::string>{"vim"});
}

TEST_F(RuntimeTransactionScope, ExploreDetailsFollowInstalledStateAfterReload) {
  view_.rootObject()->setProperty("currentPage", QStringLiteral("explore"));
  settle();
  auto* panel = find("exploreDetailPanel");
  ASSERT_NE(panel, nullptr);
  auto* indicator = visualObject(*panel, QStringLiteral("packageDetailInstalledIndicator"));
  ASSERT_NE(indicator, nullptr);
  EXPECT_FALSE(indicator->isVisible());

  explore_snapshot_.packages.front().installedVersion = "9.1-1";
  explore_source_->enqueue(explore_snapshot_);
  explore_->reload();
  ASSERT_TRUE(QTest::qWaitFor([this] { return !explore_->loading(); }, 3000));
  settle();
  EXPECT_TRUE(indicator->isVisible());

  explore_snapshot_.packages.front().installedVersion.reset();
  explore_source_->enqueue(explore_snapshot_);
  explore_->reload();
  ASSERT_TRUE(QTest::qWaitFor([this] { return !explore_->loading(); }, 3000));
  settle();
  EXPECT_FALSE(indicator->isVisible());
}

// ---- deterministic-advisor: the advisor card (T-040, T-041) -------------------------------------------------------
// Driven by the fake advisor port's held results; no pointer or focus input.

using holonight_advisor_testing::FakeAdvisorPort;
using holonight_advisor_testing::reportWith;
using holonight_packages_advisor::Level;
using holonight_packages_advisor::Phase;

class RuntimeAdvisorCard : public RuntimeTransactions {
 public:
  void SetUp() override {
    RuntimeTransactions::SetUp();
    advisor_ = std::make_unique<AdvisorController>(port_);
    controller_->setAdvisor(advisor_.get());
    settle();
  }
  void TearDown() override {
    RuntimeTransactions::TearDown();
    controller_->setAdvisor(nullptr);
  }
  // A named child of a named card (the pages and the dialog each have one card).
  QQuickItem* inCard(const char* card, const char* child) {
    auto* root = find(card);
    return root == nullptr ? nullptr : visualObject(*root, QString::fromLatin1(child));
  }
  QString cardText(const char* card, const char* child) {
    auto* item = inCard(card, child);
    return item == nullptr ? QString() : item->property("rawText").toString();
  }
  bool cardVisible(const char* card) {
    auto* item = find(card);
    return item != nullptr && item->isVisible();
  }
  void expand(const char* card) {
    find(card)->setProperty("expanded", true);
    settle();
  }
  void applyAndRun() {
    execute();
    ASSERT_TRUE(port_.releaseBaseline());
    settle();
  }

  void expectInsideWindow(const QQuickItem* item) {
    ASSERT_NE(item, nullptr);
    const auto bounds = item->mapRectToScene(item->boundingRect());
    EXPECT_GE(bounds.top(), 0);
    EXPECT_LE(bounds.bottom(), view_.height());
    EXPECT_GE(bounds.left(), 0);
    EXPECT_LE(bounds.right(), view_.width());
  }

  void expectScrollableReport(const char* card) {
    auto* list = inCard(card, "advisorDetailsList");
    ASSERT_NE(list, nullptr);
    expectInsideWindow(list);
    EXPECT_GT(list->height(), 0);
    EXPECT_LE(list->height(), 240);
    EXPECT_GT(list->property("contentHeight").toReal(), list->height());
    EXPECT_EQ(list->property("count").toInt(), 27);
    ASSERT_TRUE(QTest::qWaitFor([&] { return inCard(card, "advisorFindingTitle") != nullptr; }, 2000));
    ASSERT_TRUE(QMetaObject::invokeMethod(list, "positionViewAtEnd"));
    ASSERT_TRUE(QTest::qWaitFor(
        [&] {
          const auto* note = inCard(card, "advisorCoverageNote");
          return note != nullptr && note->mapRectToScene(note->boundingRect()).bottom() <=
                                        list->mapRectToScene(list->boundingRect()).bottom() + 1;
        },
        2000))
        << card << " contentY " << list->property("contentY").toReal() << " contentHeight "
        << list->property("contentHeight").toReal() << " originY " << list->property("originY").toReal() << " height "
        << list->height() << " note " << inCard(card, "advisorCoverageNote");
    EXPECT_EQ(cardText(card, "advisorCoverageNote"), QStringLiteral("Final coverage note"));
    // The last task and the coverage note can require separate scroll positions in a short viewport.
    constexpr int kPositionAtBeginning = 0;
    ASSERT_TRUE(
        QMetaObject::invokeMethod(list, "positionViewAtIndex", Q_ARG(int, 25), Q_ARG(int, kPositionAtBeginning)));
    const auto find_last_task = [&](const auto& self, QQuickItem* item) -> QQuickItem* {
      if (item->objectName() == QStringLiteral("advisorTaskText") &&
          item->property("rawText").toString() == QStringLiteral("Review /etc/24.pacnew")) {
        return item;
      }
      for (auto* child : item->childItems()) {
        if (auto* found = self(self, child)) {
          return found;
        }
      }
      return nullptr;
    };
    EXPECT_TRUE(QTest::qWaitFor(
        [&] {
          const auto* last_task = find_last_task(find_last_task, list);
          if (last_task == nullptr) {
            return false;
          }
          const auto viewport = list->mapRectToScene(list->boundingRect()).adjusted(0, -1, 0, 1);
          return viewport.contains(last_task->mapRectToScene(last_task->boundingRect()));
        },
        2000));
  }

  static holonight_packages_advisor::AdvisorReport longReport(Phase phase) {
    auto report = reportWith({{"P5", Level::RebootRecommended}}, {"Final coverage note"}, phase);
    report.findings.front().evidence.clear();
    for (int i = 1; i <= 24; ++i) {
      const auto path = "/etc/" + std::to_string(i) + ".pacnew";
      report.tasks.push_back({.kind = "pacnew", .text = "Review " + path, .copy_text = path});
    }
    return report;
  }

  FakeAdvisorPort port_;
  std::unique_ptr<AdvisorController> advisor_;
};

TEST_F(RuntimeAdvisorCard, ThePreCardShowsAnalysingThenTheCollapsedReport) {  // planPreviewed + releasePre
  openPreview(installPlan(), false);
  ASSERT_TRUE(cardVisible("advisorPreCard"));
  EXPECT_EQ(cardText("advisorPreCard", "advisorHeadline"), QStringLiteral("Analysing…"));
  ASSERT_TRUE(port_.releasePre(reportWith(
      {{"K1", Level::RebootRecommended}, {"U1", Level::RestartServices}, {"L1", Level::RestartApplication}})));
  settle();
  EXPECT_EQ(cardText("advisorPreCard", "advisorHeadline"), QStringLiteral("Reboot recommended"));
  EXPECT_EQ(cardText("advisorPreCard", "advisorReason"), QStringLiteral("Expected: K1"));
  EXPECT_EQ(cardText("advisorPreCard", "advisorMore"), QStringLiteral("+2 more"));
  // REQ-F-052: the level's status role; the reboot levels are the warning role, the same value an inline warning uses.
  // REQ-F-052: the reboot levels use the warning role. HnStatusIndicator.Status declares Neutral, Info, Success,
  // Warning, Error in that order.
  constexpr int kWarningStatus = 3;
  EXPECT_EQ(inCard("advisorPreCard", "advisorStatus")->property("status").toInt(), kWarningStatus);
}

TEST_F(RuntimeAdvisorCard, AnEmptyPreReportHidesTheCardAndAPartialOneSaysNoActionDetected) {
  openPreview(installPlan(), false);
  ASSERT_TRUE(port_.releasePre(reportWith({})));
  settle();
  EXPECT_FALSE(cardVisible("advisorPreCard"));
  controller_->dismiss();
  settle();
  openPreview(installPlan(), false);
  ASSERT_TRUE(port_.releasePre(reportWith({}, {"no system bus"})));
  settle();
  ASSERT_TRUE(cardVisible("advisorPreCard"));
  EXPECT_EQ(cardText("advisorPreCard", "advisorHeadline"), QStringLiteral("No action detected"));
  expand("advisorPreCard");
  ASSERT_NE(inCard("advisorPreCard", "advisorCoverageNote"), nullptr);
  EXPECT_EQ(cardText("advisorPreCard", "advisorCoverageNote"), QStringLiteral("no system bus"));
  EXPECT_EQ(view_.rootObject()->findChildren<QObject*>(QStringLiteral("advisorReportDialog")).size(), 1);
  EXPECT_FALSE(
      view_.rootObject()->findChild<QObject*>(QStringLiteral("advisorReportDialog"))->property("visible").toBool());
}

TEST_F(RuntimeAdvisorCard, TheExpandedCardListsFindingsByLevelThenTasksThenNotes) {
  openPreview(installPlan(), false);
  auto report = reportWith(
      {{"K1", Level::RebootRecommended}, {"U1", Level::RestartServices}, {"G1", Level::RebootStronglyRecommended}},
      {"2 processes not inspected."});
  std::ranges::stable_sort(report.findings,
                           [](const auto& left, const auto& right) { return left.level > right.level; });
  report.tasks = {{.kind = "pacnew", .text = "Review /etc/a.pacnew", .copy_text = "/etc/a.pacnew"}};
  ASSERT_TRUE(port_.releasePre(report));
  settle();
  expand("advisorPreCard");
  auto* list = inCard("advisorPreCard", "advisorDetailsList");
  ASSERT_NE(list, nullptr);
  EXPECT_TRUE(list->isVisible());
  EXPECT_GE(list->property("count").toInt(), 8);
  ASSERT_TRUE(QTest::qWaitFor([&] { return inCard("advisorPreCard", "advisorFindingTitle") != nullptr; }, 2000));
  EXPECT_EQ(cardText("advisorPreCard", "advisorFindingTitle"), QStringLiteral("Expected: G1"));
  ASSERT_TRUE(QMetaObject::invokeMethod(list, "positionViewAtEnd"));
  ASSERT_TRUE(QTest::qWaitFor([&] { return inCard("advisorPreCard", "advisorCoverageNote") != nullptr; }, 2000));
  EXPECT_EQ(cardText("advisorPreCard", "advisorTaskText"), QStringLiteral("Review /etc/a.pacnew"));
  auto* copy = inCard("advisorPreCard", "advisorCopyButton");
  ASSERT_NE(copy, nullptr);
  EXPECT_TRUE(QMetaObject::invokeMethod(copy, "clicked"));
  EXPECT_EQ(QGuiApplication::clipboard()->text(), QStringLiteral("/etc/a.pacnew"));
  EXPECT_TRUE(cardText("advisorPreCard", "advisorCoverageNote").contains(QStringLiteral("not inspected")));
  const auto* note = inCard("advisorPreCard", "advisorCoverageNote");
  ASSERT_NE(note, nullptr);
  EXPECT_GT(note->mapToScene({0, 0}).y(), copy->mapToScene({0, 0}).y());
}

// arch-news-matching REQ-F-035..037, G-2; deterministic-advisor REQ-F-053: an Arch News finding shows its date and
// "Open article", which only hands the https link to the opener. Every control in the expanded card is one of three
// kinds (expand, copy, open article), and none of them reaches the transaction.
TEST_F(RuntimeAdvisorCard, ANewsFindingShowsItsDateAndOpensOnlyItsArticle) {
  std::vector<QUrl> opened;
  advisor_->setUrlOpener([&opened](const QUrl& url) { opened.push_back(url); });
  openPreview(installPlan(), false);
  auto report = holonight_advisor_testing::withNews(
      reportWith({{"N1", Level::ManualIntervention}}), "https://archlinux.org/news/x/",
      std::chrono::sys_seconds{std::chrono::sys_days{std::chrono::year{2026} / 11 / 20}});
  report.tasks = {{.kind = "pacnew", .text = "Review /etc/a.pacnew", .copy_text = "/etc/a.pacnew"}};
  ASSERT_TRUE(port_.releasePre(report));
  settle();
  expand("advisorPreCard");
  ASSERT_TRUE(QTest::qWaitFor([&] { return inCard("advisorPreCard", "advisorNewsLink") != nullptr; }, 2000));
  EXPECT_TRUE(cardText("advisorPreCard", "advisorNewsDate").startsWith(QStringLiteral("Published ")));
  auto* link = inCard("advisorPreCard", "advisorNewsLink");
  EXPECT_TRUE(link->isVisible());
  EXPECT_EQ(link->property("text").toString(), QStringLiteral("Open article"));

  const auto calls_before = service_.calls().size();
  ASSERT_TRUE(QMetaObject::invokeMethod(link, "clicked"));
  settle();
  ASSERT_EQ(opened.size(), 1U);
  EXPECT_EQ(opened.front(), QUrl(QStringLiteral("https://archlinux.org/news/x/")));
  EXPECT_EQ(service_.calls().size(), calls_before);
  EXPECT_TRUE(port_.baseline_requests.empty());
  EXPECT_TRUE(enabled("transactionConfirmButton"));

  // The control enumeration: every button inside the card is one of the three allowed kinds.
  auto* list = inCard("advisorPreCard", "advisorDetailsList");
  ASSERT_NE(list, nullptr);
  ASSERT_TRUE(QMetaObject::invokeMethod(list, "positionViewAtEnd"));
  ASSERT_TRUE(QTest::qWaitFor([&] { return inCard("advisorPreCard", "advisorCopyButton") != nullptr; }, 2000));
  QSet<QString> kinds;
  const auto collect = [&kinds](const auto& self, QQuickItem* item) -> void {
    if (item->inherits("QQuickAbstractButton")) {
      kinds.insert(item->objectName());
    }
    for (auto* child : item->childItems()) {
      self(self, child);
    }
  };
  collect(collect, find("advisorPreCard"));
  const QSet<QString> allowed{
      QStringLiteral("advisorExpandButton"),
      QStringLiteral("advisorCopyButton"),
      QStringLiteral("advisorNewsLink"),
  };
  EXPECT_TRUE(kinds.contains(QStringLiteral("advisorCopyButton")));
  EXPECT_TRUE(allowed.contains(kinds)) << kinds.values().join(u',').toStdString();
}

TEST_F(RuntimeAdvisorCard, ANewsFindingWithANonHttpsLinkShowsTheDateWithoutTheButton) {
  openPreview(installPlan(), false);
  ASSERT_TRUE(port_.releasePre(holonight_advisor_testing::withNews(
      reportWith({{"N1", Level::ManualIntervention}}), "http://archlinux.org/news/x/", std::chrono::sys_seconds{})));
  settle();
  expand("advisorPreCard");
  ASSERT_TRUE(QTest::qWaitFor([&] { return inCard("advisorPreCard", "advisorNewsDate") != nullptr; }, 2000));
  EXPECT_TRUE(inCard("advisorPreCard", "advisorNewsDate")->isVisible());
  const auto* link = inCard("advisorPreCard", "advisorNewsLink");
  EXPECT_TRUE(link == nullptr || !link->isVisible());
}

namespace platform = holonight_packages_platform;

constexpr NewsTime kPublished{std::chrono::sys_days{std::chrono::year{2026} / 11 / 20}};
constexpr NewsTime kNewsNow = kPublished + std::chrono::days{1};

class RuntimeNewsFacts final : public platform::FactCollector {
 public:
  [[nodiscard]] std::string_view id() const noexcept override { return "runtime fixture"; }
  [[nodiscard]] bool wanted(platform::CollectPurpose /*purpose*/) const noexcept override { return true; }
  [[nodiscard]] std::expected<void, platform::CollectorError> collect(platform::CollectContext& context) override {
    context.host->packages = {
        {
            .name = "vim",
            .version = "9.1-1",
            .files = {},
            .depends = {},
            .provides = {},
            .dkms_trees = {},
            .install_date = (kPublished - std::chrono::days{1}).time_since_epoch().count(),
        },
    };
    return {};
  }
};

class RuntimeCachedNewsCard : public RuntimeAdvisorCard, public testing::WithParamInterface<const char*> {
 public:
  void SetUp() override {
    RuntimeTransactions::SetUp();
    ASSERT_TRUE(directory_.isValid());
    auto store = std::make_shared<holonight_packages_persistence::JsonNewsCacheStore>(
        directory_.filePath(QStringLiteral("arch-news.json")).toStdString());
    NewsCache cache;
    cache.checked_at = kNewsNow;
    cache.items.push_back({
        .guid = "runtime-news",
        .title = "vim and gpm require manual intervention",
        .link = GetParam(),
        .published = kPublished,
    });
    ASSERT_TRUE(store->save(cache).has_value());

    std::vector<std::unique_ptr<platform::FactCollector>> facts;
    facts.push_back(std::make_unique<RuntimeNewsFacts>());
    runner_.deferred = true;
    advisor_service_ = std::make_unique<holonight_packages_application::AdvisorService>(
        runner_, std::make_shared<platform::HostFactsCollector>(std::move(facts)), platform::HookFileReader{},
        holonight_packages_application::AdvisorNewsSource{
            .store = store,
            .clock = std::make_shared<holonight_packages_testing::FakeClock>(kNewsNow),
        });
    advisor_ = std::make_unique<AdvisorController>(*advisor_service_);
    controller_->setAdvisor(advisor_.get());
  }

  void TearDown() override {
    RuntimeAdvisorCard::TearDown();
    advisor_.reset();
  }

 protected:
  holonight_packages_testing::ManualWorkRunner runner_;

 private:
  QTemporaryDir directory_;
  std::unique_ptr<holonight_packages_application::AdvisorService> advisor_service_;
};

TEST_P(RuntimeCachedNewsCard, MatchesCachedNewsAndShowsTheLocalDateAndAllowedLink) {
  constexpr auto* card = "advisorPreCard";
  const QUrl article(QString::fromLatin1(GetParam()));
  std::vector<QUrl> opened;
  advisor_->setUrlOpener([&opened](const QUrl& url) { opened.push_back(url); });
  auto plan = installPlan();
  plan.changes.front().old_version = "9.1-1";
  plan.changes.front().new_version = "9.1-2";
  openPreview(plan, false);
  ASSERT_TRUE(runner_.pending());
  runner_.runPending();
  settle();
  ASSERT_TRUE(cardVisible(card));
  expand(card);
  ASSERT_TRUE(QTest::qWaitFor([&] { return inCard(card, "advisorNewsDate") != nullptr; }, 2000));
  EXPECT_EQ(cardText(card, "advisorFindingTitle"), QStringLiteral("Expected: vim and gpm require manual intervention"));
  const auto midnight = QDateTime(QDate(2026, 11, 20), QTime(0, 0), QTimeZone::UTC);
  const auto local_date = midnight.toTimeZone(QTimeZone::systemTimeZone()).date();
  EXPECT_EQ(cardText(card, "advisorNewsDate"),
            QStringLiteral("Published %1").arg(QLocale().toString(local_date, QLocale::ShortFormat)));
  ASSERT_TRUE(QTest::qWaitFor([&] { return inCard(card, "advisorEvidenceValue") != nullptr; }, 2000));
  EXPECT_EQ(cardText(card, "advisorEvidenceValue"), QStringLiteral("vim, gpm"));

  const auto before = service_.calls().size();
  auto* link = inCard(card, "advisorNewsLink");
  if (article.scheme() == u"https") {
    ASSERT_NE(link, nullptr);
    ASSERT_TRUE(link->isVisible());
    ASSERT_TRUE(QMetaObject::invokeMethod(link, "clicked"));
    EXPECT_THAT(opened, testing::ElementsAre(article));
  } else {
    EXPECT_TRUE(link == nullptr || !link->isVisible());
    EXPECT_TRUE(opened.empty());
  }
  EXPECT_EQ(service_.calls().size(), before);
  ASSERT_TRUE(enabled("transactionConfirmButton"));
  ASSERT_TRUE(QMetaObject::invokeMethod(find("transactionConfirmButton"), "clicked"));
  ASSERT_TRUE(runner_.pending());
  runner_.runPending();
  settle();
  ASSERT_EQ(service_.calls().size(), before + 1);
  EXPECT_EQ(service_.calls().back().kind, FakeTransactionService::Call::Kind::Execute);
}

INSTANTIATE_TEST_SUITE_P(ArticleSchemes, RuntimeCachedNewsCard,
                         testing::Values("https://archlinux.org/news/runtime/", "file:///tmp/runtime-news",
                                         "javascript:alert(1)"));

TEST_F(RuntimeAdvisorCard, ApplyDoesNotWaitForTheAnalysisAndManualInterventionKeepsItEnabled) {
  openPreview(installPlan(), false);
  EXPECT_TRUE(enabled("transactionConfirmButton"));  // the pre-report is still analysing
  ASSERT_TRUE(port_.releasePre(reportWith({{"News", Level::ManualIntervention}})));
  settle();
  EXPECT_TRUE(enabled("transactionConfirmButton"));
  execute();
  EXPECT_EQ(port_.baseline_requests.size(), 1U);
  ASSERT_TRUE(port_.releaseBaseline());
  settle();
  ASSERT_GE(service_.calls().size(), 2U);
  EXPECT_EQ(service_.calls().back().kind, FakeTransactionService::Call::Kind::Execute);
}

TEST_F(RuntimeAdvisorCard, TheResultPageFillsInThePostReportAndShowsNoActionNeeded) {
  openPreview(installPlan(), false);
  applyAndRun();
  service_.completeExecute(ExecutionResult::succeeded({}));
  settle();
  ASSERT_TRUE(cardVisible("advisorPostCard"));
  EXPECT_EQ(cardText("advisorPostCard", "advisorHeadline"), QStringLiteral("Analysing…"));
  EXPECT_FALSE(text("transactionMessage").isEmpty());  // the outcome is shown at once
  ASSERT_TRUE(port_.releasePost(reportWith({}, {}, Phase::Post)));
  settle();
  EXPECT_EQ(cardText("advisorPostCard", "advisorHeadline"), QStringLiteral("No action needed"));
}

TEST_F(RuntimeAdvisorCard, AFailedCommitShowsTheCardBelowTheFailureAndARefusalShowsNone) {
  openPreview(installPlan(), false);
  applyAndRun();
  ExecutionResult failed = ExecutionResult::failed(TransactionErrorCode::TransactionFailed);
  failed.facts.commit_started = true;
  service_.completeExecute(failed);
  settle();
  ASSERT_TRUE(cardVisible("advisorPostCard"));
  EXPECT_GT(find("advisorPostCard")->mapToScene({0, 0}).y(), find("transactionMessage")->mapToScene({0, 0}).y());
  controller_->dismiss();
  settle();
  openPreview(installPlan(), false);
  applyAndRun();
  service_.completeExecute(FakeTransactionService::failed(TransactionErrorCode::DownloadFailed));
  settle();
  EXPECT_FALSE(cardVisible("advisorPostCard"));
}

TEST_F(RuntimeAdvisorCard, ExpandedTransactionReportsKeepActionsAndBothListsReachable) {
  view_.resize(720, 480);
  service_.setVersion(3);
  ASSERT_TRUE(controller_->requestUpgrade());
  service_.completeProbes();
  ASSERT_TRUE(service_.completePrepare(FakeTransactionService::previewOf("plan-u", upgradePlan(500, true))));
  ASSERT_TRUE(port_.releasePre(longReport(Phase::Pre)));
  settle();
  expand("advisorPreCard");
  expectScrollableReport("advisorPreCard");
  expectInsideWindow(find("transactionConfirmButton"));
  expectInsideWindow(find("transactionCancelButton"));
  ASSERT_NE(find("upgradePreviewList"), nullptr);
  EXPECT_GT(find("upgradePreviewList")->height(), 0);

  applyAndRun();
  std::vector<ChangedPackage> changed;
  changed.reserve(24);
  for (int i = 0; i < 24; ++i) {
    changed.push_back({
        .name = "package-" + std::to_string(i),
        .action = ChangeAction::Install,
        .old_version = "1",
        .new_version = "2",
    });
  }
  ASSERT_TRUE(service_.completeExecute(ExecutionResult::succeeded(std::move(changed))));
  ASSERT_TRUE(port_.releasePost(longReport(Phase::Post)));
  settle();
  EXPECT_EQ(find("transactionTitle")->property("rawText").toString(), QStringLiteral("System updated"));
  EXPECT_TRUE(find("transactionMessage")->property("rawText").toString().contains(QStringLiteral("24 packages")));
  EXPECT_FALSE(visible("transactionResultList"));
  expand("advisorPostCard");
  expectScrollableReport("advisorPostCard");
  EXPECT_FALSE(visible("transactionResultList"));
  ASSERT_TRUE(QMetaObject::invokeMethod(find("transactionChangedPackagesButton"), "clicked"));
  settle();
  EXPECT_TRUE(visible("transactionResultList"));
  expectInsideWindow(find("transactionCloseButton"));
  ASSERT_NE(find("transactionResultList"), nullptr);
  EXPECT_GT(find("transactionResultList")->height(), 0);
}

TEST_F(RuntimeAdvisorCard, PostAndLastReportsShowTheSameCopyableCommands) {
  using holonight_packages_advisor::Scope;
  view_.resize(720, 430);
  view_.rootObject()->setProperty("currentPage", QStringLiteral("updates"));
  openPreview(installPlan(), false);
  applyAndRun();
  ASSERT_TRUE(service_.completeExecute(ExecutionResult::succeeded({})));

  auto report = reportWith({{"U1", Level::RestartServices}}, {}, Phase::Post);
  report.restart_services = {
      {.scope = Scope::System, .unit = "libvirtd.service"},
      {.scope = Scope::System, .unit = "virtlogd.service"},
      {.scope = Scope::User, .unit = "wireplumber.service"},
  };
  ASSERT_TRUE(port_.releasePost(std::move(report)));
  settle();

  const auto copyFirst = [this](const char* card) {
    auto* button = inCard(card, "advisorCopyCommandButton");
    ASSERT_NE(button, nullptr);
    ASSERT_TRUE(button->isVisible());
    ASSERT_TRUE(QMetaObject::invokeMethod(button, "clicked"));
    EXPECT_EQ(QGuiApplication::clipboard()->text(), QStringLiteral("sudo systemctl restart -- libvirtd.service"));
  };

  EXPECT_FALSE(find("advisorPostCard")->property("expanded").toBool());
  copyFirst("advisorPostCard");
  expand("advisorPostCard");
  expectInsideWindow(find("transactionCloseButton"));
  controller_->dismiss();
  settle();

  ASSERT_TRUE(QMetaObject::invokeMethod(find("lastUpdateReportButton"), "clicked"));
  settle();
  copyFirst("advisorLastCard");
  expectInsideWindow(find("advisorReportCloseButton"));
}

TEST_F(RuntimeAdvisorCard, TheUpdatesPageReopensALongReportWithFocusDuringAnOnlineCheck) {
  view_.resize(720, 480);
  view_.rootObject()->setProperty("currentPage", QStringLiteral("updates"));
  settle();
  ASSERT_NE(find("lastUpdateReportButton"), nullptr);
  EXPECT_FALSE(enabled("lastUpdateReportButton"));
  openPreview(installPlan(), false);
  applyAndRun();
  service_.completeExecute(ExecutionResult::succeeded({}));
  settle();
  ASSERT_TRUE(port_.releasePost(longReport(Phase::Post)));
  controller_->dismiss();
  settle();
  UpdateCheckClientStatus status;
  status.serviceReachable = true;
  status.checking = true;
  check_client_.setStatus(status);
  settle();
  ASSERT_TRUE(visible("updatesCheckBusy"));
  EXPECT_FALSE(enabled("updatesCheckNowButton"));
  auto* report_action = find("lastUpdateReportButton");
  auto* update_action = find("updateSystemButton");
  ASSERT_NE(report_action, nullptr);
  ASSERT_NE(update_action, nullptr);
  expectInsideWindow(report_action);
  expectInsideWindow(update_action);
  EXPECT_GT(report_action->mapToScene({0, 0}).y(), update_action->mapToScene({0, 0}).y());
  view_.resize(1360, 890);
  settle();
  EXPECT_NEAR(report_action->mapToScene({0, 0}).y(), update_action->mapToScene({0, 0}).y(), 1);
  view_.resize(720, 480);
  settle();
  EXPECT_TRUE(enabled("lastUpdateReportButton"));
  EXPECT_TRUE(QMetaObject::invokeMethod(find("lastUpdateReportButton"), "clicked"));
  settle();
  auto* dialog = view_.rootObject()->findChild<QObject*>(QStringLiteral("advisorReportDialog"));
  ASSERT_NE(dialog, nullptr);
  EXPECT_TRUE(QTest::qWaitFor([dialog] { return dialog->property("visible").toBool(); }, 2000));
  EXPECT_EQ(cardText("advisorLastCard", "advisorHeadline"), QStringLiteral("Reboot recommended"));
  EXPECT_TRUE(QTest::qWaitFor([dialog] { return dialog->property("activeFocus").toBool(); }, 2000));
  expectScrollableReport("advisorLastCard");
  expectInsideWindow(find("advisorReportCloseButton"));
}

}  // namespace
