#include "holonight_packages_build/dependency_planning.h"

#include "fake_dependency_oracle.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

namespace holonight_packages_build {
namespace {

using holonight_packages_domain::DependencyClass;
using holonight_packages_domain::DependencyEntry;
using holonight_packages_domain::DependencyKind;
using holonight_packages_testing::FakeDependencyOracle;
using ::testing::ElementsAre;
using ::testing::IsEmpty;

DependencyEntry entry(std::string text, DependencyKind kind) {
  DependencyEntry result;
  result.name = parseDependency(text).name;
  result.text = std::move(text);
  result.kind = kind;
  return result;
}

TEST(DependencyPlanningTest, ParsesNameOperatorAndVersion) {
  EXPECT_EQ(parseDependency("cmake>=3.20"), (ParsedDependency{.name = "cmake", .op = ">=", .version = "3.20"}));
  EXPECT_EQ(parseDependency("a<2"), (ParsedDependency{.name = "a", .op = "<", .version = "2"}));
  EXPECT_EQ(parseDependency("a=1:2-3"), (ParsedDependency{.name = "a", .op = "=", .version = "1:2-3"}));
  EXPECT_EQ(parseDependency("a<=2"), (ParsedDependency{.name = "a", .op = "<=", .version = "2"}));
  EXPECT_EQ(parseDependency("plain"), (ParsedDependency{.name = "plain", .op = "", .version = ""}));
}

// aur-build-workflow T-012, REQ-F-008, REQ-F-009.
TEST(DependencyPlanningTest, FourClassesAndAProvidesOnlyEntryIsSatisfied) {
  FakeDependencyOracle oracle;
  oracle.installed["glibc"] = {.package = "glibc", .repository = ""};
  oracle.installed["libfoo.so"] = {.package = "foo", .repository = ""};  // provides only
  oracle.sync["cmake>=3.20"] = {.package = "cmake", .repository = "extra"};
  oracle.sync["java-environment"] = {.package = "jdk-openjdk", .repository = "extra"};  // first provider
  const std::vector<DependencyEntry> entries{
      entry("glibc", DependencyKind::Depends),           entry("libfoo.so", DependencyKind::Depends),
      entry("cmake>=3.20", DependencyKind::Makedepends), entry("java-environment", DependencyKind::Makedepends),
      entry("aur-lib", DependencyKind::Depends),         entry("ghost", DependencyKind::Checkdepends),
      entry("tool-data", DependencyKind::Depends),
  };
  const std::set<std::string> self{"tool", "tool-data"};
  EXPECT_THAT(namesNeedingAurLookup(entries, self, oracle), ElementsAre("aur-lib", "ghost"));
  const auto plan = planDependencies(entries, self, oracle, {"aur-lib"});
  ASSERT_EQ(plan.entries.size(), 7U);
  EXPECT_EQ(plan.entries[0].klass, DependencyClass::Installed);
  EXPECT_EQ(plan.entries[1].klass, DependencyClass::Installed);
  EXPECT_EQ(plan.entries[2].klass, DependencyClass::Sync);
  EXPECT_EQ(plan.entries[2].repository, "extra");
  EXPECT_EQ(plan.entries[3].target, "jdk-openjdk");
  EXPECT_EQ(plan.entries[4].klass, DependencyClass::AurOnly);
  EXPECT_EQ(plan.entries[5].klass, DependencyClass::NotFound);
  EXPECT_EQ(plan.entries[6].klass, DependencyClass::Self);
  EXPECT_THAT(plan.install_targets, ElementsAre("cmake", "jdk-openjdk"));
  EXPECT_THAT(plan.unsatisfied, ElementsAre("aur-lib", "ghost"));
  EXPECT_FALSE(plan.satisfiable());
}

TEST(DependencyPlanningTest, NoSecondAurLookupIsMade) {
  // The plan reads only the one batch of AUR names it is given: an AUR-only dependency is refused, never resolved
  // further, and nothing about its own dependencies is asked.
  FakeDependencyOracle oracle;
  const std::vector<DependencyEntry> entries{entry("aur-lib", DependencyKind::Depends)};
  const auto plan = planDependencies(entries, {}, oracle, {"aur-lib", "aur-lib-dep"});
  EXPECT_THAT(plan.unsatisfied, ElementsAre("aur-lib"));
  EXPECT_THAT(plan.install_targets, IsEmpty());
  EXPECT_THAT(oracle.asked, ElementsAre("installed:aur-lib", "sync:aur-lib"));
}

TEST(DependencyPlanningTest, OnlyMakeAndCheckDependenciesAreBuildOnly) {
  FakeDependencyOracle oracle;
  oracle.sync["cmake"] = {.package = "cmake", .repository = "extra"};
  oracle.sync["python"] = {.package = "python", .repository = "core"};
  oracle.sync["zlib"] = {.package = "zlib", .repository = "core"};
  oracle.sync["ninja"] = {.package = "ninja", .repository = "extra"};
  oracle.installed["meson"] = {.package = "meson", .repository = ""};
  const std::vector<DependencyEntry> entries{
      entry("cmake", DependencyKind::Makedepends), entry("python", DependencyKind::Checkdepends),
      entry("zlib", DependencyKind::Makedepends),  entry("zlib", DependencyKind::Depends),
      entry("ninja", DependencyKind::Depends),     entry("meson", DependencyKind::Makedepends),
  };
  const auto plan = planDependencies(entries, {}, oracle, {});
  EXPECT_TRUE(plan.satisfiable());
  EXPECT_THAT(buildOnlyNames(plan.entries), ElementsAre("cmake", "python"));
}

TEST(DependencyPlanningTest, SelfNamesHoldOutputsAndTheirProvides) {
  const auto srcinfo =
      parseSrcinfo("pkgbase = tool\npkgname = tool\n\tprovides = tool-bin=1\npkgname = tool-data\n\tprovides = data\n");
  ASSERT_TRUE(srcinfo.has_value());
  EXPECT_THAT(selfNames(*srcinfo, "x86_64"), ElementsAre("data", "tool", "tool-bin", "tool-data"));
}

}  // namespace
}  // namespace holonight_packages_build
