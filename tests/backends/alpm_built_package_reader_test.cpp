#include "holonight_packages_backends/alpm_built_package_reader.h"

#include "fixture_root.h"
#include "package_spec.h"

#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>

namespace holonight_packages_backends {
namespace {

using holonight_transaction_testing::FixtureRoot;
using holonight_transaction_testing::PackageSpec;
using holonight_transaction_testing::writePackageFile;

// aur-build-workflow T-020, REQ-F-039.
TEST(AlpmBuiltPackageReaderTest, ReadsPkginfoWithoutASignatureCheck) {
  FixtureRoot world;
  const auto out = world.base() / "pkgdest";
  std::filesystem::create_directories(out);
  PackageSpec spec;
  spec.name = "tool-libs";
  spec.base = "tool";
  spec.version = "2:1.4-3";
  spec.architecture = "x86_64";
  const auto built = writePackageFile(spec, out);
  ASSERT_FALSE(std::filesystem::exists(built.path.string() + ".sig"));

  const AlpmBuiltPackageReader reader(world.installRoot(), world.dbPath());
  const auto info = reader.read(built.path);
  ASSERT_TRUE(info.has_value()) << info.error();
  EXPECT_EQ(info->name, "tool-libs");
  EXPECT_EQ(info->base, "tool");
  EXPECT_EQ(info->version, "2:1.4-3");
  EXPECT_EQ(info->arch, "x86_64");

  const auto junk = out / "junk.pkg.tar.zst";
  std::ofstream(junk) << "not a package";
  EXPECT_FALSE(reader.read(junk).has_value());
  EXPECT_FALSE(reader.read(out / "missing.pkg.tar.zst").has_value());
}

}  // namespace
}  // namespace holonight_packages_backends
