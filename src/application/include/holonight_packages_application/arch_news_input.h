#pragma once

#include "holonight_packages_advisor/arch_news.h"
#include "holonight_packages_domain/news_cache_store.h"

#include <chrono>

namespace holonight_packages_application {

// arch-news-matching (DESIGN 5.5): the cache as the rule's input. An I/O error, an absent or an invalid file gives
// Missing (REQ-F-016, REQ-F-039); a file recording the disabled setting gives Disabled (REQ-F-019, REQ-F-040). No
// network type is used here (REQ-F-008); the wording of the notes lives in the rule.
[[nodiscard]] holonight_packages_advisor::NewsRuleInput buildNewsInput(
    const holonight_packages_domain::NewsCacheStore& store, std::chrono::sys_seconds now);

}  // namespace holonight_packages_application
