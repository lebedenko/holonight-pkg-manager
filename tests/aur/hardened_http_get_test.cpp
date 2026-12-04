// external-sources-aur REQ-F-046, REQ-F-047 (DESIGN 5.4, D-2): the shared hardened GET against a loopback server and
// file:// fixtures. No test reaches the internet (REQ-C-007).
#include "holonight_packages_backends/hardened_http_get.h"

#include "http_reply.h"
#include "loopback_feed_server.h"

#include <QSignalSpy>
#include <QTemporaryDir>

#include <chrono>
#include <cstddef>
#include <fstream>
#include <gtest/gtest.h>
#include <string>

namespace holonight_packages_backends {
namespace {

using holonight_news_testing::LoopbackFeedServer;
using holonight_news_testing::ok;
using holonight_news_testing::ScriptedResponse;
using holonight_news_testing::status;
using std::chrono::milliseconds;

constexpr std::size_t kCap = 4'194'304;  // the AUR info cap of REQ-F-047

HttpGetOptions optionsFor(const QUrl& url, milliseconds timeout = milliseconds{5'000}) {
  return {
      .url = url,
      .timeout = timeout,
      .max_bytes = kCap,
      .redirect_allowed = [](const QUrl& target) { return target.host() == u"127.0.0.1"; },
      .extra_headers = {{"X-Probe", "1"}},
      .accept = "application/json",
  };
}

HttpResult run(HardenedHttpGet& get, HttpGetOptions options) {
  QSignalSpy spy(&get, &HardenedHttpGet::finished);
  get.start(std::move(options));
  if (spy.isEmpty()) {
    EXPECT_TRUE(spy.wait(10'000));
  }
  EXPECT_EQ(spy.size(), 1);
  return spy.isEmpty() ? HttpResult{} : spy.front().front().value<HttpResult>();
}

TEST(HttpReplyTest, OnlyAnHttpStatusWithoutTransportErrorIsAResponse) {
  using detail::classifyReply;
  using detail::HttpReply;
  EXPECT_EQ(classifyReply(200, QNetworkReply::NoError), HttpReply::Response);
  EXPECT_EQ(classifyReply(304, QNetworkReply::NoError), HttpReply::Response);
  EXPECT_EQ(classifyReply(200, QNetworkReply::RemoteHostClosedError), HttpReply::NetworkFailure);
  EXPECT_EQ(classifyReply(429, QNetworkReply::UnknownContentError), HttpReply::Response);
  EXPECT_EQ(classifyReply(503, QNetworkReply::ServiceUnavailableError), HttpReply::Response);
  EXPECT_EQ(classifyReply(0, QNetworkReply::ConnectionRefusedError), HttpReply::NetworkFailure);
}

TEST(HardenedHttpGetTest, ReturnsTheBodyStatusAndHeadersAndSendsThePolicyHeaders) {
  LoopbackFeedServer server;
  server.script({ok("{}", {{"Retry-After", "7"}, {"ETag", "\"e\""}})});
  HardenedHttpGet get;
  const HttpResult result = run(get, optionsFor(server.url("/rpc/v5/info")));
  EXPECT_EQ(result.failure, HttpFailure::None);
  EXPECT_EQ(result.status, 200);
  EXPECT_EQ(result.body, "{}");
  EXPECT_EQ(result.retry_after, "7");
  EXPECT_EQ(result.etag, "\"e\"");
  ASSERT_EQ(server.requests().size(), 1U);
  const auto& headers = server.requests().front().headers;
  EXPECT_EQ(headers.value("user-agent"), "holonight-packaged");
  EXPECT_EQ(headers.value("accept"), "application/json");
  EXPECT_EQ(headers.value("accept-encoding"), "identity");
  EXPECT_EQ(headers.value("x-probe"), "1");
  EXPECT_FALSE(headers.contains("cookie"));
}

TEST(HardenedHttpGetTest, AnHttpErrorStatusIsAResponseNotAFailure) {
  LoopbackFeedServer server;
  server.script({status(429, "Too Many Requests", {{"Retry-After", "120"}})});
  HardenedHttpGet get;
  const HttpResult result = run(get, optionsFor(server.url("/rpc/v5/search/x")));
  EXPECT_EQ(result.failure, HttpFailure::None);
  EXPECT_EQ(result.status, 429);
  EXPECT_EQ(result.retry_after, "120");
}

TEST(HardenedHttpGetTest, ABodyOfExactlyTheCapPassesWithAndWithoutContentLength) {
  for (const bool chunked : {false, true}) {
    LoopbackFeedServer server;
    ScriptedResponse response = ok(QByteArray(static_cast<qsizetype>(kCap), 'x'));
    response.chunked = chunked;
    server.script({response});
    HardenedHttpGet get;
    const HttpResult result = run(get, optionsFor(server.url("/rpc/v5/info")));
    EXPECT_EQ(result.failure, HttpFailure::None) << "chunked=" << chunked;
    EXPECT_EQ(static_cast<std::size_t>(result.body.size()), kCap) << "chunked=" << chunked;
  }
}

TEST(HardenedHttpGetTest, ABodyOfTheCapPlusOneIsRejectedWithAndWithoutContentLength) {
  for (const bool chunked : {false, true}) {
    LoopbackFeedServer server;
    ScriptedResponse response = ok(QByteArray(static_cast<qsizetype>(kCap) + 1, 'x'));
    response.chunked = chunked;
    server.script({response});
    HardenedHttpGet get;
    const HttpResult result = run(get, optionsFor(server.url("/rpc/v5/info")));
    EXPECT_EQ(result.failure, HttpFailure::TooLarge) << "chunked=" << chunked;
    EXPECT_TRUE(result.body.isEmpty()) << "chunked=" << chunked;
  }
}

TEST(HardenedHttpGetTest, AStalledServerEndsAtTheOverallDeadline) {
  LoopbackFeedServer server;
  ScriptedResponse stalled;
  stalled.stall = true;
  server.script({stalled});
  HardenedHttpGet get;
  const auto started = std::chrono::steady_clock::now();
  const HttpResult result = run(get, optionsFor(server.url("/rpc/v5/info"), milliseconds{200}));
  const auto elapsed = std::chrono::steady_clock::now() - started;
  EXPECT_EQ(result.failure, HttpFailure::Timeout);
  EXPECT_GE(elapsed, milliseconds{200});
  EXPECT_LT(elapsed, milliseconds{3'000});
}

TEST(HardenedHttpGetTest, ARedirectTheCallerRejectsSendsNoSecondRequest) {
  LoopbackFeedServer server;
  server.script({status(302, "Found", {{"Location", "https://example.invalid/rpc/v5/info"}})});
  HardenedHttpGet get;
  const HttpResult result = run(get, optionsFor(server.url("/rpc/v5/info")));
  EXPECT_EQ(result.failure, HttpFailure::RedirectRejected);
  EXPECT_EQ(server.requests().size(), 1U);
}

TEST(HardenedHttpGetTest, ARedirectTheCallerApprovesIsFollowed) {
  LoopbackFeedServer server;
  server.script({status(302, "Found", {{"Location", server.url("/moved").toString().toUtf8()}}), ok("moved")});
  HardenedHttpGet get;
  const HttpResult result = run(get, optionsFor(server.url("/rpc/v5/info")));
  EXPECT_EQ(result.failure, HttpFailure::None);
  EXPECT_EQ(result.body, "moved");
  ASSERT_EQ(server.requests().size(), 2U);
  EXPECT_EQ(server.requests().back().target, "/moved");
}

TEST(HardenedHttpGetTest, AConnectionRefusedIsANetworkFailureWithASanitisedDetail) {
  quint16 port = 0;
  {
    LoopbackFeedServer closed;  // take a free port, then close it
    port = static_cast<quint16>(closed.url().port());
  }
  HardenedHttpGet get;
  const HttpResult result = run(get, optionsFor(QUrl(QStringLiteral("http://127.0.0.1:%1/").arg(port))));
  EXPECT_EQ(result.failure, HttpFailure::Network);
  EXPECT_FALSE(result.detail.empty());
  EXPECT_LE(result.detail.size(), kMaxHttpDetailBytes);
}

TEST(HardenedHttpGetTest, AFileUrlIsReadWithTheSameCap) {
  QTemporaryDir dir;
  ASSERT_TRUE(dir.isValid());
  const std::string small = dir.filePath(QStringLiteral("small.json")).toStdString();
  const std::string large = dir.filePath(QStringLiteral("large.json")).toStdString();
  std::ofstream(small) << R"({"type":"multiinfo"})";
  std::ofstream(large) << std::string(kCap + 1, 'x');
  HardenedHttpGet get;
  const HttpResult read = run(get, optionsFor(QUrl::fromLocalFile(QString::fromStdString(small))));
  EXPECT_EQ(read.failure, HttpFailure::None);
  EXPECT_EQ(read.status, 200);
  EXPECT_EQ(read.body, R"({"type":"multiinfo"})");
  const HttpResult too_large = run(get, optionsFor(QUrl::fromLocalFile(QString::fromStdString(large))));
  EXPECT_EQ(too_large.failure, HttpFailure::TooLarge);
  const HttpResult missing = run(get, optionsFor(QUrl::fromLocalFile(dir.filePath(QStringLiteral("none.json")))));
  EXPECT_EQ(missing.failure, HttpFailure::Network);
}

TEST(HardenedHttpGetTest, SanitizeDetailDropsControlCharactersAndBoundsTheLength) {
  EXPECT_EQ(sanitizeDetail(QStringLiteral("a\nb\tc\x7f")), "abc");
  EXPECT_EQ(sanitizeDetail(QString(500, QLatin1Char('y'))).size(), kMaxHttpDetailBytes);
}

}  // namespace
}  // namespace holonight_packages_backends
