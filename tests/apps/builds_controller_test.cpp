// aur-build-workflow T-047 (REQ-F-042, REQ-F-052, REQ-F-053, REQ-F-067): BuildsController over a scripted Builds
// client and the real TransactionController with a fake helper service.
#include "BuildsController.h"
#include "TransactionController.h"
#include "fake_builds_client.h"
#include "fake_package_list_refresh.h"
#include "fake_transaction_service.h"

#include <QSignalSpy>
#include <QTest>

#include <gtest/gtest.h>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace {

using holonight_packages_domain::AurClassification;
using holonight_packages_domain::AurEntry;
using holonight_packages_domain::AurStatus;
using holonight_packages_domain::BuildOutput;
using holonight_packages_domain::BuildPlanReply;
using holonight_packages_domain::BuildState;
using holonight_packages_domain::FileDescriptor;
using holonight_packages_domain::OutputKind;
using holonight_packages_domain::PlanAction;
using holonight_packages_domain::ProbeMode;
using holonight_packages_domain::ServiceError;
using holonight_packages_testing::FakeBuildsClient;
using holonight_packages_testing::FakePackageListRefresh;
using holonight_packages_testing::FakeTransactionService;

const std::string kBuild(32, 'a');

AurEntry entry(const std::string& name, AurClassification classification) {
  return {
      .name = name,
      .classification = classification,
      .installed_version = "1.0-1",
      .aur_version = "1.1-1",
      .package_base = name,
      .maintainer = "someone",
      .out_of_date = {},
      .last_lookup_at = 1'764'400'000,
      .last_error = {},
  };
}

BuildOutput output(const std::string& name, bool preselected, bool installed) {
  return {
      .pkgname = name,
      .version = "1.1-1",
      .arch = "x86_64",
      .kind = OutputKind::Regular,
      .preselected = preselected,
      .installed = installed,
      .size = 10,
  };
}

holonight_packages_domain::BuiltFileHandle handle(const std::string& name) {
  return {
      .pkgname = name,
      .pkgbase = "foo",
      .version = "1.1-1",
      .arch = "x86_64",
      .sha256 = std::string(64, 'f'),
      .descriptor = std::make_shared<const FileDescriptor>(),
  };
}

class BuildsControllerTest : public ::testing::Test {
 protected:
  void SetUp() override {
    controller_.setAurStatus(AurStatus{
        .link_templates = {},
        .entries =
            {
                entry("foo", AurClassification::AurUpdate),
                entry("tool-git", AurClassification::Development),
                entry("same", AurClassification::UpToDate),
                entry("newer", AurClassification::InstalledNewer),
            },
    });
  }

  // begin(name, intent) up to the ready page with `outputs`; the helper answers the probe with `version`.
  void ready(const QString& name, const QString& intent, std::vector<BuildOutput> outputs, std::uint32_t version,
             bool helper_exits_during_build = false) {
    service_.setVersion(version);
    BuildPlanReply planned;
    planned.summary.id = kBuild;
    planned.summary.pkgname = name.toStdString();
    planned.summary.pkgbase = name.toStdString();
    planned.summary.state = BuildState::Reviewing;
    planned.summary.commit = std::string(40, 'c');
    client_.plan_replies.emplace_back(planned);
    client_.review_files_replies.emplace_back(holonight_packages_domain::BuildReviewFilesReply{
        .result = {},
        .files = {{.path = "PKGBUILD", .kind = "text"}},
    });
    ASSERT_TRUE(controller_.begin(name, intent));
    service_.completeProbes();
    client_.deliver();
    ASSERT_EQ(controller_.state(), QStringLiteral("notice"));
    controller_.continueAfterNotice();
    client_.deliver();
    ASSERT_EQ(controller_.state(), QStringLiteral("reviewing"));
    controller_.approve();
    client_.deliver();
    ASSERT_EQ(controller_.state(), QStringLiteral("building"));
    if (helper_exits_during_build) {
      stopHelper();
      service_.completeProbes();
    }
    client_.artifacts_replies.emplace_back(
        holonight_packages_domain::BuildArtifactsReply{.result = {}, .outputs = std::move(outputs)});
    client_.emitState({.build = kBuild, .state = BuildState::Ready, .reason = {}, .reason_text = {}});
    client_.deliver();
    ASSERT_EQ(controller_.state(), QStringLiteral("ready"));
    service_.completeProbes();
  }

  void stopHelper() {
    service_.setVersion(std::unexpected(ServiceError{.kind = ServiceError::Kind::HelperUnavailable, .failure = {}}));
    service_.notifyOwnerChanged();
  }

  void queueBuiltFile() {
    client_.begin_install_replies.emplace_back(
        holonight_packages_domain::BuildBeginInstallReply{.result = {}, .files = {handle("foo")}});
  }

  void expectNoInstall() {
    EXPECT_EQ(client_.callsStartingWith("BeginInstall"), 0U);
    EXPECT_EQ(client_.callsStartingWith("Discard"), 0U);
    EXPECT_TRUE(service_.calls().empty());
  }

  FakeBuildsClient client_;
  FakeTransactionService service_;
  FakePackageListRefresh refresh_;
  TransactionController transactions_{service_, refresh_};
  BuildsController controller_{client_, transactions_, [] { return std::string("AUR notice"); }};
};

// REQ-F-042.
TEST_F(BuildsControllerTest, InstalledSiblingsArePreCheckedAndSentInOnePlan) {
  ready(QStringLiteral("foo"), QStringLiteral("update"),
        {output("foo", true, true), output("foo-libs", false, true), output("foo-docs", false, false)}, 4);
  BuildOutputModel* outputs = controller_.outputs();
  ASSERT_EQ(outputs->rowCount(), 3);
  EXPECT_EQ(outputs->selectedCount(), 2);
  EXPECT_TRUE(outputs->data(outputs->index(1), BuildOutputModel::SelectedRole).toBool());
  EXPECT_FALSE(outputs->data(outputs->index(2), BuildOutputModel::SelectedRole).toBool());
  EXPECT_TRUE(controller_.installEnabled());

  controller_.chooseInstall();
  client_.begin_install_replies.emplace_back(
      holonight_packages_domain::BuildBeginInstallReply{.result = {}, .files = {handle("foo"), handle("foo-libs")}});
  controller_.install();
  service_.completeProbes();
  client_.deliver();
  EXPECT_EQ(client_.callsStartingWith("BeginInstall " + kBuild + " foo foo-libs"), 1U);
  ASSERT_EQ(service_.prepareCalls(), 1U);
  const auto& request = service_.calls().back().request;
  EXPECT_EQ(request.action, PlanAction::InstallLocal);
  EXPECT_EQ(request.names, (std::vector<std::string>{"foo", "foo-libs"}));
  ASSERT_TRUE(request.local.has_value());
  EXPECT_EQ(request.local->packages.size(), 2U);
  EXPECT_EQ(transactions_.title(), QStringLiteral("Install built package foo"));
}

TEST_F(BuildsControllerTest, HelperThatExitsDuringBuildIsProbedOnlyOnFinalInstall) {
  ready(QStringLiteral("foo"), QStringLiteral("update"), {output("foo", true, true)}, 4, true);
  ASSERT_TRUE(controller_.installEnabled());
  EXPECT_TRUE(controller_.installDisabledReason().isEmpty());
  const auto probes = service_.probeCalls();
  controller_.chooseInstall();
  controller_.cancelSelection();
  controller_.chooseInstall();
  EXPECT_EQ(service_.probeCalls(), probes);

  controller_.install();
  controller_.install();
  EXPECT_EQ(controller_.stateText(), QStringLiteral("Checking the package helper…"));
  EXPECT_FALSE(controller_.installEnabled());
  ASSERT_EQ(service_.probeCalls(), probes + 1);
  EXPECT_EQ(service_.probes().back(), ProbeMode::AutoStartForBuild);
  expectNoInstall();

  queueBuiltFile();
  service_.setVersion(4U);
  service_.notifyOwnerChanged();  // the probe activated the helper
  service_.completeProbes();
  client_.deliver();
  EXPECT_EQ(client_.callsStartingWith("BeginInstall"), 1U);
  ASSERT_EQ(service_.prepareCalls(), 1U);
  EXPECT_EQ(service_.calls().back().request.action, PlanAction::InstallLocal);
}

TEST_F(BuildsControllerTest, HelperThatExitsDuringSelectionIsProbedAgain) {
  ready(QStringLiteral("foo"), QStringLiteral("update"), {output("foo", true, true)}, 4);
  controller_.chooseInstall();
  stopHelper();  // leave its passive probe pending
  ASSERT_TRUE(controller_.installEnabled());
  controller_.install();
  ASSERT_EQ(service_.probes().back(), ProbeMode::AutoStartForBuild);
  queueBuiltFile();
  service_.completeProbe(1, 4U);
  service_.completeProbes();  // the older passive failure must leave the explicit result intact
  client_.deliver();
  EXPECT_TRUE(transactions_.localInstallAvailable());
  EXPECT_EQ(client_.callsStartingWith("BeginInstall"), 1U);
  EXPECT_EQ(service_.prepareCalls(), 1U);
}

TEST_F(BuildsControllerTest, FailedAndTimedOutProbesKeepSelectionForSuccessfulRetry) {
  ready(QStringLiteral("foo"), QStringLiteral("update"), {output("foo", true, true)}, 4);
  controller_.chooseInstall();
  for (const auto error : {ServiceError::Kind::HelperUnavailable, ServiceError::Kind::NoReply}) {
    controller_.install();
    service_.completeProbe(0, std::unexpected(ServiceError{.kind = error, .failure = {}}));
    EXPECT_EQ(controller_.noticeText(), QStringLiteral("Could not contact the package helper. Try again."));
    EXPECT_EQ(controller_.state(), QStringLiteral("confirmingInstall"));
    EXPECT_TRUE(controller_.installEnabled());
    EXPECT_EQ(controller_.outputs()->selectedCount(), 1);
    expectNoInstall();
  }

  queueBuiltFile();
  controller_.install();
  service_.completeProbes();
  client_.deliver();
  EXPECT_EQ(client_.callsStartingWith("BeginInstall"), 1U);
  EXPECT_EQ(service_.prepareCalls(), 1U);
}

TEST_F(BuildsControllerTest, FreshProbeCanFindAnOlderHelper) {
  ready(QStringLiteral("foo"), QStringLiteral("update"), {output("foo", true, true)}, 4);
  controller_.chooseInstall();
  controller_.install();
  service_.completeProbe(0, 3U);
  EXPECT_EQ(controller_.installDisabledReason(), QString::fromLatin1(BuildsController::kOlderHelperText));
  EXPECT_FALSE(controller_.installEnabled());
  const auto probes = service_.probeCalls();
  controller_.install();
  EXPECT_EQ(service_.probeCalls(), probes);
  expectNoInstall();
}

TEST_F(BuildsControllerTest, BackCancelsPendingProbeAndAReopenedSelectionCanRetry) {
  ready(QStringLiteral("foo"), QStringLiteral("update"), {output("foo", true, true)}, 4);
  controller_.chooseInstall();
  controller_.install();
  const auto probes = service_.probeCalls();
  controller_.cancelSelection();
  controller_.chooseInstall();
  EXPECT_EQ(service_.probeCalls(), probes);
  EXPECT_TRUE(controller_.installEnabled());
  controller_.install();
  service_.completeProbe(0, 3U);  // stale reply from the first selection
  EXPECT_EQ(controller_.stateText(), QStringLiteral("Checking the package helper…"));
  EXPECT_TRUE(controller_.installDisabledReason().isEmpty());
  expectNoInstall();

  queueBuiltFile();
  service_.completeProbes();
  client_.deliver();
  EXPECT_EQ(client_.callsStartingWith("BeginInstall"), 1U);
  EXPECT_EQ(service_.prepareCalls(), 1U);
}

// REQ-F-052, REQ-F-053.
TEST_F(BuildsControllerTest, UpdateAndRebuildIntentsFollowTheAurStatus) {
  EXPECT_EQ(controller_.actionFor(QStringLiteral("foo")), QStringLiteral("update"));
  EXPECT_EQ(controller_.actionFor(QStringLiteral("tool-git")), QStringLiteral("rebuild"));
  EXPECT_TRUE(controller_.actionFor(QStringLiteral("same")).isEmpty());
  EXPECT_TRUE(controller_.actionFor(QStringLiteral("newer")).isEmpty());
  EXPECT_TRUE(controller_.actionFor(QStringLiteral("unknown")).isEmpty());

  EXPECT_FALSE(controller_.begin(QStringLiteral("same"), QStringLiteral("update")));
  EXPECT_FALSE(controller_.begin(QStringLiteral("tool-git"), QStringLiteral("update")));
  EXPECT_FALSE(controller_.begin(QStringLiteral("foo"), QStringLiteral("rebuild")));
  EXPECT_FALSE(controller_.begin(QStringLiteral("foo"), QStringLiteral("upgrade")));
  EXPECT_EQ(client_.callsStartingWith("CheckToolchain"), 0U);  // only the startup ListBuilds was sent
  EXPECT_EQ(client_.callsStartingWith("Plan"), 0U);

  ASSERT_TRUE(controller_.begin(QStringLiteral("tool-git"), QStringLiteral("rebuild")));
  client_.deliver();
  controller_.continueAfterNotice();
  EXPECT_EQ(client_.callsStartingWith("Plan tool-git rebuild"), 1U);
  EXPECT_EQ(controller_.intent(), QStringLiteral("rebuild"));
  EXPECT_FALSE(controller_.begin(QStringLiteral("foo"), QStringLiteral("update")));  // one build at a time
}

// REQ-F-067.
TEST_F(BuildsControllerTest, AnOlderHelperDisablesTheInstallControl) {
  ready(QStringLiteral("foo"), QStringLiteral("update"), {output("foo", true, true)}, 3);
  EXPECT_FALSE(controller_.installEnabled());
  EXPECT_EQ(controller_.installDisabledReason(), QString::fromLatin1(BuildsController::kOlderHelperText));
  EXPECT_EQ(controller_.noticeText(), QString::fromLatin1(BuildsController::kOlderHelperText));
  controller_.chooseInstall();
  controller_.install();
  client_.deliver();
  EXPECT_EQ(client_.callsStartingWith("BeginInstall"), 0U);
  EXPECT_EQ(client_.callsStartingWith("Discard"), 0U);  // the artifact stays
  EXPECT_EQ(service_.prepareCalls(), 0U);
}

TEST_F(BuildsControllerTest, ANewerHelperFoundLaterEnablesTheInstallControl) {
  ready(QStringLiteral("foo"), QStringLiteral("update"), {output("foo", true, true)}, 3);
  ASSERT_FALSE(controller_.installEnabled());
  service_.setVersion(std::uint32_t{4});
  transactions_.probeForBuild();
  service_.completeProbes();
  EXPECT_TRUE(controller_.installEnabled());
  EXPECT_TRUE(controller_.installDisabledReason().isEmpty());
  EXPECT_TRUE(controller_.noticeText().isEmpty());
}

TEST_F(BuildsControllerTest, EmptyReattachmentNotifiesBothAvailabilityChanges) {
  client_.deliver();
  QSignalSpy changed(&controller_, &BuildsController::changed);
  client_.setAvailable(false);
  ASSERT_FALSE(changed.isEmpty());
  EXPECT_FALSE(controller_.available());
  changed.clear();
  client_.setAvailable(true);
  client_.deliver();
  EXPECT_TRUE(controller_.available());
  EXPECT_FALSE(changed.isEmpty());
  EXPECT_FALSE(controller_.open());
}

TEST_F(BuildsControllerTest, UnknownInstallStaysDisabledWhileTheHelperIsBusy) {
  service_.setVersion(4);
  holonight_packages_domain::BuildSummary summary;
  summary.id = kBuild;
  summary.pkgname = summary.pkgbase = "foo";
  summary.state = BuildState::Ready;
  summary.reason = holonight_packages_domain::BuildReason::InstallOutcomeUnknown;
  summary.reason_text = "Installation outcome unknown";
  client_.list_replies.emplace_back(std::vector{summary});
  client_.artifacts_replies.emplace_back(
      holonight_packages_domain::BuildArtifactsReply{.result = {}, .outputs = {output("foo", true, false)}});
  client_.setAvailable(false);
  client_.setAvailable(true);
  client_.deliver();
  service_.completeProbes();
  EXPECT_EQ(controller_.resultText(), QStringLiteral("Installation outcome unknown"));
  EXPECT_FALSE(controller_.installEnabled());
  service_.idle = true;
  EXPECT_TRUE(QTest::qWaitFor([&] { return controller_.installEnabled(); }, 3000));
}

// DESIGN 5.7: a build plan ends when its dialog closes, with the last result it showed.
TEST_F(BuildsControllerTest, ABuildPlanEndsWhenItsDialogClosesWithItsLastResult) {
  using holonight_packages_application::HelperPlanEnd;
  using holonight_packages_application::HelperPlanPurpose;
  using holonight_packages_domain::TransactionErrorCode;
  std::vector<HelperPlanEnd> ends;
  const auto record = [&](HelperPlanEnd end) { ends.push_back(end); };
  const holonight_packages_domain::PlanRequest remove{.action = PlanAction::Remove, .names = {"cmake", "ninja"}};

  ASSERT_TRUE(transactions_.requestPlan(remove, HelperPlanPurpose::Cleanup, record));
  EXPECT_FALSE(transactions_.requestPlan(remove, HelperPlanPurpose::Cleanup, record));  // one dialog at a time
  holonight_packages_domain::ResolvedPlan plan;
  plan.action = PlanAction::Remove;
  ASSERT_TRUE(service_.completePrepare(FakeTransactionService::previewOf("plan-1", plan)));
  EXPECT_EQ(transactions_.title(), QStringLiteral("Remove build dependencies"));
  transactions_.confirm();
  ASSERT_TRUE(service_.completeExecute(FakeTransactionService::failed(TransactionErrorCode::NotAuthorized)));
  EXPECT_EQ(transactions_.state(), TransactionController::State::Previewed);  // the denial keeps the confirmation
  EXPECT_TRUE(ends.empty());
  transactions_.dismiss();
  (void)service_.completeCancel({});
  ASSERT_EQ(ends.size(), 1U);
  EXPECT_EQ(ends.back(), HelperPlanEnd::NotAuthorized);

  ASSERT_TRUE(transactions_.requestPlan(remove, HelperPlanPurpose::Cleanup, record));
  ASSERT_TRUE(service_.completePrepare(FakeTransactionService::refusal(TransactionErrorCode::Busy)));
  EXPECT_EQ(ends.size(), 1U);  // the refusal is shown until the dialog closes
  transactions_.dismiss();
  ASSERT_EQ(ends.size(), 2U);
  EXPECT_EQ(ends.back(), HelperPlanEnd::Busy);
}

// aur-bulk-update T-035 (DESIGN 5.4 step 8): the failure that ended a plan is readable inside its `done`, with the
// names the helper gave, and is empty after a success.
TEST_F(BuildsControllerTest, TheLastFailureHoldsTheRejectionInsideDoneAndIsEmptyAfterASuccess) {
  using holonight_packages_application::HelperPlanEnd;
  using holonight_packages_application::HelperPlanPurpose;
  using holonight_packages_domain::TransactionErrorCode;
  using holonight_packages_domain::TransactionFailure;
  const holonight_packages_domain::PlanRequest remove{.action = PlanAction::Remove, .names = {"cmake"}};
  std::optional<TransactionFailure> seen;
  std::optional<HelperPlanEnd> ended;
  const auto record = [&](HelperPlanEnd end) {
    ended = end;
    seen = transactions_.lastFailure();
  };

  ASSERT_TRUE(transactions_.requestPlan(remove, HelperPlanPurpose::Cleanup, record));
  ASSERT_TRUE(service_.completePrepare(FakeTransactionService::refusal(TransactionErrorCode::FileConflicts, {"two"})));
  transactions_.dismiss();
  ASSERT_EQ(ended, HelperPlanEnd::Refused);
  ASSERT_TRUE(seen.has_value());
  EXPECT_EQ(seen->code, TransactionErrorCode::FileConflicts);
  EXPECT_EQ(seen->names, std::vector<std::string>{"two"});

  ended.reset();
  ASSERT_TRUE(transactions_.requestPlan(remove, HelperPlanPurpose::Cleanup, record));
  EXPECT_FALSE(transactions_.lastFailure().has_value());  // a new plan starts clean
  holonight_packages_domain::ResolvedPlan plan;
  plan.action = PlanAction::Remove;
  ASSERT_TRUE(service_.completePrepare(FakeTransactionService::previewOf("plan-2", plan)));
  transactions_.confirm();
  ASSERT_TRUE(service_.completeExecute(holonight_packages_domain::ExecutionResult::succeeded()));
  transactions_.dismiss();
  ASSERT_EQ(ended, HelperPlanEnd::Succeeded);
  EXPECT_FALSE(seen.has_value());
}

}  // namespace
