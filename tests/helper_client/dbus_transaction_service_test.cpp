#include "DBusTransactionService.h"
#include "helper_bus_fixture.h"

#include <QDBusArgument>
#include <QElapsedTimer>
#include <QFile>
#include <QMap>
#include <QSet>
#include <QTemporaryDir>
#include <QTimer>
#include <QXmlStreamReader>

#include <fcntl.h>
#include <memory>
#include <optional>
#include <sys/stat.h>
#include <unistd.h>

namespace {

using namespace holonight_packages_domain;
using holonight_packages_testing::FakeHelperObject;
using holonight_packages_testing::HelperBusFixture;
using Mode = FakeHelperObject::Mode;

helper_wire::PreviewWire installPreview() {
  helper_wire::PreviewWire preview;
  preview.action = QStringLiteral("install");
  preview.targets.push_back({
      .name = QStringLiteral("app"),
      .action = QStringLiteral("install"),
      .old_version = QString(),
      .new_version = QStringLiteral("1-1"),
      .repository = QStringLiteral("extra"),
  });
  preview.expires_at = 1700000300;
  return preview;
}

QVariantList preparedReply(const QString& plan_id = QStringLiteral("plan-1")) {
  return {QVariant::fromValue(helper_wire::StatusWire{}), plan_id, QVariant::fromValue(installPreview())};
}

class DBusTransactionServiceCalls : public HelperBusFixture {
 protected:
  std::unique_ptr<DBusTransactionService> makeService(DBusTransactionService::Timeouts timeouts = {}) {
    return std::make_unique<DBusTransactionService>([this] { return connect(QStringLiteral("adapter")); }, timeouts);
  }

  template <typename Reply>
  struct Captured {
    std::optional<Reply> reply;
    [[nodiscard]] bool done() const { return reply.has_value(); }
  };

  static void probeUpgrade(DBusTransactionService& service) {
    Captured<VersionReply> version;
    service.queryProtocolVersion(ProbeMode::AutoStart, [&](VersionReply reply) { version.reply = reply; });
    ASSERT_TRUE(waitFor([&] { return version.done(); }));
    ASSERT_TRUE(version.reply->has_value());
    EXPECT_GE(**version.reply, 2U);
  }

  static bool waitFor(const std::function<bool()>& condition, int timeout_ms = 5000) {
    return QTest::qWaitFor(condition, timeout_ms);
  }
};

TEST_F(DBusTransactionServiceCalls, ProductionTimeoutsAreThirtySecondsOneHourAndTheBusDefault) {
  const DBusTransactionService::Timeouts defaults;
  EXPECT_EQ(defaults.prepare_ms, 30'000);
  EXPECT_EQ(defaults.execute_ms, 3'600'000);
  EXPECT_EQ(defaults.cancel_ms, -1);
  const auto service = makeService();
  EXPECT_EQ(service->timeouts().prepare_ms, 30'000);
  EXPECT_EQ(service->timeouts().execute_ms, 3'600'000);
  EXPECT_EQ(service->timeouts().cancel_ms, -1);
  EXPECT_NE(service->timeouts().cancel_ms, service->timeouts().execute_ms);
}

TEST_F(DBusTransactionServiceCalls, PrepareExecuteAndCancelSendOnlyTheDeclaredArguments) {
  FakeHelperObject& fake = startFakeHelper();
  fake.script(QStringLiteral("PreparePlan"), {.mode = Mode::Immediate, .delay_ms = 0, .reply = preparedReply()});
  helper_wire::ResultWire result;
  result.outcome = QStringLiteral("Succeeded");
  fake.script(QStringLiteral("Execute"),
              {.mode = Mode::Immediate, .delay_ms = 0, .reply = {QVariant::fromValue(result)}});
  fake.script(QStringLiteral("Cancel"),
              {.mode = Mode::Immediate, .delay_ms = 0, .reply = {QVariant::fromValue(helper_wire::StatusWire{})}});
  const auto service = makeService();

  Captured<PrepareReply> prepared;
  service->preparePlan(PlanRequest{.action = PlanAction::Install, .names = {"app"}},
                       [&](PrepareReply reply) { prepared.reply = std::move(reply); });
  ASSERT_TRUE(waitFor([&] { return prepared.done(); }));
  ASSERT_TRUE(prepared.reply->has_value());
  EXPECT_EQ((*prepared.reply)->plan_id, "plan-1");

  Captured<ExecuteReply> executed;
  service->execute("plan-1", [&](ExecuteReply reply) { executed.reply = std::move(reply); });
  ASSERT_TRUE(waitFor([&] { return executed.done(); }));
  ASSERT_TRUE(executed.reply->has_value());
  EXPECT_EQ((*executed.reply)->outcome, ExecutionOutcome::Succeeded);

  Captured<CancelReply> cancelled;
  service->cancel("plan-1", [&](CancelReply reply) { cancelled.reply = std::move(reply); });
  ASSERT_TRUE(waitFor([&] { return cancelled.done(); }));
  EXPECT_TRUE(cancelled.reply->has_value());

  EXPECT_TRUE(fake.rejected().isEmpty());
  ASSERT_EQ(fake.argumentsOf(QStringLiteral("PreparePlan")).size(), 1);
  const QVariantList sent = fake.argumentsOf(QStringLiteral("PreparePlan")).front();
  ASSERT_EQ(sent.size(), 3);
  EXPECT_EQ(sent.at(0).toString(), QStringLiteral("install"));
  EXPECT_EQ(sent.at(1).toStringList(), QStringList{QStringLiteral("app")});
}

TEST_F(DBusTransactionServiceCalls, AnInjectedShortExecuteTimeoutReportsNoReplyWithOneExecuteRecorded) {
  FakeHelperObject& fake = startFakeHelper();
  fake.script(QStringLiteral("Execute"), {.mode = Mode::Never, .delay_ms = 0, .reply = {}});
  const auto service = makeService({.prepare_ms = 30'000, .execute_ms = 300, .cancel_ms = -1});

  Captured<ExecuteReply> executed;
  service->execute("plan-1", [&](ExecuteReply reply) { executed.reply = std::move(reply); });
  ASSERT_TRUE(waitFor([&] { return executed.done(); }));
  ASSERT_FALSE(executed.reply->has_value());
  EXPECT_EQ(executed.reply->error().kind, ServiceError::Kind::NoReply);
  EXPECT_EQ(fake.calls(QStringLiteral("Execute")), 1);
  QTest::qWait(200);
  EXPECT_EQ(fake.calls(QStringLiteral("Execute")), 1) << "the adapter never resends Execute";
  EXPECT_EQ(fake.calls(QStringLiteral("PreparePlan")), 0);
}

TEST_F(DBusTransactionServiceCalls, ExecuteReportsNoReplyWhenTheHelperDiesMidCall) {
  FakeHelperObject& fake = startFakeHelper();
  fake.script(QStringLiteral("Execute"), {.mode = Mode::Never, .delay_ms = 0, .reply = {}});
  const auto service = makeService();

  Captured<ExecuteReply> executed;
  service->execute("plan-1", [&](ExecuteReply reply) { executed.reply = std::move(reply); });
  ASSERT_TRUE(waitFor([&] { return fake.calls(QStringLiteral("Execute")) == 1; }));
  fake_.reset();
  helper_connection_.reset();
  QDBusConnection::disconnectFromBus(helper_name_);
  ASSERT_TRUE(waitFor([&] { return executed.done(); }));
  ASSERT_FALSE(executed.reply->has_value());
  EXPECT_EQ(executed.reply->error().kind, ServiceError::Kind::NoReply);
}

TEST_F(DBusTransactionServiceCalls, CallsDoNotBlockTheEventLoop) {
  FakeHelperObject& fake = startFakeHelper();
  fake.script(QStringLiteral("PreparePlan"), {.mode = Mode::Delayed, .delay_ms = 2000, .reply = preparedReply()});
  const auto service = makeService();

  int ticks = 0;
  QTimer ticker;
  ticker.setInterval(100);
  QObject::connect(&ticker, &QTimer::timeout, [&ticks] { ++ticks; });
  ticker.start();

  Captured<PrepareReply> prepared;
  service->preparePlan(PlanRequest{.action = PlanAction::Install, .names = {"app"}},
                       [&](PrepareReply reply) { prepared.reply = std::move(reply); });
  ASSERT_TRUE(waitFor([&] { return prepared.done(); }, 6000));
  EXPECT_GE(ticks, 10) << "the event loop kept running while the call waited";
  EXPECT_TRUE(prepared.reply->has_value());
}

TEST_F(DBusTransactionServiceCalls, ACallToANameWithNoOwnerReportsHelperUnavailable) {
  const auto service = makeService();
  Captured<PrepareReply> prepared;
  service->preparePlan(PlanRequest{.action = PlanAction::Install, .names = {"app"}},
                       [&](PrepareReply reply) { prepared.reply = std::move(reply); });
  ASSERT_TRUE(waitFor([&] { return prepared.done(); }));
  ASSERT_FALSE(prepared.reply->has_value());
  EXPECT_EQ(prepared.reply->error().kind, ServiceError::Kind::HelperUnavailable);
}

TEST_F(DBusTransactionServiceCalls, AFactoryWithoutAConnectionReportsHelperUnavailableAsynchronously) {
  DBusTransactionService service([] { return QDBusConnection(QStringLiteral("not-connected")); });
  Captured<PrepareReply> prepared;
  bool called_inside = true;
  service.preparePlan(PlanRequest{.action = PlanAction::Install, .names = {"app"}},
                      [&](PrepareReply reply) { prepared.reply = std::move(reply); });
  called_inside = prepared.done();
  EXPECT_FALSE(called_inside) << "never synchronous";
  ASSERT_TRUE(waitFor([&] { return prepared.done(); }));
  EXPECT_EQ(prepared.reply->error().kind, ServiceError::Kind::HelperUnavailable);
}

TEST_F(DBusTransactionServiceCalls, DomainRefusalsAreNeverReportedAsHelperUnavailable) {
  FakeHelperObject& fake = startFakeHelper();
  helper_wire::StatusWire status;
  status.code = QStringLiteral("NotAuthorized");
  helper_wire::ResultWire result;
  result.outcome = QStringLiteral("Failed");
  result.status = status;
  fake.script(QStringLiteral("Execute"),
              {.mode = Mode::Immediate, .delay_ms = 0, .reply = {QVariant::fromValue(result)}});
  const auto service = makeService();
  Captured<ExecuteReply> executed;
  service->execute("plan-1", [&](ExecuteReply reply) { executed.reply = std::move(reply); });
  ASSERT_TRUE(waitFor([&] { return executed.done(); }));
  ASSERT_TRUE(executed.reply->has_value());
  EXPECT_EQ((*executed.reply)->failure.code, TransactionErrorCode::NotAuthorized);
}

TEST_F(DBusTransactionServiceCalls, AnUnknownCodeBecomesInternalErrorWithNoNames) {
  FakeHelperObject& fake = startFakeHelper();
  helper_wire::StatusWire status;
  status.code = QStringLiteral("SomethingElse");
  status.names = {QStringLiteral("secret")};
  fake.script(QStringLiteral("PreparePlan"),
              {
                  .mode = Mode::Immediate,
                  .delay_ms = 0,
                  .reply = {QVariant::fromValue(status), QString(), QVariant::fromValue(helper_wire::PreviewWire{})},
              });
  const auto service = makeService();
  Captured<PrepareReply> prepared;
  service->preparePlan(PlanRequest{.action = PlanAction::Install, .names = {"app"}},
                       [&](PrepareReply reply) { prepared.reply = std::move(reply); });
  ASSERT_TRUE(waitFor([&] { return prepared.done(); }));
  ASSERT_FALSE(prepared.reply->has_value());
  EXPECT_EQ(prepared.reply->error().failure.code, TransactionErrorCode::InternalError);
  EXPECT_TRUE(prepared.reply->error().failure.names.empty());
}

TEST_F(DBusTransactionServiceCalls, AllTwentyFourCodesDecodeToThemselves) {
  FakeHelperObject& fake = startFakeHelper();
  const auto service = makeService();
  for (std::size_t index = 0; index < kTransactionErrorCodeCount; ++index) {
    const auto code = static_cast<TransactionErrorCode>(index);
    helper_wire::StatusWire status;
    status.code = QString::fromLatin1(transactionErrorName(code).data(),
                                      static_cast<qsizetype>(transactionErrorName(code).size()));
    fake.script(QStringLiteral("Cancel"),
                {.mode = Mode::Immediate, .delay_ms = 0, .reply = {QVariant::fromValue(status)}});
    Captured<CancelReply> cancelled;
    service->cancel("plan-1", [&](CancelReply reply) { cancelled.reply = std::move(reply); });
    ASSERT_TRUE(waitFor([&] { return cancelled.done(); }));
    ASSERT_FALSE(cancelled.reply->has_value());
    EXPECT_EQ(cancelled.reply->error().failure.code, code);
  }
}

TEST_F(DBusTransactionServiceCalls, AnUndecodableReplyIsNoReplyNotAFailure) {
  FakeHelperObject& fake = startFakeHelper();
  fake.script(QStringLiteral("Cancel"),
              {.mode = Mode::Immediate, .delay_ms = 0, .reply = {QStringLiteral("not a status")}});
  const auto service = makeService();
  Captured<CancelReply> cancelled;
  service->cancel("plan-1", [&](CancelReply reply) { cancelled.reply = std::move(reply); });
  ASSERT_TRUE(waitFor([&] { return cancelled.done(); }));
  ASSERT_FALSE(cancelled.reply->has_value());
  EXPECT_EQ(cancelled.reply->error().kind, ServiceError::Kind::NoReply) << "an undecodable reply cannot be trusted";
}

}  // namespace

namespace {

class DBusTransactionServiceProgress : public DBusTransactionServiceCalls {
 protected:
  struct Seen {
    std::vector<std::pair<std::string, ProgressUpdate>> events;
  };

  // Prepares a plan through the adapter (so it subscribes) and returns the adapter.
  std::unique_ptr<DBusTransactionService> preparedAdapter(FakeHelperObject& fake, Seen& seen) {
    fake.script(QStringLiteral("PreparePlan"), {.mode = Mode::Immediate, .delay_ms = 0, .reply = preparedReply()});
    auto service = makeService();
    service->setProgressHandler([&seen](const std::string& plan_id, const ProgressUpdate& update) {
      seen.events.emplace_back(plan_id, update);
    });
    Captured<PrepareReply> prepared;
    service->preparePlan(PlanRequest{.action = PlanAction::Install, .names = {"app"}},
                         [&](PrepareReply reply) { prepared.reply = std::move(reply); });
    EXPECT_TRUE(waitFor([&] { return prepared.done(); }));
    return service;
  }
};

// system-upgrade REQ-F-080: the sync of a preparation reports with an empty plan ID, before any plan exists.
TEST_F(DBusTransactionServiceProgress, SyncingWithAnEmptyPlanIdArrivesWhileAnUpgradeIsPrepared) {
  FakeHelperObject& fake = startFakeHelper();
  fake.script(QStringLiteral("PrepareUpgrade"), {.mode = Mode::Never, .delay_ms = 0, .reply = {}});
  Seen seen;
  auto service = makeService();
  service->setProgressHandler(
      [&seen](const std::string& plan_id, const ProgressUpdate& update) { seen.events.emplace_back(plan_id, update); });
  ASSERT_NO_FATAL_FAILURE(probeUpgrade(*service));
  service->preparePlan(PlanRequest{.action = PlanAction::Upgrade, .names = {}}, [](PrepareReply) {});
  ASSERT_TRUE(waitFor([&] { return fake.calls(QStringLiteral("PrepareUpgrade")) == 1; }));
  fake.emitProgress(QString(), QStringLiteral("Syncing"), 1, 2, QStringLiteral("core"));
  ASSERT_TRUE(waitFor([&] { return !seen.events.empty(); }));
  EXPECT_EQ(seen.events.front().first, "");
  EXPECT_EQ(seen.events.front().second.phase, ProgressPhase::Syncing);
  EXPECT_EQ(seen.events.front().second.item, "core");
}

TEST_F(DBusTransactionServiceProgress, MatchRuleNamesTheInterfaceTheMemberAndTheHelpersWellKnownName) {
  const QString rule = DBusTransactionService::progressMatchRule();
  EXPECT_TRUE(rule.contains(QStringLiteral("interface='org.holonight.PackageHelper1.Transactions'")));
  EXPECT_TRUE(rule.contains(QStringLiteral("member='Progress'")));
  EXPECT_TRUE(rule.contains(QStringLiteral("sender='org.holonight.PackageHelper1'")));
}

TEST_F(DBusTransactionServiceProgress, TheHelpersEventsForTheCurrentPlanArriveInOrder) {
  FakeHelperObject& fake = startFakeHelper();
  Seen seen;
  const auto service = preparedAdapter(fake, seen);
  fake.emitProgress(QStringLiteral("plan-1"), QStringLiteral("Downloading"), 1, 2, QStringLiteral("foo"));
  fake.emitProgress(QStringLiteral("plan-1"), QStringLiteral("Installing"), 1, 1, QStringLiteral("bar"));
  ASSERT_TRUE(waitFor([&] { return seen.events.size() == 2; }));
  EXPECT_EQ(seen.events[0].first, "plan-1");
  EXPECT_EQ(seen.events[0].second.phase, ProgressPhase::Downloading);
  EXPECT_EQ(seen.events[0].second.item, "foo");
  EXPECT_EQ(seen.events[1].second.phase, ProgressPhase::Installing);
}

TEST_F(DBusTransactionServiceProgress, AnUnrelatedConnectionEmittingProgressForTheSamePlanIsIgnored) {
  FakeHelperObject& fake = startFakeHelper();
  Seen seen;
  const auto service = preparedAdapter(fake, seen);
  QDBusConnection intruder = connect(QStringLiteral("intruder"));
  QDBusMessage forged = QDBusMessage::createSignal(QStringLiteral("/org/holonight/PackageHelper1"),
                                                   QStringLiteral("org.holonight.PackageHelper1.Transactions"),
                                                   QStringLiteral("Progress"));
  forged << QStringLiteral("plan-1") << QStringLiteral("Downloading") << 5U << 5U << QStringLiteral("evil");
  ASSERT_TRUE(intruder.send(forged));
  fake.emitProgress(QStringLiteral("plan-1"), QStringLiteral("Verifying"), 0, 0, QStringLiteral("real"));
  ASSERT_TRUE(waitFor([&] { return !seen.events.empty(); }));
  QTest::qWait(200);
  ASSERT_EQ(seen.events.size(), 1U) << "only the helper's own emission arrives";
  EXPECT_EQ(seen.events[0].second.item, "real");
}

TEST_F(DBusTransactionServiceProgress, AnEventForAnotherPlanIsDropped) {
  FakeHelperObject& fake = startFakeHelper();
  Seen seen;
  const auto service = preparedAdapter(fake, seen);
  fake.emitProgress(QStringLiteral("someone-elses-plan"), QStringLiteral("Downloading"), 1, 2, QStringLiteral("x"));
  fake.emitProgress(QStringLiteral("plan-1"), QStringLiteral("Dancing"), 1, 2, QStringLiteral("unknown phase"));
  fake.emitProgress(QStringLiteral("plan-1"), QStringLiteral("Done"), 1, 1, QString());
  ASSERT_TRUE(waitFor([&] { return !seen.events.empty(); }));
  QTest::qWait(200);
  ASSERT_EQ(seen.events.size(), 1U);
  EXPECT_EQ(seen.events[0].second.phase, ProgressPhase::Done);
}

// ---- deterministic-advisor T-011: the ExecutionFacts signal ----

TEST_F(DBusTransactionServiceProgress, FactsOfTheCurrentPlanAreAttachedAndFactsOfAnotherPlanAreDropped) {
  FakeHelperObject& fake = startFakeHelper();
  Seen seen;
  const auto service = preparedAdapter(fake, seen);
  helper_wire::ResultWire succeeded;
  succeeded.outcome = QStringLiteral("Succeeded");
  fake.script(QStringLiteral("Execute"),
              {.mode = Mode::Delayed, .delay_ms = 100, .reply = {QVariant::fromValue(succeeded)}});
  Captured<ExecuteReply> executed;
  service->execute("plan-1", [&](ExecuteReply reply) { executed.reply = std::move(reply); });
  ASSERT_TRUE(waitFor([&] { return fake.calls(QStringLiteral("Execute")) == 1; }));
  fake.emitExecutionFacts(
      {.plan_id = QStringLiteral("plan-1"), .commit_started = true, .pacnew = {QStringLiteral("/etc/a.conf.pacnew")}});
  fake.emitExecutionFacts({.plan_id = QStringLiteral("someone-elses-plan"), .pacnew = {QStringLiteral("/etc/x")}});
  FakeHelperObject other_sender(connect(QStringLiteral("other-sender")));
  other_sender.emitExecutionFacts({.plan_id = QStringLiteral("plan-1"), .pacnew = {QStringLiteral("/etc/forged")}});
  ASSERT_TRUE(waitFor([&] { return executed.done(); }));
  ASSERT_TRUE(executed.reply->has_value());
  EXPECT_TRUE((*executed.reply)->facts.reported);
  EXPECT_EQ((*executed.reply)->facts.pacnew, std::vector<std::string>{"/etc/a.conf.pacnew"});
}

TEST_F(DBusTransactionServiceProgress, AReplyWithoutAFactsSignalIsDeliveredWithUnreportedFacts) {
  FakeHelperObject& fake = startFakeHelper();
  Seen seen;
  const auto service = preparedAdapter(fake, seen);
  helper_wire::ResultWire succeeded;
  succeeded.outcome = QStringLiteral("Succeeded");
  fake.script(QStringLiteral("Execute"),
              {.mode = Mode::Immediate, .delay_ms = 0, .reply = {QVariant::fromValue(succeeded)}});
  Captured<ExecuteReply> executed;
  service->execute("plan-1", [&](ExecuteReply reply) { executed.reply = std::move(reply); });
  ASSERT_TRUE(waitFor([&] { return executed.done(); }));
  ASSERT_TRUE(executed.reply->has_value());
  EXPECT_EQ((*executed.reply)->outcome, ExecutionOutcome::Succeeded);
  EXPECT_FALSE((*executed.reply)->facts.reported);
}

TEST_F(DBusTransactionServiceProgress, FailedAndCancelledRepliesWaitForMatchingFacts) {
  FakeHelperObject& fake = startFakeHelper();
  Seen seen;
  const auto service = preparedAdapter(fake, seen);
  const auto execute = QStringLiteral("Execute");
  for (const auto& outcome : {QStringLiteral("Failed"), QStringLiteral("Cancelled")}) {
    helper_wire::ResultWire result;
    result.outcome = outcome;
    fake.script(execute, {.mode = Mode::Immediate, .delay_ms = 0, .reply = {QVariant::fromValue(result)}});
    const int next_call = fake.calls(execute) + 1;
    Captured<ExecuteReply> executed;
    service->execute("plan-1", [&](ExecuteReply reply) { executed.reply = std::move(reply); });
    ASSERT_TRUE(waitFor([&] { return fake.calls(execute) == next_call; }));
    QTest::qWait(10);
    ASSERT_FALSE(executed.done());
    fake.emitExecutionFacts({.plan_id = QStringLiteral("wrong"), .commit_started = true});
    fake.emitExecutionFacts({.plan_id = QStringLiteral("plan-1"), .commit_started = true});
    ASSERT_TRUE(waitFor([&] { return executed.done(); }));
    ASSERT_TRUE(executed.reply->has_value());
    EXPECT_TRUE((*executed.reply)->facts.reported);
    EXPECT_TRUE((*executed.reply)->facts.commit_started);
  }
}

// ---- system-upgrade T-065: PrepareUpgrade, its preview, the probe and the version 1 contract ----

helper_wire::UpgradePreviewWire upgradePreview() {
  helper_wire::UpgradePreviewWire preview;
  preview.upgrades.push_back({
      .name = QStringLiteral("app"),
      .old_version = QStringLiteral("1"),
      .new_version = QStringLiteral("2"),
      .repository = QStringLiteral("core"),
  });
  preview.replacements.push_back({
      .old_name = QStringLiteral("old"),
      .old_version = QStringLiteral("1"),
      .new_name = QStringLiteral("new"),
      .new_version = QStringLiteral("3"),
      .repository = QStringLiteral("extra"),
  });
  preview.new_dependencies.push_back(
      {.name = QStringLiteral("dep"), .version = QStringLiteral("4"), .repository = QStringLiteral("core")});
  preview.held_back.push_back({.name = QStringLiteral("kept"), .installed_version = QStringLiteral("5")});
  preview.keyring = true;
  preview.keyring_packages = {QStringLiteral("archlinux-keyring")};
  preview.download_bytes = 1234;
  preview.size_change_bytes = -56;
  preview.expires_at = 1700000300;
  return preview;
}

TEST_F(DBusTransactionServiceCalls, PrepareUpgradeSendsAnEmptyOptionsMapWithATenMinuteTimeout) {
  EXPECT_EQ(DBusTransactionService::Timeouts{}.upgrade_prepare_ms, 600'000);
  FakeHelperObject& fake = startFakeHelper();
  fake.script(QStringLiteral("PrepareUpgrade"), {
                                                    .mode = Mode::Immediate,
                                                    .delay_ms = 0,
                                                    .reply =
                                                        {
                                                            QVariant::fromValue(helper_wire::StatusWire{}),
                                                            QStringLiteral("plan-u"),
                                                            QVariant::fromValue(upgradePreview()),
                                                        },
                                                });
  const auto service = makeService();
  Captured<PrepareReply> prepared;
  ASSERT_NO_FATAL_FAILURE(probeUpgrade(*service));
  service->preparePlan(PlanRequest{.action = PlanAction::Upgrade, .names = {}},
                       [&](PrepareReply reply) { prepared.reply = std::move(reply); });
  ASSERT_TRUE(waitFor([&] { return prepared.done(); }));
  EXPECT_TRUE(fake.rejected().isEmpty());
  EXPECT_EQ(fake.calls(QStringLiteral("PreparePlan")), 0);
  ASSERT_EQ(fake.argumentsOf(QStringLiteral("PrepareUpgrade")).size(), 1);
  const QVariantList sent = fake.argumentsOf(QStringLiteral("PrepareUpgrade")).front();
  ASSERT_EQ(sent.size(), 1);
  EXPECT_TRUE(qdbus_cast<QVariantMap>(sent.at(0)).isEmpty());

  ASSERT_TRUE(prepared.reply->has_value()) << static_cast<int>(prepared.reply->error().kind);
  const PreparedPlan& plan = **prepared.reply;
  EXPECT_EQ(plan.plan_id, "plan-u");
  ASSERT_TRUE(plan.plan.upgrade.has_value());
  const UpgradeDetail& detail = *plan.plan.upgrade;
  ASSERT_EQ(detail.upgrades.size(), 1U);
  EXPECT_EQ(detail.upgrades[0].new_version, "2");
  ASSERT_EQ(detail.replacements.size(), 1U);
  EXPECT_EQ(detail.replacements[0].old_name, "old");
  ASSERT_EQ(detail.new_dependencies.size(), 1U);
  ASSERT_EQ(detail.held_back.size(), 1U);
  EXPECT_EQ(detail.keyring_packages, std::vector<std::string>{"archlinux-keyring"});
  EXPECT_EQ(detail.download_bytes, 1234U);
  EXPECT_EQ(detail.size_change_bytes, -56);
}

TEST_F(DBusTransactionServiceCalls, AnUpgradeRefusalIsADomainRefusal) {
  FakeHelperObject& fake = startFakeHelper();
  helper_wire::StatusWire status;
  status.code = QStringLiteral("NothingToDo");
  fake.script(QStringLiteral("PrepareUpgrade"), {
                                                    .mode = Mode::Immediate,
                                                    .delay_ms = 0,
                                                    .reply =
                                                        {
                                                            QVariant::fromValue(status),
                                                            QString(),
                                                            QVariant::fromValue(helper_wire::UpgradePreviewWire{}),
                                                        },
                                                });
  const auto service = makeService();
  Captured<PrepareReply> prepared;
  ASSERT_NO_FATAL_FAILURE(probeUpgrade(*service));
  service->preparePlan(PlanRequest{.action = PlanAction::Upgrade, .names = {}},
                       [&](PrepareReply reply) { prepared.reply = std::move(reply); });
  ASSERT_TRUE(waitFor([&] { return prepared.done(); }));
  ASSERT_FALSE(prepared.reply->has_value());
  EXPECT_EQ(prepared.reply->error().kind, ServiceError::Kind::Refused);
  EXPECT_EQ(prepared.reply->error().failure.code, TransactionErrorCode::NothingToDo);
}

TEST_F(DBusTransactionServiceCalls, OwnerReplacementInvalidatesCapabilityAndCannotReceiveAnEarlierPrepare) {
  const QString name = FakeHelperObject::serviceName();
  auto& first = startFakeHelper();
  first.setProtocolVersion(1);
  auto service = makeService();
  int owner_changes = 0;
  service->setCapabilityInvalidatedHandler([&] { ++owner_changes; });
  const auto passiveVersion = [&] {
    Captured<VersionReply> version;
    service->queryProtocolVersion(ProbeMode::NoAutoStart, [&](VersionReply reply) { version.reply = reply; });
    if (!waitFor([&] { return version.done(); }) || !*version.reply) {
      return 0U;
    }
    return **version.reply;
  };
  ASSERT_EQ(passiveVersion(), 1U);
  const int initial_owner_changes = owner_changes;

  ASSERT_TRUE(helper_connection_->unregisterService(name));
  auto next_connection = connect(QStringLiteral("version-two"));
  FakeHelperObject next(next_connection);
  ASSERT_TRUE(next.start());
  ASSERT_TRUE(waitFor([&] { return owner_changes > initial_owner_changes; }));
  ASSERT_EQ(passiveVersion(), 2U);
  ASSERT_NO_FATAL_FAILURE(probeUpgrade(*service));

  ASSERT_TRUE(next_connection.unregisterService(name));
  ASSERT_TRUE(helper_connection_->registerService(name));
  Captured<PrepareReply> prepared;
  service->preparePlan(PlanRequest{.action = PlanAction::Upgrade, .names = {}},
                       [&](PrepareReply reply) { prepared.reply = std::move(reply); });
  ASSERT_TRUE(waitFor([&] { return prepared.done(); }));
  ASSERT_FALSE(prepared.reply->has_value());
  EXPECT_EQ(prepared.reply->error().kind, ServiceError::Kind::HelperUnavailable);
  EXPECT_EQ(first.calls(QStringLiteral("PrepareUpgrade")), 0);
  EXPECT_EQ(next.calls(QStringLiteral("PrepareUpgrade")), 0);
  EXPECT_EQ(passiveVersion(), 1U);
}

TEST_F(DBusTransactionServiceCalls, ABuildProbeRejectsAReplyFromThePreviousOwner) {
  auto& first = startFakeHelper();
  first.setProtocolVersion(4);
  first.holdProtocolReply();
  const auto service = makeService();
  Captured<VersionReply> stale;
  service->queryProtocolVersion(ProbeMode::AutoStartForBuild, [&](VersionReply reply) { stale.reply = reply; });
  ASSERT_TRUE(waitFor([&] { return first.propertyReads() == 1; }));

  ASSERT_TRUE(helper_connection_->unregisterService(FakeHelperObject::serviceName()));
  auto next_connection = connect(QStringLiteral("replacement"));
  FakeHelperObject next(next_connection);
  next.setProtocolVersion(3);
  ASSERT_TRUE(next.start());
  first.releaseProtocolReply();
  ASSERT_TRUE(waitFor([&] { return stale.done(); }));
  ASSERT_FALSE(stale.reply->has_value());
  EXPECT_EQ(stale.reply->error().kind, ServiceError::Kind::HelperUnavailable);

  Captured<VersionReply> fresh;
  service->queryProtocolVersion(ProbeMode::AutoStartForBuild, [&](VersionReply reply) { fresh.reply = reply; });
  ASSERT_TRUE(waitFor([&] { return fresh.done(); }));
  ASSERT_TRUE(fresh.reply->has_value());
  EXPECT_EQ(**fresh.reply, 3U);
}

TEST_F(DBusTransactionServiceCalls, ABuildProbeTimesOutWhenTheHelperDoesNotAnswer) {
  auto& helper = startFakeHelper();
  helper.holdProtocolReply();
  const auto service = makeService({.probe_ms = 300});
  Captured<VersionReply> version;
  service->queryProtocolVersion(ProbeMode::AutoStartForBuild, [&](VersionReply reply) { version.reply = reply; });
  ASSERT_TRUE(waitFor([&] { return version.done(); }));
  ASSERT_FALSE(version.reply->has_value());
  EXPECT_EQ(version.reply->error().kind, ServiceError::Kind::NoReply);
  EXPECT_EQ(helper.propertyReads(), 1);
}

TEST_F(DBusTransactionServiceCalls, TheProbeReadsTheProtocolVersion) {
  FakeHelperObject& fake = startFakeHelper();
  fake.setProtocolVersion(1);
  const auto service = makeService();
  std::optional<VersionReply> version;
  service->queryProtocolVersion(ProbeMode::NoAutoStart, [&](VersionReply reply) { version = reply; });
  ASSERT_TRUE(waitFor([&] { return version.has_value(); }));
  ASSERT_TRUE(version->has_value());
  EXPECT_EQ(version->value(), 1U);
  EXPECT_EQ(fake.propertyReads(), 1);
}

TEST_F(DBusTransactionServiceCalls, AProbeWithoutAutoStartOfAMissingHelperIsHelperUnavailable) {
  const auto service = makeService();
  std::optional<VersionReply> version;
  service->queryProtocolVersion(ProbeMode::NoAutoStart, [&](VersionReply reply) { version = reply; });
  ASSERT_TRUE(waitFor([&] { return version.has_value(); }));
  ASSERT_FALSE(version->has_value());
  EXPECT_EQ(version->error().kind, ServiceError::Kind::HelperUnavailable);
}

// The argument members of the interface XML as "kind name [direction] arg type" lines, plus its properties.
QSet<QString> interfaceMembers() {
  QFile xmlFile(QString::fromLatin1(HOLONIGHT_HELPER_DBUS_XML));
  EXPECT_TRUE(xmlFile.open(QIODevice::ReadOnly));
  QSet<QString> members;
  QXmlStreamReader xml(&xmlFile);
  QString owner;
  while (!xml.atEnd()) {
    xml.readNext();
    if (!xml.isStartElement()) {
      continue;
    }
    const auto attributes = xml.attributes();
    const QString name = attributes.value(QLatin1String("name")).toString();
    if (xml.name() == QLatin1String("method") || xml.name() == QLatin1String("signal")) {
      owner = xml.name().toString() + QLatin1Char(' ') + name;
    } else if (xml.name() == QLatin1String("arg")) {
      const QString direction = attributes.value(QLatin1String("direction")).toString();
      members.insert(owner + (direction.isEmpty() ? QString() : QLatin1Char(' ') + direction) + QLatin1Char(' ') +
                     name + QLatin1Char(' ') + attributes.value(QLatin1String("type")).toString());
    }
  }
  return members;
}

TEST(HelperProtocol, VersionThreeAddsTheExecutionFactsSignalAsDeclared) {
  QFile golden(QString::fromLatin1(HOLONIGHT_PROTOCOL_V3_SIGNALS));
  ASSERT_TRUE(golden.open(QIODevice::ReadOnly | QIODevice::Text));
  const QSet<QString> members = interfaceMembers();
  int lines = 0;
  while (!golden.atEnd()) {
    const QString line = QString::fromUtf8(golden.readLine()).trimmed();
    if (line.isEmpty() || line.startsWith(QLatin1Char('#'))) {
      continue;
    }
    ++lines;
    EXPECT_TRUE(members.contains(line)) << line.toStdString();
  }
  EXPECT_EQ(lines, 7);
}

TEST(HelperProtocol, VersionTwoKeepsEveryMemberOfVersionOneUnchanged) {
  QFile golden(QString::fromLatin1(HOLONIGHT_PROTOCOL_V1_SIGNATURES));
  ASSERT_TRUE(golden.open(QIODevice::ReadOnly | QIODevice::Text));
  QFile xmlFile(QString::fromLatin1(HOLONIGHT_HELPER_DBUS_XML));
  ASSERT_TRUE(xmlFile.open(QIODevice::ReadOnly));
  QSet<QString> members;
  QXmlStreamReader xml(&xmlFile);
  QString owner;
  while (!xml.atEnd()) {
    xml.readNext();
    if (!xml.isStartElement()) {
      continue;
    }
    const auto attributes = xml.attributes();
    const QString name = attributes.value(QLatin1String("name")).toString();
    if (xml.name() == QLatin1String("method") || xml.name() == QLatin1String("signal")) {
      owner = xml.name().toString() + QLatin1Char(' ') + name;
    } else if (xml.name() == QLatin1String("arg")) {
      const QString direction = attributes.value(QLatin1String("direction")).toString();
      members.insert(owner + (direction.isEmpty() ? QString() : QLatin1Char(' ') + direction) + QLatin1Char(' ') +
                     name + QLatin1Char(' ') + attributes.value(QLatin1String("type")).toString());
    } else if (xml.name() == QLatin1String("property")) {
      members.insert(QStringLiteral("property %1 %2 %3")
                         .arg(name, attributes.value(QLatin1String("type")).toString(),
                              attributes.value(QLatin1String("access")).toString()));
    }
  }
  int lines = 0;
  while (!golden.atEnd()) {
    const QString line = QString::fromUtf8(golden.readLine()).trimmed();
    if (line.isEmpty() || line.startsWith(QLatin1Char('#'))) {
      continue;
    }
    ++lines;
    EXPECT_TRUE(members.contains(line)) << line.toStdString();
  }
  EXPECT_EQ(lines, 17);
}

// aur-build-workflow T-045 (REQ-F-047, REQ-F-048, REQ-C-005): the build plans the GUI sends to the helper.
class DBusTransactionServiceTest : public DBusTransactionServiceCalls {
 protected:
  // A built package file in the test's temporary directory, opened read-only as BeginInstall hands it out.
  std::shared_ptr<const FileDescriptor> builtFile(const QString& name, const QByteArray& content) {
    const QString path = dir_.filePath(name);
    QFile file(path);
    EXPECT_TRUE(file.open(QIODevice::WriteOnly));
    file.write(content);
    file.close();
    QFile reader(path);
    EXPECT_TRUE(reader.open(QIODevice::ReadOnly));
    const int descriptor = ::dup(reader.handle());  // the test owns this copy; Qt closes its own
    EXPECT_GE(descriptor, 0);
    return std::make_shared<const FileDescriptor>(descriptor);
  }

  static QVariantMap optionsOf(const QVariantList& arguments, qsizetype index) {
    return qdbus_cast<QVariantMap>(arguments.at(index));
  }

  QTemporaryDir dir_;
};

TEST_F(DBusTransactionServiceTest, PlanASendsTheOption) {
  FakeHelperObject& fake = startFakeHelper();
  fake.setProtocolVersion(4);
  fake.script(QStringLiteral("PreparePlan"), {.mode = Mode::Immediate, .delay_ms = 0, .reply = preparedReply()});
  const auto service = makeService();
  Captured<PrepareReply> prepared;
  service->preparePlan(
      PlanRequest{.action = PlanAction::Install, .names = {"cmake", "ninja"}, .reason = InstallReason::Dependency},
      [&](PrepareReply reply) { prepared.reply = std::move(reply); });
  ASSERT_TRUE(waitFor([&] { return prepared.done(); }));
  ASSERT_TRUE(prepared.reply->has_value());
  EXPECT_TRUE(fake.rejected().isEmpty());
  ASSERT_EQ(fake.argumentsOf(QStringLiteral("PreparePlan")).size(), 1);
  const QVariantList sent = fake.argumentsOf(QStringLiteral("PreparePlan")).front();
  EXPECT_EQ(sent.at(1).toStringList(), (QStringList{QStringLiteral("cmake"), QStringLiteral("ninja")}));
  const QVariantMap options = optionsOf(sent, 2);
  ASSERT_EQ(options.size(), 1);
  EXPECT_EQ(options.value(QStringLiteral("install_reason")).toString(), QStringLiteral("dependency"));
}

// D-10: for a helper below protocol 4 the build flow asks for an explicit install, which sends an empty map.
TEST_F(DBusTransactionServiceTest, OlderHelperPlanAHasNoOption) {
  FakeHelperObject& fake = startFakeHelper();
  fake.setProtocolVersion(3);
  fake.script(QStringLiteral("PreparePlan"), {.mode = Mode::Immediate, .delay_ms = 0, .reply = preparedReply()});
  const auto service = makeService();
  Captured<PrepareReply> prepared;
  service->preparePlan(PlanRequest{.action = PlanAction::Install, .names = {"cmake"}},
                       [&](PrepareReply reply) { prepared.reply = std::move(reply); });
  ASSERT_TRUE(waitFor([&] { return prepared.done(); }));
  ASSERT_TRUE(prepared.reply->has_value());
  const QVariantList sent = fake.argumentsOf(QStringLiteral("PreparePlan")).front();
  EXPECT_TRUE(optionsOf(sent, 2).isEmpty());
  // A remove never carries the option, whatever the request says.
  Captured<PrepareReply> removed;
  fake.script(QStringLiteral("PreparePlan"), {.mode = Mode::Immediate, .delay_ms = 0, .reply = preparedReply()});
  service->preparePlan(
      PlanRequest{.action = PlanAction::Remove, .names = {"cmake"}, .reason = InstallReason::Dependency},
      [&](PrepareReply reply) { removed.reply = std::move(reply); });
  ASSERT_TRUE(waitFor([&] { return removed.done(); }));
  EXPECT_TRUE(optionsOf(fake.argumentsOf(QStringLiteral("PreparePlan")).back(), 2).isEmpty());
}

// ---- install-provider-choice T-018: providers as a{ss}, and GetPlanTotals ----

TEST_F(DBusTransactionServiceTest, ProvidersArriveAsAnAOfSS) {
  FakeHelperObject& fake = startFakeHelper();
  fake.setProtocolVersion(6);
  fake.script(QStringLiteral("PreparePlan"), {.mode = Mode::Immediate, .delay_ms = 0, .reply = preparedReply()});
  const auto service = makeService();
  Captured<PrepareReply> prepared;
  service->preparePlan(
      PlanRequest{
          .action = PlanAction::Install,
          .names = {"okular"},
          .providers = {{"qt6-multimedia-backend", "qt6-multimedia-gstreamer"}},
      },
      [&](PrepareReply reply) { prepared.reply = std::move(reply); });
  ASSERT_TRUE(waitFor([&] { return prepared.done(); }));
  ASSERT_TRUE(prepared.reply->has_value());
  EXPECT_TRUE(fake.rejected().isEmpty());
  const QVariantMap options = optionsOf(fake.argumentsOf(QStringLiteral("PreparePlan")).front(), 2);
  ASSERT_EQ(options.size(), 1);
  const QVariant providers = options.value(QStringLiteral("providers"));
  ASSERT_EQ(providers.metaType(), QMetaType::fromType<QDBusArgument>());
  const auto argument = providers.value<QDBusArgument>();
  EXPECT_EQ(argument.currentSignature(), QStringLiteral("a{ss}"));
  QMap<QString, QString> entries;
  argument >> entries;
  EXPECT_EQ(entries.value(QStringLiteral("qt6-multimedia-backend")), QStringLiteral("qt6-multimedia-gstreamer"));

  // An install without answers and a remove with answers send no providers key.
  fake.script(QStringLiteral("PreparePlan"), {.mode = Mode::Immediate, .delay_ms = 0, .reply = preparedReply()});
  Captured<PrepareReply> removed;
  service->preparePlan(PlanRequest{.action = PlanAction::Remove, .names = {"okular"}, .providers = {{"a", "b"}}},
                       [&](PrepareReply reply) { removed.reply = std::move(reply); });
  ASSERT_TRUE(waitFor([&] { return removed.done(); }));
  EXPECT_TRUE(optionsOf(fake.argumentsOf(QStringLiteral("PreparePlan")).back(), 2).isEmpty());
}

TEST_F(DBusTransactionServiceTest, TotalsComeFromTheHelperForThePlanId) {
  FakeHelperObject& fake = startFakeHelper();
  fake.setProtocolVersion(6);
  const QVariantList reply{
      QVariant::fromValue(helper_wire::StatusWire{}),
      QVariant::fromValue(qulonglong{4096}),
      QVariant::fromValue(qlonglong{-512}),
  };
  fake.script(QStringLiteral("GetPlanTotals"), {.mode = Mode::Immediate, .delay_ms = 0, .reply = reply});
  const auto service = makeService();
  Captured<TotalsReply> totals;
  service->planTotals("plan-1", [&](TotalsReply reply) { totals.reply = std::move(reply); });
  ASSERT_TRUE(waitFor([&] { return totals.done(); }));
  ASSERT_TRUE(totals.reply->has_value()) << static_cast<int>(totals.reply->error().kind);
  EXPECT_EQ((*totals.reply)->download_bytes, 4096U);
  EXPECT_EQ((*totals.reply)->installed_size_change, -512);
  EXPECT_TRUE(fake.rejected().isEmpty());
  ASSERT_EQ(fake.argumentsOf(QStringLiteral("GetPlanTotals")).size(), 1);
  EXPECT_EQ(fake.argumentsOf(QStringLiteral("GetPlanTotals")).front().at(0).toString(), QStringLiteral("plan-1"));
}

TEST_F(DBusTransactionServiceCalls, TotalsOfAMissingHelperAreHelperUnavailable) {
  const auto service = makeService();
  std::optional<TotalsReply> totals;
  service->planTotals("plan-1", [&](TotalsReply reply) { totals = std::move(reply); });
  ASSERT_TRUE(waitFor([&] { return totals.has_value(); }));
  ASSERT_FALSE(totals->has_value());
  EXPECT_EQ(totals->error().kind, ServiceError::Kind::HelperUnavailable);
}

TEST_F(DBusTransactionServiceTest, AVersionFiveHelperAnswersTotalsWithAnError) {
  FakeHelperObject& fake = startFakeHelper();
  fake.setProtocolVersion(5);
  fake.forgetMethod(QStringLiteral("GetPlanTotals"));
  const auto service = makeService();
  Captured<VersionReply> version;
  service->queryProtocolVersion(ProbeMode::NoAutoStart, [&](VersionReply reply) { version.reply = reply; });
  ASSERT_TRUE(waitFor([&] { return version.done(); }));
  ASSERT_TRUE(version.reply->has_value());
  EXPECT_EQ(**version.reply, 5U);
  Captured<TotalsReply> totals;
  service->planTotals("plan-1", [&](TotalsReply reply) { totals.reply = std::move(reply); });
  ASSERT_TRUE(waitFor([&] { return totals.done(); }));
  ASSERT_FALSE(totals.reply->has_value());
  EXPECT_EQ(totals.reply->error().kind, ServiceError::Kind::Rejected);
}

TEST_F(DBusTransactionServiceTest, PlanBSendsDescriptorsAndNoPath) {
  ASSERT_TRUE(dir_.isValid());
  FakeHelperObject& fake = startFakeHelper();
  fake.setProtocolVersion(4);
  helper_wire::PreviewWire preview = installPreview();
  preview.action = QStringLiteral("install_local");
  fake.script(QStringLiteral("PrepareLocalPlan"), {
                                                      .mode = Mode::Immediate,
                                                      .delay_ms = 0,
                                                      .reply =
                                                          {
                                                              QVariant::fromValue(helper_wire::StatusWire{}),
                                                              QStringLiteral("plan-9"),
                                                              QVariant::fromValue(preview),
                                                          },
                                                  });
  const auto service = makeService();
  EXPECT_EQ(service->timeouts().prepare_local_ms, 120'000);

  const std::string build(32, 'b');
  const std::string digest(64, 'f');
  LocalInstall local{.build = build, .packages = {}};
  local.packages.push_back({
      .name = "tool",
      .base = "tool",
      .version = "1.0-1",
      .arch = "x86_64",
      .sha256 = digest,
      .staged = {},
      .descriptor = builtFile(QStringLiteral("tool.pkg"), "package tool 1.0-1"),
  });
  Captured<PrepareReply> prepared;
  service->preparePlan(
      PlanRequest{
          .action = PlanAction::InstallLocal,
          .names = {"tool"},
          .reason = InstallReason::Explicit,
          .local = local,
      },
      [&](PrepareReply reply) { prepared.reply = std::move(reply); });
  ASSERT_TRUE(waitFor([&] { return prepared.done(); }));
  ASSERT_TRUE(prepared.reply->has_value());
  EXPECT_EQ((*prepared.reply)->plan_id, "plan-9");
  EXPECT_EQ((*prepared.reply)->plan.action, PlanAction::InstallLocal);
  EXPECT_TRUE(fake.rejected().isEmpty());
  EXPECT_EQ(fake.calls(QStringLiteral("PreparePlan")), 0);

  ASSERT_EQ(fake.argumentsOf(QStringLiteral("PrepareLocalPlan")).size(), 1);
  const QVariantList sent = fake.argumentsOf(QStringLiteral("PrepareLocalPlan")).front();
  ASSERT_EQ(sent.size(), 4);
  EXPECT_EQ(sent.at(0).toString(), QString::fromStdString(build));
  const auto files = qdbus_cast<QList<helper_wire::LocalFileWire>>(sent.at(1));
  ASSERT_EQ(files.size(), 1);
  const helper_wire::LocalFileWire& file = files.front();
  for (const QString& text : {file.name, file.base, file.version, file.arch, file.sha256}) {
    EXPECT_FALSE(text.contains(u'/')) << text.toStdString();  // no path crosses the bus
  }
  EXPECT_EQ(file.sha256, QString::fromStdString(digest));
  ASSERT_TRUE(file.descriptor.isValid());
  std::string content(64, '\0');
  const auto read = ::pread(file.descriptor.fileDescriptor(), content.data(), content.size(), 0);
  ASSERT_GT(read, 0);
  content.resize(static_cast<std::size_t>(read));
  EXPECT_EQ(content, "package tool 1.0-1");
  EXPECT_EQ(sent.at(2).toStringList(), QStringList{QStringLiteral("tool")});
  EXPECT_TRUE(optionsOf(sent, 3).isEmpty());
}

TEST_F(DBusTransactionServiceTest, ALocalRequestWithoutADescriptorIsNotSent) {
  FakeHelperObject& fake = startFakeHelper();
  const auto service = makeService();
  LocalInstall local{.build = std::string(32, 'b'), .packages = {}};
  local.packages.push_back({
      .name = "tool",
      .base = "tool",
      .version = "1.0-1",
      .arch = "x86_64",
      .sha256 = std::string(64, 'f'),
      .staged = {},
      .descriptor = nullptr,
  });
  Captured<PrepareReply> prepared;
  service->preparePlan(
      PlanRequest{
          .action = PlanAction::InstallLocal,
          .names = {"tool"},
          .reason = InstallReason::Explicit,
          .local = local,
      },
      [&](PrepareReply reply) { prepared.reply = std::move(reply); });
  ASSERT_TRUE(waitFor([&] { return prepared.done(); }));
  EXPECT_FALSE(prepared.reply->has_value());
  EXPECT_EQ(fake.calls(QStringLiteral("PrepareLocalPlan")), 0);
}

}  // namespace
