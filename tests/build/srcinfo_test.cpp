#include "holonight_packages_build/srcinfo.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <string>

namespace holonight_packages_build {
namespace {

using holonight_packages_domain::BuildReason;
using holonight_packages_domain::DependencyEntry;
using holonight_packages_domain::DependencyKind;
using ::testing::ElementsAre;
using ::testing::Pair;

constexpr std::string_view kSplit = R"(pkgbase = tool
	pkgdesc = A tool
	pkgver = 1.2
	pkgrel = 3
	epoch = 1
	arch = x86_64
	arch = aarch64
	makedepends = cmake>=3.20
	makedepends = tool-data
	makedepends_aarch64 = arm-only
	makedepends_x86_64 = nasm
	checkdepends = python
	depends = glibc
	depends_x86_64 = lib32-thing

pkgname = tool
	depends = glibc
	depends = cmake
	provides = tool-bin=1.2

pkgname = tool-data
	arch = any
)";

std::vector<std::pair<DependencyKind, std::string>> kindsAndTexts(const std::vector<DependencyEntry>& entries) {
  std::vector<std::pair<DependencyKind, std::string>> result;
  result.reserve(entries.size());
  for (const auto& entry : entries) {
    result.emplace_back(entry.kind, entry.text);
  }
  return result;
}

// aur-build-workflow T-011, REQ-F-007.
TEST(SrcinfoTest, OnlyHostAndCommonArchEntriesAreReturned) {
  const auto srcinfo = parseSrcinfo(kSplit);
  ASSERT_TRUE(srcinfo.has_value());
  EXPECT_EQ(srcinfo->base.name, "tool");
  ASSERT_EQ(srcinfo->packages.size(), 2U);
  EXPECT_EQ(srcinfo->fullVersion(), "1:1.2-3");
  const auto entries = hostDependencies(*srcinfo, "x86_64");
  EXPECT_THAT(kindsAndTexts(entries),
              ElementsAre(Pair(DependencyKind::Depends, "glibc"), Pair(DependencyKind::Depends, "lib32-thing"),
                          Pair(DependencyKind::Depends, "cmake"), Pair(DependencyKind::Makedepends, "cmake>=3.20"),
                          Pair(DependencyKind::Makedepends, "tool-data"), Pair(DependencyKind::Makedepends, "nasm"),
                          Pair(DependencyKind::Checkdepends, "python")));
  EXPECT_EQ(entries[3].name, "cmake");
  for (const auto& entry : entries) {
    EXPECT_NE(entry.name, "arm-only");
  }
  EXPECT_TRUE(supportsArchitecture(*srcinfo, "x86_64"));
  EXPECT_FALSE(supportsArchitecture(*srcinfo, "riscv64"));
}

TEST(SrcinfoTest, TheSameNameInTwoKindsGivesBothKinds) {
  const auto srcinfo = parseSrcinfo(kSplit);
  ASSERT_TRUE(srcinfo.has_value());
  int cmake = 0;
  for (const auto& entry : hostDependencies(*srcinfo, "x86_64")) {
    cmake += entry.name == "cmake" ? 1 : 0;
  }
  EXPECT_EQ(cmake, 2);  // depends of the output and makedepends of the pkgbase
}

TEST(SrcinfoTest, AKeyWithoutAValueIsInvalid) {
  EXPECT_EQ(parseSrcinfo("pkgbase = tool\n\tpkgver =\npkgname = tool\n").error(), BuildReason::BadSrcinfo);
  EXPECT_EQ(parseSrcinfo("pkgbase = tool\n\tpkgver\npkgname = tool\n").error(), BuildReason::BadSrcinfo);
  EXPECT_EQ(parseSrcinfo("\tpkgver = 1\npkgbase = tool\npkgname = tool\n").error(), BuildReason::BadSrcinfo);
  EXPECT_EQ(parseSrcinfo("pkgbase = tool\npkgbase = other\npkgname = tool\n").error(), BuildReason::BadSrcinfo);
  EXPECT_EQ(parseSrcinfo("pkgbase = ../tool\npkgname = tool\n").error(), BuildReason::BadSrcinfo);
  EXPECT_EQ(parseSrcinfo("pkgbase = tool\npkgname = a;b\n").error(), BuildReason::BadSrcinfo);
}

TEST(SrcinfoTest, NoPkgnameSectionIsInvalid) {
  EXPECT_EQ(parseSrcinfo("pkgbase = tool\n\tpkgver = 1\n").error(), BuildReason::BadSrcinfo);
  EXPECT_EQ(parseSrcinfo("").error(), BuildReason::BadSrcinfo);
  std::string many = "pkgbase = tool\n";
  for (int index = 0; index < 65; ++index) {
    many += "pkgname = tool" + std::to_string(index) + "\n";
  }
  EXPECT_EQ(parseSrcinfo(many).error(), BuildReason::BadSrcinfo);
}

TEST(SrcinfoTest, AnOutputOverridesAKeyOfThePkgbase) {
  const auto srcinfo = parseSrcinfo(kSplit);
  ASSERT_TRUE(srcinfo.has_value());
  EXPECT_THAT(srcinfo->architecturesOf(srcinfo->packages[1]), ElementsAre("any"));
  EXPECT_THAT(srcinfo->packageValues(srcinfo->packages[0], "depends", "x86_64"), ElementsAre("glibc", "cmake"));
  EXPECT_THAT(srcinfo->packageValues(srcinfo->packages[1], "depends", "x86_64"), ElementsAre("glibc", "lib32-thing"));
  const auto noEpoch = parseSrcinfo("pkgbase = t\n\tpkgver = 2\n\tpkgrel = 1\n\tepoch = 0\npkgname = t\n");
  ASSERT_TRUE(noEpoch.has_value());
  EXPECT_EQ(noEpoch->fullVersion(), "2-1");
}

}  // namespace
}  // namespace holonight_packages_build
