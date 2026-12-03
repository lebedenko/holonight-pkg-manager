#pragma once

#include "holonight_packages_domain/news_cache_store.h"

#include <cstdint>
#include <filesystem>
#include <functional>

namespace holonight_packages_persistence {

struct JsonNewsCacheStoreHooks {
  // Fault injection for tests: runs after the temporary file is complete and before the rename. Returning false
  // makes save() fail at that point.
  std::function<bool()> before_rename;
};

// arch-news-matching (DESIGN 4.3, 5.3): arch-news.json, schema version 1. load() is read-only and treats the file as
// untrusted (strict schema and caps); save() belongs to holonight-packaged.
class JsonNewsCacheStore final : public holonight_packages_domain::NewsCacheStore {
 public:
  static constexpr int kSchemaVersion = 1;
  static constexpr std::uintmax_t kMaxFileBytes = 1ULL << 20U;
  static constexpr std::size_t kMaxGuidBytes = holonight_packages_domain::kMaxNewsGuidBytes;
  static constexpr std::size_t kMaxTitleBytes = holonight_packages_domain::kMaxNewsTitleBytes;
  static constexpr std::size_t kMaxLinkBytes = holonight_packages_domain::kMaxNewsLinkBytes;

  explicit JsonNewsCacheStore(std::filesystem::path file, JsonNewsCacheStoreHooks hooks = {});

  [[nodiscard]] const std::filesystem::path& file() const { return file_; }

  [[nodiscard]] std::expected<holonight_packages_domain::NewsCacheLoad, holonight_packages_domain::NewsStoreError>
  load() const override;
  [[nodiscard]] std::expected<void, holonight_packages_domain::NewsStoreError> save(
      const holonight_packages_domain::NewsCache& cache) override;

 private:
  std::filesystem::path file_;
  JsonNewsCacheStoreHooks hooks_;
};

}  // namespace holonight_packages_persistence
