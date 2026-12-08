#include "holonight_packages_build/toolchain.h"

#include "fake_dependency_oracle.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

namespace holonight_packages_build {
namespace {

using holonight_packages_testing::FakeDependencyOracle;
using ::testing::ElementsAre;
using ::testing::IsEmpty;

// aur-build-workflow T-012, REQ-F-024.
TEST(ToolchainTest, ExactlyTheMissingMemberIsOffered) {
  FakeDependencyOracle group;  // base-devel as a group
  group.members["base-devel"] = {"make", "gcc", "fakeroot"};
  group.installed["git"] = {.package = "git", .repository = ""};
  group.installed["make"] = {.package = "make", .repository = ""};
  group.installed["gcc"] = {.package = "gcc", .repository = ""};
  EXPECT_THAT(planToolchain(group), ElementsAre("fakeroot"));

  FakeDependencyOracle meta;  // base-devel as a meta-package with versioned dependencies
  meta.members["base-devel"] = {"make", "gcc>=14", "pkgconf"};
  meta.installed["make"] = {.package = "make", .repository = ""};
  meta.installed["gcc"] = {.package = "gcc", .repository = ""};
  meta.installed["pkg-config"] = {.package = "pkgconf", .repository = ""};
  EXPECT_THAT(planToolchain(meta), ElementsAre("git", "pkgconf"));
}

TEST(ToolchainTest, AToolchainInstalledMakesNoOffer) {
  FakeDependencyOracle oracle;
  oracle.members["base-devel"] = {"make", "gcc"};
  for (const char* name : {"git", "make", "gcc"}) {
    oracle.installed[name] = {.package = name, .repository = ""};
  }
  EXPECT_THAT(planToolchain(oracle), IsEmpty());
}

TEST(ToolchainTest, AnUnknownBaseDevelIsOfferedByName) {
  FakeDependencyOracle oracle;
  oracle.installed["git"] = {.package = "git", .repository = ""};
  EXPECT_THAT(planToolchain(oracle), ElementsAre("base-devel"));
}

}  // namespace
}  // namespace holonight_packages_build
