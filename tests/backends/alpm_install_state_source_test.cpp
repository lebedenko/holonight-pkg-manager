#include "holonight_packages_backends/alpm_install_state_source.h"

#include "fixture_root.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

namespace holonight_packages_backends {
namespace {

using holonight_transaction_testing::FixtureRoot;
using holonight_transaction_testing::InstallReason;
using holonight_transaction_testing::PackageSpec;
using ::testing::ElementsAre;
using ::testing::IsEmpty;

// aur-build-workflow T-020, REQ-F-012, REQ-F-042.
TEST(AlpmInstallStateSourceTest, ReasonRequiredByAndSiblingsAreRead) {
  FixtureRoot world;
  PackageSpec tool;
  tool.name = "tool";
  tool.version = "1.1-1";
  PackageSpec libs;
  libs.name = "tool-libs";
  libs.base = "tool";
  PackageSpec app;
  app.name = "app";
  app.depends = {"tool-libs>=1"};
  world.installPackage(tool);
  world.installPackage(libs, InstallReason::Dependency);
  world.installPackage(app);

  const AlpmInstallStateSource source(world.installRoot(), world.dbPath());
  const auto facts = source.factsOf("tool-libs");
  ASSERT_TRUE(facts.has_value());
  EXPECT_TRUE(facts->dependency_reason);
  EXPECT_THAT(facts->required_by, ElementsAre("app"));
  EXPECT_EQ(facts->base, "tool");
  EXPECT_EQ(facts->version, "1.0-1");
  const auto toolFacts = source.factsOf("tool");
  ASSERT_TRUE(toolFacts.has_value());
  EXPECT_FALSE(toolFacts->dependency_reason);
  EXPECT_THAT(toolFacts->required_by, IsEmpty());
  EXPECT_FALSE(source.factsOf("ghost").has_value());
  EXPECT_THAT(source.installedOfBase("tool"), ElementsAre("tool", "tool-libs"));
  EXPECT_THAT(source.installedOfBase("app"), ElementsAre("app"));
}

}  // namespace
}  // namespace holonight_packages_backends
