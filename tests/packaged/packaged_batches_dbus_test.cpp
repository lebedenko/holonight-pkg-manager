// aur-bulk-update T-028..T-034 (DESIGN 5.1, 5.3): the Batches interface of holonight-packaged over a private bus, with
// the batch engine on the "build" thread against the engine rig. No call here asks the bus to start a service.
#include "packaged_batches_rig.h"

#include <QElapsedTimer>
#include <QFile>

#include <gmock/gmock.h>

namespace holonight_packages_testing {
namespace {

using holonight_packages_domain::BatchState;
using holonight_packages_domain::BatchSummary;
using holonight_packages_domain::BuildReason;
using holonight_packages_domain::BuildState;
using holonight_packages_domain::MemberState;
using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::IsEmpty;

const QString kInvalidArgument = QStringLiteral("org.holonight.Packages1.Error.InvalidArgument");

QString interfaceElement(const QByteArray& xml) {
  const QString text = QString::fromUtf8(xml);
  const auto begin = text.indexOf(u"<interface");
  const auto end = text.indexOf(u"</interface>");
  return begin < 0 || end < 0 ? QString() : text.mid(begin, end + qsizetype{12} - begin);
}

std::size_t filesUnder(const std::filesystem::path& directory) {
  std::size_t count = 0;
  std::error_code error;
  for (auto it = std::filesystem::recursive_directory_iterator(directory, error);
       !error && it != std::filesystem::recursive_directory_iterator(); it.increment(error)) {
    count += it->is_regular_file() ? 1 : 0;
  }
  return count;
}

QString qs(const std::string& text) { return QString::fromStdString(text); }

// T-028, REQ-C-004, REQ-C-005.
TEST_F(PackagedBatchesDbusTest, TheIntrospectionEqualsTheRecordedFile) {
  batchService();
  QFile contract(QStringLiteral(HOLONIGHT_PACKAGED_BATCHES_DBUS_XML));
  ASSERT_TRUE(contract.open(QIODevice::ReadOnly));
  const QByteArray recorded = contract.readAll();
  const QDBusMessage reply = call(QStringLiteral("org.freedesktop.DBus.Introspectable"), QStringLiteral("Introspect"));
  ASSERT_EQ(reply.type(), QDBusMessage::ReplyMessage);
  const QString introspection = reply.arguments().first().toString();
  const QString element = interfaceElement(recorded);
  ASSERT_FALSE(element.isEmpty());
  EXPECT_TRUE(introspection.contains(element));
  EXPECT_EQ(typedMembersOf(introspection.toUtf8(), kRigBatches), typedMembersOf(recorded, kRigBatches));
  EXPECT_EQ(property(kRigBatches, QStringLiteral("ProtocolVersion")).toUInt(), 1U);
  // The Builds interface and its version are unchanged.
  EXPECT_EQ(property(kRigBuilds, QStringLiteral("ProtocolVersion")).toUInt(), 1U);
}

TEST_F(PackagedBatchesDbusTest, NoMemberOutsideTheRecordExists) {
  batchService();
  for (const QString& method : {
           QStringLiteral("Install"),
           QStringLiteral("Resume"),
           QStringLiteral("sendBatchChanged"),
           QStringLiteral("protocolVersion"),
       }) {
    const QDBusMessage reply = call(kRigBatches, method, {});
    EXPECT_EQ(reply.errorName(), QStringLiteral("org.freedesktop.DBus.Error.UnknownMethod")) << method.toStdString();
  }
}

// T-029, REQ-F-002, REQ-F-005, REQ-F-006, REQ-F-007, REQ-F-045.
TEST_F(PackagedBatchesDbusTest, ADevelopmentPackageIsNotACandidate) {
  member("tool");
  member("suite", {}, {"suite", "suite-extra"}, {"suite", "suite-extra"});
  developmentPackage("tool-git");
  batchService();
  const auto rows = candidates();
  ASSERT_EQ(rows.size(), 2U);
  EXPECT_EQ(rows[0].candidate.pkgbase, "suite");
  EXPECT_THAT(rows[0].candidate.pkgnames, ElementsAre("suite", "suite-extra"));
  EXPECT_EQ(rows[0].candidate.installed_version, "0.9-1");
  EXPECT_EQ(rows[0].candidate.aur_version, "1.0-1");
  EXPECT_EQ(rows[1].candidate.pkgbase, "tool");
  EXPECT_EQ(begin({QStringLiteral("tool-git")}).result.reason, BuildReason::NotCandidate);
}

TEST_F(PackagedBatchesDbusTest, ANonCandidateIsRefused) {
  member("tool");
  batchService();
  const auto refused = begin({QStringLiteral("tool"), QStringLiteral("unknown")});
  EXPECT_EQ(refused.result.reason, BuildReason::NotCandidate);
  EXPECT_TRUE(refused.batch.empty());
  EXPECT_EQ(engine_.processes->runsWith("clone"), 0U);
  EXPECT_TRUE(batchList().empty());
  // A malformed name is the only D-Bus error.
  const QDBusMessage bad = call(kRigBatches, QStringLiteral("Begin"), {QStringList{QStringLiteral("../x")}});
  EXPECT_EQ(bad.errorName(), kInvalidArgument);
}

TEST_F(PackagedBatchesDbusTest, AWaitingArtifactDisablesItsRowAndIsNotBuilt) {
  member("tool");
  member("other");
  holonight_packages_domain::BuildRecord waiting;
  waiting.id = buildIdOf(50);
  waiting.pkgbase = "tool";
  waiting.pkgname = "tool";
  waiting.state = BuildState::Ready;
  engine_.keepWithArtifact(waiting);
  batchService();
  const auto rows = candidates();
  ASSERT_EQ(rows.size(), 2U);
  EXPECT_EQ(rows[0].candidate.pkgbase, "other");
  EXPECT_FALSE(rows[0].candidate.disabled);
  EXPECT_EQ(rows[1].candidate.pkgbase, "tool");
  EXPECT_TRUE(rows[1].candidate.disabled);
  EXPECT_EQ(rows[1].candidate.reason, BuildReason::ArtifactWaiting);
  EXPECT_FALSE(rows[1].reason_text.empty());
  EXPECT_EQ(begin({QStringLiteral("tool")}).result.reason, BuildReason::NotCandidate);
}

TEST_F(PackagedBatchesDbusTest, ABatchOfSeventeenFilesIsTooLarge) {
  std::vector<std::string> outputs;
  outputs.reserve(17);
  for (int index = 0; index < 17; ++index) {
    outputs.push_back("split" + std::to_string(index));
  }
  member("split", {}, outputs, outputs);
  batchService();
  EXPECT_EQ(begin({QStringLiteral("split")}).result.reason, BuildReason::BatchTooLarge);
  EXPECT_TRUE(batchList().empty());
  EXPECT_FALSE(std::filesystem::exists(engine_.state / "batches") &&
               !std::filesystem::is_empty(engine_.state / "batches"));
}

// T-030, REQ-F-031.
TEST_F(PackagedBatchesDbusTest, ASingleBuildDuringABatchIsRefused) {
  member("tool");
  engine_.recipe("single");
  batchService();
  const std::string batch = planned({QStringLiteral("tool")});
  const auto refused = plan(QStringLiteral("single"));
  EXPECT_EQ(refused.result.reason, BuildReason::BatchRunning);
  EXPECT_EQ(refused.result.text, "a batch update is running");
  EXPECT_EQ(get(batch).state, BatchState::Reviewing);
}

TEST_F(PackagedBatchesDbusTest, ABatchDuringASingleBuildIsRefused) {
  member("tool");
  engine_.recipe("single");
  batchService();
  ASSERT_TRUE(plan(QStringLiteral("single")).result.ok());
  const auto refused = begin({QStringLiteral("tool")});
  EXPECT_EQ(refused.result.reason, BuildReason::Busy);
  EXPECT_EQ(refused.result.text, "Another build is running");
  EXPECT_TRUE(batchList().empty());
}

TEST_F(PackagedBatchesDbusTest, TheBuildOfAnOpenBatchAnswersBatchMemberAndIsNotListed) {
  member("tool");
  batchService();
  const std::string batch = planned({QStringLiteral("tool")});
  const QString build = qs(memberOf(batch, "tool").build);
  ASSERT_FALSE(build.isEmpty());
  EXPECT_EQ(result(QStringLiteral("Approve"), {build, commitOf(batch, "tool")}).reason, BuildReason::BatchMember);
  EXPECT_EQ(result(QStringLiteral("Start"), {build}).reason, BuildReason::BatchMember);
  EXPECT_EQ(result(QStringLiteral("Cancel"), {build}).reason, BuildReason::BatchMember);
  EXPECT_EQ(result(QStringLiteral("EndInstall"), {build, QStringLiteral("installed")}).reason,
            BuildReason::BatchMember);
  EXPECT_EQ(result(QStringLiteral("Discard"), {build}).reason, BuildReason::BatchMember);
  const QDBusMessage install = call(kRigBuilds, QStringLiteral("BeginInstall"), {build, QStringList{"tool"}});
  EXPECT_EQ(builds_wire::beginInstallFromArguments(install.arguments())->result.reason, BuildReason::BatchMember);
  EXPECT_TRUE(list().empty());
  // The read-only review methods still answer for the member (F-8).
  const QDBusMessage files = call(kRigBuilds, QStringLiteral("GetReviewFiles"), {build});
  EXPECT_TRUE(builds_wire::reviewFilesFromArguments(files.arguments())->result.ok());
  EXPECT_EQ(memberOf(batch, "tool").state, MemberState::Pending);
}

// T-031, REQ-F-017 to REQ-F-021.
TEST_F(PackagedBatchesDbusTest, ApproveWritesTheFileBeforeTheSecondReview) {
  member("one");
  member("two");
  batchService();
  const std::string batch = planned({QStringLiteral("one"), QStringLiteral("two")});
  ASSERT_TRUE(decide(batch, "one", QStringLiteral("approve")).ok());
  EXPECT_EQ(filesUnder(engine_.state / "approvals"), 1U);  // written before the reply
  EXPECT_EQ(memberOf(batch, "one").state, MemberState::Approved);
  EXPECT_EQ(memberOf(batch, "two").state, MemberState::Pending);
}

TEST_F(PackagedBatchesDbusTest, DropWritesNoApprovalAndLeavesOneMember) {
  member("one");
  member("two");
  batchService();
  const std::string batch = planned({QStringLiteral("one"), QStringLiteral("two")});
  ASSERT_TRUE(decide(batch, "one", QStringLiteral("drop")).ok());
  ASSERT_TRUE(decide(batch, "two", QStringLiteral("approve")).ok());
  EXPECT_EQ(filesUnder(engine_.state / "approvals"), 1U);
  ASSERT_TRUE(continueReview(batch).result.ok());
  ASSERT_TRUE(waitWhileBatch(batch, BatchState::Building));
  EXPECT_THAT(engine_.unit_bases, ElementsAre("two"));
  EXPECT_EQ(memberOf(batch, "one").state, MemberState::Dropped);
  // A malformed decision or a commit with a drop is the D-Bus error.
  EXPECT_EQ(call(kRigBatches, QStringLiteral("Decide"),
                 {qs(batch), QStringLiteral("one"), QStringLiteral("maybe"), QString()})
                .errorName(),
            kInvalidArgument);
  EXPECT_EQ(call(kRigBatches, QStringLiteral("Decide"),
                 {qs(batch), QStringLiteral("one"), QStringLiteral("drop"), QString(40, u'a')})
                .errorName(),
            kInvalidArgument);
}

TEST_F(PackagedBatchesDbusTest, DropAfterApproveKeepsTheApprovalFile) {
  member("one");
  batchService();
  const std::string batch = planned({QStringLiteral("one")});
  ASSERT_TRUE(decide(batch, "one", QStringLiteral("approve")).ok());
  ASSERT_TRUE(decide(batch, "one", QStringLiteral("drop")).ok());
  EXPECT_EQ(filesUnder(engine_.state / "approvals"), 1U);
  EXPECT_EQ(memberOf(batch, "one").state, MemberState::Dropped);
}

TEST_F(PackagedBatchesDbusTest, ContinueStartsPlanAForApprovedMembersOnly) {
  engine_.oracle->sync["libfoo"] = {.package = "libfoo", .repository = "extra"};
  engine_.oracle->sync["libbar"] = {.package = "libbar", .repository = "extra"};
  member("one", {"makedepends = libfoo"});
  member("two", {"makedepends = libbar"});
  member("three", {"depends = libfoo"});
  batchService();
  const std::string batch = planned({QStringLiteral("one"), QStringLiteral("two"), QStringLiteral("three")});
  ASSERT_TRUE(decide(batch, "one", QStringLiteral("approve")).ok());
  ASSERT_TRUE(decide(batch, "two", QStringLiteral("drop")).ok());
  EXPECT_EQ(continueReview(batch).result.reason, BuildReason::UndecidedMembers);
  ASSERT_TRUE(decide(batch, "three", QStringLiteral("approve")).ok());
  const auto reply = continueReview(batch);
  ASSERT_TRUE(reply.result.ok());
  ASSERT_EQ(reply.missing.size(), 1U);
  EXPECT_EQ(reply.missing[0].name, "libfoo");
  EXPECT_THAT(reply.missing[0].members, ElementsAre("one", "three"));
  EXPECT_EQ(get(batch).state, BatchState::AwaitingDependencies);
  // Plan (a) has not run: StartBuilds refuses and names the package.
  const auto early = batchResult(QStringLiteral("StartBuilds"), {qs(batch)});
  EXPECT_EQ(early.reason, BuildReason::DependenciesMissing);
  engine_.oracle->installed["libfoo"] = {.package = "libfoo", .repository = {}};
  engine_.installed->install("libfoo", "1-1", true);
  ASSERT_TRUE(batchResult(QStringLiteral("StartBuilds"), {qs(batch)}).ok());
  ASSERT_TRUE(waitWhileBatch(batch, BatchState::Building));
  EXPECT_THAT(get(batch).build_only, ElementsAre("libfoo"));
}

TEST_F(PackagedBatchesDbusTest, DroppingEveryMemberEndsTheBatchWithZeroHelperCalls) {
  member("one");
  member("two");
  batchService();
  const std::string batch = planned({QStringLiteral("one"), QStringLiteral("two")});
  ASSERT_TRUE(decide(batch, "one", QStringLiteral("drop")).ok());
  ASSERT_TRUE(decide(batch, "two", QStringLiteral("drop")).ok());
  const auto reply = continueReview(batch);
  EXPECT_TRUE(reply.result.ok());
  EXPECT_THAT(reply.missing, IsEmpty());
  const auto ended = get(batch);
  EXPECT_EQ(ended.state, BatchState::Ended);
  EXPECT_EQ(ended.reason, BuildReason::NoApprovedMembers);
  EXPECT_TRUE(engine_.processes->starts.empty());
}

TEST_F(PackagedBatchesDbusTest, TwoRefusedMembersEndTheBatchWithZeroHelperCallsAndUnitStarts) {
  member("one", {"depends = nowhere"});
  member("two");
  engine_.aur.records.erase("two");
  batchService();
  const std::string batch = planned({QStringLiteral("one"), QStringLiteral("two")});
  const auto ended = get(batch);
  EXPECT_EQ(ended.state, BatchState::Ended);
  EXPECT_EQ(ended.reason, BuildReason::NothingToDo);
  EXPECT_NE(memberOf(batch, "one").reason_text.find("nowhere"), std::string::npos);
  EXPECT_FALSE(ended.reason_text.empty());
  EXPECT_TRUE(engine_.processes->starts.empty());
}

TEST_F(PackagedBatchesDbusTest, TheRefusedMemberAndItsReasonAreInTheStatus) {
  member("bar");
  member("foo", {"depends = bar>=2"});
  batchService();
  const std::string batch = planned({QStringLiteral("bar"), QStringLiteral("foo")});
  const auto foo = memberOf(batch, "foo");
  EXPECT_EQ(foo.state, MemberState::Refused);
  EXPECT_EQ(foo.reason, BuildReason::BatchDependency);
  EXPECT_EQ(foo.reason_text, "needs bar >= 2, which this batch is updating; update bar first, then foo");
  EXPECT_EQ(memberOf(batch, "bar").state, MemberState::Pending);
}

// T-032, REQ-F-035.
TEST_F(PackagedBatchesDbusTest, TheSkippedMemberCarriesItsReason) {
  member("one");
  member("two");
  engine_.stalling = {"one"};
  batchService();
  const std::string batch = planned({QStringLiteral("one"), QStringLiteral("two")});
  approveAll(batch);
  ASSERT_TRUE(continueReview(batch).result.ok());
  ASSERT_TRUE(QTest::qWaitFor([&] { return get(batch).current == "one"; }, kRigWaitMs * 4));
  ASSERT_TRUE(QTest::qWaitFor([&] { return !engine_.unit_bases.empty(); }, kRigWaitMs * 4));
  ASSERT_TRUE(batchResult(QStringLiteral("Skip"), {qs(batch)}).ok());
  ASSERT_TRUE(waitWhileBatch(batch, BatchState::Building));
  const auto one = memberOf(batch, "one");
  EXPECT_EQ(one.state, MemberState::Skipped);
  EXPECT_EQ(one.reason, BuildReason::SkippedByUser);
  EXPECT_EQ(one.reason_text, "skipped by the user");
  EXPECT_EQ(memberOf(batch, "two").state, MemberState::Built);
}

// REQ-F-038.
TEST_F(PackagedBatchesDbusTest, OneBeginInstallReturnsThreeDescriptors) {
  member("one");
  member("two", {}, {"two", "two-extra"}, {"two", "two-extra"});
  batchService();
  const std::string batch = built({QStringLiteral("one"), QStringLiteral("two")});
  ASSERT_EQ(get(batch).state, BatchState::Built);
  const QDBusMessage reply =
      call(kRigBatches, QStringLiteral("BeginInstall"), {qs(batch), QStringList{QStringLiteral("one"), "two"}});
  ASSERT_EQ(reply.type(), QDBusMessage::ReplyMessage) << reply.errorMessage().toStdString();
  const auto data = builds_wire::beginInstallFromArguments(reply.arguments());
  ASSERT_TRUE(data.has_value());
  ASSERT_TRUE(data->result.ok()) << data->result.text;
  ASSERT_EQ(data->files.size(), 3U);
  for (const auto& file : data->files) {
    EXPECT_TRUE(file.descriptor.isValid());
    EXPECT_FALSE(file.sha256.empty());
    // No path: every text field is a name, a version, an architecture or a digest.
    for (const std::string& text : {file.pkgname, file.pkgbase, file.version, file.arch, file.sha256}) {
      EXPECT_FALSE(text.contains('/')) << text;
    }
  }
  EXPECT_EQ(get(batch).state, BatchState::Installing);
  ASSERT_TRUE(batchResult(QStringLiteral("EndInstall"), {qs(batch), QStringLiteral("installed")}).ok());
  EXPECT_EQ(get(batch).state, BatchState::Ended);
  EXPECT_EQ(get(batch).reason, BuildReason::Installed);
}

TEST_F(PackagedBatchesDbusTest, MoreThanSixteenFilesAtInstallAreTooLarge) {
  std::vector<std::string> big;
  big.reserve(10);
  for (int index = 0; index < 10; ++index) {
    big.push_back("big" + std::to_string(index));
  }
  std::vector<std::string> small;
  small.reserve(7);
  for (int index = 0; index < 7; ++index) {
    small.push_back("small" + std::to_string(index));
  }
  // big builds ten packages with nine installed; small builds seven: sixteen files at Begin.
  member("big", {}, big, std::vector<std::string>(big.begin(), big.end() - 1));
  member("small", {}, small, small);
  batchService();
  const std::string batch = built({QStringLiteral("big"), QStringLiteral("small")});
  ASSERT_EQ(get(batch).state, BatchState::Built);
  engine_.installed->install(big.back(), "0.9-1", false, "big");  // now seventeen
  const QDBusMessage reply =
      call(kRigBatches, QStringLiteral("BeginInstall"), {qs(batch), QStringList{QStringLiteral("big"), "small"}});
  EXPECT_EQ(builds_wire::beginInstallFromArguments(reply.arguments())->result.reason, BuildReason::BatchTooLarge);
  EXPECT_EQ(get(batch).state, BatchState::Built);
}

// REQ-F-042, REQ-F-043.
TEST_F(PackagedBatchesDbusTest, ADeniedInstallEndsTheBatchKeepsTheArtifactsAndOffersTheCleanup) {
  engine_.oracle->sync["cmake"] = {.package = "cmake", .repository = "extra"};
  member("one", {"makedepends = cmake"});
  batchService();
  const std::string batch = planned({QStringLiteral("one")});
  approveAll(batch);
  ASSERT_EQ(continueReview(batch).missing.size(), 1U);
  engine_.oracle->installed["cmake"] = {.package = "cmake", .repository = {}};
  engine_.installed->install("cmake", "1-1", true);
  ASSERT_TRUE(batchResult(QStringLiteral("StartBuilds"), {qs(batch)}).ok());
  ASSERT_TRUE(waitForBatch(batch, BatchState::Built));
  const QDBusMessage begun = call(kRigBatches, QStringLiteral("BeginInstall"), {qs(batch), QStringList{"one"}});
  ASSERT_TRUE(builds_wire::beginInstallFromArguments(begun.arguments())->result.ok());
  ASSERT_TRUE(batchResult(QStringLiteral("EndInstall"), {qs(batch), QStringLiteral("not_authorized")}).ok());
  EXPECT_EQ(get(batch).state, BatchState::Ended);
  const std::string build = memberOf(batch, "one").build;
  EXPECT_TRUE(engine_.artifacts->load(build).has_value());
  EXPECT_EQ(memberOf(batch, "one").state, MemberState::Built);
  // The ended batch is listed while it offers its cleanup; the single Builds list shows its ready build again.
  EXPECT_EQ(batchList().size(), 1U);
  ASSERT_TRUE(summary(build).has_value());
  EXPECT_EQ(summary(build)->state, BuildState::Ready);
  const QDBusMessage offered = call(kRigBatches, QStringLiteral("GetCleanup"), {qs(batch)});
  EXPECT_THAT(builds_wire::namesFromArguments(offered.arguments()).value_or(std::vector<std::string>{}),
              ElementsAre("cmake"));
  EXPECT_EQ(call(kRigBatches, QStringLiteral("DismissCleanup"), {qs(batch)}).type(), QDBusMessage::ReplyMessage);
  const QDBusMessage after = call(kRigBatches, QStringLiteral("GetCleanup"), {qs(batch)});
  EXPECT_THAT(builds_wire::namesFromArguments(after.arguments()).value_or(std::vector<std::string>{"x"}), IsEmpty());
  EXPECT_TRUE(batchList().empty());
  // A malformed outcome is the D-Bus error.
  EXPECT_EQ(call(kRigBatches, QStringLiteral("EndInstall"), {qs(batch), QStringLiteral("maybe")}).errorName(),
            kInvalidArgument);
}

// T-033, REQ-F-033, REQ-NF-005.
TEST_F(PackagedBatchesDbusTest, TheSignalArrivesWithinOneSecondOfAStateChange) {
  member("one");
  batchService();
  BuildsSignalRecorder recorder;
  ASSERT_TRUE(client_.connect(kRigService, kRigPath, kRigBatches, QStringLiteral("BatchChanged"), &recorder,
                              SLOT(onMessage(QDBusMessage))));
  const std::string batch = planned({QStringLiteral("one")});
  recorder.messages.clear();
  QElapsedTimer timer;
  timer.start();
  ASSERT_TRUE(decide(batch, "one", QStringLiteral("approve")).ok());
  const auto approved = [&] {
    return std::ranges::any_of(recorder.messages, [&](const QDBusMessage& message) {
      const auto changed = batches_wire::batchChangedFromArguments(message.arguments());
      return changed && changed->id == batch && changed->members.front().state == MemberState::Approved;
    });
  };
  ASSERT_TRUE(QTest::qWaitFor(approved, 1000));
  EXPECT_LT(timer.elapsed(), 1000);
}

TEST_F(PackagedBatchesDbusTest, ADisconnectKeepsTheBatchRunning) {
  member("one");
  member("two");
  batchService();
  std::string batch;
  {
    QDBusConnection other = QDBusConnection::connectToBus(bus_.address(), QStringLiteral("batches-other"));
    QDBusMessage message = QDBusMessage::createMethodCall(kRigService, kRigPath, kRigBatches, QStringLiteral("Begin"));
    message.setArguments({QStringList{QStringLiteral("one"), QStringLiteral("two")}});
    QDBusPendingCall pending = other.asyncCall(message, 25'000);
    QDBusPendingCallWatcher watcher(pending);
    ASSERT_TRUE(QTest::qWaitFor([&] { return watcher.isFinished(); }, 25'000));
    batch = batches_wire::beginFromArguments(pending.reply().arguments()).value_or(batches_wire::BeginData{}).batch;
    ASSERT_FALSE(batch.empty());
    QDBusMessage plan = QDBusMessage::createMethodCall(kRigService, kRigPath, kRigBatches, QStringLiteral("Plan"));
    plan.setArguments({qs(batch)});
    QDBusPendingCall planned = other.asyncCall(plan, 25'000);
    QDBusPendingCallWatcher planWatcher(planned);
    ASSERT_TRUE(QTest::qWaitFor([&] { return planWatcher.isFinished(); }, 25'000));
  }
  QDBusConnection::disconnectFromBus(QStringLiteral("batches-other"));
  ASSERT_TRUE(waitForBatch(batch, BatchState::Reviewing, 60000));
  EXPECT_EQ(memberOf(batch, "two").state, MemberState::Pending);
}

TEST_F(PackagedBatchesDbusTest, AReattachGetsMemberStatesAndBufferedLines) {
  member("one");
  member("two");
  engine_.stalling = {"two"};
  engine_.unit_chunks = {"==> Making package: two\n", "compiling\n"};
  batchService();
  const std::string batch = planned({QStringLiteral("one"), QStringLiteral("two")});
  approveAll(batch);
  ASSERT_TRUE(continueReview(batch).result.ok());
  ASSERT_TRUE(QTest::qWaitFor([&] { return get(batch).current == "two"; }, kRigWaitMs * 4));
  const std::string build = memberOf(batch, "two").build;
  ASSERT_TRUE(QTest::qWaitFor([&] { return attach(build, 0).lines.size() >= 2; }, kRigWaitMs * 4));
  const auto attached = attach(build, 0);
  EXPECT_TRUE(attached.live);
  EXPECT_EQ(attached.lines.front().text, "==> Making package: two");
  const auto reattached = get(batch);
  EXPECT_EQ(reattached.members[0].state, MemberState::Built);
  EXPECT_EQ(reattached.members[1].state, MemberState::Building);
  ASSERT_TRUE(batchResult(QStringLiteral("Cancel"), {qs(batch)}).ok());
  ASSERT_TRUE(waitWhileBatch(batch, BatchState::Building));
}

// REQ-NF-003.
TEST_F(PackagedBatchesDbusTest, EveryJournalLineHoldsTheBatchIdAndAReasonCode) {
  member("one", {"depends = nowhere"});
  member("two");
  batchService();
  const std::string batch = built({QStringLiteral("one"), QStringLiteral("two")});
  const auto lines = journal();
  ASSERT_FALSE(lines.empty());
  for (const std::string& line : lines) {
    EXPECT_TRUE(line.starts_with("batch " + batch + " ")) << line;
    EXPECT_TRUE(line.contains(" reason=")) << line;
    EXPECT_FALSE(line.contains("pkgver")) << line;
    EXPECT_FALSE(line.contains("package()")) << line;
  }
  EXPECT_THAT(
      lines, Contains("batch " + batch + " pkgbase=one state=refused outcome=refused reason=unsatisfied_dependencies"));
}

// T-034, REQ-F-037, REQ-C-005.
TEST_F(PackagedBatchesDbusTest, WithoutAHostEveryMethodAnswersBuildUnavailable) {
  batchService(false);
  const QString unknown = qs(buildIdOf(1));
  EXPECT_EQ(begin({QStringLiteral("tool")}).result.reason, BuildReason::BuildUnavailable);
  for (const auto& [method, args] : std::vector<std::pair<QString, QVariantList>>{
           {QStringLiteral("Plan"), {unknown}},
           {QStringLiteral("Decide"), {unknown, QStringLiteral("tool"), QStringLiteral("drop"), QString()}},
           {QStringLiteral("StartBuilds"), {unknown}},
           {QStringLiteral("End"), {unknown, QStringLiteral("toolchain_declined")}},
           {QStringLiteral("Skip"), {unknown}},
           {QStringLiteral("Cancel"), {unknown}},
           {QStringLiteral("EndInstall"), {unknown, QStringLiteral("failed")}},
           {QStringLiteral("Discard"), {unknown}},
       }) {
    EXPECT_EQ(batchResult(method, args).reason, BuildReason::BuildUnavailable) << method.toStdString();
  }
  EXPECT_EQ(continueReview(buildIdOf(1)).result.reason, BuildReason::BuildUnavailable);
  const QDBusMessage got = call(kRigBatches, QStringLiteral("Get"), {unknown});
  EXPECT_EQ(batches_wire::getFromArguments(got.arguments())->result.reason, BuildReason::BuildUnavailable);
  EXPECT_TRUE(candidates().empty());
  EXPECT_TRUE(batchList().empty());
}

TEST_F(PackagedBatchesDbusTest, ARecordedBatchEndsBeforeAnyRequestIsServed) {
  member("one");
  holonight_packages_domain::BatchRecord recorded;
  recorded.id = buildIdOf(77);
  recorded.state = BatchState::Reviewing;
  recorded.created_at = 1;
  recorded.members.push_back(holonight_packages_domain::BatchMember{
      .pkgbase = "one",
      .pkgnames = {"one"},
      .installed_version = "0.9-1",
      .new_version = "1.0-1",
      .build = {},
      .state = MemberState::Pending,
      .reason = BuildReason::None,
      .reason_arg = {},
      .reason_text = {},
  });
  ASSERT_TRUE(batch_store_->saveBatch(recorded).has_value());
  batchService();
  EXPECT_TRUE(batchList().empty());
  const auto ended = get(recorded.id);
  EXPECT_EQ(ended.state, BatchState::Ended);
  EXPECT_EQ(ended.reason, BuildReason::ServiceRestarted);
  EXPECT_EQ(ended.members.front().state, MemberState::Cancelled);
  EXPECT_TRUE(begin({QStringLiteral("one")}).result.ok());
}

TEST_F(PackagedBatchesDbusTest, APlanningWriteFailureIsVisibleThroughGet) {
  member("one");
  batchService();
  const auto begun = begin({QStringLiteral("one")});
  ASSERT_TRUE(begun.result.ok());
  batch_store_->setBeforeRename([count = 0] mutable { return ++count != 2; });
  ASSERT_TRUE(batchResult(QStringLiteral("Plan"), {QString::fromStdString(begun.batch)}).ok());
  ASSERT_TRUE(waitForBatch(begun.batch, BatchState::Ended, 3000));
  EXPECT_EQ(get(begun.batch).reason, BuildReason::DiskSpace);
  EXPECT_FALSE(get(begun.batch).reason_text.empty());
}
}  // namespace
}  // namespace holonight_packages_testing
