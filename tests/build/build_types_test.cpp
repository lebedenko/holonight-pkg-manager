#include "holonight_packages_domain/build_types.h"

#include "holonight_packages_domain/batch_types.h"

#include <gtest/gtest.h>
#include <string>

namespace holonight_packages_domain {
namespace {

// aur-build-workflow T-010, REQ-F-004: names that reach a URL or a path.
TEST(BuildTypesTest, PackageNamePatternTable) {
  for (const std::string refused :
       {"../x", "a;b", "-x", "a b", "", ".hidden", "_x", "@x", "Tool", "a/b", "x.pkg.tar.zst", "https://x"}) {
    EXPECT_FALSE(isValidBuildPackageName(refused)) << refused;
  }
  for (const std::string accepted :
       {"tool-git", "tool", "0ad", "lib32-foo", "foo+bar", "foo_bar", "foo@2", "foo.bar"}) {
    EXPECT_TRUE(isValidBuildPackageName(accepted)) << accepted;
  }
  EXPECT_FALSE(isValidBuildPackageName(std::string(256, 'a')));
  EXPECT_TRUE(isValidBuildPackageName(std::string(255, 'a')));
}

TEST(BuildTypesTest, StateNamesRoundTrip) {
  for (int value = 0; value <= static_cast<int>(BuildState::Cancelled); ++value) {
    const auto state = static_cast<BuildState>(value);
    EXPECT_FALSE(buildStateName(state).empty());
    EXPECT_EQ(parseBuildState(buildStateName(state)), state);
  }
  EXPECT_EQ(buildStateName(BuildState::Installing), "installing");
  EXPECT_EQ(parseBuildState("Ready"), std::nullopt);
  for (std::size_t value = 0; value < kBuildReasonCount; ++value) {
    const auto reason = static_cast<BuildReason>(value);
    EXPECT_EQ(parseBuildReason(buildReasonName(reason)), reason) << value;
  }
  EXPECT_EQ(buildReasonName(BuildReason::None), "");
  EXPECT_EQ(buildReasonName(BuildReason::NotText), "not_text");
  EXPECT_EQ(reviewKindName(ReviewKind::FullBaselineMissing), "full_baseline_missing");
  EXPECT_EQ(parseDependencyClass("aur_only"), DependencyClass::AurOnly);
  EXPECT_EQ(parseDependencyKind("checkdepends"), DependencyKind::Checkdepends);
  EXPECT_EQ(parseBuildKind("rebuild"), BuildKind::Rebuild);
  EXPECT_EQ(parseOutputKind("debug"), OutputKind::Debug);
}

TEST(BuildTypesTest, FinalAndActiveStates) {
  EXPECT_TRUE(isFinalBuildState(BuildState::Installed));
  EXPECT_TRUE(isFinalBuildState(BuildState::Failed));
  EXPECT_TRUE(isFinalBuildState(BuildState::Cancelled));
  EXPECT_FALSE(isFinalBuildState(BuildState::Ready));
  EXPECT_TRUE(isActiveBuildState(BuildState::Installing));
  EXPECT_FALSE(isActiveBuildState(BuildState::Ready));
}

TEST(BuildTypesTest, RefsAndCommitIds) {
  EXPECT_TRUE(isValidBuildRef(std::string(32, 'f')));
  EXPECT_FALSE(isValidBuildRef(std::string(32, 'F')));
  EXPECT_FALSE(isValidBuildRef(std::string(31, 'a')));
  EXPECT_TRUE(isValidCommitId(std::string(40, '0')));
  EXPECT_TRUE(isValidCommitId(std::string(64, 'a')));
  EXPECT_FALSE(isValidCommitId(std::string(41, 'a')));
  EXPECT_FALSE(isValidCommitId("HEAD"));
}

// aur-bulk-update T-006, REQ-NF-002, REQ-F-037: the batch wire names round-trip, and a single build has no batch.
TEST(BatchTypesTest, StateNamesRoundTripAndAnUnknownNameIsRefused) {
  for (int value = 0; value <= static_cast<int>(BatchState::Ended); ++value) {
    const auto state = static_cast<BatchState>(value);
    EXPECT_FALSE(batchStateName(state).empty()) << value;
    EXPECT_EQ(parseBatchState(batchStateName(state)), state);
  }
  for (int value = 0; value <= static_cast<int>(MemberState::Installed); ++value) {
    const auto state = static_cast<MemberState>(value);
    EXPECT_FALSE(memberStateName(state).empty()) << value;
    EXPECT_EQ(parseMemberState(memberStateName(state)), state);
  }
  EXPECT_EQ(batchStateName(BatchState::AwaitingDependencies), "awaiting_dependencies");
  EXPECT_EQ(memberStateName(MemberState::Skipped), "skipped");
  EXPECT_EQ(parseBatchState("Ended"), std::nullopt);
  EXPECT_EQ(parseBatchState(""), std::nullopt);
  EXPECT_EQ(parseMemberState("ready"), std::nullopt);
  EXPECT_TRUE(BuildRecord{}.batch.empty());
  EXPECT_TRUE(BuildSummary{}.batch.empty());
}

}  // namespace
}  // namespace holonight_packages_domain
