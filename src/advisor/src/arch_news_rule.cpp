#include "change_index.h"
#include "holonight_packages_advisor/arch_news.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace holonight_packages_advisor {
namespace {

constexpr std::string_view kSource = "news";

// A package name of the transaction and the window its news is matched in (REQ-F-024, REQ-F-025, REQ-F-027).
struct Candidate {
  std::string name;  // as in the change
  std::string key;   // lower-cased, compared with title tokens
  bool installed = false;
  std::int64_t install_date = 0;  // installed only; 0 = unknown, which falls back to the fresh window (D-8)
};

std::string lowerAscii(std::string_view text) {
  std::string lowered(text);
  for (char& character : lowered) {
    if (character >= 'A' && character <= 'Z') {
      character = static_cast<char>(character - 'A' + 'a');
    }
  }
  return lowered;
}

// The install dates the rule may use: the pre-report's local database, or the baseline taken at Apply (REQ-F-029).
class InstallDates {
 public:
  explicit InstallDates(const RuleContext& context) : context_(&context) {
    if (context.phase == Phase::Post && context.baseline != nullptr && context.baseline->old_packages != nullptr) {
      for (const PackageFacts& package : *context.baseline->old_packages) {
        baseline_.emplace(package.name, package.install_date);
      }
    }
  }

  [[nodiscard]] std::int64_t of(const std::string& name) const {
    if (context_->phase == Phase::Pre) {
      const PackageFacts* package = context_->index->installed(name);
      return package == nullptr ? 0 : package->install_date;
    }
    const auto found = baseline_.find(name);
    return found == baseline_.end() ? 0 : found->second;
  }

 private:
  const RuleContext* context_;
  std::unordered_map<std::string, std::int64_t> baseline_;
};

std::vector<Candidate> candidatesOf(const RuleContext& context, std::size_t& unknown) {
  const InstallDates dates(context);
  std::vector<Candidate> candidates;
  std::unordered_set<std::string> seen;
  std::unordered_set<std::string> missing_dates;
  const auto add = [&candidates, &seen, &missing_dates](const std::string& name, bool installed,
                                                        std::int64_t install_date) {
    if (name.empty()) {
      return;
    }
    std::string key = lowerAscii(name);
    if (installed && install_date == 0) {
      missing_dates.insert(key);
    }
    if (!seen.insert(key).second) {
      return;
    }
    candidates.push_back({.name = name, .key = std::move(key), .installed = installed, .install_date = install_date});
  };
  for (const Change& change : context.changes) {
    if (change.kind == ChangeKind::Install) {
      add(change.name, false, 0);
      continue;
    }
    add(change.name, true, dates.of(change.name));
    if (change.kind == ChangeKind::Replace) {
      add(change.replaced_by, false, 0);
    }
  }
  unknown = missing_dates.size();
  return candidates;
}

bool passesWindow(const Candidate& candidate, std::chrono::sys_seconds published, std::chrono::sys_seconds now) {
  if (candidate.installed && candidate.install_date != 0) {
    return published > std::chrono::sys_seconds{std::chrono::seconds{candidate.install_date}};  // strictly after
  }
  return published >= now - kFreshInstallWindow;  // no upper bound (D-14)
}

std::string joined(const std::vector<std::string>& names) {
  std::string text;
  for (const std::string& name : names) {
    if (!text.empty()) {
      text += ", ";
    }
    text += name;
  }
  return text;
}

Finding findingFor(const NewsItem& item, std::vector<std::string> packages, Phase phase) {
  const bool action = phase == Phase::Pre && isManualInterventionTitle(item.title);  // REQ-F-030..032
  std::string explanation;
  if (action) {
    explanation = "Arch News says this update needs manual intervention. Read the article before you apply it.";
  } else if (phase == Phase::Pre) {
    explanation = "An Arch News item mentions a package of this transaction.";
  } else {
    explanation = "An Arch News item mentioned a package that was just changed. It is shown as a reminder.";
  }
  std::string evidence = joined(packages);
  return {
      .rule_id = "N1",
      .severity = action ? Severity::Action : Severity::Info,
      .level = action ? Level::ManualIntervention : Level::None,
      .title = item.title,
      .explanation = std::move(explanation),
      .evidence = {{.label = "Packages", .value = std::move(evidence)}},
      .news = NewsRef{.link = item.link, .published = item.published, .packages = std::move(packages)},
  };
}

// REQ-F-038, REQ-F-039, REQ-F-041 and D-16 for an available cache. Notes never stop matching.
void cacheNotes(const NewsRuleInput& input, RuleOutput& out) {
  if (input.checked_at.has_value() && input.now - *input.checked_at > kStaleAfter) {
    const auto hours = std::chrono::duration_cast<std::chrono::hours>(input.now - *input.checked_at).count();
    out.coverage(
        {.source = std::string(kSource),
         .text = "Arch News matching may be incomplete: the news cache is " + std::to_string(hours) + " hours old."});
  }
  if (!input.last_error.empty()) {
    out.coverage(
        {.source = std::string(kSource), .text = "Arch News could not be refreshed: " + input.last_error + "."});
  }
  if (!input.checked_at.has_value() && input.last_error.empty()) {
    out.coverage({.source = std::string(kSource), .text = "Arch News has not been checked yet."});
  }
}

void runArchNews(const NewsRuleInput& input, const RuleContext& context, RuleOutput& out) {
  if (input.state == NewsCacheState::Disabled) {  // REQ-F-040: the single note, nothing else
    out.coverage({.source = std::string(kSource), .text = "Arch News checking is disabled"});
    return;
  }
  if (input.state == NewsCacheState::Missing) {  // REQ-F-039
    out.coverage({.source = std::string(kSource), .text = "Arch News has not been checked yet."});
    return;
  }
  cacheNotes(input, out);

  std::size_t unknown = 0;
  const std::vector<Candidate> candidates = candidatesOf(context, unknown);
  std::unordered_map<std::string_view, std::size_t> by_key;
  for (std::size_t index = 0; index < candidates.size(); ++index) {
    by_key.emplace(candidates[index].key, index);
  }
  std::vector<std::size_t> passing;
  for (const NewsItem& item : input.items) {
    passing.clear();
    for (const std::string& token : tokenizeTitle(item.title)) {  // REQ-F-020: the title only
      const auto found = by_key.find(token);
      if (found == by_key.end()) {
        continue;
      }
      const Candidate& candidate = candidates[found->second];
      if (passesWindow(candidate, item.published, input.now)) {
        passing.push_back(found->second);
      }
    }
    std::ranges::sort(passing);  // transaction order (REQ-F-028)
    const auto [first, last] = std::ranges::unique(passing);
    passing.erase(first, last);
    std::vector<std::string> packages;
    packages.reserve(passing.size());
    for (const std::size_t index : passing) {
      packages.push_back(candidates[index].name);
    }
    if (!packages.empty()) {
      out.finding(findingFor(item, std::move(packages), context.phase));
    }
  }
  if (unknown > 0) {  // D-8
    out.coverage({.source = std::string(kSource),
                  .text = "Install dates were unavailable for " + std::to_string(unknown) +
                          (unknown == 1 ? " package" : " packages") +
                          "; the news of the last 30 days was used for them."});
  }
}

}  // namespace

ExtraRule makeArchNewsRule(NewsRuleInput input) {
  auto shared = std::make_shared<const NewsRuleInput>(std::move(input));
  return [shared](const RuleContext& context, RuleOutput& out) { runArchNews(*shared, context, out); };
}

}  // namespace holonight_packages_advisor
