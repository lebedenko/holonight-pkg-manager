// aur-build-workflow T-048, T-050..T-052: the build dialog in the compiled module and both styles, over a scripted
// Builds client and the real TransactionController with a fake helper. No pointer or focus input (REQ-C-010).
#include "runtime_builds.h"

#include <QQuickItem>
#include <QTest>

#include <string>
#include <vector>

namespace {

using holonight_packages_domain::BuildAttachReply;
using holonight_packages_domain::BuildBeginInstallReply;
using holonight_packages_domain::BuildLogLine;
using holonight_packages_domain::BuildPlanReply;
using holonight_packages_domain::BuildReason;
using holonight_packages_domain::BuildState;
using holonight_packages_domain::DependencyClass;
using holonight_packages_domain::DependencyEntry;
using holonight_packages_domain::InstallReason;
using holonight_packages_domain::PlanAction;
using holonight_packages_domain::TransactionErrorCode;
using holonight_packages_testing::FakeTransactionService;
using holonight_runtime_testing::kFixtureNotice;
using holonight_runtime_testing::RuntimeBuilds;
using holonight_runtime_testing::visualObject;

class RuntimeBuildsFlow : public RuntimeBuilds {
 protected:
  void emitLines(std::uint64_t first, std::uint64_t count) {
    for (std::uint64_t sequence = first; sequence < first + count; ++sequence) {
      pipeline_.emitLine({.build = kBuild, .line = {.sequence = sequence, .text = "line " + std::to_string(sequence)}});
    }
    QCoreApplication::processEvents();
  }

  QString logRow(int row) { return builds_.log()->data(builds_.log()->index(row), BuildLogModel::TextRole).toString(); }

  // Ready with foo and foo-libs, both chosen, up to the helper's preview of plan (b).
  void toHelperPreview() {
    ready(QStringLiteral("foo"), {output("foo", true), output("foo-libs", false)});
    builds_.outputs()->setSelected(1, true);
    QCoreApplication::processEvents();
    ASSERT_TRUE(press("buildChooseInstallButton"));
    pipeline_.begin_install_replies.emplace_back(
        BuildBeginInstallReply{.result = {}, .files = {handle("foo"), handle("foo-libs")}});
    ASSERT_TRUE(press("buildInstallButton"));
    ASSERT_EQ(service_.prepareCalls(), 1U);
    ASSERT_TRUE(service_.completePrepare(FakeTransactionService::previewOf("plan-b", localPlan({"foo", "foo-libs"}))));
    QCoreApplication::processEvents();
  }
};

// REQ-F-024.
TEST_F(RuntimeBuildsFlow, TheToolchainOfferNamesGitInBothStyles) {
  loadBuilds(QStringLiteral("installed"));
  pipeline_.toolchain_replies.emplace_back(std::vector<std::string>{"git", "fakeroot"});
  ASSERT_TRUE(builds_.begin(QStringLiteral("yay"), QStringLiteral("install")));
  deliver();

  ASSERT_EQ(builds_.state(), QStringLiteral("toolchainOffer"));
  EXPECT_TRUE(popupOpen("buildDialog"));
  ASSERT_NE(shown("buildToolchainList"), nullptr);
  EXPECT_TRUE(showsLabel("buildToolchainList", QStringLiteral("git")));
  EXPECT_TRUE(showsLabel("buildToolchainList", QStringLiteral("fakeroot")));
  EXPECT_EQ(pipeline_.callsStartingWith("Plan"), 0U);  // nothing is planned before the tools

  ASSERT_TRUE(press("buildToolchainInstallButton"));
  ASSERT_EQ(service_.prepareCalls(), 1U);
  const auto& request = service_.calls().back().request;
  EXPECT_EQ(request.action, PlanAction::Install);
  EXPECT_EQ(request.names, (std::vector<std::string>{"git", "fakeroot"}));
  EXPECT_EQ(request.reason, InstallReason::Explicit);
  EXPECT_EQ(transactions_.title(), QStringLiteral("Install build tools"));
}

// REQ-F-022.
TEST_F(RuntimeBuildsFlow, TheNoticeShowsBeforeTheReviewAndInTheConfirmation) {
  loadBuilds(QStringLiteral("installed"));
  ASSERT_TRUE(builds_.begin(QStringLiteral("foo"), QStringLiteral("install")));
  deliver();

  ASSERT_EQ(builds_.state(), QStringLiteral("notice"));
  EXPECT_EQ(textOf("buildTrustNotice"), QString::fromLatin1(kFixtureNotice));
  EXPECT_EQ(find("reviewFileList"), nullptr);  // the review comes after the notice
  EXPECT_EQ(pipeline_.callsStartingWith("Plan"), 0U);
  builds_.close();
  deliver();
  ASSERT_EQ(builds_.state(), QStringLiteral("idle"));

  toHelperPreview();
  EXPECT_EQ(service_.calls().back().request.action, PlanAction::InstallLocal);
  EXPECT_TRUE(popupOpen("transactionDialog"));
  EXPECT_EQ(textOf("transactionNotice"), QString::fromLatin1(kFixtureNotice));
}

// REQ-F-038.
TEST_F(RuntimeBuildsFlow, TheEarlierLinesShowAboveTheLiveLines) {
  loadBuilds(QStringLiteral("installed"));
  pipeline_.setAvailable(false);
  pipeline_.list_replies.emplace_back(std::vector{summary("foo", BuildState::Building)});
  std::vector<BuildLogLine> kept;
  for (std::uint64_t sequence = 121; sequence <= 130; ++sequence) {
    kept.push_back({.sequence = sequence, .text = "line " + std::to_string(sequence)});
  }
  pipeline_.attach_replies.emplace_back(
      BuildAttachReply{.result = {}, .next_seq = 131, .dropped = 120, .lines = kept, .live = true});
  pipeline_.setAvailable(true);  // the service came back: the GUI reattaches
  deliver();

  ASSERT_EQ(builds_.state(), QStringLiteral("building"));
  ASSERT_NE(shown("buildLogView"), nullptr);
  emitLines(131, 5);
  EXPECT_EQ(textOf("buildLogEarlier"), QStringLiteral("120 earlier lines are not shown"));
  EXPECT_LT(find("buildLogEarlier")->mapToScene({0, 0}).y(), find("buildLogView")->mapToScene({0, 0}).y());
  ASSERT_EQ(builds_.log()->rowCount(), 15);
  EXPECT_EQ(logRow(0), QStringLiteral("line 121"));
  EXPECT_EQ(logRow(10), QStringLiteral("line 131"));
  EXPECT_EQ(logRow(14), QStringLiteral("line 135"));
}

// REQ-F-035.
TEST_F(RuntimeBuildsFlow, TheLogKeepsItsScrollPositionUnlessAtTheEnd) {
  loadBuilds(QStringLiteral("installed"));
  toReview(QStringLiteral("foo"), QStringLiteral("install"), {file("PKGBUILD")});
  toBuilding();
  auto* view = shown("buildLogView");
  ASSERT_NE(view, nullptr);

  emitLines(1, 300);
  const auto scrolledToEnd = [&] {
    return view->property("contentHeight").toReal() > view->height() && view->property("atYEnd").toBool();
  };
  ASSERT_TRUE(QTest::qWaitFor(scrolledToEnd, 2000));

  // The reader scrolls to the top: new lines keep the position.
  view->setProperty("contentY", view->property("originY"));
  QCoreApplication::processEvents();
  const qreal top = view->property("contentY").toReal();
  emitLines(301, 50);
  QTest::qWait(50);
  EXPECT_EQ(view->property("contentY").toReal(), top);
  EXPECT_FALSE(view->property("atYEnd").toBool());

  // Back at the end, the view follows again.
  ASSERT_TRUE(QMetaObject::invokeMethod(view, "positionViewAtEnd"));
  QCoreApplication::processEvents();
  emitLines(351, 20);
  EXPECT_TRUE(QTest::qWaitFor(scrolledToEnd, 2000));
  EXPECT_GT(view->property("contentY").toReal(), top);
}

// REQ-F-041.
TEST_F(RuntimeBuildsFlow, ASplitPackageListsBothWithTheRequestedOnePreselected) {
  loadBuilds(QStringLiteral("installed"));
  ready(QStringLiteral("foo"), {output("foo", true), output("foo-libs", false)});

  auto* requested = shown("buildOutput_foo");
  auto* sibling = shown("buildOutput_foo-libs");
  ASSERT_TRUE(requested != nullptr && sibling != nullptr);
  EXPECT_TRUE(visualObject(*requested, QStringLiteral("buildOutputSelect"))->property("checked").toBool());
  EXPECT_FALSE(visualObject(*sibling, QStringLiteral("buildOutputSelect"))->property("checked").toBool());
  EXPECT_EQ(builds_.outputs()->selectedCount(), 1);
  EXPECT_TRUE(find("buildChooseInstallButton")->isEnabled());
}

// REQ-F-022, REQ-F-041, REQ-F-054.
TEST_F(RuntimeBuildsFlow, TheConfirmationShowsFilesVersionAndNotice) {
  loadBuilds(QStringLiteral("installed"));
  ready(QStringLiteral("foo"), {output("foo", true), output("foo-libs", false), output("foo-docs", false)});
  builds_.outputs()->setSelected(1, true);
  QCoreApplication::processEvents();
  ASSERT_TRUE(press("buildChooseInstallButton"));

  ASSERT_EQ(builds_.state(), QStringLiteral("confirmingInstall"));
  EXPECT_TRUE(shown("buildOutput_foo") != nullptr && shown("buildOutput_foo-libs") != nullptr);
  EXPECT_FALSE(find("buildOutput_foo-docs")->isVisible());  // only the chosen files
  EXPECT_EQ(visualObject(*find("buildOutput_foo-libs"), QStringLiteral("buildOutputVersion"))->property("text"),
            QStringLiteral("1.1-1 x86_64"));
  EXPECT_EQ(textOf("buildConfirmNotice"), QString::fromLatin1(kFixtureNotice));

  // Back makes no helper call (REQ-F-054).
  ASSERT_TRUE(press("buildBackButton"));
  EXPECT_EQ(builds_.state(), QStringLiteral("ready"));
  EXPECT_EQ(pipeline_.callsStartingWith("BeginInstall"), 0U);
  EXPECT_EQ(service_.prepareCalls(), 0U);
}

TEST_F(RuntimeBuildsFlow, CheckingTheHelperDisablesInstallAndLeavesBackAvailable) {
  loadBuilds(QStringLiteral("installed"));
  ready(QStringLiteral("foo"), {output("foo", true)});
  ASSERT_TRUE(press("buildChooseInstallButton"));

  // Invoke without draining the fake bus, so bindings can be checked while the reply is still held.
  builds_.install();
  QCoreApplication::processEvents();
  EXPECT_EQ(textOf("buildStateText"), QStringLiteral("Checking the package helper…"));
  ASSERT_NE(shown("buildInstallButton"), nullptr);
  EXPECT_FALSE(find("buildInstallButton")->isEnabled());

  ASSERT_TRUE(press("buildBackButton"));
  EXPECT_EQ(builds_.state(), QStringLiteral("ready"));
  EXPECT_EQ(pipeline_.callsStartingWith("BeginInstall"), 0U);
  EXPECT_TRUE(service_.calls().empty());
}

// REQ-F-057.
TEST_F(RuntimeBuildsFlow, NotAuthorizedKeepsTheArtifactAndOffersRetry) {
  loadBuilds(QStringLiteral("installed"));
  toHelperPreview();
  transactions_.confirm();
  ASSERT_TRUE(service_.completeExecute(FakeTransactionService::failed(TransactionErrorCode::NotAuthorized)));
  transactions_.dismiss();
  (void)service_.completeCancel({});
  pipeline_.artifacts_replies.emplace_back(holonight_packages_domain::BuildArtifactsReply{
      .result = {},
      .outputs = {output("foo", true), output("foo-libs", false)},
  });
  deliver();

  ASSERT_EQ(builds_.state(), QStringLiteral("ready"));
  EXPECT_EQ(pipeline_.callsStartingWith("EndInstall " + std::string(kBuild) + " not_authorized"), 1U);
  EXPECT_EQ(pipeline_.callsStartingWith("Discard"), 0U);  // the artifact stays
  EXPECT_EQ(textOf("buildNotice"), QStringLiteral("Installation was not authorized. The built package is kept."));
  ASSERT_NE(shown("buildChooseInstallButton"), nullptr);
  EXPECT_TRUE(find("buildChooseInstallButton")->isEnabled());  // the retry
}

// REQ-F-067.
TEST_F(RuntimeBuildsFlow, AnOlderHelperDisablesInstallWithTheText) {
  helper_version_ = 3;
  loadBuilds(QStringLiteral("installed"));
  ready(QStringLiteral("foo"), {output("foo", true)});

  ASSERT_NE(shown("buildChooseInstallButton"), nullptr);
  EXPECT_FALSE(find("buildChooseInstallButton")->isEnabled());
  EXPECT_EQ(textOf("buildInstallDisabledReason"), QString::fromLatin1(BuildsController::kOlderHelperText));
  EXPECT_FALSE(find("buildNotice")->isVisible());  // the text is shown once
}

// REQ-F-044, REQ-F-045.
TEST_F(RuntimeBuildsFlow, TheCleanupOfferShowsAfterACancel) {
  loadBuilds(QStringLiteral("installed"));
  toReview(QStringLiteral("foo"), QStringLiteral("install"), {file("PKGBUILD")});
  toBuilding();
  pipeline_.cleanup_replies.emplace_back(std::vector<std::string>{"cmake", "ninja"});
  ASSERT_TRUE(press("buildCancelButton"));

  EXPECT_EQ(pipeline_.callsStartingWith("Cancel " + std::string(kBuild)), 1U);
  ASSERT_EQ(builds_.state(), QStringLiteral("cleanup"));
  EXPECT_EQ(textOf("buildEndedText"), QStringLiteral("The build was cancelled."));
  ASSERT_NE(shown("buildCleanupList"), nullptr);
  EXPECT_TRUE(showsLabel("buildCleanupList", QStringLiteral("cmake")));
  EXPECT_TRUE(showsLabel("buildCleanupList", QStringLiteral("ninja")));
  EXPECT_EQ(service_.prepareCalls(), 0U);  // nothing is removed before the user confirms
  ASSERT_TRUE(press("buildRemoveButton"));
  ASSERT_EQ(service_.prepareCalls(), 1U);
  EXPECT_EQ(service_.calls().back().request.action, PlanAction::Remove);
}

// REQ-F-046.
TEST_F(RuntimeBuildsFlow, TheFailedStateAndTheOfferShowAfterARestart) {
  loadBuilds(QStringLiteral("installed"));
  toReview(QStringLiteral("foo"), QStringLiteral("install"), {file("PKGBUILD")});
  toBuilding();

  auto failed = summary("foo", BuildState::Failed);
  failed.reason = BuildReason::ServiceRestarted;
  failed.reason_text = "service restarted during the build";
  pipeline_.setAvailable(false);
  pipeline_.list_replies.emplace_back(std::vector{failed});
  pipeline_.cleanup_replies.emplace_back(std::vector<std::string>{"cmake"});
  pipeline_.setAvailable(true);
  deliver();

  ASSERT_EQ(builds_.state(), QStringLiteral("cleanup"));
  EXPECT_EQ(textOf("buildEndedText"), QStringLiteral("service restarted during the build"));
  EXPECT_TRUE(showsLabel("buildCleanupList", QStringLiteral("cmake")));
  ASSERT_TRUE(press("buildKeepButton"));
  EXPECT_EQ(builds_.state(), QStringLiteral("failed"));
  EXPECT_EQ(textOf("buildStateText"), QStringLiteral("service restarted during the build"));
}

// REQ-F-033, REQ-F-061.
TEST_F(RuntimeBuildsFlow, ARefusalShowsItsReasonAndTheDependencyList) {
  loadBuilds(QStringLiteral("installed"));
  BuildPlanReply refused;
  refused.result = {.reason = BuildReason::UnsatisfiedDependencies, .text = "libfoo<b>x</b> is only in the AUR"};
  refused.dependencies = {
      DependencyEntry{
          .text = "cmake>=3.20",
          .name = "cmake",
          .kind = {},
          .klass = DependencyClass::Sync,
          .repository = "extra",
          .target = "cmake",
      },
      DependencyEntry{
          .text = "libfoo<b>x</b>",
          .name = "libfoo",
          .kind = {},
          .klass = DependencyClass::AurOnly,
          .repository = {},
          .target = {},
      },
  };
  pipeline_.plan_replies.emplace_back(refused);
  ASSERT_TRUE(builds_.begin(QStringLiteral("foo"), QStringLiteral("install")));
  deliver();
  ASSERT_TRUE(press("buildContinueButton"));

  ASSERT_EQ(builds_.state(), QStringLiteral("refused"));
  EXPECT_EQ(textOf("buildStateText"), QStringLiteral("libfoo<b>x</b> is only in the AUR"));
  ASSERT_NE(shown("buildDependencyList"), nullptr);
  EXPECT_TRUE(showsLabel("buildDependencyList", QStringLiteral("cmake>=3.20")));
  EXPECT_TRUE(showsLabel("buildDependencyList", QStringLiteral("libfoo<b>x</b>")));
  EXPECT_TRUE(showsLabel("buildDependencyList", QStringLiteral("only in the AUR")));
  EXPECT_TRUE(showsLabel("buildDependencyList", QStringLiteral("from extra")));
  ASSERT_TRUE(press("buildCloseButton"));
  EXPECT_EQ(builds_.state(), QStringLiteral("idle"));
}

}  // namespace
