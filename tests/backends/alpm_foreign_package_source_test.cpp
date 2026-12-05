#include "holonight_packages_backends/alpm_foreign_package_source.h"

#include <QTemporaryDir>

#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <string>
#include <vector>

namespace holonight_packages_backends {
namespace {

using holonight_packages_domain::ForeignPackage;

std::filesystem::path fixturePath(const char* fixture_name) {
  return std::filesystem::path(HOLONIGHT_TEST_FIXTURES_DIR) / "pacman" / fixture_name;
}

class TemporaryDatabase {
 public:
  TemporaryDatabase() {
    EXPECT_TRUE(directory_.isValid());
    root_ = std::filesystem::path(directory_.path().toStdString()) / "db";
    std::filesystem::copy(fixturePath("populated"), root_, std::filesystem::copy_options::recursive);
  }

  [[nodiscard]] const std::filesystem::path& root() const { return root_; }

  void addLocalPackage(const std::string& name, const std::string& version) const {
    const auto entry = root_ / "local" / (name + "-" + version);
    std::filesystem::create_directories(entry);
    std::ofstream(entry / "desc") << "%NAME%\n" << name << "\n\n%VERSION%\n" << version << "\n\n%REASON%\n0\n\n";
    std::ofstream(entry / "files") << "%FILES%\n\n";
  }

 private:
  QTemporaryDir directory_;
  std::filesystem::path root_;
};

// The populated fixture installs apple, foreign-tool and zebra; core.db holds apple and zebra.
TEST(AlpmForeignPackageSourceTest, APackageHeldByASyncDatabaseIsAbsent) {
  const auto root = fixturePath("populated");
  const AlpmForeignPackageSource source(root, root);

  const auto result = source.listForeign();

  ASSERT_TRUE(result.has_value()) << result.error().message;
  EXPECT_EQ(*result, (std::vector<ForeignPackage>{{.name = "foreign-tool", .version = "9.9-1"}}));
}

TEST(AlpmForeignPackageSourceTest, WithoutSyncDatabasesEveryPackageIsForeignSortedByName) {
  const TemporaryDatabase database;
  std::filesystem::remove_all(database.root() / "sync");
  const AlpmForeignPackageSource source(database.root(), database.root());

  const auto result = source.listForeign();

  ASSERT_TRUE(result.has_value()) << result.error().message;
  EXPECT_EQ(*result, (std::vector<ForeignPackage>{{.name = "apple", .version = "2.3-4"},
                                                  {.name = "foreign-tool", .version = "9.9-1"},
                                                  {.name = "zebra", .version = "1.0-1"}}));
}

TEST(AlpmForeignPackageSourceTest, APackageInstalledAfterTheFirstCallIsSeenByTheNext) {
  const TemporaryDatabase database;
  const AlpmForeignPackageSource source(database.root(), database.root());
  ASSERT_TRUE(source.listForeign().has_value());

  database.addLocalPackage("aardvark-git", "r12.abc-1");
  const auto result = source.listForeign();

  ASSERT_TRUE(result.has_value()) << result.error().message;
  EXPECT_EQ(*result, (std::vector<ForeignPackage>{{.name = "aardvark-git", .version = "r12.abc-1"},
                                                  {.name = "foreign-tool", .version = "9.9-1"}}));
}

TEST(AlpmForeignPackageSourceTest, AnEmptyDatabaseGivesAnEmptyList) {
  const auto root = fixturePath("empty");
  const AlpmForeignPackageSource source(root, root);

  const auto result = source.listForeign();

  ASSERT_TRUE(result.has_value()) << result.error().message;
  EXPECT_TRUE(result->empty());
}

TEST(AlpmForeignPackageSourceTest, ACorruptSyncDatabaseIsAnError) {
  const TemporaryDatabase database;
  std::ofstream(database.root() / "sync" / "broken.db", std::ios::trunc) << "not an alpm database";
  const AlpmForeignPackageSource source(database.root(), database.root());

  const auto result = source.listForeign();

  ASSERT_FALSE(result.has_value());
  EXPECT_FALSE(result.error().message.empty());
}

}  // namespace
}  // namespace holonight_packages_backends
