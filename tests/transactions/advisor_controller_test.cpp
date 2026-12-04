// deterministic-advisor REQ-F-042..048, REQ-F-050..053: the advisor view-model and its hookup to the dialog.
#include "AdvisorController.h"
#include "TransactionController.h"
#include "fake_advisor_port.h"
#include "fake_package_list_refresh.h"
#include "fake_transaction_service.h"

#include <QClipboard>
#include <QDateTime>
#include <QGuiApplication>
#include <QLocale>
#include <QTest>
#include <QUrl>

#include <chrono>
#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <vector>

namespace {

using namespace holonight_packages_domain;  // NOLINT(google-build-using-namespace)
using holonight_advisor_testing::FakeAdvisorPort;
using holonight_advisor_testing::reportWith;
using holonight_advisor_testing::withNews;
using holonight_packages_advisor::Level;
using holonight_packages_testing::FakePackageListRefresh;
using holonight_packages_testing::FakeTransactionService;
using State = TransactionController::State;
using ViewState = AdvisorReportView::State;
using ::testing::ElementsAre;

ResolvedPlan upgradePlan() {
  ResolvedPlan plan;
  plan.action = PlanAction::Install;
  plan.changes = {
      PlannedChange{
          .name = "linux",
          .kind = ChangeKind::Target,
          .old_version = "1",
          .new_version = "2",
          .repository = "core",
          .download_bytes = 0,
      },
  };
  return plan;
}

// ---- AdvisorReportView ----

TEST(AdvisorReportView, TheCollapsedContentShowsTheHeadlineTheReasonAndHowManyMore) {
  AdvisorReportView view(true);
  view.setReport(reportWith(
      {{"K1", Level::RebootRecommended}, {"U1", Level::RestartServices}, {"L1", Level::RestartApplication}}));
  EXPECT_TRUE(view.cardVisible());
  EXPECT_EQ(view.headline(), QStringLiteral("Reboot recommended"));
  EXPECT_EQ(view.reasonLine(), QStringLiteral("Expected: K1"));
  EXPECT_EQ(view.moreCount(), 2);
  EXPECT_EQ(view.statusKind(), QStringLiteral("warning"));
  EXPECT_EQ(view.findingCount(), 3);
  EXPECT_EQ(view.detailRows().first().toMap().value(QStringLiteral("text")).toString(),
            QStringLiteral("Reboot recommended"));
}

TEST(AdvisorReportView, APreReportWithNothingToShowIsHiddenAndPartialCoverageIsShown) {
  AdvisorReportView pre(true);
  pre.setReport(reportWith({}));
  EXPECT_FALSE(pre.cardVisible());
  pre.setReport(reportWith({}, {"no system bus"}));
  EXPECT_TRUE(pre.cardVisible());
  EXPECT_EQ(pre.headline(), QStringLiteral("No action detected"));
  EXPECT_EQ(pre.detailRows().first().toMap().value(QStringLiteral("text")).toString(), QStringLiteral("no system bus"));
  AdvisorReportView post(false);
  post.setReport(reportWith({}, {}, holonight_packages_advisor::Phase::Post));
  EXPECT_TRUE(post.cardVisible());
  EXPECT_EQ(post.headline(), QStringLiteral("No action needed"));
}

TEST(AdvisorReportView, PostActionsMergeByManagerAndKeepUrgentFindingsFirst) {
  using holonight_packages_advisor::Phase;
  using holonight_packages_advisor::Scope;
  auto report = reportWith({{"P2", Level::ManualIntervention}, {"P3", Level::RestartServices}}, {}, Phase::Post);
  report.restart_services = {
      {.scope = Scope::System, .unit = "wireplumber.service"},
      {.scope = Scope::User, .unit = "wireplumber.service"},
      {.scope = Scope::User, .unit = "wireplumber.service"},
      {.scope = Scope::System, .unit = "bad*.service"},
      {.scope = Scope::System, .unit = "failed.service"},
      {.scope = Scope::System, .unit = R"(dev-a\x2db.service)"},
  };
  report.failed_services = {{.scope = Scope::System, .unit = "failed.service"}};
  report.affected_processes.push_back(
      {.pid = 42, .start_ticks = 123, .name = "unverified", .file = "/usr/lib/libfoo.so"});

  AdvisorReportView view(false);
  view.setReport(report);
  EXPECT_EQ(view.headline(), QStringLiteral("Manual intervention required"));
  EXPECT_EQ(view.reasonLine(), QStringLiteral("Detected: P2"));
  const auto rows = view.actionRows();
  EXPECT_EQ(rows.first().toMap().value(QStringLiteral("text")).toString(),
            QStringLiteral("Review status of failed.service (system)"));
  QStringList commands;
  for (const auto& row : rows) {
    const auto command = row.toMap().value(QStringLiteral("command")).toString();
    if (!command.isEmpty()) {
      commands.push_back(command);
    }
  }
  EXPECT_THAT(commands, ElementsAre(QStringLiteral(R"(sudo systemctl restart -- 'dev-a\x2db.service')"),
                                    QStringLiteral("sudo systemctl restart -- wireplumber.service"),
                                    QStringLiteral("systemctl --user restart -- wireplumber.service")));
  EXPECT_EQ(rows.last().toMap().value(QStringLiteral("text")).toString(),
            QStringLiteral("Process still using replaced files"));
  EXPECT_EQ(view.detailRows().last().toMap().value(QStringLiteral("explanation")).toString(),
            QStringLiteral("unverified (PID 42) — /usr/lib/libfoo.so"));
  AdvisorReportView last(false);
  last.copyFrom(view);
  EXPECT_EQ(last.actionRows(), rows);
  EXPECT_EQ(last.detailRows(), view.detailRows());
}

TEST(AdvisorReportView, EveryLevelHasItsStatusRole) {
  EXPECT_EQ(AdvisorReportView::statusKindOf(Level::None), QStringLiteral("neutral"));
  EXPECT_EQ(AdvisorReportView::statusKindOf(Level::RestartApplication), QStringLiteral("notice"));
  EXPECT_EQ(AdvisorReportView::statusKindOf(Level::RestartServices), QStringLiteral("notice"));
  EXPECT_EQ(AdvisorReportView::statusKindOf(Level::LogOut), QStringLiteral("notice"));
  EXPECT_EQ(AdvisorReportView::statusKindOf(Level::RebootRecommended), QStringLiteral("warning"));
  EXPECT_EQ(AdvisorReportView::statusKindOf(Level::RebootStronglyRecommended), QStringLiteral("warning"));
  EXPECT_EQ(AdvisorReportView::statusKindOf(Level::ManualIntervention), QStringLiteral("error"));
  EXPECT_EQ(AdvisorReportView::statusKindOf(Level::RebootRecommended, true), QStringLiteral("neutral"));
}

TEST(AdvisorReportView, AnalysingShowsTheAnalysingHeadline) {
  AdvisorReportView view(true);
  view.setAnalysing();
  EXPECT_TRUE(view.cardVisible());
  EXPECT_EQ(view.headline(), QStringLiteral("Analysing…"));
  EXPECT_EQ(view.detailRows().size(), 0);
}

// arch-news-matching REQ-F-035..037: a news finding carries its local date and an https link only.
TEST(AdvisorReportView, ANewsFindingCarriesItsDateAndItsHttpsLink) {
  using namespace std::chrono;  // NOLINT(google-build-using-namespace)
  const sys_seconds published{sys_days{year{2026} / 11 / 20} + hours{12}};
  AdvisorReportView view(true);
  view.setReport(withNews(reportWith({{"N1", Level::ManualIntervention}}), "https://archlinux.org/news/x/", published));
  const auto finding = view.detailRows().at(1).toMap();
  ASSERT_EQ(finding.value(QStringLiteral("kind")).toString(), QStringLiteral("finding"));
  EXPECT_EQ(finding.value(QStringLiteral("link")).toString(), QStringLiteral("https://archlinux.org/news/x/"));
  const QDateTime local = QDateTime::fromSecsSinceEpoch(published.time_since_epoch().count()).toLocalTime();
  EXPECT_EQ(finding.value(QStringLiteral("published")).toString(),
            QLocale().toString(local.date(), QLocale::ShortFormat));
}

TEST(AdvisorReportView, ANonHttpsNewsLinkIsNotOffered) {
  for (const char* link :
       {"http://archlinux.org/news/x/", "javascript:alert(1)", "file:///etc/passwd", "https://", "not a url", ""}) {
    AdvisorReportView view(true);
    view.setReport(withNews(reportWith({{"N1", Level::ManualIntervention}}), link, std::chrono::sys_seconds{}));
    const auto finding = view.detailRows().at(1).toMap();
    EXPECT_TRUE(finding.value(QStringLiteral("link")).toString().isEmpty()) << link;
    EXPECT_FALSE(finding.value(QStringLiteral("published")).toString().isEmpty()) << link;
  }
  EXPECT_TRUE(AdvisorReportView::isOfferableLink(QStringLiteral("https://archlinux.org/news/x/")));
}

TEST(AdvisorReportView, AFindingWithoutNewsHasNoNewsKeys) {
  AdvisorReportView view(true);
  view.setReport(reportWith({{"K1", Level::RebootRecommended}}));
  const auto finding = view.detailRows().at(1).toMap();
  EXPECT_FALSE(finding.contains(QStringLiteral("published")));
  EXPECT_FALSE(finding.contains(QStringLiteral("link")));
}

// ---- AdvisorController with the dialog ----

class AdvisorHookup : public testing::Test {
 public:
  AdvisorHookup() : advisor(port), controller(service, refresh) {
    controller.setAdvisor(&advisor);
    port.log = &log;
  }

  void toPreviewed() {
    ASSERT_TRUE(controller.requestInstall(QStringLiteral("linux")));
    ASSERT_TRUE(service.completePrepare(FakeTransactionService::previewOf("plan-1", upgradePlan())));
    ASSERT_EQ(controller.state(), State::Previewed);
  }
  void toExecuting() {
    toPreviewed();
    controller.confirm();
    ASSERT_TRUE(port.releaseBaseline());
    ASSERT_EQ(service.calls().size(), 2U);  // prepare, execute
  }

  std::vector<std::string> log;
  FakeAdvisorPort port;
  AdvisorController advisor;
  FakeTransactionService service;
  FakePackageListRefresh refresh;
  TransactionController controller;
};

TEST_F(AdvisorHookup, APreviewStartsThePreReportAndTheCardShowsAnalysingUntilItArrives) {
  toPreviewed();
  ASSERT_EQ(port.pre_requests.size(), 1U);
  EXPECT_EQ(port.pre_requests[0].at(0).name, "linux");
  EXPECT_EQ(advisor.pre()->state(), ViewState::Analysing);
  ASSERT_TRUE(port.releasePre(reportWith({{"K1", Level::RebootRecommended}})));
  EXPECT_EQ(advisor.pre()->state(), ViewState::Ready);
  EXPECT_EQ(advisor.pre()->headline(), QStringLiteral("Reboot recommended"));
}

// REQ-F-044, REQ-F-042: Apply does not wait for the pre-report; the baseline is captured before the request.
TEST_F(AdvisorHookup, ApplyAbandonsThePreReportAndSendsTheRequestOnceTheBaselineIsCaptured) {
  toPreviewed();
  EXPECT_TRUE(port.prePending());
  controller.confirm();
  EXPECT_EQ(port.pre_abandoned, 1);
  EXPECT_FALSE(port.prePending());
  EXPECT_FALSE(controller.confirmEnabled());  // one request only
  EXPECT_EQ(service.calls().size(), 1U);      // the baseline gates the request
  ASSERT_TRUE(port.releaseBaseline());
  ASSERT_EQ(service.calls().size(), 2U);
  EXPECT_EQ(service.calls()[1].kind, FakeTransactionService::Call::Kind::Execute);
  EXPECT_THAT(log, ElementsAre("pre", "baseline"));
}

TEST_F(AdvisorHookup, ABaselineThatDoesNotArriveInTimeIsAbandonedAndTheRequestStillGoesOut) {
  toPreviewed();
  controller.confirm();
  QTest::qWait(AdvisorController::kBaselineDeadlineMs + 200);
  EXPECT_EQ(port.baseline_abandoned, 1);
  ASSERT_EQ(service.calls().size(), 2U);
  EXPECT_FALSE(port.releaseBaseline());
}

TEST_F(AdvisorHookup, ASucceededTransactionStartsThePostReportWithItsFacts) {
  toExecuting();
  ExecutionResult result = ExecutionResult::succeeded(
      {ChangedPackage{.name = "linux", .action = ChangeAction::Install, .old_version = "1", .new_version = "2"}});
  result.facts.reported = true;
  result.facts.commit_started = true;
  result.facts.pacnew = {"/etc/x.pacnew"};
  ASSERT_TRUE(service.completeExecute(result));
  ASSERT_EQ(controller.state(), State::Succeeded);
  ASSERT_EQ(port.post_requests.size(), 1U);
  EXPECT_EQ(port.post_requests[0].first.at(0).name, "linux");
  EXPECT_EQ(port.post_requests[0].second.pacnew, std::vector<std::string>{"/etc/x.pacnew"});
  EXPECT_EQ(advisor.post()->state(), ViewState::Analysing);
  ASSERT_TRUE(port.releasePost(reportWith({}, {}, holonight_packages_advisor::Phase::Post)));
  EXPECT_EQ(advisor.post()->headline(), QStringLiteral("No action needed"));
  EXPECT_TRUE(advisor.lastAvailable());
}

TEST_F(AdvisorHookup, AFailureAfterTheCommitBeganPassesAnEmptyChangedList) {
  toExecuting();
  ExecutionResult result = ExecutionResult::failed(TransactionErrorCode::TransactionFailed);
  result.facts.commit_started = true;
  ASSERT_TRUE(service.completeExecute(result));
  ASSERT_EQ(controller.state(), State::Failed);
  ASSERT_EQ(port.post_requests.size(), 1U);
  EXPECT_TRUE(port.post_requests[0].first.empty());
}

TEST_F(AdvisorHookup, AFailureBeforeTheCommitStartsNoPostReport) {
  toExecuting();
  ASSERT_TRUE(service.completeExecute(ExecutionResult::failed(TransactionErrorCode::DownloadFailed)));
  ASSERT_EQ(controller.state(), State::Failed);
  EXPECT_TRUE(port.post_requests.empty());
  EXPECT_EQ(advisor.post()->state(), ViewState::Idle);
}

TEST_F(AdvisorHookup, ANotAuthorizedAnswerStartsNoPostReportAndPreviewsAgain) {
  toExecuting();
  ASSERT_TRUE(service.completeExecute(ExecutionResult::failed(TransactionErrorCode::NotAuthorized)));
  EXPECT_EQ(controller.state(), State::Previewed);
  EXPECT_TRUE(port.post_requests.empty());
  EXPECT_EQ(port.pre_requests.size(), 2U);  // the preview is analysed again
}

// REQ-F-048: the last report outlives the dialog until the application ends.
TEST_F(AdvisorHookup, ClosingTheDialogKeepsTheLastReportAndAPostReportStillLandsThere) {
  toExecuting();
  ASSERT_TRUE(service.completeExecute(ExecutionResult::succeeded()));
  controller.dismiss();
  EXPECT_EQ(advisor.post()->state(), ViewState::Idle);
  ASSERT_TRUE(
      port.releasePost(reportWith({{"P5", Level::RebootRecommended}}, {}, holonight_packages_advisor::Phase::Post)));
  EXPECT_EQ(advisor.post()->state(), ViewState::Idle);
  EXPECT_TRUE(advisor.lastAvailable());
  EXPECT_EQ(advisor.last()->headline(), QStringLiteral("Reboot recommended"));
  const AdvisorController fresh(port);
  EXPECT_FALSE(fresh.lastAvailable());
}

// REQ-F-053: a Manual intervention report never disables Apply.
TEST_F(AdvisorHookup, AManualInterventionPreReportLeavesApplyEnabled) {
  toPreviewed();
  ASSERT_TRUE(port.releasePre(reportWith({{"News", Level::ManualIntervention}})));
  EXPECT_TRUE(controller.confirmEnabled());
}

// arch-news-matching REQ-F-036: the link goes to the desktop opener, never anywhere else; a bad link is dropped.
TEST_F(AdvisorHookup, OpenNewsLinkHandsOnlyAnHttpsLinkToTheOpener) {
  std::vector<QUrl> opened;
  advisor.setUrlOpener([&opened](const QUrl& url) { opened.push_back(url); });
  advisor.openNewsLink(QStringLiteral("https://archlinux.org/news/x/"));
  advisor.openNewsLink(QStringLiteral("http://archlinux.org/news/x/"));
  advisor.openNewsLink(QStringLiteral("file:///etc/passwd"));
  ASSERT_EQ(opened.size(), 1U);
  EXPECT_EQ(opened.front(), QUrl(QStringLiteral("https://archlinux.org/news/x/")));
  EXPECT_TRUE(port.baseline_requests.empty());  // opening an article touches no transaction
}

TEST_F(AdvisorHookup, CopyTextPutsTheTextOnTheClipboard) {
  advisor.copyText(QStringLiteral("/etc/x.pacnew"));
  EXPECT_EQ(QGuiApplication::clipboard()->text(), QStringLiteral("/etc/x.pacnew"));
}

}  // namespace
