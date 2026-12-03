#include "holonight_packages_domain/arch_news.h"

#include <chrono>
#include <cstddef>
#include <gtest/gtest.h>
#include <optional>
#include <string>
#include <type_traits>
#include <vector>

namespace holonight_packages_domain {
namespace {

using std::chrono::days;
using std::chrono::hours;

// 2026-12-03T00:00:00Z
constexpr NewsTime kNow{std::chrono::sys_days{std::chrono::year{2026} / 12 / 3}};

NewsItem item(const std::string& guid, std::string title, NewsTime published) {
  return {.guid = guid,
          .title = std::move(title),
          .link = "https://archlinux.org/news/" + guid + "/",
          .published = published};
}

std::vector<std::string> guids(const NewsCache& cache) {
  std::vector<std::string> result;
  result.reserve(cache.items.size());
  for (const NewsItem& stored : cache.items) {
    result.push_back(stored.guid);
  }
  return result;
}

// REQ-F-013: an item has exactly guid, title, link and the publication time; no body or description field.
static_assert(std::is_aggregate_v<NewsItem>);
static_assert(sizeof(NewsItem) == (3 * sizeof(std::string)) + sizeof(NewsTime));

TEST(NewsMerge, MergeByGuidKeepsAddsAndUpdates) {
  NewsCache cache =
      applyFeed({}, {item("a", "A", kNow - days{3}), item("b", "B", kNow - days{2})}, "", "", kNow - days{1});
  cache = applyFeed(std::move(cache), {item("b", "B renamed", kNow - days{2}), item("c", "C", kNow - hours{1})}, "", "",
                    kNow);

  EXPECT_EQ(guids(cache), (std::vector<std::string>{"c", "b", "a"}));
  EXPECT_EQ(cache.items[1].title, "B renamed");
}

TEST(NewsMerge, EqualPublicationTimesAreOrderedByGuid) {
  const NewsCache cache = applyFeed({}, {item("z", "Z", kNow), item("m", "M", kNow)}, "", "", kNow);
  EXPECT_EQ(guids(cache), (std::vector<std::string>{"m", "z"}));
}

TEST(NewsMerge, StoresValidatorsAndTimes) {
  NewsCache cache = applyFeed({}, {item("a", "A", kNow - days{1})}, "\"tag-1\"", "Tue, 02 Dec 2026 08:12:00 GMT", kNow);
  EXPECT_EQ(cache.etag, "\"tag-1\"");
  EXPECT_EQ(cache.last_modified, "Tue, 02 Dec 2026 08:12:00 GMT");
  EXPECT_EQ(cache.checked_at, kNow);
  EXPECT_EQ(cache.fetched_at, kNow);

  // An absent header clears the stored validator.
  cache = applyFeed(std::move(cache), {}, "", "Wed, 03 Dec 2026 08:00:00 GMT", kNow + hours{1});
  EXPECT_TRUE(cache.etag.empty());
  EXPECT_EQ(cache.last_modified, "Wed, 03 Dec 2026 08:00:00 GMT");
  EXPECT_EQ(cache.fetched_at, kNow + hours{1});
}

TEST(NewsMerge, SuccessClearsLastError) {
  NewsCache cache;
  cache.last_error = "HTTP 503";
  cache = applyFeed(std::move(cache), {item("a", "A", kNow)}, "", "", kNow);
  EXPECT_TRUE(cache.last_error.empty());
}

TEST(NewsMerge, KeepsTheEnabledFlag) {
  NewsCache cache;
  cache.enabled = false;
  EXPECT_FALSE(applyFeed(std::move(cache), {}, "", "", kNow).enabled);
}

TEST(NewsMerge, Prunes366DaysKeeps365And364) {
  const NewsCache cache = applyFeed(
      {},
      {item("d364", "x", kNow - days{364}), item("d365", "x", kNow - days{365}), item("d366", "x", kNow - days{366})},
      "", "", kNow);
  EXPECT_EQ(guids(cache), (std::vector<std::string>{"d364", "d365"}));
}

TEST(NewsMerge, PruningAppliesToStoredItemsToo) {
  NewsCache cache = applyFeed({}, {item("old", "x", kNow - days{300})}, "", "", kNow - days{300});
  cache = applyFeed(std::move(cache), {}, "", "", kNow + days{66});
  EXPECT_TRUE(cache.items.empty());
}

TEST(NewsMerge, KeepsOnlyTheNewestMaximumItems) {
  std::vector<NewsItem> feed;
  feed.reserve(kMaxNewsItems + 2);
  for (std::size_t index = 0; index < kMaxNewsItems + 2; ++index) {
    feed.push_back(item("g" + std::to_string(index), "x", kNow - hours{static_cast<int>(index)}));
  }
  const NewsCache cache = applyFeed({}, std::move(feed), "", "", kNow);
  ASSERT_EQ(cache.items.size(), kMaxNewsItems);
  EXPECT_EQ(cache.items.front().guid, "g0");
  EXPECT_EQ(cache.items.back().guid, "g" + std::to_string(kMaxNewsItems - 1));
}

NewsCache populated() {
  return applyFeed({}, {item("a", "A", kNow - days{2})}, "\"tag\"", "Mon, 01 Dec 2026 00:00:00 GMT", kNow - days{1});
}

TEST(NewsMerge, NotModifiedRenewsOnlyCheckedAt) {
  NewsCache before = populated();
  before.last_error = "HTTP 503";
  const NewsCache after = applyNotModified(before, kNow);

  EXPECT_EQ(after.checked_at, kNow);
  EXPECT_TRUE(after.last_error.empty());
  EXPECT_EQ(after.items, before.items);
  EXPECT_EQ(after.fetched_at, before.fetched_at);
  EXPECT_EQ(after.etag, before.etag);
  EXPECT_EQ(after.last_modified, before.last_modified);
}

TEST(NewsMerge, FailureKeepsItemsTimesAndValidators) {
  const NewsCache before = populated();
  const std::optional<NewsCache> after = applyFailure(before, "HTTP 503");

  ASSERT_TRUE(after.has_value());
  EXPECT_EQ(after->last_error, "HTTP 503");
  NewsCache expected = before;
  expected.last_error = "HTTP 503";
  EXPECT_EQ(*after, expected);
}

TEST(NewsMerge, RepeatedFailureTextNeedsNoWrite) {
  const std::optional<NewsCache> first = applyFailure(populated(), "request timeout");
  ASSERT_TRUE(first.has_value());
  EXPECT_FALSE(applyFailure(*first, "request timeout").has_value());
  EXPECT_TRUE(applyFailure(*first, "HTTP 503").has_value());
}

TEST(NewsMerge, ReconcileEnabledChangesOnlyTheFlag) {
  const NewsCache before = populated();
  EXPECT_FALSE(reconcileEnabled(before, true).has_value());

  const std::optional<NewsCache> disabled = reconcileEnabled(before, false);
  ASSERT_TRUE(disabled.has_value());
  EXPECT_FALSE(disabled->enabled);
  EXPECT_EQ(disabled->items, before.items);  // REQ-F-019: disabling keeps the items
  EXPECT_EQ(disabled->checked_at, before.checked_at);
}

}  // namespace
}  // namespace holonight_packages_domain
