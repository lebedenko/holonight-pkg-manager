#pragma once

#include <chrono>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace holonight_packages_domain {

// arch-news-matching (DESIGN 4.1): the Arch News cache that holonight-packaged writes and the GUI reads. Qt-free; the
// state transitions below are pure functions of (cache, input, now) so that the merge, pruning, 304 and failure rules
// are tested without a network or a clock (D-7).
using NewsTime = std::chrono::sys_seconds;  // UTC, whole seconds

struct NewsItem {
  std::string guid;   // non-empty
  std::string title;  // non-empty
  std::string link;   // non-empty; the scheme is checked only where it is displayed (REQ-F-037)
  NewsTime published;

  bool operator==(const NewsItem&) const = default;
};

struct NewsCache {
  bool enabled = true;                 // the setting as holonight-packaged last saw it (D-4)
  std::optional<NewsTime> checked_at;  // the last 200 or 304 (REQ-F-003, REQ-F-004)
  std::optional<NewsTime> fetched_at;  // the last 200 (REQ-F-004)
  std::string etag;                    // empty: not stored
  std::string last_modified;           // empty: not stored
  std::string last_error;              // empty: the last fetch did not fail (REQ-F-014)
  std::vector<NewsItem> items;         // sorted: published descending, then guid ascending

  bool operator==(const NewsCache&) const = default;
};

inline constexpr std::chrono::days kNewsRetention{365};  // REQ-F-012
inline constexpr std::size_t kMaxNewsItems = 500;        // the merge keeps the newest; a load rejects more
inline constexpr std::size_t kMaxFeedItems = 100;        // the parser rejects a feed with more
inline constexpr std::size_t kMaxNewsGuidBytes = 512;    // the parser and the cache reject longer fields
inline constexpr std::size_t kMaxNewsTitleBytes = 512;
inline constexpr std::size_t kMaxNewsLinkBytes = 2048;

// A parsed 200 response: upserts the feed's items by guid (REQ-F-011), keeps stored items absent from the feed,
// prunes items older than kNewsRetention (REQ-F-012), stores both validators (an empty one clears the stored one),
// sets checked_at and fetched_at to `now` and clears last_error (REQ-F-004).
[[nodiscard]] NewsCache applyFeed(NewsCache cache, std::vector<NewsItem> feed, std::string etag,
                                  std::string last_modified, NewsTime now);

// A 304 response: renews checked_at and clears last_error; items, fetched_at and validators stay (REQ-F-003).
[[nodiscard]] NewsCache applyNotModified(NewsCache cache, NewsTime now);

// A failed fetch: keeps items, times and validators and stores `message` as last_error (REQ-F-005). nullopt when the
// text equals the stored last_error, so a repeated failure writes nothing (REQ-F-015).
[[nodiscard]] std::optional<NewsCache> applyFailure(const NewsCache& cache, std::string message);

// Records the setting that holonight-packaged read (D-4). nullopt when the cache already holds it.
[[nodiscard]] std::optional<NewsCache> reconcileEnabled(const NewsCache& cache, bool enabled);

}  // namespace holonight_packages_domain
