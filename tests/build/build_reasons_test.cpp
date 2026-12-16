#include "holonight_packages_build/build_reasons.h"

#include <cctype>
#include <gmock/gmock.h>
#include <gtest/gtest.h>

namespace holonight_packages_build {
namespace {

using holonight_packages_domain::BuildReason;
using holonight_packages_domain::buildReasonName;
using holonight_packages_domain::kBuildReasonCount;
using ::testing::HasSubstr;
using ::testing::Not;

std::string lowerFirst(std::string text) {
  if (!text.empty()) {
    text.front() = static_cast<char>(std::tolower(static_cast<unsigned char>(text.front())));
  }
  return text;
}

// aur-build-workflow T-018.
TEST(BuildReasonsTest, EveryReasonHasACodeAndAText) {
  for (std::size_t value = 1; value < kBuildReasonCount; ++value) {
    const auto reason = static_cast<BuildReason>(value);
    EXPECT_FALSE(buildReasonName(reason).empty()) << value;
    EXPECT_FALSE(buildReasonText(reason).empty()) << buildReasonName(reason);
  }
  EXPECT_TRUE(buildReasonText(BuildReason::None).empty());
}

// The SPEC's phrases (REQ-F-005, REQ-F-013, REQ-F-015, REQ-F-032); the display text starts with a capital.
TEST(BuildReasonsTest, TheSpecTextsAreExact) {
  EXPECT_EQ(buildReasonText(BuildReason::AurDisabled), "AUR is disabled");
  EXPECT_EQ(lowerFirst(buildReasonText(BuildReason::ArchUnsupported)), "architecture not supported by this package");
  EXPECT_EQ(lowerFirst(buildReasonText(BuildReason::NotFound)), "not found in the AUR, or removed");
  EXPECT_EQ(lowerFirst(buildReasonText(BuildReason::DiskSpace)), "not enough disk space for the build");
  EXPECT_EQ(buildReasonText(BuildReason::UnsatisfiedDependencies,
                            {.name = {}, .repository = {}, .names = {"a", "b"}, .detail = {}}),
            "These dependencies are not in the official repositories and are not installed: a, b");
  EXPECT_EQ(
      buildReasonText(BuildReason::InRepository, {.name = "vim", .repository = "extra", .names = {}, .detail = {}}),
      "\"vim\" is in an official repository (extra), so it is not an AUR package");
  EXPECT_EQ(buildReasonText(BuildReason::SandboxPropertyRejected,
                            {.name = "PrivatePIDs", .repository = {}, .names = {}, .detail = {}}),
            "The build sandbox cannot be applied: PrivatePIDs was rejected");
}

TEST(BuildReasonsTest, ArgumentsArePlainAndBounded) {
  const std::string text =
      buildReasonText(BuildReason::InvalidName,
                      {.name = "a\x1b[31m\nb" + std::string(1000, 'x'), .repository = {}, .names = {}, .detail = {}});
  EXPECT_THAT(text, Not(HasSubstr("\x1b")));
  EXPECT_THAT(text, Not(HasSubstr("\n")));
  EXPECT_LT(text.size(), 300U);
}

// DESIGN 5.5 step 4, REQ-F-017, REQ-F-032.
TEST(BuildReasonsTest, FailureLinesMapToDiskSpaceAndSourceDownload) {
  EXPECT_EQ(failureLineReason("cc1plus: fatal error: write: No space left on device"), BuildReason::DiskSpace);
  EXPECT_EQ(failureLineReason("==> ERROR: Failure while downloading tool-1.1.tar.gz"),
            BuildReason::SourceDownloadFailed);
  EXPECT_EQ(failureLineReason("==> ERROR: A failure occurred in build()."), std::nullopt);
  EXPECT_EQ(failureLineReason(""), std::nullopt);
}

// aur-bulk-update T-007: the SPEC's verbatim batch texts (REQ-F-010, REQ-F-022, REQ-F-031, REQ-F-035, REQ-F-036).
TEST(BuildReasonsTest, TheBatchSpecTextsAreExact) {
  EXPECT_EQ(buildReasonText(BuildReason::SkippedByUser), "skipped by the user");
  EXPECT_EQ(buildReasonText(BuildReason::BatchCancelled), "batch cancelled");
  EXPECT_EQ(buildReasonText(BuildReason::ReviewTimedOut), "review timed out");
  EXPECT_EQ(buildReasonText(BuildReason::BatchRunning), "a batch update is running");
  EXPECT_EQ(lowerFirst(buildReasonText(BuildReason::Busy)), "another build is running");
  EXPECT_EQ(lowerFirst(buildReasonText(BuildReason::ArtifactWaiting)),
            "a built package is waiting to be installed or discarded");
  EXPECT_EQ(buildReasonText(BuildReason::BatchDependency,
                            {.name = "foo", .repository = {}, .names = {"bar"}, .detail = "bar >= 2"}),
            "needs bar >= 2, which this batch is updating; update bar first, then foo");
  EXPECT_THAT(buildReasonText(BuildReason::BatchTooLarge), HasSubstr("16"));
}

// The 4b ordinals did not move: the batch codes are appended after NotText.
TEST(BuildReasonsTest, TheExistingOrdinalsDidNotMove) {
  EXPECT_EQ(static_cast<int>(BuildReason::AurDisabled), 1);
  EXPECT_EQ(static_cast<int>(BuildReason::Busy), 13);
  EXPECT_EQ(static_cast<int>(BuildReason::ServiceRestarted), 31);
  EXPECT_EQ(static_cast<int>(BuildReason::NotText), 37);
  EXPECT_EQ(static_cast<int>(BuildReason::BatchRunning), 38);
  EXPECT_EQ(static_cast<std::size_t>(BuildReason::Cancelled) + 1, kBuildReasonCount);
}

}  // namespace
}  // namespace holonight_packages_build
