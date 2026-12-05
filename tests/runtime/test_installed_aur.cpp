// external-sources-aur T-039 (REQ-F-031, REQ-F-032, REQ-F-033, REQ-F-038): the AUR status of foreign packages on the
// Installed page, from a fixture aur-status.json, in the compiled module and both styles.
#include "runtime_external_sources.h"

#include <QSaveFile>
#include <QTemporaryDir>

#include <string>

namespace {

using holonight_packages_domain::AurClassification;
using holonight_packages_domain::AurEntry;
using holonight_packages_domain::AurStatus;
using holonight_packages_domain::Package;
using holonight_packages_domain::SourceType;
using holonight_packages_testing::listSourcesFixture;
using holonight_runtime_testing::RuntimeExternalSources;
using holonight_runtime_testing::visualObject;

AurEntry entry(const std::string& name, std::optional<AurClassification> classification) {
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
  AurStatus status{
      .link_templates =
          {
              {.label = "View on AUR", .url = "https://aur.archlinux.org/packages/{name}"},
              {.label = "View PKGBUILD", .url = "https://aur.archlinux.org/cgit/aur.git/tree/PKGBUILD?h={base}"},
          },
      .entries =
          {
              entry("dev-git", AurClassification::Development),
              entry("gone", AurClassification::NotFound),
              entry("newer", AurClassification::InstalledNewer),
              entry("orphaned", AurClassification::UpToDate),
              entry("same", AurClassification::UpToDate),
              entry("stale", AurClassification::UpToDate),
              entry("update", AurClassification::AurUpdate),
          },
  };
  for (AurEntry& each : status.entries) {
    if (each.name == "orphaned") {
      each.maintainer.reset();
      each.out_of_date = 1'764'000'000;
      each.package_base = "orphaned-base";
    } else if (each.name == "stale") {
      each.last_error = "HTTP 503";
    }
  }
  return status;
}

class RuntimeInstalledAur : public RuntimeExternalSources {
 protected:
  std::vector<Package> installedPackages() override {
    std::vector<Package> packages{
        Package{.name = "bash", .installedVersion = "5.2-1", .sourceType = SourceType::Official, .repository = "core"},
    };
    for (const char* name : {"dev-git", "gone", "newer", "never-looked-up", "orphaned", "same", "stale", "update"}) {
      packages.push_back(Package{.name = name, .installedVersion = "1.0-1", .sourceType = SourceType::Foreign});
    }
    return packages;
  }

  void loadInstalled(std::vector<holonight_packages_domain::SourceDescriptor> descriptors = listSourcesFixture()) {
    client_.setDescriptors(std::move(descriptors));
    presenter_.setStatus(fixtureStatus());
    load(QStringLiteral("installed"));
  }

  // Selects the package in the Installed page's filter model, as a click on its row does.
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

  QString text(const char* name) {
    auto* found = maybeItem(name);
    return found != nullptr && found->isVisible() ? found->property("text").toString() : QString();
  }
};

TEST_F(RuntimeInstalledAur, ForeignDetailsShowEveryStatusTextMaintainerLinksAndStale) {
  loadInstalled();

  const std::vector<std::pair<QString, QString>> expected{
      {QStringLiteral("update"), QStringLiteral("Update available 1.0-1 → 1.1-1")},
      {QStringLiteral("same"), QStringLiteral("Up to date")},
      {QStringLiteral("newer"), QStringLiteral("Installed version newer")},
      {QStringLiteral("dev-git"), QStringLiteral("Development package, not compared")},
      {QStringLiteral("gone"), QStringLiteral("Not found in AUR")},
      {QStringLiteral("never-looked-up"), QStringLiteral("Not checked yet")},
  };
  for (const auto& [name, status] : expected) {
    select(name);
    EXPECT_EQ(text("foreignStatusText"), status) << name.toStdString();
  }

  select(QStringLiteral("same"));
  EXPECT_EQ(text("foreignStatusMaintainer"), QStringLiteral("Maintainer: alice"));
  EXPECT_EQ(item("packageDetailOriginBadge")->property("text").toString(), QStringLiteral("AUR"));
  EXPECT_TRUE(text("foreignStatusLastChecked").startsWith(QStringLiteral("Last checked: ")));

  select(QStringLiteral("orphaned"));
  EXPECT_EQ(text("foreignStatusMaintainer"), QStringLiteral("Orphan"));
  EXPECT_TRUE(text("foreignStatusOutOfDate").startsWith(QStringLiteral("Out of date since ")));
  auto* view_on_aur = item("foreignStatusLink_0");
  auto* pkgbuild = item("foreignStatusLink_1");
  ASSERT_TRUE(view_on_aur != nullptr && pkgbuild != nullptr);
  EXPECT_TRUE(view_on_aur->isVisible());
  EXPECT_EQ(view_on_aur->property("text").toString(), QStringLiteral("View on AUR"));
  EXPECT_EQ(pkgbuild->property("text").toString(), QStringLiteral("View PKGBUILD"));
  ASSERT_TRUE(click(view_on_aur));
  ASSERT_TRUE(click(pkgbuild));
  ASSERT_EQ(opened_.size(), 2U);
  EXPECT_EQ(opened_[0], QUrl(QStringLiteral("https://aur.archlinux.org/packages/orphaned")));
  EXPECT_EQ(opened_[1], QUrl(QStringLiteral("https://aur.archlinux.org/cgit/aur.git/tree/PKGBUILD?h=orphaned-base")));

  select(QStringLiteral("stale"));
  EXPECT_TRUE(item("foreignStatusStale")->isVisible());
  EXPECT_TRUE(text("foreignStatusLastChecked").endsWith(QStringLiteral("(may be out of date: HTTP 503)")));

  select(QStringLiteral("bash"));
  EXPECT_FALSE(item("foreignStatusSection")->isVisible());  // official packages have no source status

  // Reading the details asked the service for nothing (REQ-F-033).
  EXPECT_TRUE(client_.searches().empty());
  EXPECT_TRUE(client_.detailsCalls().empty());
}

TEST_F(RuntimeInstalledAur, TheRowLabelIsAurOrForeign) {
  loadInstalled();
  EXPECT_EQ(model()->data(model()->index(0, 0), InstalledPackagesModel::SourceLabelRole).toString(),
            QStringLiteral("official"));
  select(QStringLiteral("gone"));
  EXPECT_EQ(item("packageDetailOriginBadge")->property("text").toString(), QStringLiteral("Foreign"));
  select(QStringLiteral("update"));
  EXPECT_EQ(item("packageDetailOriginBadge")->property("text").toString(), QStringLiteral("AUR"));
}

TEST_F(RuntimeInstalledAur, LocalOptOutHidesRetainedStatusBeforeExploreActivation) {
  QTemporaryDir directory;
  ASSERT_TRUE(directory.isValid());
  const auto config_path = directory.filePath(QStringLiteral("packages.toml"));
  const auto set_enabled = [&](bool enabled) {
    QSaveFile file(config_path);
    ASSERT_TRUE(file.open(QIODevice::WriteOnly));
    const QByteArray text = enabled ? "[aur]\nenabled = true\n" : "[aur]\nenabled = false\n";
    ASSERT_EQ(file.write(text), text.size());
    ASSERT_TRUE(file.commit());
  };
  set_enabled(false);
  presenter_.watchSettings(config_path.toStdString());
  loadInstalled();
  select(QStringLiteral("update"));
  EXPECT_EQ(client_.activations(), 0);
  EXPECT_EQ(text("foreignStatusText"), QStringLiteral("AUR is disabled"));
  EXPECT_EQ(item("packageDetailOriginBadge")->property("text").toString(), QStringLiteral("Foreign"));
  EXPECT_EQ(maybeItem("foreignStatusLink_0"), nullptr);

  set_enabled(true);
  EXPECT_TRUE(
      QTest::qWaitFor([&] { return text("foreignStatusText").startsWith(QStringLiteral("Update available")); }, 2000));
  EXPECT_NE(maybeItem("foreignStatusLink_0"), nullptr);
}

TEST_F(RuntimeInstalledAur, DisabledShowsAurIsDisabled) {
  auto descriptors = listSourcesFixture();
  descriptors.back().available = false;
  descriptors.back().unavailable_reason = "AUR is disabled";
  loadInstalled(descriptors);

  select(QStringLiteral("update"));

  EXPECT_EQ(text("foreignStatusText"), QStringLiteral("AUR is disabled"));
  EXPECT_EQ(item("packageDetailOriginBadge")->property("text").toString(), QStringLiteral("Foreign"));
  EXPECT_EQ(maybeItem("foreignStatusLink_0"), nullptr);
}

}  // namespace
