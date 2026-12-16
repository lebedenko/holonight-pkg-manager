#include "holonight_packages_build/batch_rules.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <map>
#include <string>
#include <vector>

namespace holonight_packages_build {
namespace {

using holonight_packages_domain::AurClassification;
using holonight_packages_domain::AurEntry;
using holonight_packages_domain::AurStatus;
using holonight_packages_domain::BuildReason;
using holonight_packages_domain::Candidate;
using holonight_packages_domain::DependencyEntry;
using holonight_packages_domain::DependencyKind;
using ::testing::ElementsAre;
using ::testing::IsEmpty;

AurEntry entry(std::string name, AurClassification classification, std::string base = {}) {
  AurEntry result;
  result.name = std::move(name);
  result.classification = classification;
  result.installed_version = "1.0-1";
  result.aur_version = "1.1-1";
  result.package_base = std::move(base);
  return result;
}

// The local database of the tests: pkgbase -> installed pkgnames.
InstalledOfBase installed(std::map<std::string, std::vector<std::string>> bases) {
  return [bases = std::move(bases)](std::string_view pkgbase) {
    const auto found = bases.find(std::string(pkgbase));
    return found != bases.end() ? found->second : std::vector<std::string>{};
  };
}

// A numeric stand-in for libalpm's vercmp: enough for "1.0-1" against "2".
int numericCompare(std::string_view left, std::string_view right) {
  const double first = std::stod(std::string(left));
  const double second = std::stod(std::string(right));
  if (first < second) {
    return -1;
  }
  return first > second ? 1 : 0;
}

DependencyEntry depends(std::string text) {
  DependencyEntry result;
  result.name = text.substr(0, text.find_first_of("<>="));
  result.text = std::move(text);
  result.kind = DependencyKind::Depends;
  return result;
}

// aur-bulk-update T-008, REQ-F-002, REQ-F-005 to REQ-F-007, REQ-F-045.
TEST(BatchRulesTest, ASplitPkgbaseIsOneRowWithItsInstalledNames) {
  AurStatus status;
  status.entries = {
      entry("tool", AurClassification::AurUpdate),
      entry("tool-libs", AurClassification::AurUpdate, "tool"),
      entry("other", AurClassification::UpToDate),
  };
  const auto rows = buildCandidates(status, installed({{"tool", {"tool-libs", "tool"}}, {"other", {"other"}}}), {});
  ASSERT_EQ(rows.size(), 1U);
  EXPECT_EQ(rows.front().pkgbase, "tool");
  EXPECT_THAT(rows.front().pkgnames, ElementsAre("tool", "tool-libs"));
  EXPECT_EQ(rows.front().installed_version, "1.0-1");
  EXPECT_EQ(rows.front().aur_version, "1.1-1");
  EXPECT_FALSE(rows.front().disabled);
}

TEST(BatchRulesTest, ADevelopmentPackageHasNoRow) {
  AurStatus status;
  status.entries = {
      entry("tool-git", AurClassification::Development),
      entry("odd-git", AurClassification::AurUpdate),
  };  // never produced by 4a; skipped by name too
  EXPECT_THAT(buildCandidates(status, installed({{"tool-git", {"tool-git"}}, {"odd-git", {"odd-git"}}}), {}),
              IsEmpty());
}

TEST(BatchRulesTest, AWaitingArtifactDisablesItsRowAndAnUninstalledPkgbaseHasNone) {
  AurStatus status;
  status.entries = {entry("waits", AurClassification::AurUpdate), entry("gone", AurClassification::AurUpdate)};
  const auto rows = buildCandidates(status, installed({{"waits", {"waits"}}}), {"waits"});
  ASSERT_EQ(rows.size(), 1U);
  EXPECT_EQ(rows.front().pkgbase, "waits");
  EXPECT_TRUE(rows.front().disabled);
  EXPECT_EQ(rows.front().reason, BuildReason::ArtifactWaiting);
}

TEST(BatchRulesTest, SeventeenFilesExceedTheLimit) {
  const BuildLimits limits;
  std::vector<Candidate> selected;
  selected.reserve(9);
  for (int index = 0; index < 8; ++index) {
    selected.push_back(Candidate{
        .pkgbase = "p" + std::to_string(index),
        .pkgnames = {"a" + std::to_string(index), "b" + std::to_string(index)},
        .installed_version = {},
        .aur_version = {},
        .disabled = false,
        .reason = BuildReason::None,
    });
  }
  EXPECT_EQ(selectionLimit(selected, limits), BuildReason::None);  // 8 pkgbases, 16 files
  selected.push_back(Candidate{
      .pkgbase = "p8",
      .pkgnames = {"c8"},
      .installed_version = {},
      .aur_version = {},
      .disabled = false,
      .reason = BuildReason::None,
  });
  EXPECT_EQ(selectionLimit(selected, limits), BuildReason::BatchTooLarge);  // 17 files
  selected.pop_back();
  selected.front().pkgnames.pop_back();
  EXPECT_EQ(selectionLimit(selected, limits), BuildReason::None);

  std::vector<Candidate> many(17, Candidate{});
  EXPECT_EQ(selectionLimit(many, limits), BuildReason::BatchTooLarge);  // 17 pkgbases
}

// aur-bulk-update T-009, REQ-F-010, REQ-F-011.
TEST(BatchRulesTest, FooNeedingBarGe2WithInstalledBar1IsDropped) {
  const std::vector<BatchPeer> peers{
      {.pkgbase = "foo", .pkgnames = {"foo"}, .installed = {{"foo", "1.0"}}},
      {.pkgbase = "bar", .pkgnames = {"bar"}, .installed = {{"bar", "1.0"}}},
  };
  const auto refusal = memberDependencyRefusal("foo", {depends("glibc"), depends("bar>=2")}, peers, numericCompare);
  ASSERT_TRUE(refusal.has_value());
  EXPECT_EQ(refusal->reason, BuildReason::BatchDependency);
  EXPECT_EQ(refusal->other, "bar");
  EXPECT_EQ(refusal->arguments.detail, "bar >= 2");
  EXPECT_EQ(buildReasonText(refusal->reason, refusal->arguments),
            "needs bar >= 2, which this batch is updating; update bar first, then foo");
  // bar itself is not refused.
  EXPECT_EQ(memberDependencyRefusal("bar", {depends("glibc")}, peers, numericCompare), std::nullopt);
}

TEST(BatchRulesTest, FooNeedingBarGe1IsNotDropped) {
  const std::vector<BatchPeer> peers{
      {.pkgbase = "foo", .pkgnames = {"foo"}, .installed = {{"foo", "1.0"}}},
      {.pkgbase = "bar", .pkgnames = {"bar"}, .installed = {{"bar", "1.0"}}},
  };
  EXPECT_EQ(memberDependencyRefusal("foo", {depends("bar>=1")}, peers, numericCompare), std::nullopt);
  EXPECT_EQ(memberDependencyRefusal("foo", {depends("bar")}, peers, numericCompare), std::nullopt);
  EXPECT_EQ(memberDependencyRefusal("foo", {depends("bar<2")}, peers, numericCompare), std::nullopt);
}

TEST(BatchRulesTest, AnUnsatisfiedEntryThatNamesNoMemberKeepsTheOrdinaryResult) {
  const std::vector<BatchPeer> peers{
      {.pkgbase = "foo", .pkgnames = {"foo"}, .installed = {{"foo", "1.0"}}},
      {.pkgbase = "bar", .pkgnames = {"bar"}, .installed = {{"bar", "1.0"}}},
  };
  EXPECT_EQ(memberDependencyRefusal("foo", {depends("libmissing>=3")}, peers, numericCompare), std::nullopt);
}

TEST(BatchRulesTest, ASplitPeerIsNamedByItsPkgname) {
  const std::vector<BatchPeer> peers{
      {.pkgbase = "foo", .pkgnames = {"foo"}, .installed = {{"foo", "1.0"}}},
      {.pkgbase = "bar", .pkgnames = {"bar", "libbar"}, .installed = {{"bar", "1.0"}, {"libbar", "1.0"}}},
  };
  const auto refusal = memberDependencyRefusal("foo", {depends("libbar=2")}, peers, numericCompare);
  ASSERT_TRUE(refusal.has_value());
  EXPECT_EQ(refusal->other, "libbar");
  EXPECT_EQ(refusal->arguments.detail, "libbar = 2");
}

}  // namespace
}  // namespace holonight_packages_build
