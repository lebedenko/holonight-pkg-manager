// external-sources-aur REQ-F-002..REQ-F-009, REQ-F-025, REQ-F-027, REQ-F-028, REQ-C-004 (DESIGN 5.1, 5.6, 6.2): the
// Sources interface of holonight-packaged over a private bus, with a fake second source and the real AurSource on a
// loopback AUR.
#include "SourcesProtocol.h"
#include "packaged_sources_rig.h"

#include <QDBusPendingReply>
#include <QFile>
#include <QSet>

#include <algorithm>
#include <vector>

namespace holonight_packages_testing {
namespace {

using holonight_aur_testing::aurRecord;
using holonight_aur_testing::multiinfoOf;
using holonight_news_testing::ok;
using holonight_packages_domain::ExternalRecord;
using holonight_packages_domain::ExternalSearchResult;
using holonight_packages_domain::RecordExtra;
using holonight_packages_domain::RecordLink;
using holonight_packages_domain::SourceDescriptor;
using holonight_packages_domain::SourceTrust;

// Declared before the JSON raw strings below, which moc's scope tracking does not parse.
class SignalRecorder : public QObject {
  Q_OBJECT

 public:
  std::vector<QDBusMessage> messages;

 public slots:
  void onMessage(const QDBusMessage& message) { messages.push_back(message); }
};

QByteArray searchBody(const QByteArray& name) {
  return R"({"version":5,"type":"search","resultcount":1,"results":[{"Name":")" + name +
         R"(","Version":"1.0-1","Popularity":1.5}]})";
}

SourceDescriptor fakeDescriptor(bool has_details) {
  return {
      .id = "fake",
      .label = "Fake",
      .available = true,
      .unavailable_reason = {},
      .trust = SourceTrust::Community,
      .remote = true,
      .has_details = has_details,
      .can_install = false,
      .trust_notice = {},
      .updates_note = {},
      .install_note = {},
  };
}

class PackagedSourcesDbusTest : public PackagedSourcesRig {
 protected:
  std::vector<SourceDescriptor> listSources() {
    const QDBusMessage reply = call(kRigSources, QStringLiteral("ListSources"));
    EXPECT_EQ(reply.type(), QDBusMessage::ReplyMessage) << reply.errorMessage().toStdString();
    if (reply.arguments().size() != 1) {
      return {};
    }
    return sources_wire::descriptorsFromVariant(reply.arguments().first()).value_or(std::vector<SourceDescriptor>{});
  }
};

TEST_F(PackagedSourcesDbusTest, ListSourcesReturnsRepositoriesAndAurWithTrustAndNoInstall) {
  build();
  const auto sources = listSources();
  ASSERT_EQ(sources.size(), 2U);
  EXPECT_EQ(sources[0].id, "repositories");
  EXPECT_EQ(sources[0].trust, SourceTrust::Distribution);
  EXPECT_TRUE(sources[0].available);
  EXPECT_EQ(sources[1].id, "aur");
  EXPECT_EQ(sources[1].label, "AUR");
  EXPECT_EQ(sources[1].trust, SourceTrust::Community);
  EXPECT_TRUE(sources[1].available);
  EXPECT_FALSE(sources[1].trust_notice.empty());
  // aur-build-workflow D-21: the AUR can install (through the Builds interface) while it is available.
  EXPECT_FALSE(sources[0].can_install);
  EXPECT_TRUE(sources[1].can_install);
  EXPECT_EQ(property(kRigSources, QStringLiteral("ProtocolVersion")).toUInt(), 1U);
}

TEST_F(PackagedSourcesDbusTest, ListSourcesWithTheFakeSourceReturnsThreeInOrder) {
  build({.fake = std::make_shared<FakeRemoteSource>(fakeDescriptor(true))});
  const auto sources = listSources();
  std::vector<std::string> ids;
  std::ranges::transform(sources, std::back_inserter(ids), &SourceDescriptor::id);
  EXPECT_EQ(ids, (std::vector<std::string>{"repositories", "aur", "fake"}));
}

TEST_F(PackagedSourcesDbusTest, UnknownSourceErrorNamesTheIdentifier) {
  build();
  const QDBusMessage search =
      call(kRigSources, QStringLiteral("Search"), {QStringLiteral("nope"), QStringLiteral("abc")});
  ASSERT_EQ(search.type(), QDBusMessage::ErrorMessage);
  EXPECT_EQ(search.errorName(), QStringLiteral("org.holonight.Packages1.Error.UnknownSource"));
  EXPECT_EQ(search.errorMessage(), QStringLiteral("unknown source: nope"));
  const QDBusMessage details =
      call(kRigSources, QStringLiteral("Details"), {QStringLiteral("nope"), QStringLiteral("x")});
  EXPECT_EQ(details.errorName(), QStringLiteral("org.holonight.Packages1.Error.UnknownSource"));
  const QDBusMessage local =
      call(kRigSources, QStringLiteral("Search"), {QStringLiteral("repositories"), QStringLiteral("abc")});
  EXPECT_EQ(local.errorName(), QStringLiteral("org.holonight.Packages1.Error.LocalSource"));
  EXPECT_TRUE(server_.requests().empty());
}

TEST_F(PackagedSourcesDbusTest, DetailsForASourceWithoutDetailsErrorsAndMakesNoRequest) {
  auto fake = std::make_shared<FakeRemoteSource>(fakeDescriptor(false));
  build({.fake = fake});
  const QDBusMessage reply =
      call(kRigSources, QStringLiteral("Details"), {QStringLiteral("fake"), QStringLiteral("x")});
  ASSERT_EQ(reply.type(), QDBusMessage::ErrorMessage);
  EXPECT_EQ(reply.errorName(), QStringLiteral("org.holonight.Packages1.Error.NoDetails"));
  EXPECT_TRUE(fake->detailsCalls().empty());
  EXPECT_TRUE(server_.requests().empty());
}

TEST_F(PackagedSourcesDbusTest, RemoteIsFalseForRepositoriesAndTrueForAur) {
  build();
  const auto sources = listSources();
  ASSERT_EQ(sources.size(), 2U);
  EXPECT_FALSE(sources[0].remote);
  EXPECT_TRUE(sources[1].remote);
}

TEST_F(PackagedSourcesDbusTest, UpdatesPropertyIsReadWithinASecondDuringAStalledSearch) {
  server_.script({{.stall = true}});
  build();
  QDBusPendingCall search =
      callAsync(kRigSources, QStringLiteral("Search"), {QStringLiteral("aur"), QStringLiteral("yay")});
  ASSERT_TRUE(QTest::qWaitFor([&] { return server_.requests().size() == 1; }, kRigWaitMs));
  int elapsed_ms = 0;
  EXPECT_EQ(property(kRigUpdates, QStringLiteral("Count"), &elapsed_ms).toUInt(), 7U);
  EXPECT_LT(elapsed_ms, 1000);
  EXPECT_FALSE(search.isFinished());
}

TEST_F(PackagedSourcesDbusTest, SourcesChangedPayloadEqualsTheNextListSources) {
  build({.config = std::string("[aur]\nenabled = true\n")});
  SignalRecorder recorder;
  ASSERT_TRUE(client_.connect(kRigService, kRigPath, kRigSources, QStringLiteral("SourcesChanged"), &recorder,
                              SLOT(onMessage(QDBusMessage))));

  writeConfig("[aur]\nenabled = false\n");
  ASSERT_TRUE(QTest::qWaitFor([&] { return !recorder.messages.empty(); }, kRigWaitMs));
  QTest::qWait(300);  // a second watcher event must not emit again
  ASSERT_EQ(recorder.messages.size(), 1U);
  const auto payload = sources_wire::descriptorsFromVariant(recorder.messages.front().arguments().value(0));
  ASSERT_TRUE(payload.has_value());
  EXPECT_EQ(*payload, listSources());
  ASSERT_EQ(payload->size(), 2U);
  EXPECT_FALSE((*payload)[1].available);
  EXPECT_EQ((*payload)[1].unavailable_reason, "AUR is disabled");
}

TEST_F(PackagedSourcesDbusTest, IntrospectionMatchesTheCheckedInContractMembersAndTypes) {
  build();
  QFile contract(QStringLiteral(HOLONIGHT_PACKAGED_SOURCES_DBUS_XML));
  ASSERT_TRUE(contract.open(QIODevice::ReadOnly));
  const QSet<QString> expected = typedMembersOf(contract.readAll(), kRigSources);

  const QDBusMessage reply = call(QStringLiteral("org.freedesktop.DBus.Introspectable"), QStringLiteral("Introspect"));
  ASSERT_EQ(reply.type(), QDBusMessage::ReplyMessage);
  const QSet<QString> actual = typedMembersOf(reply.arguments().first().toString().toUtf8(), kRigSources);

  EXPECT_EQ(actual, expected);
  EXPECT_TRUE(actual.contains(QStringLiteral("method Search arg records a(sssssbbbsda(ss)) out")));
  EXPECT_TRUE(actual.contains(QStringLiteral("property ProtocolVersion u read")));
}

TEST_F(PackagedSourcesDbusTest, SpacingAndSupersedingOverTheBus) {
  server_.script({ok(searchBody("aa")), ok(searchBody("cc")), ok(multiinfoOf({aurRecord("dd", "1.0-1")}))});
  build();
  const auto search = [this](const QString& query) {
    return callAsync(kRigSources, QStringLiteral("Search"), {QStringLiteral("aur"), query});
  };
  const auto details = [this](const QString& package_id) {
    return callAsync(kRigSources, QStringLiteral("Details"), {QStringLiteral("aur"), package_id});
  };
  auto first = search(QStringLiteral("aa"));
  auto old_search = search(QStringLiteral("bb"));
  auto old_details = details(QStringLiteral("ee"));
  auto new_search = search(QStringLiteral("cc"));
  auto new_details = details(QStringLiteral("dd"));
  ASSERT_TRUE(QTest::qWaitFor(
      [&] {
        return first.isFinished() && old_search.isFinished() && old_details.isFinished() && new_search.isFinished() &&
               new_details.isFinished();
      },
      kRigWaitMs));

  EXPECT_FALSE(first.isError()) << first.error().message().toStdString();
  EXPECT_EQ(old_search.error().name(), QStringLiteral("org.holonight.Packages1.Error.Superseded"));
  EXPECT_EQ(old_details.error().name(), QStringLiteral("org.holonight.Packages1.Error.Superseded"));
  EXPECT_FALSE(new_search.isError()) << new_search.error().message().toStdString();
  EXPECT_FALSE(new_details.isError()) << new_details.error().message().toStdString();

  ASSERT_EQ(server_.requests().size(), 3U);
  EXPECT_TRUE(server_.requests()[0].target.endsWith("/aa?by=name-desc"));
  EXPECT_TRUE(server_.requests()[1].target.endsWith("/cc?by=name-desc"));
  EXPECT_TRUE(server_.requests()[2].target.endsWith("=dd"));
  // Allow loopback delivery jitter. The scheduler unit test checks the exact interval from admission.
  for (std::size_t i = 1; i < server_.requests().size(); ++i) {
    EXPECT_GE(server_.requests()[i].received_at_ms - server_.requests()[i - 1].received_at_ms, 980);
  }
}

TEST_F(PackagedSourcesDbusTest, TheSameSearchTwiceMakesTwoRequests) {
  server_.script({ok(searchBody("yay")), ok(searchBody("yay"))});
  build();
  for (int round = 0; round < 2; ++round) {
    const QDBusMessage reply =
        call(kRigSources, QStringLiteral("Search"), {QStringLiteral("aur"), QStringLiteral("yay")});
    ASSERT_EQ(reply.type(), QDBusMessage::ReplyMessage) << reply.errorMessage().toStdString();
    const auto result = sources_wire::searchResultFromArguments(reply.arguments());
    ASSERT_TRUE(result.has_value());
    ASSERT_EQ(result->records.size(), 1U);
    EXPECT_EQ(result->records.front().name, "yay");
  }
  EXPECT_EQ(server_.requests().size(), 2U);
}

TEST_F(PackagedSourcesDbusTest, SearchReturnsTheFakeSourcesTypedRecords) {
  auto fake = std::make_shared<FakeRemoteSource>(fakeDescriptor(true));
  const ExternalRecord record{
      .name = "tool",
      .id = "tool-id",
      .version = "2.0-1",
      .description = "A <b>tool</b>",
      .status = holonight_packages_domain::RecordStatus::Available,
      .out_of_date = true,
      .orphan = true,
      .installed = false,
      .trust = SourceTrust::Community,
      .rank = 4.5,
      .links = {RecordLink{.label = "Home", .url = "https://example.invalid/tool"}},
  };
  fake->answerSearches(ExternalSearchResult{.records = {record}, .dropped = 0});
  build({.fake = fake});

  const QDBusMessage reply =
      call(kRigSources, QStringLiteral("Search"), {QStringLiteral("fake"), QStringLiteral("to")});
  ASSERT_EQ(reply.type(), QDBusMessage::ReplyMessage) << reply.errorMessage().toStdString();
  const auto result = sources_wire::searchResultFromArguments(reply.arguments());
  ASSERT_TRUE(result.has_value());
  ASSERT_EQ(result->records.size(), 1U);
  EXPECT_EQ(result->records.front(), record);
  EXPECT_EQ(fake->searches(), (std::vector<std::string>{"to"}));
  EXPECT_TRUE(server_.requests().empty());  // the fake source makes no AUR request
}

TEST_F(PackagedSourcesDbusTest, AurDetailsReturnCommonFieldsAndTheOq1Extras) {
  const QByteArray yay =
      aurRecord("yay-bin", "12.4.2-1",
                R"(,"Description":"Yet another yogurt","Maintainer":"jguer","NumVotes":2000,"Popularity":30.5,)"
                R"("URL":"https://github.com/Jguer/yay","Depends":["pacman","git"],"PackageBase":"yay")");
  server_.script({
      ok(multiinfoOf({yay})),
  });
  build();

  const QDBusMessage reply =
      call(kRigSources, QStringLiteral("Details"), {QStringLiteral("aur"), QStringLiteral("yay-bin")});
  ASSERT_EQ(reply.type(), QDBusMessage::ReplyMessage) << reply.errorMessage().toStdString();
  const auto details = sources_wire::detailsFromArguments(reply.arguments());
  ASSERT_TRUE(details.has_value());
  EXPECT_EQ(details->record.name, "yay-bin");
  EXPECT_EQ(details->record.version, "12.4.2-1");
  EXPECT_EQ(details->record.description, "Yet another yogurt");
  EXPECT_EQ(details->record.trust, SourceTrust::Community);
  EXPECT_FALSE(details->record.orphan);
  EXPECT_EQ(details->record.links.size(), 2U);
  const std::vector<RecordExtra> expected{
      {.key = "maintainer", .label = "Maintainer", .value = "jguer"},
      {.key = "votes", .label = "Votes", .value = "2000"},
      {.key = "popularity", .label = "Popularity", .value = "30.50"},
      {.key = "upstream_url", .label = "Upstream URL", .value = "https://github.com/Jguer/yay"},
      {.key = "depends", .label = "Depends", .value = "pacman, git"},
      {.key = "package_base", .label = "Package base", .value = "yay"},
  };
  EXPECT_EQ(details->extras, expected);
  ASSERT_EQ(server_.requests().size(), 1U);
  EXPECT_TRUE(server_.requests().front().target.contains("info"));
}

TEST_F(PackagedSourcesDbusTest, DisabledSearchAndDetailsReturnDisabledAndListSourcesGivesTheReason) {
  build({.config = std::string("[aur]\nenabled = false\n")});

  const QDBusMessage search =
      call(kRigSources, QStringLiteral("Search"), {QStringLiteral("aur"), QStringLiteral("yay")});
  ASSERT_EQ(search.type(), QDBusMessage::ErrorMessage);
  EXPECT_EQ(search.errorName(), QStringLiteral("org.holonight.Packages1.Error.Disabled"));
  const QDBusMessage details =
      call(kRigSources, QStringLiteral("Details"), {QStringLiteral("aur"), QStringLiteral("yay")});
  ASSERT_EQ(details.type(), QDBusMessage::ErrorMessage);
  EXPECT_EQ(details.errorName(), QStringLiteral("org.holonight.Packages1.Error.Disabled"));

  const auto sources = listSources();
  ASSERT_EQ(sources.size(), 2U);
  EXPECT_FALSE(sources[1].available);
  EXPECT_EQ(sources[1].unavailable_reason, "AUR is disabled");
  EXPECT_TRUE(server_.requests().empty());
}

}  // namespace
}  // namespace holonight_packages_testing

#include "packaged_sources_dbus_test.moc"
