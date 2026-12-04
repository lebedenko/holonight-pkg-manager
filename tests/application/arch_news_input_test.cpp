// arch-news-matching REQ-F-008, 016, 019, 039, 040: the cache as the rule's input.
#include "holonight_packages_application/arch_news_input.h"

#include "holonight_packages_persistence/json_news_cache_store.h"

#include <QTemporaryDir>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>

namespace holonight_packages_application {
namespace {

namespace fs = std::filesystem;
namespace advisor = holonight_packages_advisor;
using holonight_packages_domain::NewsCache;
using holonight_packages_persistence::JsonNewsCacheStore;

constexpr std::chrono::sys_seconds kNow{std::chrono::sys_days{std::chrono::year{2026} / 12 / 3}};

class NewsInputTest : public ::testing::Test {
 protected:
  void SetUp() override { ASSERT_TRUE(directory_.isValid()); }
  [[nodiscard]] fs::path file() const { return fs::path(directory_.path().toStdString()) / "arch-news.json"; }

 private:
  QTemporaryDir directory_;
};

TEST_F(NewsInputTest, AbsentFileIsMissing) {
  const auto input = buildNewsInput(JsonNewsCacheStore(file()), kNow);
  EXPECT_EQ(input.state, advisor::NewsCacheState::Missing);
  EXPECT_EQ(input.now, kNow);
}

TEST_F(NewsInputTest, CorruptFileIsMissing) {
  std::ofstream(file()) << "{ not json";
  EXPECT_EQ(buildNewsInput(JsonNewsCacheStore(file()), kNow).state, advisor::NewsCacheState::Missing);
}

TEST_F(NewsInputTest, DisabledCacheIsDisabledState) {
  NewsCache cache;
  cache.enabled = false;
  cache.items = {{.guid = "g", .title = "t", .link = "https://l/", .published = kNow}};
  JsonNewsCacheStore store(file());
  ASSERT_TRUE(store.save(cache).has_value());
  const auto input = buildNewsInput(store, kNow);
  EXPECT_EQ(input.state, advisor::NewsCacheState::Disabled);
  EXPECT_TRUE(input.items.empty());
}

TEST_F(NewsInputTest, AvailableCacheCarriesItemsTimesAndError) {
  NewsCache cache;
  cache.checked_at = kNow - std::chrono::hours{2};
  cache.last_error = "HTTP 503";
  cache.items = {
      {
          .guid = "g",
          .title = "glibc news",
          .link = "https://archlinux.org/news/g/",
          .published = kNow - std::chrono::days{1},
      },
  };
  JsonNewsCacheStore store(file());
  ASSERT_TRUE(store.save(cache).has_value());
  const auto input = buildNewsInput(store, kNow);
  EXPECT_EQ(input.state, advisor::NewsCacheState::Available);
  EXPECT_EQ(input.checked_at, kNow - std::chrono::hours{2});
  EXPECT_EQ(input.last_error, "HTTP 503");
  ASSERT_EQ(input.items.size(), 1U);
  EXPECT_EQ(input.items[0].title, "glibc news");
  EXPECT_EQ(input.items[0].link, "https://archlinux.org/news/g/");
  EXPECT_EQ(input.items[0].published, kNow - std::chrono::days{1});
}

}  // namespace
}  // namespace holonight_packages_application
