// deterministic-advisor T-012: the read-only local facts port over a fixture local database.
#include "holonight_packages_backends/alpm_local_package_facts_source.h"

#include <QTemporaryDir>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <string>
#include <vector>

namespace holonight_packages_backends {
namespace {

namespace fs = std::filesystem;
using holonight_packages_domain::DependencyOp;
using holonight_packages_domain::LocalDependency;
using ::testing::ElementsAre;
using ::testing::IsEmpty;

class LocalFactsDatabase {
 public:
  LocalFactsDatabase() {
    EXPECT_TRUE(directory_.isValid());
    base_ = fs::path(directory_.path().toStdString());
    fs::create_directories(base_ / "db/local");
    fs::create_directories(base_ / "db/sync");
    fs::create_directories(base_ / "root");
    std::ofstream(base_ / "db/local/ALPM_DB_VERSION") << "9\n";
  }

  void install(const std::string& name, const std::string& version, const std::vector<std::string>& files,
               const std::vector<std::string>& depends = {}, const std::vector<std::string>& provides = {},
               std::int64_t install_date = 0) const {
    const fs::path entry = base_ / "db/local" / (name + "-" + version);
    fs::create_directories(entry);
    std::ofstream desc(entry / "desc");
    desc << "%NAME%\n" << name << "\n\n%VERSION%\n" << version << "\n\n%DESC%\nfixture\n\n%REASON%\n0\n\n";
    if (install_date != 0) {
      desc << "%INSTALLDATE%\n" << install_date << "\n\n";
    }
    if (!depends.empty()) {
      desc << "%DEPENDS%\n";
      for (const auto& depend : depends) {
        desc << depend << "\n";
      }
      desc << "\n";
    }
    if (!provides.empty()) {
      desc << "%PROVIDES%\n";
      for (const auto& provide : provides) {
        desc << provide << "\n";
      }
      desc << "\n";
    }
    std::ofstream list(entry / "files");
    list << "%FILES%\n";
    for (const auto& file : files) {
      list << file << "\n";
    }
  }

  [[nodiscard]] AlpmLocalPackageFactsSource source() const { return {base_ / "root", base_ / "db"}; }
  [[nodiscard]] const fs::path& base() const { return base_; }

 private:
  QTemporaryDir directory_;
  fs::path base_;
};

TEST(AlpmLocalPackageFactsSource, ReadsFilesDependsAndProvidesOfTheRequestedInstalledPackages) {
  LocalFactsDatabase database;
  database.install("app", "1.0-1", {"usr/", "usr/bin/", "usr/bin/app", "usr/lib/libapp.so.1"},
                   {"glibc", "libfoo>=2", "nvidia-utils=620.73.04"}, {"app-virtual=1.0"});
  const auto result = database.source().read(std::vector<std::string>{"app", "not-installed"});
  ASSERT_TRUE(result.has_value()) << result.error().message;
  ASSERT_EQ(result->packages.size(), 1U);
  const auto& app = result->packages[0];
  EXPECT_EQ(app.name, "app");
  EXPECT_EQ(app.version, "1.0-1");
  EXPECT_THAT(app.files, ElementsAre("usr/bin/app", "usr/lib/libapp.so.1"));  // directories omitted
  EXPECT_THAT(app.depends,
              ElementsAre(LocalDependency{.name = "glibc", .op = DependencyOp::None, .version = ""},
                          LocalDependency{.name = "libfoo", .op = DependencyOp::GreaterEqual, .version = "2"},
                          LocalDependency{.name = "nvidia-utils", .op = DependencyOp::Equal, .version = "620.73.04"}));
  EXPECT_THAT(app.provides, ElementsAre("app-virtual"));
}

// arch-news-matching REQ-F-024, D-8: the install date of the local entry; 0 when the entry has none.
TEST(AlpmLocalPackageFactsSource, ReadsTheInstallDateAndZeroWhenAbsent) {
  LocalFactsDatabase database;
  database.install("dated", "1.0-1", {"usr/bin/dated"}, {}, {}, 1764720000);
  database.install("undated", "1.0-1", {"usr/bin/undated"});
  const auto result = database.source().read(std::vector<std::string>{"dated", "undated"});
  ASSERT_TRUE(result.has_value()) << result.error().message;
  ASSERT_EQ(result->packages.size(), 2U);
  EXPECT_EQ(result->packages[0].install_date, 1764720000);
  EXPECT_EQ(result->packages[1].install_date, 0);
}

// REQ-F-020: the local database's list, never a sync `.files` list.
TEST(AlpmLocalPackageFactsSource, UsesTheLocalFileListAndNotTheSyncFilesDatabase) {
  LocalFactsDatabase database;
  database.install("tool", "2.0-1", {"usr/bin/tool-local"});
  std::ofstream(database.base() / "db/sync/core.files") << "a sync .files database that lists usr/bin/tool-from-sync\n";
  const auto result = database.source().read(std::vector<std::string>{"tool"});
  ASSERT_TRUE(result.has_value());
  ASSERT_EQ(result->packages.size(), 1U);
  EXPECT_THAT(result->packages[0].files, ElementsAre("usr/bin/tool-local"));
}

// DESIGN 8.3: a package that pins a changed one with '=' (directly or through provides) is returned as a pinner;
// '>=' does not pin.
TEST(AlpmLocalPackageFactsSource, ReturnsInstalledPackagesThatPinARequestedPackageExactly) {
  LocalFactsDatabase database;
  database.install("nvidia-utils", "620.73.04-1", {"usr/bin/nvidia-smi"}, {}, {"vulkan-driver"});
  database.install("nvidia-open", "620.73.04-3", {"usr/lib/modules/7.3.6-arch1-2/extramodules/nvidia.ko.zst"},
                   {"linux", "nvidia-utils=620.73.04"});
  database.install("loose", "1-1", {"usr/bin/loose"}, {"nvidia-utils>=600"});
  database.install("virtual-pinner", "1-1", {"usr/bin/vp"}, {"vulkan-driver=1"});
  const auto result = database.source().read(std::vector<std::string>{"nvidia-utils"});
  ASSERT_TRUE(result.has_value());
  ASSERT_EQ(result->packages.size(), 1U);
  std::vector<std::string> pinners;
  for (const auto& pinner : result->pinners) {
    pinners.push_back(pinner.name);
  }
  EXPECT_THAT(pinners, ::testing::UnorderedElementsAre("nvidia-open", "virtual-pinner"));
}

TEST(AlpmLocalPackageFactsSource, NoInstalledNameReadsNothingAndAMissingDatabaseIsAnError) {
  LocalFactsDatabase database;
  const auto empty = database.source().read(std::vector<std::string>{"nothing"});
  ASSERT_TRUE(empty.has_value());
  EXPECT_THAT(empty->packages, IsEmpty());
  EXPECT_THAT(empty->pinners, IsEmpty());
  const AlpmLocalPackageFactsSource broken(database.base() / "missing-root", database.base() / "missing-db");
  EXPECT_FALSE(broken.read(std::vector<std::string>{"app"}).has_value());
}

TEST(AlpmLocalPackageFactsSource, MissingLocalDirectoryOrVersionIsNotCreated) {
  LocalFactsDatabase database;
  const auto db_path = database.base() / "db";
  fs::rename(db_path / "local", db_path / "original");
  EXPECT_FALSE(database.source().read(std::vector<std::string>{"app"}));
  EXPECT_FALSE(fs::exists(db_path / "local"));

  fs::create_directory(db_path / "local");
  EXPECT_FALSE(database.source().read(std::vector<std::string>{"app"}));
  EXPECT_TRUE(fs::is_empty(db_path / "local"));
}

TEST(AlpmLocalPackageFactsSource, MissingOrUnreadablePackageFileListIsAnError) {
  LocalFactsDatabase database;
  database.install("app", "1-1", {});
  const auto files = database.base() / "db/local/app-1-1/files";
  fs::rename(files, files.parent_path() / "saved-files");
  EXPECT_FALSE(database.source().read(std::vector<std::string>{"app"}));
  fs::create_symlink(files.filename(), files);  // ELOOP even when running as root.
  EXPECT_FALSE(database.source().read(std::vector<std::string>{"app"}));
}

}  // namespace
}  // namespace holonight_packages_backends
