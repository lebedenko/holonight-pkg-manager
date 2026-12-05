// external-sources-aur REQ-F-045, REQ-C-007 (DESIGN 5.4, G-6): the test-only override of the RPC base URL.
#include "aur_test_support.h"
#include "loopback_feed_server.h"

#include <gtest/gtest.h>
#include <optional>
#include <string>
#include <string_view>

namespace holonight_packages_aur {
namespace {

using holonight_aur_testing::await;
using holonight_aur_testing::ClientRig;
using holonight_aur_testing::fixtureDirectoryUrl;
using holonight_aur_testing::multiinfoBody;
using holonight_news_testing::LoopbackFeedServer;
using holonight_news_testing::ok;

holonight_packages_backends::EnvLookup envWith(std::string value) {
  return [value = std::move(value)](std::string_view name) -> std::optional<std::string> {
    if (name == kAurOverrideVariable) {
      return value;
    }
    return std::nullopt;
  };
}

TEST(AurOverrideTest, TheProductionUrlIsRejectedWithoutARequest) {
  const AurBase base = resolveAurBase(envWith(std::string(kAurRpcBase)));
  ASSERT_FALSE(base.rejection.empty());
  EXPECT_EQ(base.rejection, "AUR URL override rejected");

  ClientRig rig(base);
  const auto result = await([&](auto done) { rig.client.search("tool", std::move(done)); });

  ASSERT_TRUE(result.has_value());
  ASSERT_FALSE(result->has_value());
  EXPECT_EQ(result->error().kind, AurRequestFailure::Kind::OverrideRejected);
  // No request: the whole daily budget is still there.
  for (std::size_t index = 0; index < holonight_packages_application::RequestLimiter::kDailyBudget; ++index) {
    ASSERT_TRUE(rig.limiter->tryAcquire().has_value()) << index;
  }
}

TEST(AurOverrideTest, OtherNonLoopbackValuesAreRejected) {
  for (const char* value : {"http://example.invalid/rpc/", "ftp://127.0.0.1/", "https://127.0.0.1/rpc/"}) {
    EXPECT_FALSE(resolveAurBase(envWith(value)).rejection.empty()) << value;
  }
}

TEST(AurOverrideTest, ALoopbackUrlReadsTheFixtureServer) {
  LoopbackFeedServer server;
  ASSERT_TRUE(server.listening());
  server.script({ok(multiinfoBody())});
  const AurBase base = resolveAurBase(envWith(server.url(QStringLiteral("/rpc/v5")).toString().toStdString()));
  ASSERT_TRUE(base.rejection.empty()) << base.rejection;

  ClientRig rig(base);
  const auto result = await([&](auto done) { rig.client.info("tool", std::move(done)); });

  ASSERT_TRUE(result.has_value() && result->has_value()) << (result && !*result ? result->error().text : "");
  EXPECT_EQ((*result)->packages.front().name, "tool");
  ASSERT_EQ(server.requests().size(), 1U);
  EXPECT_TRUE(server.requests().front().target.startsWith("/rpc/v5/info?arg"))
      << server.requests().front().target.data();
}

TEST(AurOverrideTest, AFileUrlReadsTheFixtureFiles) {
  const AurBase base = resolveAurBase(envWith(fixtureDirectoryUrl().toString().toStdString()));
  ASSERT_TRUE(base.rejection.empty()) << base.rejection;
  ClientRig rig(base);

  const auto info = await([&](auto done) { rig.client.multiinfo({"ignored", "names"}, std::move(done)); });
  ASSERT_TRUE(info.has_value() && info->has_value()) << (info && !*info ? info->error().text : "");
  EXPECT_EQ((*info)->packages.front().name, "tool");
  EXPECT_EQ((*info)->packages.front().maintainer, "alice");

  const auto search = await([&](auto done) { rig.client.search("ignored", std::move(done)); });
  ASSERT_TRUE(search.has_value() && search->has_value()) << (search && !*search ? search->error().text : "");
  EXPECT_EQ((*search)->packages.size(), 1U);
}

TEST(AurOverrideTest, AnUnsetOrEmptyVariableGivesTheProductionBase) {
  EXPECT_EQ(resolveAurBase([](std::string_view) { return std::nullopt; }).url.toString().toStdString(), kAurRpcBase);
  EXPECT_EQ(resolveAurBase(envWith("")).url.toString().toStdString(), kAurRpcBase);
}

}  // namespace
}  // namespace holonight_packages_aur
