#include "holonight_packages_domain/arch_news.h"

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace holonight_packages_domain {
namespace {

void sortNewestFirst(std::vector<NewsItem>& items) {
  std::ranges::sort(items, [](const NewsItem& left, const NewsItem& right) {
    if (left.published != right.published) {
      return left.published > right.published;
    }
    return left.guid < right.guid;
  });
}

}  // namespace

NewsCache applyFeed(NewsCache cache, std::vector<NewsItem> feed, std::string etag, std::string last_modified,
                    NewsTime now) {
  for (NewsItem& incoming : feed) {
    const auto stored = std::ranges::find(cache.items, incoming.guid, &NewsItem::guid);
    if (stored != cache.items.end()) {
      *stored = std::move(incoming);
    } else {
      cache.items.push_back(std::move(incoming));
    }
  }
  const NewsTime oldest_kept = now - kNewsRetention;  // an item exactly 365 days old is kept (OQ-N11)
  std::erase_if(cache.items, [oldest_kept](const NewsItem& stored) { return stored.published < oldest_kept; });
  sortNewestFirst(cache.items);
  if (cache.items.size() > kMaxNewsItems) {
    cache.items.resize(kMaxNewsItems);
  }
  cache.etag = std::move(etag);
  cache.last_modified = std::move(last_modified);
  cache.checked_at = now;
  cache.fetched_at = now;
  cache.last_error.clear();
  return cache;
}

NewsCache applyNotModified(NewsCache cache, NewsTime now) {
  cache.checked_at = now;
  cache.last_error.clear();
  return cache;
}

std::optional<NewsCache> applyFailure(const NewsCache& cache, std::string message) {
  if (cache.last_error == message) {
    return std::nullopt;
  }
  NewsCache failed = cache;
  failed.last_error = std::move(message);
  return failed;
}

std::optional<NewsCache> reconcileEnabled(const NewsCache& cache, bool enabled) {
  if (cache.enabled == enabled) {
    return std::nullopt;
  }
  NewsCache reconciled = cache;
  reconciled.enabled = enabled;
  return reconciled;
}

}  // namespace holonight_packages_domain
