// aur-build-workflow T-053 (REQ-F-052, REQ-F-053): the build actions of the Installed, Updates and Explore pages in
// the compiled module and both styles. Each starts a build through BuildsController only. No pointer or focus input
// (REQ-C-010).
#include "runtime_builds.h"

#include <QQuickItem>

#include <string>
#include <vector>

namespace {

using holonight_packages_domain::AurClassification;
using holonight_packages_domain::AurEntry;
using holonight_packages_domain::AurStatus;
using holonight_packages_domain::ExternalRecord;
using holonight_packages_domain::ExternalSearchResult;
using holonight_packages_domain::Package;
using holonight_packages_domain::SourceType;
using holonight_runtime_testing::RuntimeBuilds;
using holonight_runtime_testing::visualObject;

AurEntry entry(const std::string& name, AurClassification classification) {
  return {
      .name = name,
      .classification = classification,
      .installed_version = "1.0-1",
      .aur_version = classification == AurClassification::AurUpdate ? "1.1-1" : "1.0-1",
      .package_base = {},
      .maintainer = "alice",
      .out_of_date = {},
      .last_lookup_at = 1'764'400'000,
      .last_error = {},
  };
}

AurStatus fixtureStatus() {
  return {
      .link_templates = {},
      .entries =
          {
              entry("dev-git", AurClassification::Development),
              entry("newer", AurClassification::InstalledNewer),
              entry("same", AurClassification::UpToDate),
              entry("update", AurClassification::AurUpdate),
          },
  };
}

class RuntimeBuildsActions : public RuntimeBuilds {
 protected:
  std::vector<Package> installedPackages() override {
    std::vector<Package> packages{
        Package{.name = "bash", .installedVersion = "5.2-1", .sourceType = SourceType::Official, .repository = "core"},
    };
    for (const char* name : {"dev-git", "newer", "same", "update"}) {
      packages.push_back(Package{.name = name, .installedVersion = "1.0-1", .sourceType = SourceType::Foreign});
    }
    return packages;
  }

  void select(const QString& name) {
    auto* model = filter();
    int found = -1;
    for (int row = 0; row < model->rowCount(); ++row) {
      if (model->index(row, 0).data(InstalledPackagesModel::NameRole).toString() == name) {
        found = row;
      }
    }
    ASSERT_GE(found, 0) << name.toStdString();
    model->setCurrentRow(found);
    QCoreApplication::processEvents();
  }

  // The text of the visible build button of the Installed page's details, or empty.
  QString buildButton() { return textOf("foreignStatusBuildButton"); }
};

// REQ-F-052.
TEST_F(RuntimeBuildsActions, UpdateShowsForAurUpdateOnlyInBothStyles) {
  loadBuilds(QStringLiteral("installed"), fixtureStatus());

  select(QStringLiteral("update"));
  EXPECT_EQ(buildButton(), QStringLiteral("Update"));
  for (const char* name : {"same", "newer", "bash"}) {
    select(QString::fromLatin1(name));
    EXPECT_TRUE(buildButton().isEmpty()) << name;
  }

  // The Updates page offers the same Update for each AUR update.
  updateStatus().setValues(true, 0, QStringLiteral("ready"));
  updateStatus().setExternalUpdates({{QStringLiteral("aur"), 1U}});
  view()->rootObject()->setProperty("currentPage", QStringLiteral("updates"));
  QCoreApplication::processEvents();
  auto* group = shown("externalUpdateGroup_aur");
  ASSERT_NE(group, nullptr);
  auto* update = visualObject(*group, QStringLiteral("externalUpdateBuildButton_update"));
  ASSERT_NE(update, nullptr);
  EXPECT_TRUE(update->isVisible());
  EXPECT_EQ(update->property("text").toString(), QStringLiteral("Update"));
  EXPECT_EQ(visualObject(*group, QStringLiteral("externalUpdateBuildButton_dev-git")), nullptr);

  ASSERT_TRUE(click(update));
  deliver();
  EXPECT_EQ(pipeline_.callsStartingWith("CheckToolchain"), 1U);
  EXPECT_EQ(builds_.packageName(), QStringLiteral("update"));
  EXPECT_EQ(builds_.intent(), QStringLiteral("update"));
  EXPECT_EQ(service_.prepareCalls(), 0U);  // nothing goes to the repository path
  EXPECT_FALSE(update->isEnabled());       // one build at a time
}

// REQ-F-053.
TEST_F(RuntimeBuildsActions, RebuildShowsForDevelopmentOnly) {
  loadBuilds(QStringLiteral("installed"), fixtureStatus());

  select(QStringLiteral("dev-git"));
  EXPECT_EQ(buildButton(), QStringLiteral("Rebuild"));
  select(QStringLiteral("update"));
  EXPECT_EQ(buildButton(), QStringLiteral("Update"));
  select(QStringLiteral("same"));
  EXPECT_TRUE(buildButton().isEmpty());

  select(QStringLiteral("dev-git"));
  ASSERT_TRUE(press("foreignStatusBuildButton"));
  EXPECT_EQ(builds_.packageName(), QStringLiteral("dev-git"));
  EXPECT_EQ(builds_.intent(), QStringLiteral("rebuild"));
  EXPECT_EQ(builds_.state(), QStringLiteral("notice"));
}

// REQ-F-052: Explore offers Install for a record of a source that can install, and the note otherwise.
TEST_F(RuntimeBuildsActions, ExploreOffersInstallWhenTheSourceCanInstall) {
  holonight_packages_domain::ExploreSnapshot snapshot;
  snapshot.packages = {{.name = "fixture-app", .repository = "extra", .description = "fixture"}};
  snapshot.databasesFound = true;
  loadBuilds(QStringLiteral("explore"), fixtureStatus(), std::move(snapshot));
  controller_.select(QStringLiteral("aur"));
  const std::size_t before = client_.searches().size();
  exploreModel().setSearchText(QStringLiteral("yay"));
  ASSERT_TRUE(QTest::qWaitFor([&] { return client_.searches().size() == before + 1; }, 2000));
  client_.finishLastSearch(ExternalSearchResult{
      .records = {ExternalRecord{.name = "yay", .id = "yay", .version = "12-1", .description = "helper", .rank = 1}},
      .dropped = 0,
  });
  controller_.selectRow(0);
  QCoreApplication::processEvents();

  EXPECT_EQ(textOf("exploreRemoteBuildButton"), QStringLiteral("Install…"));
  EXPECT_TRUE(textOf("exploreRemoteInstallNote").isEmpty());
  ASSERT_TRUE(press("exploreRemoteBuildButton"));
  EXPECT_EQ(builds_.packageName(), QStringLiteral("yay"));
  EXPECT_EQ(builds_.intent(), QStringLiteral("install"));
  EXPECT_EQ(service_.prepareCalls(), 0U);
}

}  // namespace
