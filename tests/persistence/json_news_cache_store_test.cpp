// arch-news-matching REQ-F-009, 010, 013, 014, 016, REQ-NF-003: the arch-news.json store.
#include "holonight_packages_persistence/json_news_cache_store.h"

#include "holonight_packages_persistence/cache_locations.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace holonight_packages_persistence {
namespace {

namespace fs = std::filesystem;
using holonight_packages_domain::NewsCache;
using holonight_packages_domain::NewsFileState;
using holonight_packages_domain::NewsItem;
using holonight_packages_domain::NewsTime;
using std::chrono::days;
using std::chrono::hours;

constexpr NewsTime kNow{std::chrono::sys_days{std::chrono::year{2026} / 12 / 3}};

std::string slurp(const fs::path& path) {
  std::ifstream input(path, std::ios::binary);
  std::stringstream buffer;
  buffer << input.rdbuf();
  return buffer.str();
}

void spit(const fs::path& path, const std::string& content) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << content;
}

class NewsStoreTest : public ::testing::Test {
 protected:
  void SetUp() override { ASSERT_TRUE(directory_.isValid()); }
  [[nodiscard]] fs::path file() const {
    return fs::path(directory_.path().toStdString()) / "cache" / std::string(kNewsCacheFileName);
  }

 private:
  QTemporaryDir directory_;
};

NewsCache sample() {
  NewsCache cache;
  cache.checked_at = kNow;
  cache.fetched_at = kNow - hours{6};
  cache.etag = "\"5f1c\"";
  cache.last_modified = "Tue, 02 Dec 2026 08:12:00 GMT";
  cache.items = {
      {
          .guid = "https://archlinux.org/news/b/",
          .title = "glibc 2.41 corrupting Discord installation",
          .link = "https://archlinux.org/news/b/",
          .published = kNow - days{1},
      },
      {
          .guid = "https://archlinux.org/news/a/",
          .title = "Manual intervention for pacman",
          .link = "https://archlinux.org/news/a/",
          .published = kNow - days{20},
      },
  };
  return cache;
}

TEST_F(NewsStoreTest, MetadataFieldsRoundTrip) {
  JsonNewsCacheStore store(file());
  ASSERT_TRUE(store.save(sample()).has_value());
  const auto loaded = store.load();
  ASSERT_TRUE(loaded.has_value());
  ASSERT_EQ(loaded->state, NewsFileState::Valid);
  EXPECT_EQ(*loaded->cache, sample());

  NewsCache failed = sample();
  failed.enabled = false;
  failed.last_error = "HTTP 503";
  failed.etag.clear();
  failed.fetched_at.reset();
  ASSERT_TRUE(store.save(failed).has_value());
  EXPECT_EQ(*store.load()->cache, failed);
}

TEST_F(NewsStoreTest, OnlyTheFourItemKeysAreWritten) {
  JsonNewsCacheStore store(file());
  ASSERT_TRUE(store.save(sample()).has_value());
  const QJsonObject root = QJsonDocument::fromJson(QByteArray::fromStdString(slurp(file()))).object();
  EXPECT_EQ(root.value("schemaVersion").toInt(), 1);
  EXPECT_FALSE(root.contains("lastError"));  // REQ-F-014: only while the last fetch failed
  EXPECT_EQ(root.value("checkedAt").toString(), "2026-12-03T00:00:00Z");
  for (const auto& row : root.value("items").toArray()) {
    EXPECT_EQ(row.toObject().keys(), (QStringList{"guid", "link", "pubDate", "title"}));
  }
}

TEST_F(NewsStoreTest, CacheFileNameSitsNextToTheSnapshot) {
  EXPECT_EQ(kNewsCacheFileName, "arch-news.json");
  JsonNewsCacheStore store(file());
  ASSERT_TRUE(store.save({}).has_value());
  EXPECT_TRUE(fs::is_regular_file(file().parent_path() / "arch-news.json"));
}

TEST_F(NewsStoreTest, AbsentFileIsAbsent) {
  const auto loaded = JsonNewsCacheStore(file()).load();
  ASSERT_TRUE(loaded.has_value());
  EXPECT_EQ(loaded->state, NewsFileState::Absent);
  EXPECT_EQ(JsonNewsCacheStore(fs::path()).load()->state, NewsFileState::Absent);
}

TEST_F(NewsStoreTest, CorruptOrMalformedFilesAreInvalid) {
  fs::create_directories(file().parent_path());
  const std::string valid_item = R"({"guid":"g","title":"t","link":"https://x/","pubDate":"2026-12-01T00:00:00Z"})";
  for (const std::string& content : {
           std::string("{ not json"),
           std::string(R"([])"),
           std::string(R"({"schemaVersion":2,"items":[]})"),
           std::string(R"({"items":[]})"),
           std::string(R"({"schemaVersion":1})"),
           std::string(R"({"schemaVersion":1,"enabled":"yes","items":[]})"),
           std::string(R"({"schemaVersion":1,"checkedAt":"2026-12-03T00:00:00+01:00","items":[]})"),
           std::string(R"({"schemaVersion":1,"checkedAt":"2026-12-03T00:00:00.5Z","items":[]})"),
           std::string(
               R"({"schemaVersion":1,"items":[{"guid":"","title":"t","link":"l","pubDate":"2026-12-01T00:00:00Z"}]})"),
           std::string(R"({"schemaVersion":1,"items":[{"guid":"g","title":"t","link":"l"}]})"),
           std::string(R"({"schemaVersion":1,"items":[)") + valid_item + "," + R"({"guid":"g2","title":")" +
               std::string(JsonNewsCacheStore::kMaxTitleBytes + 1, 'x') +
               R"(","link":"l","pubDate":"2026-12-01T00:00:00Z"}]})",
       }) {
    spit(file(), content);
    const auto loaded = JsonNewsCacheStore(file()).load();
    ASSERT_TRUE(loaded.has_value()) << content;
    EXPECT_EQ(loaded->state, NewsFileState::Invalid) << content;
  }
}

TEST_F(NewsStoreTest, MissingEnabledReadsAsEnabledAndUnknownKeysAreIgnored) {
  fs::create_directories(file().parent_path());
  spit(file(), R"({"schemaVersion":1,"future":true,"items":[{"guid":"g","title":"t","link":"https://x/",)"
               R"("pubDate":"2026-12-01T00:00:00Z","extra":1}]})");
  const auto loaded = JsonNewsCacheStore(file()).load();
  ASSERT_EQ(loaded->state, NewsFileState::Valid);
  EXPECT_TRUE(loaded->cache->enabled);
  ASSERT_EQ(loaded->cache->items.size(), 1U);
}

TEST_F(NewsStoreTest, OversizedFileAndDirectoryAreInvalid) {
  fs::create_directories(file().parent_path());
  spit(file(), std::string(JsonNewsCacheStore::kMaxFileBytes + 1, ' '));
  EXPECT_EQ(JsonNewsCacheStore(file()).load()->state, NewsFileState::Invalid);
  fs::remove(file());
  fs::create_directories(file());
  EXPECT_EQ(JsonNewsCacheStore(file()).load()->state, NewsFileState::Invalid);
}

TEST_F(NewsStoreTest, FailureBeforeRenameLeavesThePreviousFileByteIdentical) {
  JsonNewsCacheStore good(file());
  ASSERT_TRUE(good.save(sample()).has_value());
  const std::string before = slurp(file());

  JsonNewsCacheStore failing(file(), {.before_rename = [] { return false; }});
  NewsCache changed = sample();
  changed.last_error = "HTTP 503";
  EXPECT_FALSE(failing.save(changed).has_value());
  EXPECT_EQ(slurp(file()), before);
  EXPECT_EQ(good.load()->state, NewsFileState::Valid);
  for (const auto& entry : fs::directory_iterator(file().parent_path())) {
    EXPECT_FALSE(entry.path().filename().string().starts_with(".arch-news-")) << entry.path();
  }
}

TEST_F(NewsStoreTest, OversizedMergePreservesReadableHistory) {
  NewsCache cache;
  std::vector<NewsItem> incoming;
  for (int index = 0; index < 400; ++index) {
    NewsItem item{
        .guid = std::to_string(index),
        .title = std::string(JsonNewsCacheStore::kMaxTitleBytes, 't'),
        .link = std::string(JsonNewsCacheStore::kMaxLinkBytes, 'l'),
        .published = kNow,
    };
    (index < 200 ? cache.items : incoming).push_back(std::move(item));
  }
  JsonNewsCacheStore store(file());
  ASSERT_TRUE(store.save(cache).has_value());
  const auto before = slurp(file());

  const auto merged = holonight_packages_domain::applyFeed(cache, std::move(incoming), {}, {}, kNow);
  ASSERT_EQ(merged.items.size(), 400U);
  EXPECT_FALSE(store.save(merged).has_value());
  EXPECT_EQ(slurp(file()), before);
  EXPECT_EQ(store.load()->cache, cache);
}

TEST_F(NewsStoreTest, OversizedValidatorPreservesReadableHistory) {
  JsonNewsCacheStore store(file());
  NewsCache cache = sample();
  ASSERT_TRUE(store.save(cache).has_value());
  const auto before = slurp(file());

  cache.etag.assign(JsonNewsCacheStore::kMaxLinkBytes + 1, 'e');
  EXPECT_FALSE(store.save(cache).has_value());
  EXPECT_EQ(slurp(file()), before);
  EXPECT_EQ(store.load()->cache, sample());
}

TEST_F(NewsStoreTest, AcceptsExactlyOneMiB) {
  NewsCache cache;
  for (std::size_t index = 0; index < holonight_packages_domain::kMaxNewsItems; ++index) {
    cache.items.push_back({.guid = std::to_string(index), .title = "t", .link = "l", .published = kNow});
  }
  JsonNewsCacheStore store(file());
  ASSERT_TRUE(store.save(cache).has_value());
  auto bytes_left = JsonNewsCacheStore::kMaxFileBytes - fs::file_size(file());
  for (auto& item : cache.items) {
    const auto extra = std::min<std::uintmax_t>(bytes_left, JsonNewsCacheStore::kMaxLinkBytes - item.link.size());
    item.link.append(static_cast<std::size_t>(extra), 'l');
    bytes_left -= extra;
  }
  ASSERT_EQ(bytes_left, 0U);
  ASSERT_TRUE(store.save(cache).has_value());
  EXPECT_EQ(fs::file_size(file()), JsonNewsCacheStore::kMaxFileBytes);
  EXPECT_EQ(store.load()->cache, cache);

  cache.items.back().title += 't';
  EXPECT_FALSE(store.save(cache).has_value());
  EXPECT_EQ(fs::file_size(file()), JsonNewsCacheStore::kMaxFileBytes);
}

TEST_F(NewsStoreTest, HundredItemsOf300BytesIsUnder64KiB) {
  NewsCache cache = sample();
  cache.items.clear();
  for (int index = 0; index < 100; ++index) {
    const std::string suffix = std::to_string(1000 + index);
    // title + link = 300 bytes per item; the guid is the link, as in the real feed.
    const std::string link = "https://archlinux.org/news/" + std::string(116, 'l') + suffix + "/";
    const std::string title = std::string(300 - link.size() - suffix.size(), 't') + suffix;
    cache.items.push_back({.guid = link, .title = title, .link = link, .published = kNow - hours{index}});
  }
  JsonNewsCacheStore store(file());
  ASSERT_TRUE(store.save(cache).has_value());
  EXPECT_LT(fs::file_size(file()), 65536U);
  EXPECT_EQ(store.load()->cache->items.size(), 100U);
}

}  // namespace
}  // namespace holonight_packages_persistence
