#pragma once

// arch-news-matching (DESIGN 11.1): feed builders and a counting cache store for the news tests.
#include "holonight_packages_domain/news_cache_store.h"
#include "holonight_packages_persistence/json_news_cache_store.h"

#include <QByteArray>

#include <filesystem>
#include <string>
#include <utility>

namespace holonight_news_testing {

inline QByteArray rssItem(const std::string& guid, const std::string& title,
                          const std::string& pub_date = "Wed, 02 Dec 2026 10:00:00 +0000") {
  return QByteArray::fromStdString("<item><title>" + title + "</title><link>https://archlinux.org/news/" + guid +
                                   "/</link><description>body</description><pubDate>" + pub_date +
                                   "</pubDate><guid isPermaLink=\"false\">" + guid + "</guid></item>");
}

inline QByteArray rssFeed(const QByteArray& items) {
  return R"(<?xml version="1.0" encoding="utf-8"?><rss version="2.0"><channel><title>Arch Linux</title>)" + items +
         "</channel></rss>";
}

// A JSON store over a real file that counts successful saves (REQ-F-015).
class CountingNewsStore final : public holonight_packages_domain::NewsCacheStore {
 public:
  explicit CountingNewsStore(std::filesystem::path file) : store_(std::move(file)) {}

  [[nodiscard]] std::expected<holonight_packages_domain::NewsCacheLoad, holonight_packages_domain::NewsStoreError>
  load() const override {
    return store_.load();
  }
  [[nodiscard]] std::expected<void, holonight_packages_domain::NewsStoreError> save(
      const holonight_packages_domain::NewsCache& cache) override {
    auto saved = store_.save(cache);
    if (saved) {
      ++writes_;
    }
    return saved;
  }

  [[nodiscard]] int writes() const noexcept { return writes_; }
  [[nodiscard]] holonight_packages_domain::NewsCache cache() const { return store_.load()->cache.value(); }
  [[nodiscard]] const std::filesystem::path& file() const { return store_.file(); }

 private:
  holonight_packages_persistence::JsonNewsCacheStore store_;
  int writes_ = 0;
};

}  // namespace holonight_news_testing
