#include "local_package.h"

#include "alpm_session.h"
#include "fixture_root.h"
#include "package_spec.h"

#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <string>
#include <vector>

namespace holonight_packages_transaction {
namespace {

namespace fs = std::filesystem;
using holonight_packages_domain::LocalPackage;
using holonight_packages_domain::PlanAction;
using holonight_packages_domain::TransactionErrorCode;
using holonight_transaction_testing::FixtureRoot;
using holonight_transaction_testing::PackageSpec;
using holonight_transaction_testing::writePackageFile;

// aur-build-workflow T-005, REQ-F-050, REQ-F-051, REQ-F-056: the staged copy of a locally built package is loaded
// without a signature and must be exactly the package the caller expected.
class LocalPackageTest : public ::testing::Test {
 public:
  LocalPackageTest() {
    world_.writeConf(std::vector<std::string>{});
    fs::create_directories(staging());
  }

  [[nodiscard]] fs::path staging() const { return world_.base() / "staging"; }

  // Writes the package as the staged copy, unsigned, and returns the identity a correct request would carry.
  [[nodiscard]] LocalPackage stage(const PackageSpec& spec) const {
    const auto built = writePackageFile(spec, staging());
    return LocalPackage{
        .name = spec.name,
        .base = spec.base.empty() ? spec.name : spec.base,
        .version = spec.version,
        .arch = spec.architecture,
        .sha256 = built.sha256,
        .staged = built.path,
    };
  }

  auto load(const LocalPackage& expected) {
    if (!session_) {
      auto opened = AlpmSession::open(world_.config(), PlanAction::InstallLocal, {});
      EXPECT_TRUE(opened.has_value());
      session_ = std::move(*opened);
    }
    return loadLocalPackage(session_->handle(), expected);
  }

  FixtureRoot world_;
  std::unique_ptr<AlpmSession> session_;
};

PackageSpec toolSpec() {
  return PackageSpec{
      .name = "tool",
      .base = "tool-src",
      .version = "1:2.0-3",
      .architecture = "x86_64",
      .files = {{"usr/bin/tool", "#!/bin/sh\n"}},
  };
}

TEST_F(LocalPackageTest, AMatchingPkginfoLoadsTheUnsignedStagedCopy) {
  const LocalPackage expected = stage(toolSpec());
  ASSERT_FALSE(fs::exists(expected.staged.string() + ".sig"));
  const auto loaded = load(expected);
  ASSERT_TRUE(loaded.has_value()) << static_cast<int>(loaded.error().code);
  EXPECT_STREQ(alpm_pkg_get_name(loaded->get()), "tool");
  EXPECT_STREQ(alpm_pkg_get_version(loaded->get()), "1:2.0-3");
}

TEST_F(LocalPackageTest, ADifferentPkgverIsRefused) {
  LocalPackage expected = stage(toolSpec());
  expected.version = "1:2.0-4";
  const auto loaded = load(expected);
  ASSERT_FALSE(loaded.has_value());
  EXPECT_EQ(loaded.error().code, TransactionErrorCode::IdentityMismatch);
  EXPECT_EQ(loaded.error().names, std::vector<std::string>{"tool"});
}

TEST_F(LocalPackageTest, ADifferentBaseOrArchitectureIsRefused) {
  LocalPackage base = stage(toolSpec());
  base.base = "tool";
  EXPECT_EQ(load(base).error().code, TransactionErrorCode::IdentityMismatch);
  LocalPackage arch = stage(toolSpec());
  arch.arch = "any";
  EXPECT_EQ(load(arch).error().code, TransactionErrorCode::IdentityMismatch);
}

TEST_F(LocalPackageTest, ASwappedValidPackageIsRefused) {
  const LocalPackage expected = stage(toolSpec());
  PackageSpec other = toolSpec();
  other.name = "other";
  const LocalPackage swapped = stage(other);
  // The request names tool with tool's digest, but the staged file is another valid package.
  LocalPackage request = expected;
  request.staged = swapped.staged;
  EXPECT_EQ(load(request).error().code, TransactionErrorCode::IdentityMismatch);
  // Even with the swapped file's own digest, its .PKGINFO does not match the expected identity.
  request.sha256 = swapped.sha256;
  EXPECT_EQ(load(request).error().code, TransactionErrorCode::IdentityMismatch);
}

TEST_F(LocalPackageTest, AnArchiveThatIsNotAPackageIsPackageFileInvalid) {
  const fs::path junk = staging() / "junk.pkg";
  std::ofstream(junk) << "not an archive";
  const auto digest = fileSha256(junk);
  ASSERT_TRUE(digest.has_value());
  EXPECT_EQ(digest->size(), 64U);
  const LocalPackage expected{
      .name = "tool",
      .base = "tool",
      .version = "1.0-1",
      .arch = "any",
      .sha256 = *digest,
      .staged = junk,
  };
  EXPECT_EQ(load(expected).error().code, TransactionErrorCode::PackageFileInvalid);
  LocalPackage missing = expected;
  missing.staged = staging() / "absent.pkg";
  EXPECT_EQ(load(missing).error().code, TransactionErrorCode::PackageFileInvalid);
}

}  // namespace
}  // namespace holonight_packages_transaction
