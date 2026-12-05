// external-sources-aur REQ-C-004, REQ-F-004, REQ-F-005, REQ-F-011 (DESIGN 5.1, 5.2): the Sources wire, marshalled
// through a private dbus-daemon so the real QDBusArgument path is exercised.
#include "SourcesProtocol.h"
#include "private_bus.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QFile>
#include <QObject>
#include <QTest>

#include <gtest/gtest.h>
#include <optional>

namespace sources_wire {
namespace {

using holonight_packages_domain::ExternalDetails;
using holonight_packages_domain::ExternalRecord;
using holonight_packages_domain::ExternalSearchResult;
using holonight_packages_domain::RecordStatus;
using holonight_packages_domain::SourceDescriptor;
using holonight_packages_domain::SourceError;
using holonight_packages_domain::SourceErrorCode;
using holonight_packages_domain::SourceTrust;

constexpr int kWaitMs = 5000;
const QString kPath = QStringLiteral("/org/holonight/Packages1");
const QString kSignal = QStringLiteral("Probe");

QString interfaceName() {
  return QString::fromLatin1(kInterfaceName.data(), static_cast<qsizetype>(kInterfaceName.size()));
}

std::vector<SourceDescriptor> descriptors() {
  return {
      {.id = "repositories", .label = "Repositories", .trust = SourceTrust::Distribution},
      {
          .id = "aur",
          .label = "AUR",
          .available = false,
          .unavailable_reason = "AUR is disabled",
          .trust = SourceTrust::Community,
          .remote = true,
          .has_details = true,
          .can_install = false,
          .trust_notice = "not reviewed",
          .updates_note = "use a helper",
          .install_note = "not supported",
      },
  };
}

ExternalRecord record(const std::string& name, double rank) {
  return {
      .name = name,
      .id = name,
      .version = "1.0-1",
      .description = "A <b>tool</b> with ünïcode",
      .status = RecordStatus::Unavailable,
      .out_of_date = true,
      .orphan = true,
      .installed = false,
      .trust = SourceTrust::Community,
      .rank = rank,
      .links = {{.label = "View on AUR", .url = "https://aur.example/packages/" + name}},
  };
}

// Emits one signal from one private connection and returns the arguments as the other connection received them.
class BusRoundTrip : public QObject {
 public:
  BusRoundTrip() {
    registerSourcesWireTypes();
    started_ = bus_.start();
    sender_ = QDBusConnection::connectToBus(bus_.address(), QStringLiteral("wire-sender"));
    receiver_ = QDBusConnection::connectToBus(bus_.address(), QStringLiteral("wire-receiver"));
    receiver_.connect({}, kPath, interfaceName(), kSignal, this, SLOT(onMessage(QDBusMessage)));
  }
  ~BusRoundTrip() override {
    QDBusConnection::disconnectFromBus(QStringLiteral("wire-sender"));
    QDBusConnection::disconnectFromBus(QStringLiteral("wire-receiver"));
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

TEST(SourcesProtocolTest, SignaturesMatchTheInterfaceXml) {
  registerSourcesWireTypes();
  EXPECT_EQ(QByteArray(QDBusMetaType::typeToSignature(QMetaType::fromType<QList<SourceDescriptorWire>>())),
            QByteArray("a(ssbssbbbsss)"));
  EXPECT_EQ(QByteArray(QDBusMetaType::typeToSignature(QMetaType::fromType<QList<RecordWire>>())),
            QByteArray("a(sssssbbbsda(ss))"));
  EXPECT_EQ(QByteArray(QDBusMetaType::typeToSignature(QMetaType::fromType<RecordWire>())),
            QByteArray("(sssssbbbsda(ss))"));
  EXPECT_EQ(QByteArray(QDBusMetaType::typeToSignature(QMetaType::fromType<QList<ExtraWire>>())), QByteArray("a(sss)"));

  QFile contract(QStringLiteral(HOLONIGHT_PACKAGED_SOURCES_DBUS_XML));
  ASSERT_TRUE(contract.open(QIODevice::ReadOnly));
  const QByteArray xml = contract.readAll();
  for (const char* signature : {"a(ssbssbbbsss)", "a(sssssbbbsda(ss))", "(sssssbbbsda(ss))", "a(sss)"}) {
    EXPECT_TRUE(xml.contains(QByteArray("type=\"") + signature + "\"")) << signature;
  }
}

TEST(SourcesProtocolTest, RoundTripsDescriptorsAndRecords) {
  BusRoundTrip bus;
  ASSERT_TRUE(bus.started()) << "dbus-daemon is required";

  const auto listed = bus.send({QVariant::fromValue(toWire(descriptors()))});
  ASSERT_TRUE(listed.has_value());
  ASSERT_EQ(listed->size(), 1);
  EXPECT_EQ(descriptorsFromVariant(listed->front()), descriptors());

  const ExternalSearchResult result{.records = {record("high", 9.5), record("low", 0.25)}, .dropped = 3};
  const auto searched = bus.send(searchResultArguments(result));
  ASSERT_TRUE(searched.has_value());
  const auto decoded = searchResultFromArguments(*searched);
  ASSERT_TRUE(decoded.has_value()) << decoded.error().message;
  EXPECT_EQ(decoded->records, result.records);
  EXPECT_EQ(decoded->dropped, 3U);

  const ExternalDetails details{
      .record = record("tool", 1.25),
      .extras =
          {
              {.key = "maintainer", .label = "Maintainer", .value = "alice"},
              {.key = "votes", .label = "Votes", .value = "42"},
          },
  };
  const auto detailed = bus.send(detailsArguments(details));
  ASSERT_TRUE(detailed.has_value());
  const auto decoded_details = detailsFromArguments(*detailed);
  ASSERT_TRUE(decoded_details.has_value()) << decoded_details.error().message;
  EXPECT_EQ(decoded_details->record, details.record);
  EXPECT_EQ(decoded_details->extras, details.extras);
}

TEST(SourcesProtocolTest, InProcessArgumentsDecodeWithoutTheBus) {
  const ExternalSearchResult result{.records = {record("tool", 1.0)}, .dropped = 0};
  const auto decoded = searchResultFromArguments(searchResultArguments(result));
  ASSERT_TRUE(decoded.has_value());
  EXPECT_EQ(decoded->records, result.records);
  EXPECT_EQ(descriptorsFromVariant(QVariant::fromValue(toWire(descriptors()))), descriptors());
}

TEST(SourcesProtocolTest, WrongFieldCountDecodesToBadResponse) {
  BusRoundTrip bus;
  ASSERT_TRUE(bus.started()) << "dbus-daemon is required";

  // A record list of (ss) structures: the right container, the wrong field count.
  QList<RecordLinkWire> wrong_shape{{.label = "a", .url = "b"}};
  const auto received = bus.send({QVariant::fromValue(wrong_shape), QVariant::fromValue(uint{0})});
  ASSERT_TRUE(received.has_value());
  const auto decoded = searchResultFromArguments(*received);
  ASSERT_FALSE(decoded.has_value());
  EXPECT_EQ(decoded.error().code, SourceErrorCode::BadResponse);

  const auto details = detailsFromArguments(*received);
  ASSERT_FALSE(details.has_value());
  EXPECT_EQ(details.error().code, SourceErrorCode::BadResponse);

  EXPECT_FALSE(descriptorsFromVariant(received->front()).has_value());
  EXPECT_EQ(searchResultFromArguments({}).error().code, SourceErrorCode::BadResponse);
  EXPECT_EQ(searchResultFromArguments({QVariant::fromValue(QList<RecordWire>{}), QStringLiteral("3")}).error().code,
            SourceErrorCode::BadResponse);
}

TEST(SourcesProtocolTest, AnUnknownEnumerationStringIsBadResponse) {
  RecordWire wire = toWire(record("tool", 1.0));
  wire.trust = QStringLiteral("trusted");
  EXPECT_EQ(searchResultFromArguments({QVariant::fromValue(QList<RecordWire>{wire}), QVariant::fromValue(uint{0})})
                .error()
                .code,
            SourceErrorCode::BadResponse);
  SourceDescriptorWire descriptor = toWire(descriptors().front());
  descriptor.trust = QStringLiteral("official");
  EXPECT_FALSE(descriptorsFromVariant(QVariant::fromValue(QList<SourceDescriptorWire>{descriptor})).has_value());
}

TEST(SourcesProtocolTest, ErrorNamesRoundTrip) {
  for (const SourceErrorCode code : {
           SourceErrorCode::UnknownSource,
           SourceErrorCode::LocalSource,
           SourceErrorCode::Disabled,
           SourceErrorCode::Unavailable,
           SourceErrorCode::InvalidArgument,
           SourceErrorCode::NoDetails,
           SourceErrorCode::NotFound,
           SourceErrorCode::Superseded,
           SourceErrorCode::Network,
           SourceErrorCode::BadResponse,
           SourceErrorCode::Remote,
       }) {
    const SourceError error{.code = code, .message = "some text", .retry_at = {}};
    EXPECT_TRUE(errorName(code).startsWith(QStringLiteral("org.holonight.Packages1.Error.")));
    EXPECT_EQ(fromDBusError(errorName(code), errorMessage(error)), error) << errorName(code).toStdString();
  }
  EXPECT_EQ(errorName(SourceErrorCode::RateLimited), QStringLiteral("org.holonight.Packages1.Error.RateLimited"));
}

TEST(SourcesProtocolTest, RateLimitedCarriesTheRetryTime) {
  const SourceError limited{.code = SourceErrorCode::RateLimited, .message = "HTTP 429", .retry_at = 1764400120};
  EXPECT_EQ(errorMessage(limited), QStringLiteral("retry-at=1764400120 HTTP 429"));
  EXPECT_EQ(fromDBusError(errorName(limited.code), errorMessage(limited)), limited);

  const auto bare = fromDBusError(errorName(SourceErrorCode::RateLimited), QStringLiteral("retry-at=1764400120"));
  ASSERT_TRUE(bare.has_value());
  EXPECT_EQ(bare->retry_at, 1764400120);
  EXPECT_TRUE(bare->message.empty());

  const auto garbled = fromDBusError(errorName(SourceErrorCode::RateLimited), QStringLiteral("retry-at=soon"));
  ASSERT_TRUE(garbled.has_value());
  EXPECT_FALSE(garbled->retry_at.has_value());
}

TEST(SourcesProtocolTest, ForeignErrorNamesAreLeftToTheCaller) {
  EXPECT_FALSE(fromDBusError(QStringLiteral("org.freedesktop.DBus.Error.UnknownMethod"), {}).has_value());
  EXPECT_FALSE(fromDBusError(QStringLiteral("org.freedesktop.DBus.Error.ServiceUnknown"), {}).has_value());
  EXPECT_EQ(fromDBusError(QStringLiteral("org.holonight.Packages1.Error.Future"), QStringLiteral("x"))->code,
            SourceErrorCode::BadResponse);
}

}  // namespace
}  // namespace sources_wire

#include "sources_protocol_test.moc"
