// external-sources-aur REQ-F-044, REQ-F-046, REQ-F-047, REQ-F-051, REQ-C-007 (DESIGN 5.4): the AUR client against a
// loopback server. The production URL is only built, never requested.
#include "aur_test_support.h"
#include "loopback_feed_server.h"

#include <QUrlQuery>

#include <chrono>
#include <gtest/gtest.h>
#include <string>
#include <vector>

namespace holonight_packages_aur {
namespace {

using holonight_aur_testing::await;
using holonight_aur_testing::ClientRig;
using holonight_aur_testing::multiinfoBody;
using holonight_aur_testing::paddedBody;
using holonight_aur_testing::searchBody;
using holonight_news_testing::LoopbackFeedServer;
using holonight_news_testing::ok;
using holonight_news_testing::ScriptedResponse;
using holonight_news_testing::status;
using Kind = AurRequestFailure::Kind;
using std::chrono::milliseconds;
using std::chrono::minutes;
using std::chrono::seconds;

AurBase loopbackBase(const LoopbackFeedServer& server) {
  return {.url = server.url(QStringLiteral("/rpc/v5/")), .rejection = {}};
}

std::int64_t unixSeconds(std::chrono::system_clock::time_point time) {
  return std::chrono::duration_cast<seconds>(time.time_since_epoch()).count();
}

std::string failureText(const std::optional<AurResult>& result) {
  return result && !result->has_value() ? result->error().text : std::string("<no failure>");
}

TEST(AurClientTest, TheProductionRequestIsHttpsToTheAurHost) {
  const AurBase base = resolveAurBase([](std::string_view) { return std::nullopt; });
  ASSERT_TRUE(base.rejection.empty());

  const std::vector<std::string> names{"tool", "c++-lib", "a b"};
  const QUrl info = infoRequestUrl(base.url, names);
  EXPECT_EQ(info.scheme(), u"https");
  EXPECT_EQ(info.host(), u"aur.archlinux.org");
  EXPECT_EQ(info.path(), u"/rpc/v5/info");
  QStringList values;
  for (const auto& [key, value] : QUrlQuery(info).queryItems(QUrl::FullyDecoded)) {
    EXPECT_EQ(key, u"arg[]");
    values.append(value);
  }
  EXPECT_EQ(values, (QStringList{QStringLiteral("tool"), QStringLiteral("c++-lib"), QStringLiteral("a b")}));

  const QUrl search = searchRequestUrl(base.url, "a/b c");
  EXPECT_EQ(search.scheme(), u"https");
  EXPECT_EQ(search.host(), u"aur.archlinux.org");
  EXPECT_EQ(search.toString(QUrl::FullyEncoded), u"https://aur.archlinux.org/rpc/v5/search/a%2Fb%20c?by=name-desc");
}

TEST(AurClientTest, OnlyHttpsRedirectsToTheAurHostAreAllowed) {
  EXPECT_TRUE(aurRedirectAllowed(QUrl(QStringLiteral("https://aur.archlinux.org/rpc/v5/info"))));
  EXPECT_FALSE(aurRedirectAllowed(QUrl(QStringLiteral("http://aur.archlinux.org/rpc/v5/info"))));
  EXPECT_FALSE(aurRedirectAllowed(QUrl(QStringLiteral("https://aur.archlinux.org.example/"))));
  EXPECT_FALSE(aurRedirectAllowed(QUrl(QStringLiteral("http://127.0.0.1/rpc/v5/info"))));
}

TEST(AurClientTest, ARedirectToAForeignHostIsRejectedWithoutASecondRequest) {
  LoopbackFeedServer server;
  server.script({status(302, "Found", {{"Location", server.url(QStringLiteral("/elsewhere")).toEncoded()}})});
  ClientRig rig(loopbackBase(server));

  const auto result = await([&](auto done) { rig.client.search("tool", std::move(done)); });

  ASSERT_TRUE(result && !result->has_value());
  EXPECT_EQ(result->error().text, "redirect rejected");
  EXPECT_EQ(server.requests().size(), 1U);
}

TEST(AurClientTest, AStalledServerAbortsAtTheInjectedTimeoutAndKeepsTheStatus) {
  LoopbackFeedServer server;
  ScriptedResponse stalled;
  stalled.stall = true;
  server.script({stalled});
  ClientRig rig(loopbackBase(server), milliseconds{200});

  const auto started = std::chrono::steady_clock::now();
  const auto result = await([&](auto done) { rig.client.multiinfo({"tool"}, std::move(done)); });
  const auto elapsed = std::chrono::steady_clock::now() - started;

  ASSERT_TRUE(result && !result->has_value());
  EXPECT_EQ(result->error().kind, Kind::Network);
  EXPECT_EQ(result->error().text, "request timeout");
  EXPECT_LT(elapsed, seconds{3});
}

TEST(AurClientTest, ProductionTimeoutsAre10And5Seconds) {
  EXPECT_EQ(kAurInfoTimeout, seconds{10});
  EXPECT_EQ(kAurSearchTimeout, seconds{5});
  const AurClientOptions defaults;
  EXPECT_EQ(defaults.info_timeout, seconds{10});
  EXPECT_EQ(defaults.search_timeout, seconds{5});
  EXPECT_EQ(defaults.info_max_bytes, 4'194'304U);
  EXPECT_EQ(defaults.search_max_bytes, 2'097'152U);
}

TEST(AurClientTest, InfoBodyOf4MiBIsAcceptedAndPlusOneRejectedWithLengthAndChunked) {
  constexpr qsizetype kInfoCap = 4'194'304;
  for (const bool chunked : {false, true}) {
    LoopbackFeedServer server;
    ScriptedResponse exact = ok(paddedBody(kInfoCap));
    exact.chunked = chunked;
    ScriptedResponse over = ok(paddedBody(kInfoCap + 1));
    over.chunked = chunked;
    server.script({exact, over});
    ClientRig rig(loopbackBase(server));

    const auto accepted = await([&](auto done) { rig.client.multiinfo({"tool"}, std::move(done)); });
    ASSERT_TRUE(accepted.has_value());
    EXPECT_TRUE(accepted->has_value()) << "chunked=" << chunked << ": " << failureText(accepted);

    const auto rejected = await([&](auto done) { rig.client.multiinfo({"tool"}, std::move(done)); });
    ASSERT_TRUE(rejected && !rejected->has_value()) << "chunked=" << chunked;
    EXPECT_EQ(rejected->error().text, "response larger than 4 MiB") << "chunked=" << chunked;
  }
}

TEST(AurClientTest, SearchBodyPlusOneByteIsRejectedNamingTheLimit) {
  LoopbackFeedServer server;
  server.script({ok(paddedBody(2'097'152 + 1, "search"))});
  ClientRig rig(loopbackBase(server));

  const auto result = await([&](auto done) { rig.client.search("tool", std::move(done)); });

  ASSERT_TRUE(result && !result->has_value());
  EXPECT_EQ(result->error().text, "response larger than 2 MiB");
}

TEST(AurClientTest, A429WithRetryAfter120BacksOffAndSendsNothingMore) {
  LoopbackFeedServer server;
  server.script({status(429, "Too Many Requests", {{"Retry-After", "120"}}), ok(searchBody())});
  ClientRig rig(loopbackBase(server));
  const auto answered = rig.clock->now();

  const auto limited = await([&](auto done) { rig.client.search("tool", std::move(done)); });
  ASSERT_TRUE(limited && !limited->has_value());
  EXPECT_EQ(limited->error().kind, Kind::RateLimited);
  EXPECT_EQ(limited->error().retry_at, unixSeconds(answered + seconds{120}));
  EXPECT_NE(limited->error().text.find("429"), std::string::npos);

  rig.clock->advance(seconds{119});
  const auto refused = await([&](auto done) { rig.client.search("tool", std::move(done)); });
  ASSERT_TRUE(refused && !refused->has_value());
  EXPECT_EQ(refused->error().kind, Kind::RateLimited);
  EXPECT_EQ(refused->error().retry_at, unixSeconds(answered + seconds{120}));
  EXPECT_EQ(server.requests().size(), 1U);

  rig.clock->advance(seconds{1});
  const auto resumed = await([&](auto done) { rig.client.search("tool", std::move(done)); });
  EXPECT_TRUE(resumed && resumed->has_value()) << failureText(resumed);
  EXPECT_EQ(server.requests().size(), 2U);
}

TEST(AurClientTest, A503WithoutRetryAfterBacksOffFor15Minutes) {
  LoopbackFeedServer server;
  server.script({status(503, "Service Unavailable"), ok(multiinfoBody())});
  ClientRig rig(loopbackBase(server));
  const auto answered = rig.clock->now();

  const auto limited = await([&](auto done) { rig.client.multiinfo({"tool"}, std::move(done)); });
  ASSERT_TRUE(limited && !limited->has_value());
  EXPECT_EQ(limited->error().kind, Kind::RateLimited);
  EXPECT_EQ(limited->error().text, "HTTP 503");
  EXPECT_EQ(limited->error().retry_at, unixSeconds(answered + minutes{15}));

  rig.clock->advance(minutes{15} - seconds{1});
  const auto refused = await([&](auto done) { rig.client.multiinfo({"tool"}, std::move(done)); });
  ASSERT_TRUE(refused && !refused->has_value());
  EXPECT_EQ(refused->error().kind, Kind::RateLimited);
  EXPECT_EQ(server.requests().size(), 1U);
}

TEST(AurClientTest, AnHttpDateRetryAfterGetsTheDefaultBackoff) {
  LoopbackFeedServer server;
  server.script({status(429, "Too Many Requests", {{"Retry-After", "Wed, 21 Oct 2026 07:28:00 GMT"}})});
  ClientRig rig(loopbackBase(server));
  const auto answered = rig.clock->now();

  const auto limited = await([&](auto done) { rig.client.search("tool", std::move(done)); });
  ASSERT_TRUE(limited && !limited->has_value());
  EXPECT_EQ(limited->error().retry_at, unixSeconds(answered + minutes{15}));
}

TEST(AurClientTest, AnotherStatusFailsWithTheCodeAndNoBackoff) {
  LoopbackFeedServer server;
  server.script({status(500, "Internal Server Error"), ok(searchBody())});
  ClientRig rig(loopbackBase(server));

  const auto failed = await([&](auto done) { rig.client.search("tool", std::move(done)); });
  ASSERT_TRUE(failed && !failed->has_value());
  EXPECT_EQ(failed->error().kind, Kind::Network);
  EXPECT_EQ(failed->error().text, "HTTP 500");
  const auto next = await([&](auto done) { rig.client.search("tool", std::move(done)); });
  EXPECT_TRUE(next && next->has_value()) << failureText(next);
}

TEST(AurClientTest, AnAurErrorAndAMalformedBodyAreDistinguished) {
  LoopbackFeedServer server;
  server.script({
      ok(R"({"version":5,"type":"error","resultcount":0,"results":[],"error":"Too many package results."})"),
      ok(R"({"version":5,"type":"search","resultcount":"1","results":[]})"),
  });
  ClientRig rig(loopbackBase(server));

  const auto remote = await([&](auto done) { rig.client.search("t", std::move(done)); });
  ASSERT_TRUE(remote && !remote->has_value());
  EXPECT_EQ(remote->error().kind, Kind::Remote);
  EXPECT_EQ(remote->error().text, "AUR error: Too many package results.");

  const auto malformed = await([&](auto done) { rig.client.search("t", std::move(done)); });
  ASSERT_TRUE(malformed && !malformed->has_value());
  EXPECT_EQ(malformed->error().kind, Kind::BadResponse);
  EXPECT_EQ(malformed->error().text, "malformed response: resultcount");
}

TEST(AurClientTest, ASpentBudgetSendsNothing) {
  LoopbackFeedServer server;
  server.script({ok(searchBody())});
  ClientRig rig(loopbackBase(server));
  for (std::size_t index = 0; index < holonight_packages_application::RequestLimiter::kDailyBudget; ++index) {
    ASSERT_TRUE(rig.limiter->tryAcquire().has_value());
  }

  const auto refused = await([&](auto done) { rig.client.search("tool", std::move(done)); });

  ASSERT_TRUE(refused && !refused->has_value());
  EXPECT_EQ(refused->error().kind, Kind::RateLimited);
  EXPECT_EQ(refused->error().text, "request budget reached");
  EXPECT_TRUE(refused->error().retry_at.has_value());
  EXPECT_TRUE(server.requests().empty());
}

TEST(AurClientTest, InteractiveTransferCanFinishDuringAStalledLookup) {
  LoopbackFeedServer server;
  server.script({{.stall = true}, ok(searchBody())});
  ClientRig rig(loopbackBase(server));

  bool lookup_done = false;
  rig.client.multiinfo({"a"}, [&](AurResult) { lookup_done = true; });
  ASSERT_TRUE(QTest::qWaitFor([&] { return server.requests().size() == 1; }, 2000));
  const auto result = await([&](auto done) { rig.client.search("tool", std::move(done)); });
  ASSERT_TRUE(result && result->has_value());
  EXPECT_FALSE(lookup_done);
  EXPECT_EQ(server.requests().size(), 2U);
}

TEST(AurClientTest, BackoffUsesHeadersEvenWhenTheBodyExceedsTheCapOrStalls) {
  for (const int code : {429, 503}) {
    for (const bool stalled : {false, true}) {
      LoopbackFeedServer server;
      auto response = status(code, "Try later", {{"Retry-After", "120"}});
      if (stalled) {
        response.headers.emplace_back("Content-Length", "64");
        response.stall_after_headers = true;
      } else {
        response.body = QByteArray(1024, 'x');
      }
      server.script({response});
      ClientRig rig(loopbackBase(server));
      AurClient client({.base = loopbackBase(server),
                        .search_timeout = std::chrono::milliseconds{500},
                        .search_max_bytes = 128,
                        .limiter = rig.limiter});
      const auto result = await([&](auto done) { client.search("tool", std::move(done)); });
      ASSERT_TRUE(result && !result->has_value());
      EXPECT_EQ(result->error().kind, Kind::RateLimited);
      EXPECT_TRUE(result->error().retry_at.has_value());
    }
  }
}

}  // namespace
}  // namespace holonight_packages_aur
