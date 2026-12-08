// aur-build-workflow T-035..T-040 (DESIGN 5.1, 5.5, 11): the Builds interface of holonight-packaged over a private bus,
// with the BuildEngine on its "build" thread against the engine rig (file:// git fixtures, scripted units, fake AUR).
#include "DBusUserUnitManager.h"
#include "packaged_builds_rig.h"

#include <QDBusUnixFileDescriptor>
#include <QFile>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <gmock/gmock.h>
#include <set>
#include <thread>
#include <unistd.h>
#include <vector>

namespace holonight_packages_testing {
namespace {

using holonight_packages_domain::BuildKind;
using holonight_packages_domain::BuildReason;
using holonight_packages_domain::BuildRecord;
using holonight_packages_domain::BuildState;
using holonight_packages_domain::BuildSummary;
using ::testing::ElementsAre;

QString interfaceElement(const QByteArray& xml) {
  const QString text = QString::fromUtf8(xml);
  const auto begin = text.indexOf(u"<interface");
  const auto end = text.indexOf(u"</interface>");
  return begin < 0 || end < 0 ? QString() : text.mid(begin, end + qsizetype{12} - begin);
}

// T-035, REQ-F-065.
TEST_F(PackagedBuildsDbusTest, TheIntrospectionEqualsTheRecordedFile) {
  buildService();
  QFile contract(QStringLiteral(HOLONIGHT_PACKAGED_BUILDS_DBUS_XML));
  ASSERT_TRUE(contract.open(QIODevice::ReadOnly));
  const QByteArray recorded = contract.readAll();
  const QDBusMessage reply = call(QStringLiteral("org.freedesktop.DBus.Introspectable"), QStringLiteral("Introspect"));
  ASSERT_EQ(reply.type(), QDBusMessage::ReplyMessage);
  const QString introspection = reply.arguments().first().toString();
  const QString element = interfaceElement(recorded);
  ASSERT_FALSE(element.isEmpty());
  EXPECT_TRUE(introspection.contains(element));  // the recorded text, comments included
  EXPECT_EQ(typedMembersOf(introspection.toUtf8(), kRigBuilds), typedMembersOf(recorded, kRigBuilds));
  EXPECT_EQ(property(kRigBuilds, QStringLiteral("ProtocolVersion")).toUInt(), 1U);
}

TEST_F(PackagedBuildsDbusTest, NoMemberOutsideTheRecordExists) {
  buildService();
  QFile contract(QStringLiteral(HOLONIGHT_PACKAGED_BUILDS_DBUS_XML));
  ASSERT_TRUE(contract.open(QIODevice::ReadOnly));
  const QSet<QString> recorded = typedMembersOf(contract.readAll(), kRigBuilds);
  for (const QString& member : {
           QStringLiteral("method Install"),
           QStringLiteral("method Build"),
           QStringLiteral("method SkipReview"),
           QStringLiteral("method sendLogLine"),
       }) {
    EXPECT_FALSE(recorded.contains(member)) << member.toStdString();
  }
  for (const QString& method : {
           QStringLiteral("SkipReview"),
           QStringLiteral("sendLogLine"),
           QStringLiteral("protocolVersion"),
           QStringLiteral("Install"),
       }) {
    const QDBusMessage reply = call(kRigBuilds, method, {});
    EXPECT_EQ(reply.type(), QDBusMessage::ErrorMessage) << method.toStdString();
    EXPECT_EQ(reply.errorName(), QStringLiteral("org.freedesktop.DBus.Error.UnknownMethod")) << method.toStdString();
  }
}

using BuildsAdaptorTest = PackagedBuildsDbusTest;

TEST_F(BuildsAdaptorTest, DelayedReplyIsSentFromTheCompletion) {
  engine_.recipe("tool");
  stallClones();
  buildService();
  QDBusPendingCall pending =
      callAsync(kRigBuilds, QStringLiteral("Plan"), {QStringLiteral("tool"), QStringLiteral("install")});
  ASSERT_TRUE(QTest::qWaitFor([&] { return clone_started_.load(); }, kRigWaitMs));
  QTest::qWait(200);
  EXPECT_FALSE(pending.isFinished());  // no reply until the engine completes
  release_clone_ = true;
  ASSERT_TRUE(QTest::qWaitFor([&] { return pending.isFinished(); }, 25'000));
  const auto data = builds_wire::planFromArguments(pending.reply().arguments());
  ASSERT_TRUE(data.has_value());
  EXPECT_TRUE(data->result.ok()) << data->result.text;
  EXPECT_EQ(data->summary.state, BuildState::Reviewing);
}

// T-036, REQ-F-003.
TEST_F(PackagedBuildsDbusTest, AUrlInsteadOfANameIsRefusedWithZeroClones) {
  buildService();
  const auto planned = plan(QStringLiteral("https://example.invalid/evil.git"));
  EXPECT_EQ(planned.result.reason, BuildReason::InvalidName);
  EXPECT_TRUE(planned.summary.id.empty());
  EXPECT_EQ(engine_.processes->runsWith("clone"), 0U);
  EXPECT_TRUE(engine_.aur.requests.empty());
  EXPECT_TRUE(list().empty());
  // A malformed argument (not a name) is the only D-Bus error.
  const QDBusMessage bad = call(kRigBuilds, QStringLiteral("Plan"), {QStringLiteral("tool"), QStringLiteral("x")});
  EXPECT_EQ(bad.errorName(), QStringLiteral("org.holonight.Packages1.Error.InvalidArgument"));
}

// REQ-F-033.
TEST_F(PackagedBuildsDbusTest, ASecondBuildIsRefusedAndTheFirstIsUnchanged) {
  engine_.recipe("tool");
  engine_.recipe("other");
  buildService();
  const auto first = plan(QStringLiteral("tool"));
  ASSERT_TRUE(first.result.ok()) << first.result.text;
  const auto second = plan(QStringLiteral("other"));
  EXPECT_EQ(second.result.reason, BuildReason::Busy);
  EXPECT_TRUE(second.summary.id.empty());
  const auto builds = list();
  ASSERT_EQ(builds.size(), 1U);
  EXPECT_EQ(builds.front().id, first.summary.id);
  EXPECT_EQ(builds.front().state, BuildState::Reviewing);
}

TEST_F(PackagedBuildsDbusTest, AWaitingArtifactBlocksOnlyItsOwnPkgbase) {
  engine_.recipe("foo");
  engine_.recipe("bar");
  BuildRecord waiting;
  waiting.id = buildIdOf(50);
  waiting.pkgbase = "foo";
  waiting.pkgname = "foo";
  waiting.state = BuildState::Ready;
  waiting.ended_at = 1;
  engine_.keepWithArtifact(waiting);
  buildService();
  EXPECT_EQ(plan(QStringLiteral("foo")).result.reason, BuildReason::ArtifactWaiting);
  EXPECT_TRUE(plan(QStringLiteral("bar")).result.ok());
}

// REQ-F-062.
TEST_F(PackagedBuildsDbusTest, ListAnswersWithinASecondDuringAStalledClone) {
  engine_.recipe("tool");
  stallClones();
  buildService();
  QDBusPendingCall pending =
      callAsync(kRigBuilds, QStringLiteral("Plan"), {QStringLiteral("tool"), QStringLiteral("install")});
  ASSERT_TRUE(QTest::qWaitFor([&] { return clone_started_.load(); }, kRigWaitMs));
  int elapsed = 0;
  const auto builds = list(&elapsed);
  EXPECT_LT(elapsed, 1000);
  ASSERT_EQ(builds.size(), 1U);
  EXPECT_EQ(builds.front().state, BuildState::Planning);
  // A cancel during the clone ends it at once.
  EXPECT_TRUE(result(QStringLiteral("Cancel"), {QString::fromStdString(builds.front().id)}).ok());
  EXPECT_GE(engine_.processes->interrupts, 1);
  release_clone_ = true;
  ASSERT_TRUE(QTest::qWaitFor([&] { return pending.isFinished(); }, 25'000));
  EXPECT_EQ(summary(builds.front().id)->state, BuildState::Cancelled);
}

// T-037, REQ-F-048.
TEST_F(PackagedBuildsDbusTest, DiscardDeletesFileAndRecordAndKeepsTheLog) {
  buildService();
  const std::string build = readyBuild("tool");
  const auto artifact_dir = engine_.cache / "artifacts" / build;
  ASSERT_TRUE(std::filesystem::exists(artifact_dir));
  EXPECT_TRUE(result(QStringLiteral("Discard"), {QString::fromStdString(build)}).ok());
  EXPECT_FALSE(std::filesystem::exists(artifact_dir));  // the files and artifact.json
  const auto kept = summary(build);
  ASSERT_TRUE(kept.has_value());
  EXPECT_EQ(kept->state, BuildState::Cancelled);
  EXPECT_EQ(kept->reason, BuildReason::Discarded);
  EXPECT_TRUE(std::filesystem::exists(engine_.store->logPath(build)));
  EXPECT_EQ(result(QStringLiteral("Discard"), {QString::fromStdString(build)}).reason, BuildReason::WrongState);
}

// REQ-F-025, REQ-F-059.
TEST_F(PackagedBuildsDbusTest, BeginInstallReturnsDescriptorsAndNoPath) {
  buildService();
  const std::string build = readyBuild("tool");
  const QDBusMessage reply = call(kRigBuilds, QStringLiteral("BeginInstall"),
                                  {QString::fromStdString(build), QStringList{QStringLiteral("tool")}});
  ASSERT_EQ(reply.type(), QDBusMessage::ReplyMessage) << reply.errorMessage().toStdString();
  const auto data = builds_wire::beginInstallFromArguments(reply.arguments());
  ASSERT_TRUE(data.has_value()) << data.error();
  ASSERT_TRUE(data->result.ok()) << data->result.text;
  ASSERT_EQ(data->files.size(), 1U);
  const auto& file = data->files.front();
  EXPECT_EQ(file.pkgname, "tool");
  EXPECT_EQ(file.sha256, BuildEngineRig::sha256("package tool 1.0-1"));
  for (const std::string& text : {file.pkgname, file.pkgbase, file.version, file.arch, file.sha256}) {
    EXPECT_EQ(text.find('/'), std::string::npos) << text;  // no path crosses the bus
  }
  ASSERT_TRUE(file.descriptor.isValid());
  std::string content(64, '\0');
  const auto read = ::pread(file.descriptor.fileDescriptor(), content.data(), content.size(), 0);
  ASSERT_GT(read, 0);
  content.resize(static_cast<std::size_t>(read));
  EXPECT_EQ(content, "package tool 1.0-1");
  EXPECT_EQ(summary(build)->state, BuildState::Installing);
  // Installing: GetArtifacts still answers; a discard is refused.
  EXPECT_EQ(result(QStringLiteral("Discard"), {QString::fromStdString(build)}).reason, BuildReason::WrongState);
  EXPECT_TRUE(
      result(QStringLiteral("EndInstall"), {QString::fromStdString(build), QStringLiteral("not_authorized")}).ok());
  EXPECT_EQ(summary(build)->state, BuildState::Ready);
  const QDBusMessage again = call(kRigBuilds, QStringLiteral("BeginInstall"),
                                  {QString::fromStdString(build), QStringList{QStringLiteral("tool")}});
  ASSERT_TRUE(builds_wire::beginInstallFromArguments(again.arguments()).value().result.ok());
  EXPECT_TRUE(result(QStringLiteral("EndInstall"), {QString::fromStdString(build), QStringLiteral("installed")}).ok());
  EXPECT_EQ(summary(build)->state, BuildState::Installed);
  EXPECT_FALSE(std::filesystem::exists(engine_.cache / "artifacts" / build));
}

TEST_F(PackagedBuildsDbusTest, OnlyTheHandoffOwnerCanEndInstallAndDisconnectKeepsTheArtifact) {
  buildService();
  const auto build = readyBuild("tool");
  const auto build_id = QString::fromStdString(build);
  const auto callAs = [&](const QDBusConnection& bus, const QString& member, const QVariantList& args) {
    auto message = QDBusMessage::createMethodCall(kRigService, kRigPath, kRigBuilds, member);
    message.setArguments(args);
    QDBusPendingCallWatcher pending(bus.asyncCall(message));
    EXPECT_TRUE(QTest::qWaitFor([&] { return pending.isFinished(); }, kRigWaitMs));
    return pending.reply();
  };
  const QString ownerName = QStringLiteral("install-owner");
  {
    const auto owner = QDBusConnection::connectToBus(bus_.address(), ownerName);
    const auto begun = callAs(owner, QStringLiteral("BeginInstall"), {build_id, QStringList{QStringLiteral("tool")}});
    const auto data = builds_wire::beginInstallFromArguments(begun.arguments());
    ASSERT_TRUE(data && data->result.ok());
    EXPECT_EQ(result(QStringLiteral("EndInstall"), {build_id, QStringLiteral("installed")}).reason,
              BuildReason::WrongState);
    EXPECT_EQ(summary(build)->state, BuildState::Installing);
    QDBusConnection::disconnectFromBus(ownerName);
  }
  ASSERT_TRUE(waitForState(build, BuildState::Ready));
  EXPECT_EQ(summary(build)->reason, BuildReason::InstallOutcomeUnknown);
  EXPECT_TRUE(engine_.artifacts->load(build));
}

TEST_F(PackagedBuildsDbusTest, ANameRaceLoserLeavesRecordsUntouched) {
  buildService();
  BuildRecord unfinished;
  unfinished.id = buildIdOf(99);
  unfinished.pkgbase = "tool";
  unfinished.pkgname = "tool";
  unfinished.state = BuildState::Installing;
  engine_.keepWithArtifact(unfinished);

  const QString rivalName = QStringLiteral("build-race-loser");
  auto rivalBus = QDBusConnection::connectToBus(bus_.address(), rivalName);
  {
    UpdateStatusService rival(monitor_.get());
    BuildsInterface rivalBuilds(
        &rival, [&] { return rival.connection(); }, std::make_unique<BuildHost>(engine_.options()));
    EXPECT_FALSE(rival.registerOn(rivalBus));
    EXPECT_EQ(engine_.store->loadBuild(unfinished.id)->state, BuildState::Installing);
  }
  QDBusConnection::disconnectFromBus(rivalName);
}

TEST_F(PackagedBuildsDbusTest, UnavailableSystemdDoesNotConfirmAnInactiveUnit) {
  const DBusUserUnitManager::Timeouts timeouts{
      .stop = std::chrono::milliseconds(0),
      .kill = std::chrono::milliseconds(0),
      .poll = std::chrono::milliseconds(0),
  };
  DBusUserUnitManager units(service_connection_, timeouts);
  EXPECT_TRUE(units.exists("holonight-build-fixture"));
  EXPECT_FALSE(units.stop("holonight-build-fixture"));
}

TEST_F(PackagedBuildsDbusTest, ReviewPlanReturnsThePinnedPlan) {
  engine_.recipe("tool");
  buildService();
  const auto planned = plan(QStringLiteral("tool"));
  ASSERT_TRUE(planned.result.ok());
  const auto response = call(kRigBuilds, QStringLiteral("GetReviewPlan"), {QString::fromStdString(planned.summary.id)});
  const auto review = builds_wire::planFromArguments(response.arguments());
  ASSERT_TRUE(review);
  EXPECT_EQ(*review, planned);
}

// T-038, REQ-F-035.
TEST_F(PackagedBuildsDbusTest, OneSignalPerDeliveredLine) {
  engine_.recipe("tool");
  engine_.builds("tool");
  engine_.unit_chunks = {"one\ntwo\n", "three\n"};
  buildService();
  BuildsSignalRecorder lines;
  BuildsSignalRecorder states;
  connectSignal(QStringLiteral("LogLine"), &lines);
  connectSignal(QStringLiteral("StateChanged"), &states);
  const std::string build = planApproved("tool");
  EXPECT_TRUE(attach(build, 0).result.ok());
  EXPECT_TRUE(result(QStringLiteral("Start"), {QString::fromStdString(build)}).ok());
  ASSERT_TRUE(waitForState(build, BuildState::Ready));
  ASSERT_TRUE(QTest::qWaitFor([&] { return lines.messages.size() >= 3; }, kRigWaitMs));
  QTest::qWait(50);
  std::vector<std::string> received;
  received.reserve(lines.messages.size());
  for (const QDBusMessage& message : lines.messages) {
    const auto line = builds_wire::logLineFromArguments(message.arguments());
    ASSERT_TRUE(line.has_value());
    EXPECT_EQ(line->build, build);
    received.push_back(std::to_string(line->line.sequence) + " " + line->line.text);
  }
  EXPECT_THAT(received, ElementsAre("1 one", "2 two", "3 three"));
  std::vector<BuildState> changes;
  changes.reserve(states.messages.size());
  for (const QDBusMessage& message : states.messages) {
    changes.push_back(builds_wire::stateChangedFromArguments(message.arguments()).value().state);
  }
  EXPECT_THAT(changes,
              ElementsAre(BuildState::Planning, BuildState::Reviewing, BuildState::Building, BuildState::Ready));
}

TEST_F(PackagedBuildsDbusTest, AttachAfterFiftyLinesGetsThemInOrder) {
  engine_.recipe("tool");
  std::string chunk;
  for (int line = 1; line <= 50; ++line) {
    chunk += "line " + std::to_string(line) + "\n";
  }
  engine_.unit_chunks = {chunk};
  engine_.unit_stall = true;
  buildService();
  const std::string build = planApproved("tool");
  EXPECT_TRUE(result(QStringLiteral("Start"), {QString::fromStdString(build)}).ok());
  builds_wire::AttachData data;
  ASSERT_TRUE(QTest::qWaitFor(
      [&] {
        data = attach(build, 0);
        return data.next_seq == 50;
      },
      kRigWaitMs));
  EXPECT_TRUE(data.live);
  EXPECT_EQ(data.dropped, 0U);
  ASSERT_EQ(data.lines.size(), 50U);
  for (std::size_t index = 0; index < data.lines.size(); ++index) {
    EXPECT_EQ(data.lines[index].sequence, index + 1);
    EXPECT_EQ(data.lines[index].text, "line " + std::to_string(index + 1));
  }
  const auto tail = attach(build, 45);
  EXPECT_EQ(tail.lines.size(), 5U);
  EXPECT_TRUE(result(QStringLiteral("Cancel"), {QString::fromStdString(build)}).ok());
  // An ended build answers from its kept log.
  const auto ended = attach(build, 48);
  EXPECT_FALSE(ended.live);
  ASSERT_EQ(ended.lines.size(), 2U);
  EXPECT_EQ(ended.lines.back().sequence, 50U);
  EXPECT_EQ(ended.lines.back().text, "line 50");
}

// REQ-F-037.
TEST_F(PackagedBuildsDbusTest, ADisconnectKeepsTheBuildAndStoresTheArtifact) {
  engine_.recipe("tool");
  engine_.builds("tool");
  engine_.unit_chunks = {"compiling\n"};
  buildService();
  const std::string build = planApproved("tool");
  {
    QDBusConnection viewer = QDBusConnection::connectToBus(bus_.address(), QStringLiteral("builds-viewer"));
    ASSERT_TRUE(viewer.isConnected());
    EXPECT_TRUE(attach(build, 0, &viewer).result.ok());
    ASSERT_EQ(builds_->service()->attachedClients().size(), 1U);
  }
  QDBusConnection::disconnectFromBus(QStringLiteral("builds-viewer"));
  ASSERT_TRUE(QTest::qWaitFor([&] { return builds_->service()->attachedClients().empty(); }, kRigWaitMs));
  EXPECT_TRUE(result(QStringLiteral("Start"), {QString::fromStdString(build)}).ok());
  ASSERT_TRUE(waitForState(build, BuildState::Ready));
  EXPECT_TRUE(std::filesystem::exists(engine_.cache / "artifacts" / build));
}

// REQ-F-038, G-B10.
TEST_F(PackagedBuildsDbusTest, AGapIsRefilledByAttachAfterSeq) {
  engine_.recipe("tool");
  engine_.unit_chunks = {"a\nb\nc\nd\ne\n"};
  engine_.unit_stall = true;
  buildService(true, LogTokenBucket(0.0, 2.0));  // two signals, then none
  BuildsSignalRecorder lines;
  connectSignal(QStringLiteral("LogLine"), &lines);
  const std::string build = planApproved("tool");
  EXPECT_TRUE(attach(build, 0).result.ok());
  EXPECT_TRUE(result(QStringLiteral("Start"), {QString::fromStdString(build)}).ok());
  ASSERT_TRUE(QTest::qWaitFor([&] { return attach(build, 0).next_seq == 5; }, kRigWaitMs));
  QTest::qWait(50);
  ASSERT_EQ(lines.messages.size(), 2U);
  const auto last = builds_wire::logLineFromArguments(lines.messages.back().arguments()).value();
  EXPECT_EQ(last.line.sequence, 2U);
  const auto refill = attach(build, last.line.sequence);
  std::vector<std::string> texts;
  texts.reserve(refill.lines.size());
  for (const auto& line : refill.lines) {
    texts.push_back(line.text);
  }
  EXPECT_THAT(texts, ElementsAre("c", "d", "e"));
  EXPECT_EQ(refill.dropped, 0U);
  EXPECT_TRUE(result(QStringLiteral("Cancel"), {QString::fromStdString(build)}).ok());
}

// T-040, REQ-F-060: a ready artifact and the build workflow leave the update count alone.
TEST_F(PackagedBuildsDbusTest, CountAndTheUpgradeIgnoreAReadyArtifactAndAnAurUpdate) {
  engine_.installed->install("tool", "0.9-1");  // an installed foreign package with an AUR update
  buildService();
  const std::string build = readyBuild("tool", QStringLiteral("update"));
  EXPECT_EQ(property(kRigUpdates, QStringLiteral("Count")).toUInt(), 7U);
  const QDBusMessage artifacts = call(kRigBuilds, QStringLiteral("GetArtifacts"), {QString::fromStdString(build)});
  const auto outputs = builds_wire::artifactsFromArguments(artifacts.arguments());
  ASSERT_TRUE(outputs.has_value());
  ASSERT_EQ(outputs->outputs.size(), 1U);
  EXPECT_EQ(monitor_->status().updateCount, 7);
}

// REQ-C-001: the build workflow writes approvals, build records, logs and artifacts, and nothing else.
TEST_F(PackagedBuildsDbusTest, AFullRunInATempHomeCreatesOnlyTheFourKindsOfEntries) {
  buildService();
  (void)readyBuild("tool");
  std::set<std::string> kinds;
  for (const auto& top : {engine_.state, engine_.cache}) {
    for (const auto& entry : std::filesystem::directory_iterator(top)) {
      kinds.insert(std::filesystem::relative(entry.path(), engine_.root).string());
    }
  }
  EXPECT_THAT(kinds, ElementsAre("cache/holonight-packages/artifacts", "cache/holonight-packages/builds",
                                 "state/holonight-packages/approvals", "state/holonight-packages/builds",
                                 "state/holonight-packages/logs"));
  EXPECT_TRUE(std::filesystem::is_empty(engine_.cache / "builds"));  // the work directory is gone
}

// REQ-F-046 through BuildHost::recover.
TEST_F(PackagedBuildsDbusTest, ARestartFailsABuildingRecordThroughTheHost) {
  BuildRecord building;
  building.id = buildIdOf(9);
  building.pkgbase = "tool";
  building.pkgname = "tool";
  building.kind = BuildKind::Install;
  building.state = BuildState::Building;
  building.unit = "holonight-build-" + building.id;
  ASSERT_TRUE(engine_.store->saveBuild(building).has_value());
  engine_.units->running.insert(building.unit);
  buildService();
  const auto kept = summary(building.id);
  ASSERT_TRUE(kept.has_value());
  EXPECT_EQ(kept->state, BuildState::Failed);
  EXPECT_EQ(kept->reason, BuildReason::ServiceRestarted);
  EXPECT_THAT(engine_.units->stops, ElementsAre(building.unit));
}

// Without a cache or state directory every method answers build_unavailable.
TEST_F(PackagedBuildsDbusTest, WithoutAHostEveryCallIsUnavailable) {
  buildService(false);
  EXPECT_EQ(plan(QStringLiteral("tool")).result.reason, BuildReason::BuildUnavailable);
  EXPECT_EQ(result(QStringLiteral("Start"), {QString::fromStdString(buildIdOf(1))}).reason,
            BuildReason::BuildUnavailable);
  EXPECT_TRUE(list().empty());
  EXPECT_EQ(attach(buildIdOf(1), 0).result.reason, BuildReason::BuildUnavailable);
}

}  // namespace
}  // namespace holonight_packages_testing
