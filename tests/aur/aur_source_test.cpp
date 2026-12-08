// external-sources-aur REQ-F-002..REQ-F-008, REQ-F-028, REQ-F-038..REQ-F-040 (DESIGN 5.4, 5.6, 8): AurSource and
// AurEngine over file:// fixtures and a loopback server.
#include "holonight_packages_backends/aur_source.h"

#include "aur_fixtures.h"
#include "aur_test_support.h"
#include "holonight_packages_backends/alpm_version_compare.h"
#include "holonight_packages_persistence/json_aur_status_store.h"
#include "loopback_feed_server.h"

#include <QTemporaryDir>
#include <QThread>

#include <atomic>
#include <filesystem>
#include <gtest/gtest.h>
#include <memory>
#include <optional>
#include <string>

namespace holonight_packages_aur {
namespace {

namespace fs = std::filesystem;
using holonight_aur_testing::ClientRig;
using holonight_aur_testing::FakeForeignSource;
using holonight_aur_testing::fixtureDirectoryUrl;
using holonight_news_testing::LoopbackFeedServer;
using holonight_packages_application::DetailsOutcome;
using holonight_packages_application::SearchOutcome;
using holonight_packages_domain::RecordExtra;
using holonight_packages_domain::RecordLink;
using holonight_packages_domain::SourceErrorCode;
using holonight_packages_domain::SourceTrust;

class AurSourceTest : public ::testing::Test {
 protected:
  void SetUp() override { ASSERT_TRUE(directory_.isValid()); }

  [[nodiscard]] fs::path cacheDirectory() const { return fs::path(directory_.path().toStdString()) / "cache"; }

  std::unique_ptr<AurEngine> makeEngine(AurBase base) {
    return std::make_unique<AurEngine>(AurEngineOptions{
        .client = {.base = std::move(base), .limiter = rig_.limiter},
        .lookup = {
            .foreign = std::make_shared<FakeForeignSource>(),
            .store = std::make_shared<holonight_packages_persistence::JsonAurStatusStore>(cacheDirectory() /
                                                                                          "aur-status.json"),
            .compare = holonight_packages_backends::alpmVersionCompare,
            .enabled = [this] { return enabled_.load(); },
            .now = [] { return std::int64_t{1764400000}; },
        },
    });
  }

  template <typename Outcome, typename Call>
  std::optional<Outcome> await(Call call) {
    std::optional<Outcome> result;
    call([&result](Outcome outcome) { result = std::move(outcome); });
    EXPECT_FALSE(result.has_value()) << "done ran inside the call (REQ-F-002)";
    EXPECT_TRUE(QTest::qWaitFor([&result] { return result.has_value(); }, 10'000));
    return result;
  }

  QTemporaryDir directory_;
  ClientRig rig_{AurBase{}};  // only its limiter is used
  std::atomic<bool> enabled_{true};
  QObject context_;
};

TEST_F(AurSourceTest, DescriptorCarriesCanInstallTrueWhileEnabled) {
  const auto engine = makeEngine({.url = fixtureDirectoryUrl(), .rejection = {}});
  const AurSource source(engine.get(), [this] { return enabled_.load(); }, &context_);

  const auto descriptor = source.descriptor();
  EXPECT_EQ(descriptor.id, "aur");
  EXPECT_EQ(descriptor.label, "AUR");
  EXPECT_TRUE(descriptor.available);
  EXPECT_TRUE(descriptor.unavailable_reason.empty());
  EXPECT_EQ(descriptor.trust, SourceTrust::Community);
  EXPECT_TRUE(descriptor.remote);
  EXPECT_TRUE(descriptor.has_details);
  EXPECT_TRUE(descriptor.can_install);
  EXPECT_EQ(descriptor.trust_notice, kAurTrustNotice);
  EXPECT_NE(descriptor.updates_note.find("one package at a time"), std::string::npos);
  EXPECT_EQ(descriptor.install_note, "Building from the AUR is not available right now.");
  EXPECT_EQ(source.interactivePolicy().min_spacing, std::chrono::milliseconds{1000});
  EXPECT_EQ(source.interactivePolicy().min_query_length, 2U);

  enabled_ = false;
  EXPECT_FALSE(source.descriptor().available);
  EXPECT_EQ(source.descriptor().unavailable_reason, "AUR is disabled");
  EXPECT_FALSE(source.descriptor().can_install);
}

TEST_F(AurSourceTest, WithoutACacheDirectoryTheSourceIsUnavailableAndMakesNoRequest) {
  AurSource source(nullptr, [] { return true; }, nullptr);
  EXPECT_FALSE(source.descriptor().available);
  EXPECT_EQ(source.descriptor().unavailable_reason, "AUR needs a cache directory");
  EXPECT_FALSE(source.descriptor().can_install);

  const auto result = await<SearchOutcome>([&](auto done) { source.search("tool", &context_, std::move(done)); });
  ASSERT_TRUE(result && !result->has_value());
  EXPECT_EQ(result->error().code, SourceErrorCode::Unavailable);
}

TEST_F(AurSourceTest, DisabledSearchAndDetailsMakeNoRequest) {
  LoopbackFeedServer server;
  const auto engine = makeEngine({.url = server.url(QStringLiteral("/rpc/v5/")), .rejection = {}});
  AurSource source(engine.get(), [this] { return enabled_.load(); }, &context_);
  enabled_ = false;

  const auto search = await<SearchOutcome>([&](auto done) { source.search("tool", &context_, std::move(done)); });
  const auto details = await<DetailsOutcome>([&](auto done) { source.details("tool", &context_, std::move(done)); });

  ASSERT_TRUE(search && !search->has_value());
  EXPECT_EQ(search->error().code, SourceErrorCode::Disabled);
  EXPECT_EQ(search->error().message, "AUR is disabled");
  ASSERT_TRUE(details && !details->has_value());
  EXPECT_EQ(details->error().code, SourceErrorCode::Disabled);
  EXPECT_TRUE(server.requests().empty());
}

TEST_F(AurSourceTest, ASearchWritesNoFile) {
  const auto engine = makeEngine({.url = fixtureDirectoryUrl(), .rejection = {}});
  AurSource source(engine.get(), [this] { return enabled_.load(); }, &context_);

  const auto result = await<SearchOutcome>([&](auto done) { source.search("tool", &context_, std::move(done)); });

  ASSERT_TRUE(result && result->has_value());
  EXPECT_EQ((*result)->records.size(), 1U);
  EXPECT_TRUE(fs::is_empty(fs::path(directory_.path().toStdString())));  // REQ-F-028: no search cache
}

TEST_F(AurSourceTest, SearchRecordsAreSortedByPopularityAndCarryCommonFields) {
  LoopbackFeedServer server;
  server.script({
      holonight_news_testing::ok(R"({"version":5,"type":"search","resultcount":3,"results":[)"
                                 R"({"Name":"low","Version":"1","Popularity":0.5,"Maintainer":"a"},)"
                                 R"({"Name":"high","Version":"2","Popularity":9.5,"OutOfDate":1700000000},)"
                                 R"({"Name":"broken"}]})"),
  });
  const auto engine = makeEngine({.url = server.url(QStringLiteral("/rpc/v5/")), .rejection = {}});
  AurSource source(engine.get(), [this] { return enabled_.load(); }, &context_);

  const auto result = await<SearchOutcome>([&](auto done) { source.search("tool", &context_, std::move(done)); });

  ASSERT_TRUE(result && result->has_value()) << (result && !*result ? result->error().message : "");
  const auto& records = (*result)->records;
  ASSERT_EQ(records.size(), 2U);
  EXPECT_EQ((*result)->dropped, 1U);
  EXPECT_EQ(records[0].name, "high");
  EXPECT_TRUE(records[0].out_of_date);
  EXPECT_TRUE(records[0].orphan);
  EXPECT_EQ(records[0].rank, 9.5);
  EXPECT_EQ(records[1].name, "low");
  EXPECT_FALSE(records[1].orphan);
  EXPECT_FALSE(records[1].installed);
  EXPECT_EQ(records[1].trust, SourceTrust::Community);
  EXPECT_TRUE(server.requests().front().target.startsWith("/rpc/v5/search/tool?by=name-desc"));
}

TEST_F(AurSourceTest, DetailsCarryCommonFieldsAndExtras) {
  const auto engine = makeEngine({.url = fixtureDirectoryUrl(), .rejection = {}});
  AurSource source(engine.get(), [this] { return enabled_.load(); }, &context_);

  const auto result = await<DetailsOutcome>([&](auto done) { source.details("tool", &context_, std::move(done)); });

  ASSERT_TRUE(result && result->has_value()) << (result && !*result ? result->error().message : "");
  const auto& record = (*result)->record;
  EXPECT_EQ(record.name, "tool");
  EXPECT_EQ(record.id, "tool");
  EXPECT_EQ(record.version, "1.1-1");
  EXPECT_EQ(record.description, "A tool");
  EXPECT_FALSE(record.orphan);
  EXPECT_FALSE(record.out_of_date);
  ASSERT_EQ(record.links.size(), 2U);
  EXPECT_EQ(record.links[0].label, "View on AUR");
  EXPECT_TRUE(record.links[0].url.ends_with("/packages/tool"));
  EXPECT_EQ(record.links[1].label, "View PKGBUILD");
  EXPECT_TRUE(record.links[1].url.ends_with("PKGBUILD?h=tool"));
  for (const RecordLink& link : record.links) {
    EXPECT_TRUE(link.url.starts_with("https://")) << link.url;
  }

  std::vector<std::pair<std::string, std::string>> facts;
  for (const RecordExtra& extra : (*result)->extras) {
    facts.emplace_back(extra.label, extra.value);
  }
  EXPECT_EQ(facts, (std::vector<std::pair<std::string, std::string>>{
                       {"Maintainer", "alice"},
                       {"Votes", "42"},
                       {"Popularity", "1.25"},
                       {"First submitted", "2020-09-13"},
                       {"Last modified", "2025-11-24"},
                       {"Upstream URL", "https://tool.example"},
                       {"Licences", "MIT"},
                       {"Depends", "glibc"},
                       {"Make dependencies", "cmake"},
                       {"Optional dependencies", "bash: completion"},
                   }));
}

TEST(AurExtrasTest, AnOrphanSplitPackageShowsOrphanOutOfDateAndThePackageBase) {
  const AurPackage package{
      .name = "split-a",
      .version = "1-1",
      .package_base = "split",
      .out_of_date = 1764300000,
  };
  const auto extras = aurExtras(package);
  const auto value = [&extras](const std::string& key) {
    const auto found = std::ranges::find(extras, key, &RecordExtra::key);
    return found == extras.end() ? std::string("<absent>") : found->value;
  };
  EXPECT_EQ(value("maintainer"), "Orphan");
  EXPECT_EQ(value("out_of_date"), "2025-11-28");
  EXPECT_EQ(value("package_base"), "split");
  EXPECT_EQ(value("upstream_url"), "<absent>");
  EXPECT_EQ(value("depends"), "<absent>");

  const auto record = toExternalRecord(package);
  EXPECT_TRUE(record.orphan);
  EXPECT_TRUE(record.out_of_date);
  EXPECT_TRUE(record.links[1].url.ends_with("PKGBUILD?h=split"));
}

TEST(AurExtrasTest, LinkNamesArePercentEncoded) {
  const auto record = toExternalRecord(AurPackage{.name = "c++ lib", .version = "1"});
  EXPECT_TRUE(record.links[0].url.ends_with("/packages/c%2B%2B%20lib")) << record.links[0].url;
}

TEST_F(AurSourceTest, DetailsForAnUnknownNameIsNotFound) {
  LoopbackFeedServer server;
  server.script({holonight_news_testing::ok(R"({"version":5,"type":"multiinfo","resultcount":0,"results":[]})")});
  const auto engine = makeEngine({.url = server.url(QStringLiteral("/rpc/v5/")), .rejection = {}});
  AurSource source(engine.get(), [this] { return enabled_.load(); }, &context_);

  const auto result = await<DetailsOutcome>([&](auto done) { source.details("ghost", &context_, std::move(done)); });

  ASSERT_TRUE(result && !result->has_value());
  EXPECT_EQ(result->error().code, SourceErrorCode::NotFound);
}

TEST_F(AurSourceTest, FailuresMapToSourceErrors) {
  LoopbackFeedServer server;
  server.script({holonight_news_testing::status(429, "Too Many Requests", {{"Retry-After", "30"}})});
  const auto engine = makeEngine({.url = server.url(QStringLiteral("/rpc/v5/")), .rejection = {}});
  AurSource source(engine.get(), [this] { return enabled_.load(); }, &context_);

  const auto result = await<SearchOutcome>([&](auto done) { source.search("tool", &context_, std::move(done)); });

  ASSERT_TRUE(result && !result->has_value());
  EXPECT_EQ(result->error().code, SourceErrorCode::RateLimited);
  EXPECT_TRUE(result->error().retry_at.has_value());
}

// DESIGN 7: the engine runs on its own thread and the reply comes back on the context's thread.
TEST_F(AurSourceTest, TheEngineWorksOnItsThreadAndRepliesOnTheContextThread) {
  QThread worker;
  worker.setObjectName(QStringLiteral("aur"));
  auto engine = makeEngine({.url = fixtureDirectoryUrl(), .rejection = {}});
  engine->moveToThread(&worker);
  worker.start();
  AurSource source(engine.get(), [this] { return enabled_.load(); }, &context_);

  QThread* reply_thread = nullptr;
  const auto result = await<SearchOutcome>([&](auto done) {
    source.search("tool", &context_, [&reply_thread, done = std::move(done)](SearchOutcome outcome) {
      reply_thread = QThread::currentThread();
      done(std::move(outcome));
    });
  });

  EXPECT_TRUE(result && result->has_value());
  EXPECT_EQ(reply_thread, QThread::currentThread());
  QMetaObject::invokeMethod(engine.release(), &QObject::deleteLater, Qt::QueuedConnection);
  worker.quit();
  worker.wait();
}

TEST_F(AurSourceTest, OptOutAfterDispatchRefusesTransportAdmission) {
  LoopbackFeedServer server;
  auto engine = makeEngine({.url = server.url(QStringLiteral("/rpc/v5/")), .rejection = {}});
  AurSource source(engine.get(), [this] { return enabled_.load(); }, &context_);
  bool refused = false;
  const auto result = await<SearchOutcome>([&](auto done) {
    source.search("tool", &context_, std::move(done), [&](auto start) { refused = !start; });
    enabled_ = false;
  });
  ASSERT_TRUE(result && !result->has_value());
  EXPECT_EQ(result->error().code, SourceErrorCode::Disabled);
  EXPECT_TRUE(refused);
  EXPECT_TRUE(server.requests().empty());
}

TEST_F(AurSourceTest, DestroyedReceiverDoesNotGetALateReply) {
  LoopbackFeedServer server;
  server.script({{.stall = true}});
  auto engine = makeEngine({.url = server.url(QStringLiteral("/rpc/v5/")), .rejection = {}});
  AurSource source(engine.get(), [this] { return enabled_.load(); }, &context_);
  auto receiver = std::make_unique<QObject>();
  bool replied = false;
  source.search("tool", receiver.get(), [&](SearchOutcome) { replied = true; });
  ASSERT_TRUE(QTest::qWaitFor([&] { return server.requests().size() == 1; }, 2000));
  receiver.reset();
  ASSERT_TRUE(server.releaseStalled(holonight_news_testing::ok(holonight_aur_testing::searchBody())));
  server.script({holonight_news_testing::ok(holonight_aur_testing::searchBody())});
  EXPECT_TRUE(await<SearchOutcome>([&](auto done) { source.search("tool", &context_, std::move(done)); }));
  EXPECT_FALSE(replied);
}

TEST_F(AurSourceTest, ALookupDuringALookupCoalescesIntoOneFollowUp) {
  LoopbackFeedServer server;
  server.script({holonight_news_testing::ok(R"({"version":5,"type":"multiinfo","resultcount":0,"results":[]})")});
  auto foreign = std::make_shared<FakeForeignSource>(
      std::vector<holonight_packages_domain::ForeignPackage>{{.name = "tool", .version = "1-1"}});
  AurEngine engine(AurEngineOptions{
      .client = {.base = {.url = server.url(QStringLiteral("/rpc/v5/")), .rejection = {}}, .limiter = rig_.limiter},
      .lookup = {
          .foreign = foreign,
          .store = std::make_shared<holonight_packages_persistence::JsonAurStatusStore>(cacheDirectory() /
                                                                                        "aur-status.json"),
          .compare = holonight_packages_backends::alpmVersionCompare,
          .enabled = [] { return true; },
          .now = [] { return std::int64_t{1764400000}; },
      },
  });
  int finished = 0;
  QObject::connect(&engine, &AurEngine::lookupFinished, [&finished] { ++finished; });

  engine.runLookup();
  engine.runLookup();
  engine.runLookup();
  ASSERT_TRUE(QTest::qWaitFor([&finished] { return finished == 2; }, 10'000));
  QTest::qWait(200);

  EXPECT_EQ(finished, 2);
  EXPECT_EQ(foreign->calls(), 2);
  EXPECT_EQ(server.requests().size(), 2U);
}

// aur-build-workflow REQ-F-022, D-21.
TEST_F(AurSourceTest, TheNoticeStatesTheFourFacts) {
  const auto engine = makeEngine({.url = fixtureDirectoryUrl(), .rejection = {}});
  const AurSource source(engine.get(), [this] { return enabled_.load(); }, &context_);
  const std::string notice = source.descriptor().trust_notice;
  for (const char* fact : {
           "user-written build recipes",
           "not reviewed by Arch Linux",
           "run or install as root when the package is installed",
           "The build sandbox does not protect the install step",
       }) {
    EXPECT_NE(notice.find(fact), std::string::npos) << fact;
  }
}

}  // namespace
}  // namespace holonight_packages_aur
