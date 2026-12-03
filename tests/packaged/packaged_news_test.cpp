// arch-news-matching REQ-F-001, 006, 017, 018, REQ-NF-004, 005, REQ-C-006: the Arch News fetch inside
// holonight-packaged, driven by the real UpdateCheckService and a loopback feed server. No live network.
#include "ArchNewsService.h"
#include "PackagedConfig.h"
#include "UpdateStatusService.h"
#include "fake_clock.h"
#include "fake_snapshot_store.h"
#include "fake_update_checker.h"
#include "fake_update_source.h"
#include "holonight_packages_application/update_check_service.h"
#include "holonight_packages_application/update_monitor.h"
#include "loopback_feed_server.h"
#include "news_fixtures.h"
#include "private_bus.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCall>
#include <QDBusPendingCallWatcher>
#include <QElapsedTimer>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <memory>

namespace {

namespace fs = std::filesystem;
using holonight_news_testing::CountingNewsStore;
using holonight_news_testing::LoopbackFeedServer;
using holonight_news_testing::ok;
using holonight_news_testing::rssFeed;
using holonight_news_testing::rssItem;
using holonight_news_testing::ScriptedResponse;
using holonight_news_testing::status;
using holonight_packages_application::CheckOrigin;
using holonight_packages_application::UpdateCheckOutcome;
using holonight_packages_application::UpdateCheckPolicy;
using holonight_packages_application::UpdateCheckService;
using holonight_packages_backends::ArchNewsOptions;
using holonight_packages_backends::NewsFetchOutcome;
using holonight_packages_backends::NewsFetchResult;
using holonight_packages_domain::UpdateSnapshot;
using holonight_packages_testing::FakeClock;
using holonight_packages_testing::FakeSnapshotStore;
using holonight_packages_testing::FakeUpdateChecker;

constexpr int kWaitMs = 8000;

class PackagedNewsTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(directory_.isValid());
    ASSERT_TRUE(server_.listening());
    news_store_ = std::make_shared<CountingNewsStore>(base() / "cache" / "arch-news.json");
    check_ = std::make_unique<UpdateCheckService>(
        UpdateCheckService::Dependencies{
            .checker = checker_,
            .store = store_,
            .clock = clock_,
            .capabilities = {.canCheckForUpdates = true},
        },
        UpdateCheckPolicy{});
  }

  void TearDown() override {
    news_.reset();
    check_.reset();
  }

  [[nodiscard]] fs::path base() const { return {directory_.path().toStdString()}; }

  // The production wiring of main.cpp, with the loopback feed and the toml in the temporary directory.
  void startNews(std::chrono::milliseconds timeout = std::chrono::seconds{5}) {
    const fs::path config = base() / "packages.toml";
    news_ = std::make_unique<ArchNewsService>(ArchNewsOptions{
        .url = server_.url(),
        .url_rejection = {},
        .timeout = timeout,
        .now = [] { return std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now()); },
        .enabled = [config] { return packaged_config::archNewsEnabled(config); },
        .store = news_store_,
    });
    QObject::connect(check_.get(), &UpdateCheckService::checkStarted, news_.get(), &ArchNewsService::onCheckStarted);
    spy_ = std::make_unique<QSignalSpy>(news_.get(), &ArchNewsService::fetchFinished);
  }

  void writeConfig(const std::string& contents) const { std::ofstream(base() / "packages.toml") << contents; }

  UpdateCheckOutcome runCheck(CheckOrigin origin) {
    std::optional<UpdateCheckOutcome> outcome;
    checker_->enqueue(UpdateSnapshot{});
    check_->requestCheck(origin, [&outcome](const UpdateCheckOutcome& done) { outcome = done; });
    EXPECT_TRUE(QTest::qWaitFor([&outcome] { return outcome.has_value(); }, kWaitMs));
    return outcome.value_or(UpdateCheckOutcome{});
  }

  bool waitForFetches(qsizetype count) {
    return QTest::qWaitFor([this, count] { return spy_->size() >= count; }, kWaitMs);
  }

  [[nodiscard]] NewsFetchResult fetch(qsizetype index) const {
    return spy_->at(index).front().value<NewsFetchResult>();
  }

  QTemporaryDir directory_;
  LoopbackFeedServer server_;
  std::shared_ptr<CountingNewsStore> news_store_;
  std::shared_ptr<FakeUpdateChecker> checker_ = std::make_shared<FakeUpdateChecker>();
  std::shared_ptr<FakeSnapshotStore> store_ = std::make_shared<FakeSnapshotStore>();
  std::shared_ptr<FakeClock> clock_ = std::make_shared<FakeClock>();
  std::unique_ptr<UpdateCheckService> check_;
  std::unique_ptr<ArchNewsService> news_;
  std::unique_ptr<QSignalSpy> spy_;
};

TEST_F(PackagedNewsTest, OnePeriodicCheckAndOneCheckNowEachMakeOneRequest) {
  server_.script({ok(rssFeed(rssItem("a", "A")))});
  startNews();
  (void)runCheck(CheckOrigin::Automatic);
  ASSERT_TRUE(waitForFetches(1));
  EXPECT_EQ(server_.requests().size(), 1U);

  clock_->advance(std::chrono::seconds{11});  // past the CheckNow cooldown (DESIGN G-7)
  (void)runCheck(CheckOrigin::OnDemand);
  ASSERT_TRUE(waitForFetches(2));
  EXPECT_EQ(server_.requests().size(), 2U);
  EXPECT_EQ(news_store_->cache().items.size(), 1U);
}

TEST_F(PackagedNewsTest, EmptySettingsFetches) {
  server_.script({ok(rssFeed(rssItem("a", "A")))});
  startNews();  // no packages.toml at all (REQ-F-017)
  (void)runCheck(CheckOrigin::Automatic);
  ASSERT_TRUE(waitForFetches(1));
  EXPECT_EQ(fetch(0).outcome, NewsFetchOutcome::Updated);
}

TEST_F(PackagedNewsTest, DisabledMakesNoRequestOnCheckOrCheckNow) {
  writeConfig("[updates]\narch_news = false\n");
  server_.script({ok(rssFeed(rssItem("a", "A")))});
  startNews();
  (void)runCheck(CheckOrigin::Automatic);
  ASSERT_TRUE(waitForFetches(1));
  clock_->advance(std::chrono::seconds{11});
  (void)runCheck(CheckOrigin::OnDemand);
  ASSERT_TRUE(waitForFetches(2));
  EXPECT_TRUE(server_.requests().empty());
  EXPECT_EQ(fetch(1).outcome, NewsFetchOutcome::Disabled);
  EXPECT_FALSE(news_store_->cache().enabled);  // the GUI shows "Arch News checking is disabled"

  writeConfig("[updates]\narch_news = true\n");  // an edit applies at the next check, without a restart
  clock_->advance(std::chrono::seconds{11});
  (void)runCheck(CheckOrigin::OnDemand);
  ASSERT_TRUE(waitForFetches(3));
  EXPECT_EQ(server_.requests().size(), 1U);
}

TEST_F(PackagedNewsTest, StalledNewsServerDoesNotDelayTheCheckResult) {
  ScriptedResponse stall;
  stall.stall = true;
  server_.script({stall});
  startNews();
  QElapsedTimer timer;
  timer.start();
  const UpdateCheckOutcome outcome = runCheck(CheckOrigin::Automatic);
  EXPECT_LT(timer.elapsed(), 500);
  EXPECT_TRUE(outcome.succeeded);
  EXPECT_TRUE(spy_->isEmpty());  // the news fetch is still waiting
}

class QueuedPackagedNewsTest : public PackagedNewsTest, public ::testing::WithParamInterface<bool> {};

TEST_P(QueuedPackagedNewsTest, CheckNowWaitsItsTurnAndReadsTheLatestSettingAndValidators) {
  ScriptedResponse stall;
  stall.stall = true;
  server_.script({stall, status(304, "Not Modified")});
  startNews();
  ASSERT_TRUE(runCheck(CheckOrigin::Automatic).succeeded);
  ASSERT_TRUE(QTest::qWaitFor([this] { return server_.requests().size() == 1; }, kWaitMs));

  clock_->advance(std::chrono::seconds{11});
  ASSERT_TRUE(runCheck(CheckOrigin::OnDemand).succeeded);
  ASSERT_TRUE(spy_->isEmpty());
  ASSERT_EQ(server_.requests().size(), 1U);
  if (GetParam()) {
    writeConfig("[updates]\narch_news = false\n");
  }
  ASSERT_TRUE(server_.releaseStalled(ok(rssFeed(rssItem("a", "A")), {{"ETag", "\"first\""}})));
  ASSERT_TRUE(waitForFetches(2));
  EXPECT_EQ(fetch(0).outcome, NewsFetchOutcome::Updated);
  EXPECT_EQ(news_store_->cache().items.size(), 1U);
  if (GetParam()) {
    EXPECT_EQ(fetch(1).outcome, NewsFetchOutcome::Disabled);
    EXPECT_EQ(server_.requests().size(), 1U);
    EXPECT_FALSE(news_store_->cache().enabled);
  } else {
    EXPECT_EQ(fetch(1).outcome, NewsFetchOutcome::NotModified);
    ASSERT_EQ(server_.requests().size(), 2U);
    EXPECT_EQ(server_.requests().back().headers.value("if-none-match"), "\"first\"");
  }
}

INSTANTIATE_TEST_SUITE_P(NewsSettingAtDrain, QueuedPackagedNewsTest, ::testing::Bool());

TEST_F(PackagedNewsTest, FailingNewsDoesNotChangeTheCheckResult) {
  const UpdateCheckOutcome without = runCheck(CheckOrigin::Automatic);
  server_.script({status(500, "Internal Server Error")});
  startNews();
  const UpdateCheckOutcome with = runCheck(CheckOrigin::Automatic);
  ASSERT_TRUE(waitForFetches(1));
  EXPECT_EQ(fetch(0).outcome, NewsFetchOutcome::Failed);
  EXPECT_EQ(with.succeeded, without.succeeded);
  EXPECT_EQ(with.error, without.error);
  EXPECT_EQ(check_->status().lastCheckSucceeded, true);
}

TEST_F(PackagedNewsTest, Status503IsOneRequestPerCheck) {
  server_.script({status(503, "Service Unavailable")});
  startNews();
  (void)runCheck(CheckOrigin::Automatic);
  ASSERT_TRUE(waitForFetches(1));
  QTest::qWait(100);  // no retry arrives
  EXPECT_EQ(server_.requests().size(), 1U);
  clock_->advance(std::chrono::seconds{11});
  (void)runCheck(CheckOrigin::OnDemand);
  ASSERT_TRUE(waitForFetches(2));
  EXPECT_EQ(server_.requests().size(), 2U);
}

TEST_F(PackagedNewsTest, ShutdownWithAFetchInFlightDoesNotWaitForTheDeadline) {
  ScriptedResponse stall;
  stall.stall = true;
  server_.script({stall});
  startNews(std::chrono::seconds{60});
  (void)runCheck(CheckOrigin::Automatic);
  ASSERT_TRUE(QTest::qWaitFor([this] { return !server_.requests().empty(); }, kWaitMs));
  QElapsedTimer timer;
  timer.start();
  news_.reset();
  EXPECT_LT(timer.elapsed(), 2000);
}

// REQ-NF-005: the service answers D-Bus while a news request stalls.
TEST_F(PackagedNewsTest, DBusReadIsAnsweredDuringAStalledFetch) {
  holonight_packages_testing::PrivateBus bus;
  ASSERT_TRUE(bus.start()) << bus.error().toStdString();
  QDBusConnection service_connection = QDBusConnection::connectToBus(bus.address(), QStringLiteral("news-service"));
  QDBusConnection client = QDBusConnection::connectToBus(bus.address(), QStringLiteral("news-client"));
  {
    auto source = std::make_shared<holonight_packages_testing::FakeUpdateSource>();
    source->enqueue(UpdateSnapshot{});
    holonight_packages_application::UpdateMonitor monitor(
        source, holonight_packages_application::UpdateMonitorOptions{.debounce = std::chrono::milliseconds{10}});
    UpdateStatusService service(&monitor, check_.get());
    ASSERT_TRUE(service.registerOn(service_connection)) << service.error().toStdString();

    ScriptedResponse stall;
    stall.stall = true;
    server_.script({stall});
    startNews(std::chrono::seconds{30});
    (void)runCheck(CheckOrigin::Automatic);
    ASSERT_TRUE(QTest::qWaitFor([this] { return !server_.requests().empty(); }, kWaitMs));

    QDBusMessage message = QDBusMessage::createMethodCall(
        QString::fromLatin1(UpdateStatusService::kServiceName), QString::fromLatin1(UpdateStatusService::kObjectPath),
        QStringLiteral("org.freedesktop.DBus.Properties"), QStringLiteral("Get"));
    message.setArguments({QString::fromLatin1(UpdateStatusService::kCheckInterfaceName), QStringLiteral("CanCheck")});
    QElapsedTimer timer;
    timer.start();
    QDBusPendingCall pending = client.asyncCall(message, kWaitMs);
    QDBusPendingCallWatcher watcher(pending);
    ASSERT_TRUE(QTest::qWaitFor([&watcher] { return watcher.isFinished(); }, 1000));
    EXPECT_LT(timer.elapsed(), 1000);
    EXPECT_EQ(pending.reply().type(), QDBusMessage::ReplyMessage);
    EXPECT_TRUE(spy_->isEmpty());  // answered before the stalled fetch ended
    news_.reset();
  }
  QDBusConnection::disconnectFromBus(QStringLiteral("news-service"));
  QDBusConnection::disconnectFromBus(QStringLiteral("news-client"));
}

}  // namespace
