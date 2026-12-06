#include "StagingRoots.h"
#include "StateDirScratchRoots.h"

#include <QTemporaryDir>

#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <sys/stat.h>
#include <unistd.h>

namespace holonight_helper {
namespace {

namespace fs = std::filesystem;

class StagingRootsTest : public ::testing::Test {
 public:
  [[nodiscard]] fs::path base() const { return {directory_.path().toStdString()}; }
  [[nodiscard]] fs::path state() const { return base() / "state"; }

  QTemporaryDir directory_;
};

// aur-build-workflow T-003, REQ-F-049: a staging root is private to the helper's user (root in production).
TEST_F(StagingRootsTest, CreatesRootsOwnedAndModeZero700) {
  StagingRoots roots(state());
  const auto root = roots.create();
  ASSERT_TRUE(root.has_value());
  EXPECT_EQ(root->parent_path(), state());
  EXPECT_TRUE(root->filename().string().starts_with("local-"));
  struct stat status{};
  ASSERT_EQ(::stat(root->c_str(), &status), 0);
  EXPECT_EQ(status.st_mode & 0777, 0700U);
  EXPECT_EQ(status.st_uid, ::geteuid());
  ASSERT_EQ(::stat(state().c_str(), &status), 0);
  EXPECT_EQ(status.st_mode & 0777, 0711U);
  EXPECT_NE(*roots.create(), *root);
}

TEST_F(StagingRootsTest, RemoveAllTouchesOnlyLocalEntriesAndNeverFollowsASymlink) {
  const fs::path outside = base() / "outside";
  fs::create_directories(outside);
  std::ofstream(outside / "keep") << "x";
  StagingRoots roots(state());
  StateDirScratchRoots upgradeRoots(state());
  const auto local = roots.create();
  const auto upgrade = upgradeRoots.create();
  ASSERT_TRUE(local.has_value());
  ASSERT_TRUE(upgrade.has_value());
  fs::create_directory_symlink(outside, *local / "link");
  fs::create_directory_symlink(outside, state() / "local-link");
  std::ofstream(state() / "keep.txt") << "x";

  roots.removeAll();

  EXPECT_FALSE(fs::exists(*local));
  EXPECT_FALSE(fs::exists(fs::symlink_status(state() / "local-link")));
  EXPECT_TRUE(fs::exists(outside / "keep"));
  EXPECT_TRUE(fs::exists(*upgrade));
  EXPECT_TRUE(fs::exists(state() / "keep.txt"));

  upgradeRoots.removeAll();  // and the upgrade roots never remove a staging root
  const auto again = roots.create();
  ASSERT_TRUE(again.has_value());
  upgradeRoots.removeAll();
  EXPECT_TRUE(fs::exists(*again));
}

TEST_F(StagingRootsTest, RemoveIgnoresARootOutsideTheStateDirectory) {
  StagingRoots roots(state());
  const fs::path elsewhere = base() / "local-elsewhere";
  fs::create_directories(elsewhere);
  roots.remove(elsewhere);
  EXPECT_TRUE(fs::exists(elsewhere));
  const auto root = roots.create();
  ASSERT_TRUE(root.has_value());
  roots.remove(*root);
  EXPECT_FALSE(fs::exists(*root));
}

}  // namespace
}  // namespace holonight_helper
