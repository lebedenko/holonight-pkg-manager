#include "holonight_packages_build/review_listing.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <string>

namespace holonight_packages_build {
namespace {

using namespace std::string_literals;
using ::testing::ElementsAre;

ReviewEntry entry(std::string path, ReviewEntryKind kind = ReviewEntryKind::Text) {
  return ReviewEntry{.path = std::move(path), .object = "o", .size = 1, .kind = kind, .sha256 = {}, .change = 0};
}

std::vector<std::string> paths(const std::vector<ReviewEntry>& entries) {
  std::vector<std::string> result;
  result.reserve(entries.size());
  for (const auto& item : entries) {
    result.push_back(item.path);
  }
  return result;
}

// aur-build-workflow T-013, REQ-F-019.
TEST(ReviewListingTest, InstallPkgbuildSrcinfoThenPathOrder) {
  std::vector<ReviewEntry> entries{
      entry("z.patch"),     entry("zz.png", ReviewEntryKind::Binary),
      entry(".SRCINFO"),    entry("PKGBUILD"),
      entry("foo.install"), entry("a/b.install"),
      entry("README"),      entry("sub/PKGBUILD"),
  };
  orderReviewEntries(entries);
  EXPECT_THAT(paths(entries), ElementsAre("a/b.install", "foo.install", "PKGBUILD", ".SRCINFO", "README",
                                          "sub/PKGBUILD", "z.patch", "zz.png"));
}

TEST(ReviewListingTest, BinaryEntryHasSizeAndSha256AndNoText) {
  EXPECT_EQ(classifyBlob("pkgname=tool\n"), ReviewEntryKind::Text);
  EXPECT_EQ(classifyBlob("caf\xC3\xA9\n"), ReviewEntryKind::Text);
  EXPECT_EQ(classifyBlob("\x89PNG\r\n\x1a\n\0\0\0"s), ReviewEntryKind::Binary);  // NUL
  EXPECT_EQ(classifyBlob("latin1 caf\xE9 text"), ReviewEntryKind::Binary);       // invalid UTF-8
  EXPECT_EQ(classifyBlob("cut in \xC3", 8000, true), ReviewEntryKind::Text);     // truncated read
  EXPECT_EQ(classifyBlob("cut in \xC3", 8000, false), ReviewEntryKind::Binary);
  std::string late(9000, 'a');
  late[8500] = '\0';
  EXPECT_EQ(classifyBlob(late, 8000), ReviewEntryKind::Text);  // a NUL past the probe is not a binary marker...
  EXPECT_EQ(classifyBlob(late, 9000), ReviewEntryKind::Binary);

  const auto tree = parseLsTree(
      "100644 blob 78981922613b2afb6025042ff6bd878ac1994e85       2\tPKGBUILD\0"
      "100644 blob 8352675d67aed6625ece79af41c27fdb4ee2e867  123456\tzz.png\0"
      "120000 blob e925797940020dc34cdfb775c7d3d4d311283ff5       8\tlink\0"
      "160000 commit 587be6b4c3f93f93c489c0111bba5596147a26cb       -\tsub\0"s);
  ASSERT_TRUE(tree.has_value());
  ASSERT_EQ(tree->size(), 4U);
  EXPECT_EQ((*tree)[1].size, 123456U);
  EXPECT_EQ((*tree)[1].path, "zz.png");
  EXPECT_EQ((*tree)[1].object, "8352675d67aed6625ece79af41c27fdb4ee2e867");
  EXPECT_TRUE(isRegularBlob((*tree)[0]));
  EXPECT_FALSE(isRegularBlob((*tree)[2]));  // a symbolic link is never followed
  EXPECT_FALSE(isRegularBlob((*tree)[3]));  // a submodule
  EXPECT_FALSE(parseLsTree("100644 blob abc\tno-size\0"s).has_value());
  EXPECT_FALSE(parseLsTree("100644 blob abc 12x\tbad\0"s).has_value());
  EXPECT_FALSE(parseLsTree("100644 blob abc 1\t\0"s).has_value());
}

// REQ-F-020.
TEST(ReviewListingTest, RawDiffKeepsOnlyTheChangedEntries) {
  const auto diff = parseRawDiff(
      ":100644 100644 78981922613b2afb6025042ff6bd878ac1994e85 61780798228d17af2d34fce4cfbdf35556832472 M\0PKGBUILD\0"
      ":100644 000000 8352675d67aed6625ece79af41c27fdb4ee2e867 0000000000000000000000000000000000000000 D\0bin.dat\0"
      ":000000 100644 0000000000000000000000000000000000000000 8ba3a16384aacc37d01564b28401755ce8053f51 A\0new.txt\0"
      ":100644 100644 8ba3a16384aacc37d01564b28401755ce8053f51 8ba3a16384aacc37d01564b28401755ce8053f51 M\0same\0"
      ":100644 100644 1111111111111111111111111111111111111111 2222222222222222222222222222222222222222 U\0merge\0"s);
  ASSERT_TRUE(diff.has_value());
  ASSERT_EQ(diff->size(), 3U);
  EXPECT_EQ((*diff)[0].path, "PKGBUILD");
  EXPECT_EQ((*diff)[0].status, 'M');
  EXPECT_EQ((*diff)[1].status, 'D');
  EXPECT_EQ((*diff)[2].new_object, "8ba3a16384aacc37d01564b28401755ce8053f51");
  EXPECT_FALSE(parseRawDiff("100644 100644 a b M\0x\0"s).has_value());  // no leading colon
  EXPECT_FALSE(parseRawDiff(":100644 100644 a b M\0"s).has_value());    // no path
  EXPECT_TRUE(parseRawDiff("").has_value());
}

}  // namespace
}  // namespace holonight_packages_build
