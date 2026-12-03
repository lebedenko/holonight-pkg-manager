// arch-news-matching REQ-F-002..005, 007, 009, 014..016, 018, 019, 043, 044, 047..050: the Arch News fetcher against a
// loopback server and file:// fixtures. No test reaches the internet (REQ-C-007).
#include "holonight_packages_backends/arch_news_fetcher.h"

#include "arch_news_reply.h"
#include "holonight_packages_persistence/cache_locations.h"
#include "loopback_feed_server.h"
#include "news_fixtures.h"

#include <QSignalSpy>
#include <QTcpServer>
#include <QTemporaryDir>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <memory>
#include <sstream>
#include <string>

namespace holonight_packages_backends {
namespace {

TEST(ArchNewsReplyTest, OnlyTransportSuccessCanUpdateOrRenewTheCache) {
  using holonight_packages_backends::detail::classifyNewsReply;
  using holonight_packages_backends::detail::NewsReply;
  for (bool conditional : {false, true}) {
    EXPECT_EQ(classifyNewsReply(200, QNetworkReply::NoError, conditional), NewsReply::Feed);
    EXPECT_EQ(classifyNewsReply(304, QNetworkReply::NoError, conditional),
              conditional ? NewsReply::NotModified : NewsReply::HttpFailure);
    for (auto error : {QNetworkReply::RemoteHostClosedError, QNetworkReply::UnknownContentError,
                       QNetworkReply::ProtocolFailure, QNetworkReply::ServiceUnavailableError}) {
      EXPECT_EQ(classifyNewsReply(200, error, conditional), NewsReply::NetworkFailure);
      EXPECT_EQ(classifyNewsReply(304, error, conditional), NewsReply::NetworkFailure);
    }
    EXPECT_EQ(classifyNewsReply(503, QNetworkReply::ServiceUnavailableError, conditional), NewsReply::HttpFailure);
    EXPECT_EQ(classifyNewsReply(0, QNetworkReply::ConnectionRefusedError, conditional), NewsReply::NetworkFailure);
  }
}

namespace fs = std::filesystem;
using holonight_news_testing::CountingNewsStore;
using holonight_news_testing::LoopbackFeedServer;
using holonight_news_testing::ok;
using holonight_news_testing::rssFeed;
using holonight_news_testing::rssItem;
using holonight_news_testing::ScriptedResponse;
using holonight_news_testing::status;
using holonight_packages_domain::NewsCache;
using holonight_packages_domain::NewsTime;
using std::chrono::hours;

constexpr NewsTime kNow{std::chrono::sys_days{std::chrono::year{2026} / 12 / 3}};

std::string slurp(const fs::path& path) {
  std::ifstream input(path, std::ios::binary);
  std::stringstream buffer;
  buffer << input.rdbuf();
  return buffer.str();
}

class NewsFetchTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(directory_.isValid());
    ASSERT_TRUE(server_.listening());
    store_ = std::make_shared<CountingNewsStore>(base() / "cache" / "arch-news.json");
  }

  [[nodiscard]] fs::path base() const { return {directory_.path().toStdString()}; }

  // Runs one fetch to completion and returns its result.
  NewsFetchResult run(const QUrl& url, std::chrono::milliseconds timeout = std::chrono::seconds{5}) {
    ArchNewsFetcher fetcher({.url = url,
                             .url_rejection = rejection_,
                             .timeout = timeout,
                             .now = [this] { return now_; },
                             .enabled = [this] { return enabled_; },
                             .store = store_});
    QSignalSpy spy(&fetcher, &ArchNewsFetcher::finished);
    fetcher.fetch();
    if (spy.isEmpty()) {
      EXPECT_TRUE(spy.wait(10'000));
    }
    EXPECT_EQ(spy.size(), 1);
    return spy.isEmpty() ? NewsFetchResult{} : spy.front().front().value<NewsFetchResult>();
  }
  NewsFetchResult run() { return run(server_.url()); }

  void seed() {  // a successful first fetch with two items and both validators
    server_.script({ok(rssFeed(rssItem("a", "A") + rssItem("b", "B")),
                       {{"ETag", "\"tag-1\""}, {"Last-Modified", "Tue, 02 Dec 2026 08:12:00 GMT"}})});
    ASSERT_EQ(run().outcome, NewsFetchOutcome::Updated);
  }

  QTemporaryDir directory_;
  LoopbackFeedServer server_;
  std::shared_ptr<CountingNewsStore> store_;
  NewsTime now_ = kNow;
  bool enabled_ = true;
  std::string rejection_;
};

// ---- 200 and 304 (REQ-F-002..004) ----

TEST_F(NewsFetchTest, Answer200StoresItemsValidatorsAndTimes) {
  seed();
  const NewsCache cache = store_->cache();
  ASSERT_EQ(cache.items.size(), 2U);
  EXPECT_EQ(cache.etag, "\"tag-1\"");
  EXPECT_EQ(cache.last_modified, "Tue, 02 Dec 2026 08:12:00 GMT");
  EXPECT_EQ(cache.checked_at, kNow);
  EXPECT_EQ(cache.fetched_at, kNow);
  EXPECT_TRUE(cache.last_error.empty());
  EXPECT_EQ(server_.requests().front().target, "/feeds/news/");
}

TEST_F(NewsFetchTest, NoValidatorsSendsNoConditionalHeaders) {
  seed();
  EXPECT_FALSE(server_.requests().front().headers.contains("if-none-match"));
  EXPECT_FALSE(server_.requests().front().headers.contains("if-modified-since"));
}

TEST_F(NewsFetchTest, SecondFetchSendsStoredValidators) {
  seed();
  server_.script({status(304, "Not Modified")});
  now_ = kNow + hours{6};
  EXPECT_EQ(run().outcome, NewsFetchOutcome::NotModified);
  ASSERT_EQ(server_.requests().size(), 2U);
  EXPECT_EQ(server_.requests()[1].headers.value("if-none-match"), "\"tag-1\"");
  EXPECT_EQ(server_.requests()[1].headers.value("if-modified-since"), "Tue, 02 Dec 2026 08:12:00 GMT");
}

TEST_F(NewsFetchTest, Answer304KeepsItemsAndFetchedAt) {
  seed();
  const NewsCache before = store_->cache();
  server_.script({status(304, "Not Modified")});
  now_ = kNow + hours{6};
  const NewsFetchResult result = run();
  EXPECT_EQ(result.outcome, NewsFetchOutcome::NotModified);
  EXPECT_TRUE(result.wrote);
  const NewsCache after = store_->cache();
  EXPECT_EQ(after.items, before.items);
  EXPECT_EQ(after.fetched_at, before.fetched_at);
  EXPECT_EQ(after.etag, before.etag);
  EXPECT_EQ(after.last_modified, before.last_modified);
  EXPECT_EQ(after.checked_at, kNow + hours{6});
}

TEST_F(NewsFetchTest, RequestHeadersAreOnTheAllowList) {
  seed();
  server_.script({status(304, "Not Modified")});
  (void)run();
  for (const auto& request : server_.requests()) {
    for (const QByteArray& name : request.headers.keys()) {
      EXPECT_TRUE(name == "host" || name == "user-agent" || name == "accept" || name == "accept-encoding" ||
                  name == "accept-language" || name == "connection" || name == "if-none-match" ||
                  name == "if-modified-since")
          << name.toStdString();
    }
    EXPECT_EQ(request.headers.value("user-agent"), "holonight-packaged");
    EXPECT_EQ(request.headers.value("accept-encoding"), "identity");
    EXPECT_EQ(request.headers.value("accept-language"), "en");
    EXPECT_FALSE(request.headers.contains("cookie"));
  }
}

// ---- Failures (REQ-F-005, 007, 014..016, 043, 044) ----

TEST_F(NewsFetchTest, Status503KeepsItemsAndSetsLastError) {
  seed();
  const NewsCache before = store_->cache();
  server_.script({status(503, "Service Unavailable")});
  now_ = kNow + hours{1};
  const NewsFetchResult result = run();
  EXPECT_EQ(result.outcome, NewsFetchOutcome::Failed);
  EXPECT_EQ(result.detail, "HTTP 503");
  const NewsCache after = store_->cache();
  EXPECT_EQ(after.items, before.items);
  EXPECT_EQ(after.last_error, "HTTP 503");
}

TEST_F(NewsFetchTest, FailureKeepsPreviousTimes) {
  seed();
  server_.script({status(500, "Internal Server Error")});
  now_ = kNow + hours{1};
  (void)run();
  const NewsCache after = store_->cache();
  EXPECT_EQ(after.checked_at, kNow);
  EXPECT_EQ(after.fetched_at, kNow);
  EXPECT_EQ(after.etag, "\"tag-1\"");
}

TEST_F(NewsFetchTest, ConnectionRefusedKeepsItems) {
  seed();
  const NewsCache before = store_->cache();
  QTcpServer closed;
  ASSERT_TRUE(closed.listen(QHostAddress::LocalHost, 0));
  const quint16 port = closed.serverPort();
  closed.close();
  const NewsFetchResult result = run(QUrl(QStringLiteral("http://127.0.0.1:%1/feeds/news/").arg(port)));
  EXPECT_EQ(result.outcome, NewsFetchOutcome::Failed);
  EXPECT_TRUE(result.detail.starts_with("network error: ")) << result.detail;
  EXPECT_EQ(store_->cache().items, before.items);
  EXPECT_EQ(store_->cache().last_error, result.detail);
}

TEST_F(NewsFetchTest, StalledServerAbortsAtTheInjectedTimeout) {
  seed();
  const NewsCache before = store_->cache();
  ScriptedResponse stall;
  stall.stall = true;
  server_.script({stall});
  const auto started = std::chrono::steady_clock::now();
  const NewsFetchResult result = run(server_.url(), std::chrono::milliseconds{200});
  EXPECT_LT(std::chrono::steady_clock::now() - started, std::chrono::seconds{5});
  EXPECT_EQ(result.detail, "request timeout");
  EXPECT_EQ(store_->cache().items, before.items);
}

TEST(NewsFetch, ProductionTimeoutIs15Seconds) { EXPECT_EQ(kArchNewsTimeout, std::chrono::seconds{15}); }

TEST_F(NewsFetchTest, OneMiBIsAcceptedAndOneMiBPlusOneIsRejected) {
  // A valid feed padded with an XML comment to an exact size.
  const auto padded = [](qsizetype size) {
    QByteArray feed = rssFeed(rssItem("a", "A"));
    const QByteArray open = "<!--";
    const QByteArray close = "-->";
    feed.append(open + QByteArray(size - feed.size() - open.size() - close.size(), 'x') + close);
    return feed;
  };
  for (const bool chunked : {false, true}) {
    ScriptedResponse exact = ok(padded(static_cast<qsizetype>(kArchNewsMaxBytes)));
    exact.chunked = chunked;
    server_.script({exact});
    EXPECT_EQ(run().outcome, NewsFetchOutcome::Updated) << "chunked " << chunked;

    ScriptedResponse over = ok(padded(static_cast<qsizetype>(kArchNewsMaxBytes) + 1));
    over.chunked = chunked;
    server_.script({over});
    const NewsFetchResult result = run();
    EXPECT_EQ(result.detail, "response larger than 1 MiB") << "chunked " << chunked;
  }
}

TEST_F(NewsFetchTest, EmptyBodyKeepsItems) {
  seed();
  const NewsCache before = store_->cache();
  server_.script({ok({})});
  const NewsFetchResult result = run();
  EXPECT_EQ(result.detail, "malformed feed: malformed XML");
  EXPECT_EQ(store_->cache().items, before.items);
}

TEST_F(NewsFetchTest, MalformedFeedKeepsItems) {
  seed();
  const NewsCache before = store_->cache();
  server_.script({ok("<rss><channel><item>")});
  EXPECT_TRUE(run().detail.starts_with("malformed feed: "));
  EXPECT_EQ(store_->cache().items, before.items);
}

TEST_F(NewsFetchTest, SameFeedTwiceWritesTwiceWithLaterCheckedAt) {
  server_.script({ok(rssFeed(rssItem("a", "A")))});
  (void)run();
  const NewsCache first = store_->cache();
  now_ = kNow + hours{6};
  (void)run();
  EXPECT_EQ(store_->writes(), 2);
  const NewsCache second = store_->cache();
  EXPECT_EQ(second.items, first.items);
  EXPECT_EQ(second.checked_at, kNow + hours{6});
}

TEST_F(NewsFetchTest, TwoConsecutive503WriteOnce) {
  seed();
  server_.script({status(503, "Service Unavailable")});
  (void)run();
  (void)run();
  EXPECT_EQ(store_->writes(), 2);  // the seed and the first failure
  EXPECT_EQ(server_.requests().size(), 3U);
}

TEST_F(NewsFetchTest, AFirstFailureCreatesTheFile) {
  server_.script({status(503, "Service Unavailable")});
  (void)run();
  ASSERT_TRUE(fs::exists(store_->file()));
  EXPECT_EQ(store_->cache().last_error, "HTTP 503");
  EXPECT_FALSE(store_->cache().checked_at.has_value());
}

TEST_F(NewsFetchTest, CorruptCacheIsReplacedByTheNextSuccess) {
  fs::create_directories(store_->file().parent_path());
  std::ofstream(store_->file()) << "{ not json";
  server_.script({ok(rssFeed(rssItem("a", "A")))});
  EXPECT_EQ(run().outcome, NewsFetchOutcome::Updated);
  EXPECT_EQ(store_->cache().items.size(), 1U);
}

// ---- Redirects and the URL (REQ-F-047..049) ----

TEST_F(NewsFetchTest, RedirectToHttpIsRejected) {
  seed();
  server_.script({status(302, "Found", {{"Location", server_.url(QStringLiteral("/moved/")).toEncoded()}})});
  const NewsFetchResult result = run();
  EXPECT_EQ(result.detail, "redirect rejected");
  EXPECT_EQ(server_.requests().size(), 2U);  // no request to the redirect target
}

TEST_F(NewsFetchTest, FileUrlReadsTheFixture) {
  const fs::path feed = base() / "feed.xml";
  std::ofstream(feed) << rssFeed(rssItem("a", "A") + rssItem("b", "B")).toStdString();
  EXPECT_EQ(run(QUrl::fromLocalFile(QString::fromStdString(feed.string()))).outcome, NewsFetchOutcome::Updated);
  EXPECT_EQ(store_->cache().items.size(), 2U);
  EXPECT_TRUE(server_.requests().empty());
}

TEST_F(NewsFetchTest, RejectedOverrideMakesNoRequest) {
  rejection_ = std::string(news_failure::kOverride);
  const NewsFetchResult result = run(QUrl());
  EXPECT_EQ(result.detail, "feed URL override rejected");
  EXPECT_EQ(store_->cache().last_error, "feed URL override rejected");
  EXPECT_TRUE(server_.requests().empty());
}

// ---- Disabled (REQ-F-018, 019) and location (REQ-F-009) ----

TEST_F(NewsFetchTest, DisablingKeepsTheFileAndItems) {
  seed();
  const NewsCache before = store_->cache();
  enabled_ = false;
  const NewsFetchResult result = run();
  EXPECT_EQ(result.outcome, NewsFetchOutcome::Disabled);
  EXPECT_EQ(server_.requests().size(), 1U);  // only the seed
  const NewsCache after = store_->cache();
  EXPECT_FALSE(after.enabled);
  EXPECT_EQ(after.items, before.items);
  (void)run();
  EXPECT_EQ(store_->writes(), 2);  // the second disabled fetch finds the flag already stored

  enabled_ = true;
  server_.script({status(304, "Not Modified")});
  EXPECT_EQ(run().outcome, NewsFetchOutcome::NotModified);
  EXPECT_TRUE(store_->cache().enabled);
}

TEST_F(NewsFetchTest, DisabledWithoutAFileCreatesOneRecordingTheSetting) {
  enabled_ = false;
  EXPECT_EQ(run().outcome, NewsFetchOutcome::Disabled);
  EXPECT_FALSE(store_->cache().enabled);
  EXPECT_TRUE(server_.requests().empty());
}

TEST(NewsFetch, CacheIsWrittenNextToTheSnapshotFile) {
  QTemporaryDir directory;
  const std::string root = directory.path().toStdString();
  const auto cache_dir = holonight_packages_persistence::appCacheDir([&root](std::string_view name) {
    return name == "XDG_CACHE_HOME" ? std::optional<std::string>(root) : std::nullopt;
  });
  ASSERT_TRUE(cache_dir.has_value());
  const fs::path news = *cache_dir / holonight_packages_persistence::kNewsCacheFileName;
  const fs::path snapshot = *cache_dir / holonight_packages_persistence::kSnapshotFileName;
  EXPECT_EQ(news.parent_path(), snapshot.parent_path());
  auto store = std::make_shared<CountingNewsStore>(news);
  ArchNewsFetcher fetcher({.url = {},
                           .url_rejection = "x",
                           .timeout = kArchNewsTimeout,
                           .now = [] { return kNow; },
                           .enabled = [] { return true; },
                           .store = store});
  QSignalSpy spy(&fetcher, &ArchNewsFetcher::finished);
  fetcher.fetch();
  EXPECT_EQ(spy.size(), 1);
  EXPECT_TRUE(fs::is_regular_file(*cache_dir / "arch-news.json"));
}

// ---- The override (REQ-F-047, REQ-F-049) ----

NewsEnvLookup envWith(std::optional<std::string> value) {
  return [value = std::move(value)](std::string_view name) {
    return name == kArchNewsOverrideVariable ? value : std::nullopt;
  };
}

TEST(NewsOverride, UnsetUsesTheFixedUrl) {
  EXPECT_EQ(resolveFeedUrl(envWith(std::nullopt)).url, QUrl(QStringLiteral("https://archlinux.org/feeds/news/")));
  EXPECT_EQ(resolveFeedUrl(envWith(std::string())).url, QUrl(QStringLiteral("https://archlinux.org/feeds/news/")));
  EXPECT_TRUE(resolveFeedUrl({}).rejection.empty());
}

TEST(NewsOverride, RemoteHttpsIsRejectedWithoutARequest) {
  for (const std::string value : {"https://example.invalid/feeds/news/", "http://192.168.1.10/feed",
                                  "ftp://127.0.0.1/feed", "not a url", "http://127.0.0.1.evil.example/"}) {
    const FeedUrl resolved = resolveFeedUrl(envWith(value));
    EXPECT_TRUE(resolved.url.isEmpty()) << value;
    EXPECT_EQ(resolved.rejection, "feed URL override rejected") << value;
  }
}

TEST(NewsOverride, LoopbackAndFileAreAccepted) {
  for (const std::string value :
       {"http://127.0.0.1:8080/feeds/news/", "http://localhost/feed", "file:///tmp/feed.xml"}) {
    const FeedUrl resolved = resolveFeedUrl(envWith(value));
    EXPECT_TRUE(resolved.rejection.empty()) << value;
    EXPECT_EQ(resolved.url.toString().toStdString(), value);
  }
}

}  // namespace
}  // namespace holonight_packages_backends
