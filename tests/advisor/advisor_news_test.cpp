// arch-news-matching REQ-F-020..034, REQ-F-038..041: the Arch News rule N1 and its tokenizer.
#include "advisor_fixtures.h"
#include "holonight_packages_advisor/arch_news.h"

#include <array>
#include <chrono>
#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <memory>
#include <string>
#include <vector>

namespace {

using namespace holonight_advisor_testing;  // NOLINT(google-build-using-namespace)
using std::chrono::days;
using std::chrono::hours;
using std::chrono::seconds;
using std::chrono::sys_seconds;
using ::testing::ElementsAre;
using ::testing::IsEmpty;

// 2026-12-03T00:00:00Z
constexpr sys_seconds kNow{std::chrono::sys_days{std::chrono::year{2026} / 12 / 3}};
constexpr sys_seconds kInstalled = kNow - days{100};

NewsItem news(std::string title, sys_seconds published, std::string link = "https://archlinux.org/news/item/") {
  return {.guid = link + title, .title = std::move(title), .link = std::move(link), .published = published};
}

NewsRuleInput available(std::vector<NewsItem> items) {
  return {
      .state = NewsCacheState::Available,
      .items = std::move(items),
      .checked_at = kNow - hours{1},
      .last_error = {},
      .now = kNow,
  };
}

PackageFacts installedAt(std::string name, sys_seconds date) {
  PackageFacts facts = package(std::move(name), "1-1", {});
  facts.install_date = date.time_since_epoch().count();
  return facts;
}

Change replacement(std::string name, std::string successor) {
  return Change{
      .name = std::move(name),
      .old_version = "1-1",
      .new_version = "2-1",
      .kind = ChangeKind::Replace,
      .replaced_by = std::move(successor),
  };
}

HostFacts hostWith(std::vector<PackageFacts> packages) {
  HostFacts host = hostRunning();
  host.packages = std::move(packages);
  return host;
}

AdvisorReport preWithNews(const std::vector<Change>& changes, const HostFacts& host, NewsRuleInput input) {
  const std::array<ExtraRule, 1> rules{makeArchNewsRule(std::move(input))};
  return advise(Phase::Pre, changes, host, nullptr, nullptr, rules);
}

AdvisorReport postWithNews(const std::vector<Change>& changes, const HostFacts& host, const Baseline* baseline,
                           NewsRuleInput input) {
  const std::array<ExtraRule, 1> rules{makeArchNewsRule(std::move(input))};
  return advise(Phase::Post, changes, host, baseline, nullptr, rules);
}

std::vector<const Finding*> newsFindings(const AdvisorReport& report) {
  std::vector<const Finding*> found;
  for (const Finding& finding : report.findings) {
    if (finding.rule_id == "N1") {
      found.push_back(&finding);
    }
  }
  return found;
}

std::vector<std::string> newsNotes(const AdvisorReport& report) {
  std::vector<std::string> notes;
  for (const CoverageNote& note : report.coverage) {
    if (note.source == "news") {
      notes.push_back(note.text);
    }
  }
  return notes;
}

// One upgraded package, installed at kInstalled, and one news item about it.
AdvisorReport preOneItem(const std::string& package_name, const std::string& title, sys_seconds published) {
  return preWithNews({upgrade(package_name)}, hostWith({installedAt(package_name, kInstalled)}),
                     available({news(title, published)}));
}

// ---- Tokenizer (REQ-F-021, D-13) ----

TEST(NewsTokenizer, Table) {
  EXPECT_THAT(tokenizeTitle("linux-firmware >= 20250508.788aadc8-2 requires manual intervention"),
              ElementsAre("linux-firmware", "20250508.788aadc8-2", "requires", "manual", "intervention"));
  EXPECT_THAT(
      tokenizeTitle("Manual intervention for pacman 7.0.0 and local repositories required"),
      ElementsAre("manual", "intervention", "for", "pacman", "7.0.0", "and", "local", "repositories", "required"));
  EXPECT_THAT(tokenizeTitle("glibc 2.41 corrupting Discord installation"),
              ElementsAre("glibc", "2.41", "corrupting", "discord", "installation"));
  EXPECT_THAT(tokenizeTitle("Valkey to replace Redis in the [extra] Repository"),
              ElementsAre("valkey", "to", "replace", "redis", "in", "the", "extra", "repository"));
  EXPECT_THAT(tokenizeTitle("(linux-lts)."), ElementsAre("linux-lts"));
  EXPECT_THAT(tokenizeTitle("_foo_ - bar"), ElementsAre("foo", "bar"));
  EXPECT_THAT(tokenizeTitle("linux-firmware-amdgpu"), ElementsAre("linux-firmware-amdgpu"));
  EXPECT_THAT(tokenizeTitle("libc++ update"), ElementsAre("libc++", "update"));
}

TEST(NewsTokenizer, UnicodePunctuationSplits) {
  EXPECT_THAT(tokenizeTitle("\u201Cglibc\u201D\u2014and \u2018pacman\u2019\u2026"),
              ElementsAre("glibc", "and", "pacman"));
  EXPECT_THAT(tokenizeTitle("mesa\u00A0\u2013\u00A0\u00ABvulkan\u00BB"), ElementsAre("mesa", "vulkan"));
  EXPECT_THAT(tokenizeTitle("caf\u00E9 Linux"), ElementsAre("caf\u00E9", "linux"));  // other bytes stay
  EXPECT_THAT(tokenizeTitle("Update to php\u22658.5.12 and php-legacy \u2264 8.3"),
              ElementsAre("update", "to", "php", "8.5.12", "and", "php-legacy", "8.3"));
}

TEST(NewsTokenizer, ManualInterventionTitles) {
  EXPECT_TRUE(isManualInterventionTitle("linux-firmware >= 2025 requires manual intervention"));
  EXPECT_TRUE(isManualInterventionTitle("Manual  Intervention for pacman"));
  EXPECT_TRUE(isManualInterventionTitle("MANUAL\tINTERVENTION"));
  EXPECT_FALSE(isManualInterventionTitle("glibc 2.41 corrupting Discord installation"));
  EXPECT_FALSE(isManualInterventionTitle("manual-intervention"));
}

// ---- Matcher (REQ-F-020..029) ----

TEST(NewsMatcher, TitleWordMatches) {
  const auto report = preOneItem("glibc", "glibc 2.41 corrupting Discord installation", kNow - days{1});
  ASSERT_EQ(newsFindings(report).size(), 1U);
}

TEST(NewsMatcher, LinkWordDoesNotMatch) {
  const auto report = preWithNews(
      {upgrade("glibc")}, hostWith({installedAt("glibc", kInstalled)}),
      available({news("Unrelated maintenance notice", kNow - days{1}, "https://archlinux.org/news/glibc/")}));
  EXPECT_THAT(newsFindings(report), IsEmpty());
}

TEST(NewsMatcher, WholeTokenCaseInsensitive) {
  EXPECT_EQ(newsFindings(preOneItem("linux-firmware", "Linux-Firmware update", kNow - days{1})).size(), 1U);
  EXPECT_THAT(newsFindings(preOneItem("linux-firmware", "linux-firmware-amdgpu update", kNow - days{1})), IsEmpty());
  EXPECT_THAT(newsFindings(preOneItem("glib", "glibc update", kNow - days{1})), IsEmpty());
}

TEST(NewsMatcher, ProvidesAreNotUsed) {
  PackageFacts pacman = installedAt("pacman", kInstalled);
  pacman.provides = {"pacman-contrib"};
  const auto report =
      preWithNews({upgrade("pacman")}, hostWith({pacman}), available({news("pacman-contrib update", kNow)}));
  EXPECT_THAT(newsFindings(report), IsEmpty());
}

TEST(NewsMatcher, ValkeyOnlyNamesValkey) {
  const auto report =
      preWithNews({install("valkey")}, hostWith({}), available({news("Valkey to replace Redis", kNow - days{2})}));
  const auto found = newsFindings(report);
  ASSERT_EQ(found.size(), 1U);
  EXPECT_THAT(found[0]->news->packages, ElementsAre("valkey"));
}

TEST(NewsMatcher, VersionTokensAreNotCompared) {
  const auto report =
      preWithNews({upgrade("pacman", "6.1-1", "7.0.1-1")}, hostWith({installedAt("pacman", kInstalled)}),
                  available({
                      news("Manual intervention for pacman 7.0.0 and local repositories "
                           "required",
                           kNow - days{1}),
                  }));
  EXPECT_EQ(newsFindings(report).size(), 1U);
}

TEST(NewsMatcher, InstalledWindowIsStrictlyAfterInstallDate) {
  EXPECT_THAT(newsFindings(preOneItem("glibc", "glibc news", kInstalled - seconds{1})), IsEmpty());
  EXPECT_THAT(newsFindings(preOneItem("glibc", "glibc news", kInstalled)), IsEmpty());
  EXPECT_EQ(newsFindings(preOneItem("glibc", "glibc news", kInstalled + seconds{1})).size(), 1U);
}

TEST(NewsMatcher, FreshInstallWindowIsThirtyDaysInclusive) {
  const auto fresh = [](sys_seconds published) {
    return newsFindings(preWithNews({install("valkey")}, hostWith({}), available({news("valkey arrives", published)})));
  };
  EXPECT_EQ(fresh(kNow - days{30}).size(), 1U);
  EXPECT_THAT(fresh(kNow - days{30} - seconds{1}), IsEmpty());
  EXPECT_EQ(fresh(kNow + days{1}).size(), 1U);  // no upper bound (D-14)
}

TEST(NewsMatcher, AllCasesUseAFixedNow) {
  // The same input gives the same report: the rule reads `now` from its input only (REQ-F-026).
  NewsRuleInput input = available({news("valkey arrives", kNow - days{30})});
  const auto first = preWithNews({install("valkey")}, hostWith({}), input);
  const auto second = preWithNews({install("valkey")}, hostWith({}), input);
  EXPECT_EQ(newsFindings(first).size(), newsFindings(second).size());
  input.now = kNow + seconds{1};
  EXPECT_THAT(newsFindings(preWithNews({install("valkey")}, hostWith({}), input)), IsEmpty());
}

TEST(NewsMatcher, ReplaceCountsBothNames) {
  const auto report =
      preWithNews({replacement("redis", "valkey")}, hostWith({installedAt("redis", kNow - days{365})}),
                  available({news("Valkey to replace Redis in the [extra] Repository", kNow - days{10})}));
  const auto found = newsFindings(report);
  ASSERT_EQ(found.size(), 1U);
  EXPECT_THAT(found[0]->news->packages, ElementsAre("redis", "valkey"));
  EXPECT_EQ(evidence(*found[0], "Packages"), "redis, valkey");
}

TEST(NewsMatcher, OneFindingNamesEveryPassingPackage) {
  const auto report = preWithNews({upgrade("glibc"), upgrade("pacman")},
                                  hostWith({installedAt("glibc", kInstalled), installedAt("pacman", kInstalled)}),
                                  available({news("glibc 2.41 corrupting pacman installation", kNow - days{1})}));
  const auto found = newsFindings(report);
  ASSERT_EQ(found.size(), 1U);
  EXPECT_THAT(found[0]->news->packages, ElementsAre("glibc", "pacman"));
}

TEST(NewsMatcher, OnlyPassingPackagesAreNamed) {
  const auto report = preWithNews({upgrade("glibc"), upgrade("pacman")},
                                  hostWith({installedAt("glibc", kInstalled), installedAt("pacman", kNow - hours{1})}),
                                  available({news("glibc 2.41 corrupting pacman installation", kNow - days{1})}));
  const auto found = newsFindings(report);
  ASSERT_EQ(found.size(), 1U);
  EXPECT_THAT(found[0]->news->packages, ElementsAre("glibc"));
}

TEST(NewsMatcher, FindingCarriesTheNewsReference) {
  const auto report = preOneItem("glibc", "glibc news", kNow - days{1});
  const auto found = newsFindings(report);
  ASSERT_EQ(found.size(), 1U);
  ASSERT_TRUE(found[0]->news.has_value());
  EXPECT_EQ(found[0]->news->link, "https://archlinux.org/news/item/");
  EXPECT_EQ(found[0]->news->published, kNow - days{1});
  EXPECT_EQ(found[0]->title, "Expected: glibc news");
}

TEST(NewsMatcher, PostUsesBaselineInstallDates) {
  // The baseline was taken at Apply (T0); the upgrade moved the install date past the item afterwards.
  const sys_seconds applied_at = kNow - days{5};
  Baseline baseline;
  baseline.old_packages =
      std::make_shared<const std::vector<PackageFacts>>(std::vector{installedAt("pacman", applied_at)});
  const HostFacts after = hostWith({installedAt("pacman", applied_at + hours{2})});
  const auto report = postWithNews({upgrade("pacman")}, after, &baseline,
                                   available({news("Manual intervention for pacman", applied_at + hours{1})}));
  const auto found = newsFindings(report);
  ASSERT_EQ(found.size(), 1U);
  EXPECT_EQ(found[0]->severity, Severity::Info);
  EXPECT_EQ(found[0]->title, "Detected: Manual intervention for pacman");
}

TEST(NewsMatcher, PostFreshInstallUsesThirtyDays) {
  Baseline baseline;
  baseline.old_packages = std::make_shared<const std::vector<PackageFacts>>();
  const auto report =
      postWithNews({install("valkey")}, hostWith({}), &baseline,
                   available({news("valkey arrives", kNow - days{29}), news("valkey old", kNow - days{31})}));
  const auto found = newsFindings(report);
  ASSERT_EQ(found.size(), 1U);
  EXPECT_EQ(found[0]->title, "Detected: valkey arrives");
}

TEST(NewsMatcher, UnknownInstallDateFallsBackToThirtyDaysWithANote) {
  const auto report =
      preWithNews({upgrade("glibc")}, hostWith({package("glibc", "1-1", {})}),
                  available({news("glibc recent", kNow - days{10}), news("glibc old", kNow - days{40})}));
  const auto found = newsFindings(report);
  ASSERT_EQ(found.size(), 1U);
  EXPECT_EQ(found[0]->title, "Expected: glibc recent");
  EXPECT_THAT(newsNotes(report),
              ElementsAre("Install dates were unavailable for 1 package; the news of the last 30 days was used for "
                          "them."));
}

TEST(NewsMatcher, PostWithoutBaselineFallsBackToThirtyDays) {
  const auto report = postWithNews({upgrade("glibc")}, hostWith({installedAt("glibc", kNow)}), nullptr,
                                   available({news("glibc recent", kNow - days{10})}));
  EXPECT_EQ(newsFindings(report).size(), 1U);
  EXPECT_THAT(newsNotes(report), ElementsAre(::testing::StartsWith("Install dates were unavailable for 1 package")));
}

// ---- Severity (REQ-F-030..033) ----

TEST(NewsRule, ManualInterventionTitleIsActionAndRaisesHeadline) {
  for (const auto& [name, title] : std::vector<std::pair<std::string, std::string>>{
           {"linux-firmware", "linux-firmware >= 20250508.788aadc8-2 requires manual intervention"},
           {"pacman", "Manual intervention for pacman 7.0.0 and local repositories required"},
       }) {
    const auto report = preOneItem(name, title, kNow - days{1});
    const auto found = newsFindings(report);
    ASSERT_EQ(found.size(), 1U) << title;
    EXPECT_EQ(found[0]->severity, Severity::Action);
    EXPECT_EQ(found[0]->level, Level::ManualIntervention);
    EXPECT_EQ(report.overall, Level::ManualIntervention);
    EXPECT_EQ(report.headline, "Manual intervention required");
  }
}

TEST(NewsRule, OtherTitlesAreInfoAndLevelNone) {
  const auto glibc = preOneItem("glibc", "glibc 2.41 corrupting Discord installation", kNow - days{1});
  ASSERT_EQ(newsFindings(glibc).size(), 1U);
  EXPECT_EQ(newsFindings(glibc)[0]->severity, Severity::Info);
  EXPECT_EQ(glibc.overall, Level::None);

  const auto redis = preOneItem("redis", "Valkey to replace Redis in the [extra] Repository", kNow - days{1});
  ASSERT_EQ(newsFindings(redis).size(), 1U);
  EXPECT_EQ(newsFindings(redis)[0]->severity, Severity::Info);
  EXPECT_EQ(redis.overall, Level::None);
}

TEST(NewsRule, PostReportIsInfoOnly) {
  Baseline baseline;
  baseline.old_packages =
      std::make_shared<const std::vector<PackageFacts>>(std::vector{installedAt("linux-firmware", kInstalled)});
  const auto report = postWithNews(
      {upgrade("linux-firmware")}, hostWith({}), &baseline,
      available({news("linux-firmware >= 20250508.788aadc8-2 requires manual intervention", kNow - days{1})}));
  ASSERT_EQ(newsFindings(report).size(), 1U);
  EXPECT_EQ(newsFindings(report)[0]->severity, Severity::Info);
  EXPECT_EQ(report.overall, Level::None);
}

// ---- Coverage notes (REQ-F-038..041) ----

TEST(NewsRule, StaleNoteAfter24HoursPlusOneSecond) {
  NewsRuleInput input = available({});
  input.checked_at = kNow - hours{24};
  EXPECT_THAT(newsNotes(preWithNews({upgrade("vim")}, hostWith({installedAt("vim", kInstalled)}), input)), IsEmpty());
  input.checked_at = kNow - hours{24} - seconds{1};
  EXPECT_THAT(newsNotes(preWithNews({upgrade("vim")}, hostWith({installedAt("vim", kInstalled)}), input)),
              ElementsAre("Arch News matching may be incomplete: the news cache is 24 hours old."));
}

TEST(NewsRule, CountsDistinctInstalledPackagesWithMissingDatesWithoutMatchingTitles) {
  const auto input = available({news("Unrelated maintenance notice", kNow)});
  const auto pre = preWithNews({upgrade("vim"), upgrade("vim"), upgrade("gpm"), install("valkey")},
                               hostWith({installedAt("vim", sys_seconds{}), installedAt("gpm", sys_seconds{})}), input);
  EXPECT_THAT(newsFindings(pre), IsEmpty());
  EXPECT_THAT(newsNotes(pre), ElementsAre(::testing::StartsWith("Install dates were unavailable for 2 packages")));

  const auto post =
      postWithNews({upgrade("vim"), upgrade("vim")}, hostWith({installedAt("vim", kInstalled)}), nullptr, input);
  EXPECT_THAT(newsFindings(post), IsEmpty());
  EXPECT_THAT(newsNotes(post), ElementsAre(::testing::StartsWith("Install dates were unavailable for 1 package;")));
}

TEST(NewsRule, FreshCacheHasNoNote) {
  const auto report = preWithNews({upgrade("vim")}, hostWith({installedAt("vim", kInstalled)}), available({}));
  EXPECT_THAT(newsNotes(report), IsEmpty());
  EXPECT_EQ(report.headline, "No action needed");
}

TEST(NewsRule, MissingCacheGivesOneNoteAndNoFinding) {
  NewsRuleInput input;
  input.now = kNow;
  input.items = {news("glibc news", kNow)};  // ignored when Missing
  const auto report = preWithNews({upgrade("glibc")}, hostWith({installedAt("glibc", kInstalled)}), input);
  EXPECT_THAT(newsNotes(report), ElementsAre("Arch News has not been checked yet."));
  EXPECT_THAT(newsFindings(report), IsEmpty());
  EXPECT_TRUE(report.partial());
}

TEST(NewsRule, DisabledGivesTheSingleNote) {
  NewsRuleInput input = available({news("glibc news", kNow - days{1})});
  input.state = NewsCacheState::Disabled;
  input.checked_at = kNow - days{10};
  input.last_error = "HTTP 503";
  const auto report = preWithNews({upgrade("glibc")}, hostWith({installedAt("glibc", kInstalled)}), input);
  EXPECT_THAT(newsNotes(report), ElementsAre("Arch News checking is disabled"));
  EXPECT_THAT(newsFindings(report), IsEmpty());
}

TEST(NewsRule, LastErrorNoteForEachFailureClass) {
  for (const std::string error : {
           "request timeout",
           "HTTP 503",
           "network error: Connection refused",
           "response larger than 1 MiB",
           "malformed feed: malformed XML",
       }) {
    NewsRuleInput input = available({});
    input.last_error = error;
    EXPECT_THAT(newsNotes(preWithNews({upgrade("vim")}, hostWith({installedAt("vim", kInstalled)}), input)),
                ElementsAre("Arch News could not be refreshed: " + error + "."));
  }
}

TEST(NewsRule, AFirstFailureWithoutACheckShowsOnlyTheError) {
  NewsRuleInput input = available({});
  input.checked_at.reset();
  input.last_error = "HTTP 503";
  EXPECT_THAT(newsNotes(preWithNews({upgrade("vim")}, hostWith({installedAt("vim", kInstalled)}), input)),
              ElementsAre("Arch News could not be refreshed: HTTP 503."));
  input.last_error.clear();
  EXPECT_THAT(newsNotes(preWithNews({upgrade("vim")}, hostWith({installedAt("vim", kInstalled)}), input)),
              ElementsAre("Arch News has not been checked yet."));
}

// ---- The 5a seam (REQ-F-034) ----

TEST(NewsRule, AdviseWithoutTheRuleEqualsFiveAGolden) {
  HostFacts host = hostRunning();
  host.packages = {kernelPackage("linux", "7.3.6-arch1-2")};
  host.packages.front().install_date = kInstalled.time_since_epoch().count();
  const auto without = pre({upgrade("linux")}, host);
  const auto with = preWithNews({upgrade("linux")}, host, available({}));
  EXPECT_EQ(ruleIds(without), ruleIds(with));
  EXPECT_EQ(without.overall, with.overall);
  EXPECT_EQ(without.headline, with.headline);
  EXPECT_EQ(without.coverage, with.coverage);
}

TEST(NewsRule, RuleAddsOnlyNewsFindings) {
  HostFacts host = hostRunning();
  host.packages = {kernelPackage("linux", "7.3.6-arch1-2")};
  host.packages.front().install_date = kInstalled.time_since_epoch().count();
  const auto without = pre({upgrade("linux")}, host);
  const auto with = preWithNews({upgrade("linux")}, host, available({news("linux 7.4 notes", kNow - days{1})}));
  EXPECT_EQ(with.findings.size(), without.findings.size() + 1);
  for (const Finding& finding : with.findings) {
    EXPECT_EQ(finding.news.has_value(), finding.rule_id == "N1");
  }
}

}  // namespace
