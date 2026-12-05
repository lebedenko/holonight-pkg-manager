// external-sources-aur REQ-F-011, REQ-F-014..017, REQ-F-019, REQ-F-021, REQ-F-054 (DESIGN 4.1): the pure classification
// and merge of AUR lookups. The comparator is a fake; the real alpm_pkg_vercmp table is in the backends tests.
#include "holonight_packages_domain/aur_status.h"

#include <gtest/gtest.h>
#include <string>
#include <string_view>
#include <vector>

namespace holonight_packages_domain {
namespace {

constexpr std::int64_t kFirst = 1'764'000'000;
constexpr std::int64_t kSecond = 1'764'003'600;

// Plain byte order is enough for the fixture versions used here ("1.0-1" < "1.1-1").
int fakeCompare(std::string_view left, std::string_view right) { return left.compare(right); }

int failOnCompare(std::string_view /*left*/, std::string_view /*right*/) {
  ADD_FAILURE() << "a development or not-found package was compared";
  return 0;
}

AurRecord aur(const std::string& name, std::string version, const std::string& base = {}) {
  return {
      .name = name,
      .package_base = base.empty() ? name : base,
      .version = std::move(version),
      .maintainer = "alice",
      .out_of_date = std::nullopt,
  };
}

LookupBatch success(std::vector<std::string> names, std::vector<AurRecord> records) {
  return {.names = std::move(names), .outcome = std::move(records)};
}

LookupBatch failure(std::vector<std::string> names, std::string error) {
  return {.names = std::move(names), .outcome = std::move(error)};
}

const AurEntry& entryNamed(const AurStatus& status, std::string_view name) {
  for (const AurEntry& entry : status.entries) {
    if (entry.name == name) {
      return entry;
    }
  }
  static const AurEntry kMissing{};
  ADD_FAILURE() << "no entry " << name;
  return kMissing;
}

TEST(AurClassifyTest, EveryDevelopmentSuffixIsDevelopmentAndNeverCounted) {
  for (const std::string_view suffix : kDevelopmentSuffixes) {
    const std::string name = "tool" + std::string(suffix);
    const AurRecord newer = aur(name, "9.0-1");
    EXPECT_TRUE(isDevelopmentName(name)) << name;
    EXPECT_EQ(classify(name, "1.0-1", &newer, failOnCompare), AurClassification::Development) << name;

    const std::vector<ForeignPackage> foreign{{.name = name, .version = "1.0-1"}};
    const std::vector<LookupBatch> batches{success({name}, {newer})};
    const AurStatus status = applyLookup({}, foreign, batches, kFirst, failOnCompare);
    EXPECT_TRUE(externalUpdateCounts(status).empty()) << name;
    EXPECT_EQ(entryNamed(status, name).maintainer, "alice") << name;  // metadata stored like any found package
  }
  EXPECT_FALSE(isDevelopmentName("git"));
  EXPECT_FALSE(isDevelopmentName("-git"));
  EXPECT_FALSE(isDevelopmentName("gitg"));
  EXPECT_FALSE(isDevelopmentName("tool-github"));
}

TEST(AurClassifyTest, ADevelopmentPackageAbsentFromTheResponseIsNotFound) {
  EXPECT_EQ(classify("tool-git", "1.0-1", nullptr, failOnCompare), AurClassification::NotFound);
}

TEST(AurClassifyTest, NewerAurVersionIsAnUpdateAndCounted) {
  const AurRecord newer = aur("tool", "1.1-1");
  EXPECT_EQ(classify("tool", "1.0-1", &newer, fakeCompare), AurClassification::AurUpdate);
  const std::vector<ForeignPackage> foreign{{.name = "tool", .version = "1.0-1"}};
  const std::vector<LookupBatch> batches{success({"tool"}, {newer})};
  const AurStatus status = applyLookup({}, foreign, batches, kFirst, fakeCompare);
  EXPECT_EQ(externalUpdateCounts(status), (std::map<std::string, std::uint32_t>{{"aur", 1}}));
  EXPECT_EQ(entryNamed(status, "tool").aur_version, "1.1-1");
  EXPECT_EQ(entryNamed(status, "tool").last_lookup_at, kFirst);
}

TEST(AurClassifyTest, EqualNewerInstalledAndAbsentGiveUpToDateInstalledNewerNotFound) {
  const AurRecord same = aur("same", "1.0-1");
  const AurRecord older = aur("ahead", "1.0-1");
  const std::vector<ForeignPackage> foreign{
      {.name = "absent", .version = "1.0-1"},
      {.name = "ahead", .version = "2.0-1"},
      {.name = "same", .version = "1.0-1"},
  };
  const std::vector<LookupBatch> batches{success({"absent", "ahead", "same"}, {same, older})};
  const AurStatus status = applyLookup({}, foreign, batches, kFirst, fakeCompare);
  EXPECT_EQ(entryNamed(status, "same").classification, AurClassification::UpToDate);
  EXPECT_EQ(entryNamed(status, "ahead").classification, AurClassification::InstalledNewer);
  EXPECT_EQ(entryNamed(status, "absent").classification, AurClassification::NotFound);
  EXPECT_TRUE(entryNamed(status, "absent").aur_version.empty());
  EXPECT_TRUE(externalUpdateCounts(status).empty());
}

TEST(AurClassifyTest, SplitPackageMatchesByNameNotByPackageBase) {
  const AurRecord libs = aur("foo-libs", "1.0-1", "foo");
  const std::vector<ForeignPackage> foreign{
      {.name = "foo", .version = "1.0-1"},
      {.name = "foo-libs", .version = "1.0-1"},
  };
  const std::vector<LookupBatch> batches{success({"foo", "foo-libs"}, {libs})};
  const AurStatus status = applyLookup({}, foreign, batches, kFirst, fakeCompare);
  EXPECT_EQ(entryNamed(status, "foo-libs").classification, AurClassification::UpToDate);
  EXPECT_EQ(entryNamed(status, "foo-libs").package_base, "foo");
  EXPECT_EQ(entryNamed(status, "foo").classification, AurClassification::NotFound);
}

TEST(AurClassifyTest, A503KeepsThePreviousClassificationAndSetsTheStaleText) {
  const std::vector<ForeignPackage> foreign{{.name = "tool", .version = "1.0-1"}};
  const std::vector<LookupBatch> first{success({"tool"}, {aur("tool", "1.1-1")})};
  const AurStatus before = applyLookup({}, foreign, first, kFirst, fakeCompare);
  const std::vector<LookupBatch> second{failure({"tool"}, "HTTP 503")};
  const AurStatus after = applyLookup(before, foreign, second, kSecond, fakeCompare);
  const AurEntry& entry = entryNamed(after, "tool");
  EXPECT_EQ(entry.classification, AurClassification::AurUpdate);
  EXPECT_NE(entry.last_error.find("503"), std::string::npos);
  EXPECT_EQ(entry.last_lookup_at, kFirst);  // the time of the data, not of the failed attempt
  EXPECT_EQ(externalUpdateCounts(after), (std::map<std::string, std::uint32_t>{{"aur", 1}}));

  const AurStatus recovered = applyLookup(after, foreign, first, kSecond, fakeCompare);
  EXPECT_TRUE(entryNamed(recovered, "tool").last_error.empty());
}

TEST(AurClassifyTest, ARepeatedFailureWithTheSameTextChangesNothing) {
  const std::vector<ForeignPackage> foreign{{.name = "tool", .version = "1.0-1"}};
  const std::vector<LookupBatch> failed{failure({"tool"}, "HTTP 503")};
  const AurStatus once = applyLookup({}, foreign, failed, kFirst, fakeCompare);
  EXPECT_EQ(applyLookup(once, foreign, failed, kSecond, fakeCompare), once);
}

TEST(AurClassifyTest, AFirstFailureLeavesAnUnknownEntry) {
  const std::vector<ForeignPackage> foreign{{.name = "tool", .version = "1.0-1"}};
  const std::vector<LookupBatch> batches{failure({"tool"}, "request timeout")};
  const AurStatus status = applyLookup({}, foreign, batches, kFirst, fakeCompare);
  const AurEntry& entry = entryNamed(status, "tool");
  EXPECT_FALSE(entry.classification.has_value());
  EXPECT_EQ(entry.last_error, "request timeout");
  EXPECT_EQ(entry.last_lookup_at, 0);
  EXPECT_TRUE(externalUpdateCounts(status).empty());  // no "aur" key rather than a fresh zero
}

TEST(AurClassifyTest, AVanishedPackageBecomesNotFound) {
  const std::vector<ForeignPackage> foreign{{.name = "tool", .version = "1.0-1"}};
  const std::vector<LookupBatch> found{success({"tool"}, {aur("tool", "1.0-1")})};
  const std::vector<LookupBatch> gone{success({"tool"}, {})};
  const AurStatus before = applyLookup({}, foreign, found, kFirst, fakeCompare);
  const AurStatus after = applyLookup(before, foreign, gone, kSecond, fakeCompare);
  EXPECT_EQ(entryNamed(after, "tool").classification, AurClassification::NotFound);
  EXPECT_FALSE(entryNamed(after, "tool").maintainer.has_value());
}

TEST(AurClassifyTest, AnUninstalledPackageIsDroppedOnlyAfterASuccessfulLookup) {
  const std::vector<ForeignPackage> both{{.name = "gone", .version = "1.0-1"}, {.name = "tool", .version = "1.0-1"}};
  const std::vector<ForeignPackage> one{{.name = "tool", .version = "1.0-1"}};
  const std::vector<LookupBatch> first{success({"gone", "tool"}, {aur("gone", "1.0-1"), aur("tool", "1.0-1")})};
  const AurStatus before = applyLookup({}, both, first, kFirst, fakeCompare);

  const std::vector<LookupBatch> failed{failure({"tool"}, "HTTP 503")};
  EXPECT_EQ(applyLookup(before, one, failed, kSecond, fakeCompare).entries.size(), 2U);

  const std::vector<LookupBatch> succeeded{success({"tool"}, {aur("tool", "1.0-1")})};
  const AurStatus after = applyLookup(before, one, succeeded, kSecond, fakeCompare);
  ASSERT_EQ(after.entries.size(), 1U);
  EXPECT_EQ(after.entries.front().name, "tool");
}

TEST(AurClassifyTest, ApplyLookupKeepsTheLinkTemplatesAndSortsByName) {
  AurStatus previous;
  previous.link_templates = {{.label = "View on AUR", .url = "https://aur.archlinux.org/packages/{name}"}};
  const std::vector<ForeignPackage> foreign{{.name = "a", .version = "1"}, {.name = "b", .version = "1"}};
  const std::vector<LookupBatch> batches{success({"b"}, {aur("b", "1")}), success({"a"}, {aur("a", "1")})};
  const AurStatus status = applyLookup(previous, foreign, batches, kFirst, fakeCompare);
  EXPECT_EQ(status.link_templates, previous.link_templates);
  ASSERT_EQ(status.entries.size(), 2U);
  EXPECT_EQ(status.entries[0].name, "a");
  EXPECT_EQ(status.entries[1].name, "b");
}

TEST(AurClassifyTest, LongMaintainerAndErrorTextsAreCutAtAUtf8Boundary) {
  AurRecord record = aur("tool", "1.0-1");
  record.maintainer = std::string(63, 'm') + "\xC3\xA9";  // 'é' would straddle byte 64
  const std::vector<ForeignPackage> foreign{{.name = "tool", .version = "1.0-1"}};
  const std::vector<LookupBatch> batches{success({"tool"}, {record})};
  const AurStatus status = applyLookup({}, foreign, batches, kFirst, fakeCompare);
  EXPECT_EQ(entryNamed(status, "tool").maintainer, std::string(63, 'm'));

  const std::vector<LookupBatch> failed{failure({"tool"}, std::string(300, 'e'))};
  EXPECT_EQ(entryNamed(applyLookup(status, foreign, failed, kSecond, fakeCompare), "tool").last_error.size(),
            kMaxErrorBytes);
}

TEST(AurClassifyTest, ReclassifyFollowsALocalUpgradeWithoutARequest) {
  const std::vector<ForeignPackage> old_version{{.name = "tool", .version = "1.0-1"}};
  const std::vector<LookupBatch> batches{success({"tool"}, {aur("tool", "1.1-1")})};
  const AurStatus status = applyLookup({}, old_version, batches, kFirst, fakeCompare);
  const std::vector<ForeignPackage> upgraded{{.name = "tool", .version = "1.1-1"}};
  const std::optional<AurStatus> next = reclassify(status, upgraded, fakeCompare);
  ASSERT_TRUE(next.has_value());
  EXPECT_EQ(entryNamed(*next, "tool").classification, AurClassification::UpToDate);
  EXPECT_EQ(entryNamed(*next, "tool").installed_version, "1.1-1");
  EXPECT_EQ(entryNamed(*next, "tool").last_lookup_at, kFirst);
  EXPECT_TRUE(externalUpdateCounts(*next).empty());
}

TEST(AurClassifyTest, ReclassifyDropsUninstalledAndNeverComparesDevelopmentOrNotFound) {
  const std::vector<ForeignPackage> foreign{
      {.name = "gone", .version = "1"},
      {.name = "missing", .version = "1"},
      {.name = "tool-git", .version = "1"},
  };
  const std::vector<LookupBatch> batches{
      success({"gone", "missing", "tool-git"}, {aur("gone", "1"), aur("tool-git", "5")}),
  };
  const AurStatus status = applyLookup({}, foreign, batches, kFirst, fakeCompare);
  const std::vector<ForeignPackage> later{{.name = "missing", .version = "2"}, {.name = "tool-git", .version = "2"}};
  const std::optional<AurStatus> next = reclassify(status, later, failOnCompare);
  ASSERT_TRUE(next.has_value());
  ASSERT_EQ(next->entries.size(), 2U);
  EXPECT_EQ(entryNamed(*next, "missing").classification, AurClassification::NotFound);
  EXPECT_EQ(entryNamed(*next, "tool-git").classification, AurClassification::Development);
}

TEST(AurClassifyTest, ReclassifyReturnsNulloptWhenNothingChanged) {
  const std::vector<ForeignPackage> foreign{{.name = "tool", .version = "1.0-1"}};
  const std::vector<LookupBatch> batches{success({"tool"}, {aur("tool", "1.1-1")})};
  const AurStatus status = applyLookup({}, foreign, batches, kFirst, fakeCompare);
  EXPECT_FALSE(reclassify(status, foreign, fakeCompare).has_value());
}

TEST(AurClassifyTest, ExternalUpdateCountsOmitZeroAndUnknown) {
  EXPECT_TRUE(externalUpdateCounts({}).empty());
  AurStatus status;
  status.entries = {
      {.name = "a", .classification = std::nullopt},
      {.name = "b", .classification = AurClassification::UpToDate},
  };
  EXPECT_TRUE(externalUpdateCounts(status).empty());
  status.entries.push_back({.name = "c", .classification = AurClassification::AurUpdate});
  status.entries.push_back({.name = "d", .classification = AurClassification::AurUpdate});
  EXPECT_EQ(externalUpdateCounts(status), (std::map<std::string, std::uint32_t>{{"aur", 2}}));
}

TEST(AurClassifyTest, TruncateUtf8KeepsShortTextAndNeverSplitsASequence) {
  EXPECT_EQ(truncateUtf8("abc", 3), "abc");
  EXPECT_EQ(truncateUtf8("abcd", 3), "abc");
  EXPECT_EQ(truncateUtf8("a\xE2\x82\xAC", 3), "a");  // the euro sign needs bytes 2..4
  EXPECT_EQ(truncateUtf8("a\xE2\x82\xAC", 4), "a\xE2\x82\xAC");
}

}  // namespace
}  // namespace holonight_packages_domain
