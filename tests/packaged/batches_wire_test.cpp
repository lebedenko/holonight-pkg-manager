// aur-bulk-update T-027, REQ-C-004 (DESIGN 5.1): the Batches wire, marshalled through a private dbus-daemon so the
// real QDBusArgument path is exercised.
#include "BatchesProtocol.h"
#include "private_bus.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QObject>
#include <QTest>

#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <optional>

namespace batches_wire {
namespace {

using holonight_packages_domain::BatchState;
using holonight_packages_domain::BatchSummary;
using holonight_packages_domain::BuildReason;
using holonight_packages_domain::BuildResult;
using holonight_packages_domain::Candidate;
using holonight_packages_domain::CandidateSummary;
using holonight_packages_domain::MemberState;
using holonight_packages_domain::MemberSummary;
using holonight_packages_domain::MissingDependency;
using ::testing::HasSubstr;

constexpr int kWaitMs = 5000;
const QString kPath = QStringLiteral("/org/holonight/Packages1");
const QString kSignal = QStringLiteral("Probe");

QString interfaceName() {
  return QString::fromLatin1(kInterfaceName.data(), static_cast<qsizetype>(kInterfaceName.size()));
}

class BatchesRoundTrip : public QObject {
 public:
  BatchesRoundTrip() {
    registerBatchesWireTypes();
    started_ = bus_.start();
    sender_ = QDBusConnection::connectToBus(bus_.address(), QStringLiteral("batches-wire-sender"));
    receiver_ = QDBusConnection::connectToBus(bus_.address(), QStringLiteral("batches-wire-receiver"));
    receiver_.connect({}, kPath, interfaceName(), kSignal, this, SLOT(onMessage(QDBusMessage)));
  }
  ~BatchesRoundTrip() override {
    QDBusConnection::disconnectFromBus(QStringLiteral("batches-wire-sender"));
    QDBusConnection::disconnectFromBus(QStringLiteral("batches-wire-receiver"));
  }
  BatchesRoundTrip(const BatchesRoundTrip&) = delete;
  BatchesRoundTrip& operator=(const BatchesRoundTrip&) = delete;
  BatchesRoundTrip(BatchesRoundTrip&&) = delete;
  BatchesRoundTrip& operator=(BatchesRoundTrip&&) = delete;

  [[nodiscard]] bool started() const { return started_ && sender_.isConnected() && receiver_.isConnected(); }

  std::optional<QVariantList> send(const QVariantList& arguments) {
    received_.reset();
    QDBusMessage message = QDBusMessage::createSignal(kPath, interfaceName(), kSignal);
    message.setArguments(arguments);
    EXPECT_TRUE(sender_.send(message));
    EXPECT_TRUE(QTest::qWaitFor([this] { return received_.has_value(); }, kWaitMs));
    return received_;
  }

 private:
  Q_OBJECT

 private slots:
  void onMessage(const QDBusMessage& message) { received_ = message.arguments(); }

 private:
  holonight_packages_testing::PrivateBus bus_;
  bool started_ = false;
  QDBusConnection sender_{QString()};
  QDBusConnection receiver_{QString()};
  std::optional<QVariantList> received_;
};

BatchSummary sampleBatch() {
  return {
      .id = std::string(32, 'b'),
      .state = BatchState::Building,
      .reason = BuildReason::None,
      .reason_text = {},
      .current = "two",
      .created_at = 1'764'400'000,
      .ended_at = 0,
      .members =
          {
              MemberSummary{
                  .pkgbase = "one",
                  .pkgnames = {"one", "one-extra"},
                  .build = std::string(32, '1'),
                  .state = MemberState::Built,
                  .reason = BuildReason::None,
                  .reason_text = {},
                  .installed_version = "0.9-1",
                  .new_version = "1.0-1",
              },
              MemberSummary{
                  .pkgbase = "foo",
                  .pkgnames = {"foo"},
                  .build = {},
                  .state = MemberState::Refused,
                  .reason = BuildReason::BatchDependency,
                  .reason_text = "needs bar >= 2, which this batch is updating; update bar first, then foo",
                  .installed_version = "1-1",
                  .new_version = {},
              },
          },
      .build_only = {"cmake", "ninja"},
  };
}

TEST(BatchesWireTest, SignaturesMatchTheInterfaceXml) {
  registerBatchesWireTypes();
  const auto signature = [](QMetaType type) { return QByteArray(QDBusMetaType::typeToSignature(type)); };
  EXPECT_EQ(signature(QMetaType::fromType<CandidateWire>()), "(sasssbss)");
  EXPECT_EQ(signature(QMetaType::fromType<MemberWire>()), "(sasssssss)");
  EXPECT_EQ(signature(QMetaType::fromType<BatchWire>()), "(sssssxxa(sasssssss)as)");
  EXPECT_EQ(signature(QMetaType::fromType<MissingWire>()), "(sas)");
  EXPECT_EQ(kBatchesProtocolVersion, 1U);
}

TEST(BatchesWireTest, CandidatesRoundTrip) {
  BatchesRoundTrip trip;
  ASSERT_TRUE(trip.started());
  const std::vector<CandidateSummary> rows{
      {
          .candidate =
              Candidate{
                  .pkgbase = "suite",
                  .pkgnames = {"suite", "suite-extra"},
                  .installed_version = "0.9-1",
                  .aur_version = "1.0-1",
                  .disabled = false,
                  .reason = BuildReason::None,
              },
          .reason_text = {},
      },
      {
          .candidate =
              Candidate{
                  .pkgbase = "tool",
                  .pkgnames = {"tool"},
                  .installed_version = "1-1",
                  .aur_version = "2-1",
                  .disabled = true,
                  .reason = BuildReason::ArtifactWaiting,
              },
          .reason_text = "waiting",
      },
  };
  const auto received = trip.send(candidatesArguments(rows));
  ASSERT_TRUE(received.has_value());
  const auto decoded = candidatesFromArguments(*received);
  ASSERT_TRUE(decoded.has_value()) << decoded.error();
  EXPECT_EQ(*decoded, rows);
}

TEST(BatchesWireTest, BatchMemberAndMissingRoundTrip) {
  BatchesRoundTrip trip;
  ASSERT_TRUE(trip.started());
  const BatchSummary batch = sampleBatch();
  const auto changed = trip.send(batchChangedArguments(batch));
  ASSERT_TRUE(changed.has_value());
  EXPECT_EQ(batchChangedFromArguments(*changed).value_or(BatchSummary{}), batch);

  const auto listed = trip.send(listArguments({batch, batch}));
  ASSERT_TRUE(listed.has_value());
  const auto list = listFromArguments(*listed);
  ASSERT_TRUE(list.has_value()) << list.error();
  ASSERT_EQ(list->size(), 2U);
  EXPECT_EQ(list->back(), batch);

  const auto got = trip.send(getArguments({.result = {}, .batch = batch}));
  ASSERT_TRUE(got.has_value());
  EXPECT_EQ(getFromArguments(*got)->batch, batch);

  const ContinueData continued{
      .result = BuildResult{},
      .missing = {MissingDependency{.name = "libfoo", .members = {"one", "three"}}},
  };
  const auto missing = trip.send(continueArguments(continued));
  ASSERT_TRUE(missing.has_value());
  const auto decoded = continueFromArguments(*missing);
  ASSERT_TRUE(decoded.has_value()) << decoded.error();
  EXPECT_EQ(decoded->missing, continued.missing);

  const BeginData begun{
      .result = BuildResult{.reason = BuildReason::BatchRunning, .text = "a batch update is running"},
      .batch = {},
      .toolchain_missing = {"git"},
  };
  const auto began = trip.send(beginArguments(begun));
  ASSERT_TRUE(began.has_value());
  const auto beginDecoded = beginFromArguments(*began);
  ASSERT_TRUE(beginDecoded.has_value()) << beginDecoded.error();
  EXPECT_EQ(beginDecoded->result.reason, BuildReason::BatchRunning);
  EXPECT_EQ(beginDecoded->result.text, "a batch update is running");
  EXPECT_EQ(beginDecoded->toolchain_missing, std::vector<std::string>{"git"});
}

TEST(BatchesWireTest, AWrongArgumentCountOrStateIsABadResponse) {
  EXPECT_THAT(beginFromArguments({}).error(), HasSubstr("malformed reply"));
  EXPECT_THAT(continueFromArguments({QVariant(1)}).error(), HasSubstr("malformed reply"));
  EXPECT_THAT(listFromArguments({QVariant(1), QVariant(2)}).error(), HasSubstr("malformed reply"));
  EXPECT_FALSE(batchChangedFromArguments({QStringLiteral("x")}).has_value());
  BatchWire wrong = toWire(sampleBatch());
  wrong.state = QStringLiteral("dancing");
  EXPECT_FALSE(fromWire(wrong).has_value());
  BatchWire member = toWire(sampleBatch());
  member.members.front().state = QStringLiteral("sleeping");
  EXPECT_FALSE(fromWire(member).has_value());
}

TEST(BatchesWireTest, AnUnknownReasonCodeKeepsTheServiceText) {
  BatchWire wire = toWire(sampleBatch());
  wire.reason = QStringLiteral("from_the_future");
  wire.reason_text = QStringLiteral("a newer service");
  const auto batch = fromWire(wire);
  ASSERT_TRUE(batch.has_value());
  EXPECT_EQ(batch->reason, BuildReason::BuildFailed);
  EXPECT_EQ(batch->reason_text, "a newer service");
}

}  // namespace
}  // namespace batches_wire

#include "batches_wire_test.moc"
