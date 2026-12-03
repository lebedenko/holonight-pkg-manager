#include "holonight_packages_application/arch_news_input.h"

#include <utility>

namespace holonight_packages_application {

namespace advisor = holonight_packages_advisor;
using holonight_packages_domain::NewsFileState;

advisor::NewsRuleInput buildNewsInput(const holonight_packages_domain::NewsCacheStore& store,
                                      std::chrono::sys_seconds now) {
  advisor::NewsRuleInput input;
  input.now = now;
  auto loaded = store.load();
  if (!loaded || loaded->state != NewsFileState::Valid || !loaded->cache.has_value()) {
    input.state = advisor::NewsCacheState::Missing;
    return input;
  }
  holonight_packages_domain::NewsCache& cache = *loaded->cache;
  if (!cache.enabled) {
    input.state = advisor::NewsCacheState::Disabled;
    return input;
  }
  input.state = advisor::NewsCacheState::Available;
  input.checked_at = cache.checked_at;
  input.last_error = std::move(cache.last_error);
  input.items.reserve(cache.items.size());
  for (auto& item : cache.items) {
    input.items.push_back({.guid = std::move(item.guid),
                           .title = std::move(item.title),
                           .link = std::move(item.link),
                           .published = item.published});
  }
  return input;
}

}  // namespace holonight_packages_application
