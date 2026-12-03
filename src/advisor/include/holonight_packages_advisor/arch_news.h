#pragma once

#include "holonight_packages_advisor/advisor.h"

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace holonight_packages_advisor {

// arch-news-matching (SPEC REQ-F-020..041, DESIGN 4.2, 5.4): the Arch News rule N1. Pure like the rest of the
// advisor: the caller loads the cache and passes the items, the cache state and the current time; install dates come
// from the RuleContext (the pre-report's index, or the baseline's old packages in a post-report).

// A mirror of the domain news item; the advisor links no other target (5a D-2).
struct NewsItem {
  std::string guid;
  std::string title;
  std::string link;
  std::chrono::sys_seconds published;
};

enum class NewsCacheState : std::uint8_t { Disabled, Missing, Available };

struct NewsRuleInput {
  NewsCacheState state = NewsCacheState::Missing;
  std::vector<NewsItem> items;  // used only when Available
  std::optional<std::chrono::sys_seconds> checked_at;
  std::string last_error;        // empty: none
  std::chrono::sys_seconds now;  // the report's current time (REQ-F-026)
};

inline constexpr std::chrono::days kFreshInstallWindow{30};  // REQ-F-025
inline constexpr std::chrono::hours kStaleAfter{24};         // REQ-F-038

// REQ-F-021: split at whitespace and at punctuation other than - + . _ (and at a few typographic Unicode marks,
// D-13); strip leading and trailing - . _ (never +); lower-case ASCII; drop empty tokens.
[[nodiscard]] std::vector<std::string> tokenizeTitle(std::string_view title);

// True when the title contains "manual intervention", case-insensitively, with any run of whitespace between the words.
[[nodiscard]] bool isManualInterventionTitle(std::string_view title);

// The rule to pass to advise() as an ExtraRule (REQ-F-034).
[[nodiscard]] ExtraRule makeArchNewsRule(NewsRuleInput input);

}  // namespace holonight_packages_advisor
