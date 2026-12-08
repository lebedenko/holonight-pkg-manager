#include "holonight_packages_backends/alpm_dependency_oracle.h"

#include "fixture_root.h"
#include "holonight_packages_transaction/alpm_transaction_engine.h"
#include "repo_builder.h"

#include <algorithm>
#include <gmock/gmock.h>
#include <gtest/gtest.h>

namespace holonight_packages_backends {
namespace {

using holonight_transaction_testing::FixtureRoot;
using holonight_transaction_testing::PackageSpec;
using holonight_transaction_testing::RepoBuilder;
using ::testing::AnyOf;
using ::testing::ElementsAre;
using ::testing::UnorderedElementsAre;

PackageSpec spec(std::string name, std::string version = "1.0-1") {
  PackageSpec result;
  result.name = std::move(name);
  result.version = std::move(version);
  return result;
}

// aur-build-workflow T-019, REQ-F-008, REQ-F-014.
TEST(AlpmDependencyOracleTest, InstalledProvidesSatisfiesAndSyncHolderGivesItsRepository) {
  FixtureRoot world;
  RepoBuilder core(world, "core");
  PackageSpec jdkA = spec("jdk-a");
  jdkA.provides = {"java-environment=21"};
  PackageSpec jdkB = spec("jdk-b");
  jdkB.provides = {"java-environment=17"};
  core.add(spec("cmake", "3.30-1")).add(jdkA).add(jdkB);
  core.publish();
  world.writeConf(std::vector<std::string>{"core"});
  PackageSpec foo = spec("foo");
  foo.provides = {"libfoo.so=1-64"};
  world.installPackage(foo);
  world.installPackage(spec("glibc", "2.40-1"));

  AlpmDependencyOracle oracle(world.installRoot(), world.dbPath(), "x86_64", world.confPath());
  EXPECT_EQ(oracle.installedSatisfier("libfoo.so")->package, "foo");
  EXPECT_EQ(oracle.installedSatisfier("glibc>=2.39")->package, "glibc");
  EXPECT_FALSE(oracle.installedSatisfier("glibc>=3").has_value());
  EXPECT_FALSE(oracle.installedSatisfier("cmake").has_value());
  EXPECT_TRUE(oracle.isInstalled("foo"));
  EXPECT_FALSE(oracle.isInstalled("libfoo.so"));  // a provides is not a package

  const auto cmake = oracle.syncSatisfier("cmake>=3.20");
  ASSERT_TRUE(cmake.has_value());
  EXPECT_EQ(cmake->package, "cmake");
  EXPECT_EQ(cmake->repository, "core");
  EXPECT_FALSE(oracle.syncSatisfier("cmake>=4")->compatible);
  const auto java = oracle.syncSatisfier("java-environment");
  ASSERT_TRUE(java.has_value());
  EXPECT_THAT(java->package, AnyOf("jdk-a", "jdk-b"));
  EXPECT_EQ(oracle.syncSatisfier("java-environment>=20")->package, "jdk-a");
  EXPECT_EQ(oracle.syncRepositoryOf("cmake"), "core");
  EXPECT_FALSE(oracle.syncRepositoryOf("java-environment").has_value());
  EXPECT_EQ(oracle.hostArchitecture(), "x86_64");

  // refresh() makes a later install visible.
  world.installPackage(spec("cmake", "3.30-1"));
  EXPECT_FALSE(oracle.isInstalled("cmake"));
  oracle.refresh();
  EXPECT_TRUE(oracle.isInstalled("cmake"));
}

TEST(AlpmDependencyOracleTest, ConfiguredOrderMatchesTheHelperAndExcludesLeftoverDatabases) {
  FixtureRoot world;
  RepoBuilder earlier(world, "aaa");
  RepoBuilder preferred(world, "zzz");
  RepoBuilder leftover(world, "leftover");
  earlier.add(spec("tool", "3.0-1"));
  preferred.add(spec("tool", "2.0-1"));
  leftover.add(spec("leftover-only"));
  earlier.publish();
  preferred.publish();
  leftover.publish();
  world.writeConf(std::vector<std::string>{"zzz", "aaa"}, "Required DatabaseOptional");

  const AlpmDependencyOracle oracle(world.installRoot(), world.dbPath(), "x86_64", world.confPath());
  const auto candidate = oracle.syncSatisfier("tool>=2");
  ASSERT_TRUE(candidate && candidate->compatible);
  EXPECT_EQ(candidate->repository, "zzz");
  EXPECT_FALSE(oracle.syncRepositoryOf("leftover-only"));
  const auto incompatible = oracle.syncSatisfier("tool>=3");
  ASSERT_TRUE(incompatible);
  EXPECT_FALSE(incompatible->compatible);
  EXPECT_EQ(incompatible->repository, "zzz");

  holonight_packages_transaction::AlpmTransactionEngine helper(world.config(), {});
  holonight_packages_domain::PlanRequest request;
  request.action = holonight_packages_domain::PlanAction::Install;
  request.names = {candidate->package};
  const auto preview = helper.resolve(request);
  ASSERT_TRUE(preview);
  ASSERT_EQ(preview->changes.size(), 1U);
  EXPECT_EQ(preview->changes.front().repository, candidate->repository);
  EXPECT_EQ(preview->changes.front().new_version, "2.0-1");
}

TEST(AlpmDependencyOracleTest, BaseDevelGroupAndMetaPackageGiveTheirMembers) {
  {
    FixtureRoot world;
    RepoBuilder core(world, "core");
    PackageSpec make = spec("make");
    make.groups = {"base-devel"};
    PackageSpec gcc = spec("gcc");
    gcc.groups = {"base-devel"};
    core.add(make).add(gcc).add(spec("vim"));
    core.publish();
    world.writeConf(std::vector<std::string>{"core"});
    const AlpmDependencyOracle oracle(world.installRoot(), world.dbPath(), "x86_64", world.confPath());
    EXPECT_THAT(oracle.groupOrMetaMembers("base-devel"), UnorderedElementsAre("gcc", "make"));
  }
  {
    FixtureRoot world;
    RepoBuilder core(world, "core");
    PackageSpec meta = spec("base-devel");
    meta.depends = {"make", "gcc>=14"};
    core.add(meta).add(spec("make")).add(spec("gcc", "14.1-1"));
    core.publish();
    world.writeConf(std::vector<std::string>{"core"});
    const AlpmDependencyOracle oracle(world.installRoot(), world.dbPath(), "x86_64", world.confPath());
    EXPECT_THAT(oracle.groupOrMetaMembers("base-devel"), ElementsAre("make", "gcc>=14"));
    EXPECT_TRUE(oracle.groupOrMetaMembers("nothing").empty());
  }
}

}  // namespace
}  // namespace holonight_packages_backends
