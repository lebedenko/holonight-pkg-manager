#include "holonight_packages_backends/alpm_version_compare.h"

#include <array>
#include <gtest/gtest.h>
#include <string_view>

namespace holonight_packages_backends {
namespace {

int sign(int value) {
  if (value == 0) {
    return 0;
  }
  return value > 0 ? 1 : -1;
}

struct Pair {
  std::string_view left;
  std::string_view right;
  int expected;  // sign of alpmVersionCompare(left, right)
};

// external-sources-aur REQ-F-018: pacman's ordering, not a string or semantic-version ordering.
TEST(AlpmVersionCompareTest, EpochPkgrelAndPrereleasePairs) {
  constexpr auto kPairs = std::to_array<Pair>({
      {.left = "1.0-1", .right = "1.0-1", .expected = 0},
      {.left = "1.0-2", .right = "1.0-1", .expected = 1},      // pkgrel
      {.left = "1.0.1-1", .right = "1.0-9", .expected = 1},    // pkgver before pkgrel
      {.left = "1:1.0-1", .right = "2.0-1", .expected = 1},    // epoch wins
      {.left = "0:2.0-1", .right = "2.0-1", .expected = 0},    // explicit zero epoch
      {.left = "1.0rc1-1", .right = "1.0-1", .expected = -1},  // pre-release sorts first
      {.left = "1.0alpha-1", .right = "1.0beta-1", .expected = -1},
      {.left = "1.10-1", .right = "1.9-1", .expected = 1},  // numeric, not lexical
      {.left = "1.0", .right = "1.0-1", .expected = 0},     // a missing pkgrel compares equal
      {.left = "r120.abc-1", .right = "r99.fff-1", .expected = 1},
  });
  for (const Pair& pair : kPairs) {
    EXPECT_EQ(sign(alpmVersionCompare(pair.left, pair.right)), pair.expected) << pair.left << " vs " << pair.right;
    EXPECT_EQ(sign(alpmVersionCompare(pair.right, pair.left)), -pair.expected) << pair.right << " vs " << pair.left;
  }
}

TEST(AlpmVersionCompareTest, AViewThatIsNotNulTerminatedComparesOnlyItsCharacters) {
  constexpr std::string_view kText = "2.0-19";
  EXPECT_EQ(alpmVersionCompare(kText.substr(0, 5), "2.0-1"), 0);
}

}  // namespace
}  // namespace holonight_packages_backends
