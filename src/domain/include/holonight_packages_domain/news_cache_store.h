#pragma once

#include "holonight_packages_domain/arch_news.h"

#include <cstdint>
#include <expected>
#include <optional>
#include <string>

namespace holonight_packages_domain {

// arch-news-matching (DESIGN 4.1): the port over arch-news.json. holonight-packaged is the only writer; the GUI holds
// a const store and only loads.
enum class NewsFileState : std::uint8_t { Absent, Valid, Invalid };  // Invalid: unreadable, oversized or malformed

struct NewsCacheLoad {
  std::optional<NewsCache> cache;  // set if and only if state is Valid
  NewsFileState state = NewsFileState::Absent;
};

struct NewsStoreError {
  std::string message;  // developer-facing; logged only
};

class NewsCacheStore {
 public:
  NewsCacheStore() = default;
  NewsCacheStore(const NewsCacheStore&) = default;
  NewsCacheStore(NewsCacheStore&&) = default;
  NewsCacheStore& operator=(const NewsCacheStore&) = default;
  NewsCacheStore& operator=(NewsCacheStore&&) = default;
  virtual ~NewsCacheStore();

  // READ-ONLY, safe in any process. An I/O error on an existing file is an error; an invalid file is a state.
  [[nodiscard]] virtual std::expected<NewsCacheLoad, NewsStoreError> load() const = 0;
  // WRITER ONLY. Atomic: on failure the previous file is intact (REQ-F-010).
  [[nodiscard]] virtual std::expected<void, NewsStoreError> save(const NewsCache& cache) = 0;
};

}  // namespace holonight_packages_domain
