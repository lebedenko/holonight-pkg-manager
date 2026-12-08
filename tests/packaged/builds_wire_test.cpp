// aur-build-workflow T-034, REQ-F-063, REQ-F-065, REQ-C-003 (DESIGN 5.1): the Builds wire, marshalled through a
// private dbus-daemon so the real QDBusArgument path is exercised.
#include "BuildsProtocol.h"
#include "private_bus.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QFile>
#include <QObject>
#include <QTemporaryFile>
#include <QTest>

#include <gtest/gtest.h>
#include <optional>

namespace builds_wire {
namespace {

using holonight_packages_domain::BuildKind;
using holonight_packages_domain::BuildOutput;
using holonight_packages_domain::BuildReason;
using holonight_packages_domain::BuildState;
using holonight_packages_domain::BuildSummary;
using holonight_packages_domain::DependencyClass;
using holonight_packages_domain::DependencyKind;
using holonight_packages_domain::OutputKind;
using holonight_packages_domain::ReviewKind;

constexpr int kWaitMs = 5000;
const QString kPath = QStringLiteral("/org/holonight/Packages1");
const QString kSignal = QStringLiteral("Probe");

QString interfaceName() {
  return QString::fromLatin1(kInterfaceName.data(), static_cast<qsizetype>(kInterfaceName.size()));
}

// Emits one signal from one private connection and returns the arguments as the other connection received them.
class BusRoundTrip : public QObject {
 public:
  BusRoundTrip() {
    registerBuildsWireTypes();
    started_ = bus_.start();
    sender_ = QDBusConnection::connectToBus(bus_.address(), QStringLiteral("builds-wire-sender"));
    receiver_ = QDBusConnection::connectToBus(bus_.address(), QStringLiteral("builds-wire-receiver"));
    receiver_.connect({}, kPath, interfaceName(), kSignal, this, SLOT(onMessage(QDBusMessage)));
  }
  ~BusRoundTrip() override {
    QDBusConnection::disconnectFromBus(QStringLiteral("builds-wire-sender"));
    QDBusConnection::disconnectFromBus(QStringLiteral("builds-wire-receiver"));
  }
  BusRoundTrip(const BusRoundTrip&) = delete;
  BusRoundTrip& operator=(const BusRoundTrip&) = delete;
  BusRoundTrip(BusRoundTrip&&) = delete;
  BusRoundTrip& operator=(BusRoundTrip&&) = delete;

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

BuildSummary summary(BuildState state) {
  return {
      .id = std::string(32, 'a'),
      .pkgbase = "tool",
      .pkgname = "tool-libs",
      .kind = BuildKind::Update,
      .state = state,
      .reason = state == BuildState::Failed ? BuildReason::TimedOut : BuildReason::None,
      .reason_text = state == BuildState::Failed ? "Timed out" : "",
      .commit = std::string(40, 'c'),
      .approved = true,
      .started_at = 1'764'400'000,
      .ended_at = 1'764'400'100,
  };
}

TEST(BuildsWireTest, SignaturesMatchTheInterfaceXml) {
  registerBuildsWireTypes();
  const auto signature = [](QMetaType type) { return QByteArray(QDBusMetaType::typeToSignature(type)); };
  EXPECT_EQ(signature(QMetaType::fromType<ResultWire>()), "(ss)");
  EXPECT_EQ(signature(QMetaType::fromType<SummaryWire>()), "(ssssssssbxx)");
  EXPECT_EQ(signature(QMetaType::fromType<QList<DependencyWire>>()), "a(sssss)");
  EXPECT_EQ(signature(QMetaType::fromType<QList<OutputWire>>()), "a(ssssbbt)");
  EXPECT_EQ(signature(QMetaType::fromType<QList<ReviewFileWire>>()), "a(ssstss)");
  EXPECT_EQ(signature(QMetaType::fromType<QList<LogLineWire>>()), "a(ts)");
  EXPECT_EQ(signature(QMetaType::fromType<QList<ArtifactFileWire>>()), "a(sssssh)");

  QFile contract(QStringLiteral(HOLONIGHT_PACKAGED_BUILDS_DBUS_XML));
  ASSERT_TRUE(contract.open(QIODevice::ReadOnly));
  const QByteArray xml = contract.readAll();
  for (const char* type :
       {"(ss)", "(ssssssssbxx)", "a(ssssssssbxx)", "a(sssss)", "a(ssssbbt)", "a(ssstss)", "a(ts)", "a(sssssh)"}) {
    EXPECT_TRUE(xml.contains(QByteArray("type=\"") + type + "\"")) << type;
  }
}

TEST(BuildsWireTest, SummaryRoundTripsEveryStateName) {
  BusRoundTrip bus;
  ASSERT_TRUE(bus.started()) << "dbus-daemon is required";
  std::vector<BuildSummary> builds;
  for (const BuildState state : {
           BuildState::Planning,
           BuildState::Reviewing,
           BuildState::Building,
           BuildState::Ready,
           BuildState::Installing,
           BuildState::Installed,
           BuildState::Failed,
           BuildState::Cancelled,
       }) {
    builds.push_back(summary(state));
  }
  const auto received = bus.send(listArguments(builds));
  ASSERT_TRUE(received.has_value());
  const auto decoded = listFromArguments(*received);
  ASSERT_TRUE(decoded.has_value()) << decoded.error();
  EXPECT_EQ(*decoded, builds);

  auto unknown = toWire(summary(BuildState::Ready));
  unknown.state = QStringLiteral("paused");
  EXPECT_FALSE(fromWire(unknown).has_value());
}

TEST(BuildsWireTest, PlanReplyRoundTripsWithDependenciesAndOutputs) {
  BusRoundTrip bus;
  ASSERT_TRUE(bus.started()) << "dbus-daemon is required";
  const PlanReplyData reply{
      .result =
          {
              .reason = BuildReason::UnsatisfiedDependencies,
              .text = "These dependencies are not in the official repositories and are not installed: libfoo",
          },
      .summary = summary(BuildState::Failed),
      .review_kind = ReviewKind::FullBaselineMissing,
      .baseline = {},
      .dependencies =
          {
              {
                  .text = "cmake>=3.20",
                  .name = "cmake",
                  .kind = DependencyKind::Makedepends,
                  .klass = DependencyClass::Sync,
                  .repository = "extra",
                  .target = "cmake",
              },
              {
                  .text = "libfoo",
                  .name = "libfoo",
                  .kind = DependencyKind::Depends,
                  .klass = DependencyClass::AurOnly,
                  .repository = {},
                  .target = {},
              },
          },
      .outputs =
          {
              {
                  .pkgname = "tool",
                  .version = "1.1-1",
                  .arch = "x86_64",
                  .kind = OutputKind::Regular,
                  .preselected = true,
                  .installed = true,
                  .size = 0,
              },
              {
                  .pkgname = "tool-debug",
                  .version = "1.1-1",
                  .arch = "x86_64",
                  .kind = OutputKind::Debug,
                  .preselected = false,
                  .installed = false,
                  .size = 4096,
              },
          },
      .missing_official = {"cmake"},
  };
  const auto received = bus.send(planArguments(reply));
  ASSERT_TRUE(received.has_value());
  const auto decoded = planFromArguments(*received);
  ASSERT_TRUE(decoded.has_value()) << decoded.error();
  EXPECT_EQ(*decoded, reply);
}

TEST(BuildsWireTest, AttachSignalsAndDescriptorsRoundTrip) {
  BusRoundTrip bus;
  ASSERT_TRUE(bus.started()) << "dbus-daemon is required";
  const AttachData attach{
      .result = {},
      .next_seq = 52,
      .dropped = 2,
      .lines = {{.sequence = 51, .text = "==> Making package: tool"}, {.sequence = 52, .text = "ünïcode\tline"}},
      .live = true,
  };
  const auto attached = bus.send(attachArguments(attach));
  ASSERT_TRUE(attached.has_value());
  EXPECT_EQ(attachFromArguments(*attached), attach);

  const StateChangedData change{
      .build = std::string(32, 'b'),
      .state = BuildState::Failed,
      .reason = BuildReason::LogTooLarge,
      .reason_text = "Build log too large",
  };
  const auto changed = bus.send(stateChangedArguments(change));
  ASSERT_TRUE(changed.has_value());
  EXPECT_EQ(stateChangedFromArguments(*changed), change);

  QTemporaryFile file;
  ASSERT_TRUE(file.open());
  const QList<ArtifactFileWire> files{
      {
          .pkgname = QStringLiteral("tool"),
          .pkgbase = QStringLiteral("tool"),
          .version = QStringLiteral("1.1-1"),
          .arch = QStringLiteral("x86_64"),
          .sha256 = QString(64, u'f'),
          .descriptor = QDBusUnixFileDescriptor(file.handle()),
      },
  };
  const auto begun = bus.send(beginInstallArguments({}, files));
  ASSERT_TRUE(begun.has_value());
  const auto decoded = beginInstallFromArguments(*begun);
  ASSERT_TRUE(decoded.has_value()) << decoded.error();
  ASSERT_EQ(decoded->files.size(), 1U);
  EXPECT_EQ(decoded->files.front().pkgname, "tool");
  EXPECT_TRUE(decoded->files.front().descriptor.isValid());
  EXPECT_NE(decoded->files.front().descriptor.fileDescriptor(), file.handle());  // a received duplicate
}

// The summary of an older or broken peer: ten fields, the end time missing.
struct ShortSummary {
  QString id;
  QString state;
};

QDBusArgument& operator<<(QDBusArgument& argument, const ShortSummary& value) {
  argument.beginStructure();
  argument << value.id << QStringLiteral("tool") << QStringLiteral("tool") << QStringLiteral("install") << value.state
           << QString() << QString() << QString(40, u'c') << true << qint64{1};
  argument.endStructure();
  return argument;
}
const QDBusArgument& operator>>(const QDBusArgument& argument, ShortSummary& value) {
  argument.beginStructure();
  argument >> value.id;
  argument.endStructure();
  return argument;
}

void registerShortSummary() {
  qDBusRegisterMetaType<ShortSummary>();
  qDBusRegisterMetaType<QList<ShortSummary>>();
}

TEST(BuildsWireTest, WrongFieldCountDecodesToBadResponse) {
  BusRoundTrip bus;
  ASSERT_TRUE(bus.started()) << "dbus-daemon is required";
  // A summary list with ten fields instead of eleven.
  registerShortSummary();
  const ShortSummary ten{.id = QString(32, u'a'), .state = QStringLiteral("ready")};
  const auto received = bus.send({QVariant::fromValue(QList<ShortSummary>{ten})});
  ASSERT_TRUE(received.has_value());
  const auto list = listFromArguments(*received);
  ASSERT_FALSE(list.has_value());
  EXPECT_EQ(list.error(), "malformed reply: ListBuilds signature");

  const auto result = resultFromArguments({QStringLiteral("busy"), QStringLiteral("Another build is running")});
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), "malformed reply: result argument count");
  EXPECT_FALSE(planFromArguments(resultArguments({})).has_value());
  EXPECT_FALSE(attachFromArguments({}).has_value());
  EXPECT_FALSE(
      logLineFromArguments({QStringLiteral("id"), QStringLiteral("not a number"), QStringLiteral("x")}).has_value());

  // An unknown reason still carries the service's text.
  const auto unknown = fromWire(ResultWire{.code = QStringLiteral("quota_exceeded"), .text = QStringLiteral("Quota")});
  EXPECT_EQ(unknown.reason, BuildReason::BuildFailed);
  EXPECT_EQ(unknown.text, "Quota");
}

}  // namespace
}  // namespace builds_wire

#include "builds_wire_test.moc"
