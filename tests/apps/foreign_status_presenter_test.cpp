// external-sources-aur T-031 (REQ-F-032, REQ-F-033, REQ-F-038): the AUR status of foreign packages on the Installed
// page, read from aur-status.json only.
#include "AurStatusReader.h"
#include "ForeignStatusPresenter.h"
#include "SourceListModel.h"
#include "fake_sources_client.h"
#include "holonight_packages_persistence/json_aur_status_store.h"

#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <filesystem>
#include <gtest/gtest.h>
#include <memory>
#include <string>

namespace {

using holonight_packages_domain::AurClassification;
using holonight_packages_domain::AurEntry;
using holonight_packages_domain::AurStatus;
using holonight_packages_testing::FakeSourcesClient;
using holonight_packages_testing::listSourcesFixture;

AurEntry entry(const std::string& name, std::optional<AurClassification> classification) {
  return {
      .name = name,
      .classification = classification,
      .installed_version = "1.0-1",
      .aur_version = classification == AurClassification::AurUpdate ? "2.0-1" : "1.0-1",
      .package_base = {},
      .maintainer = "someone",
      .out_of_date = {},
      .last_lookup_at = 1'764'400'000,
      .last_error = {},
  };
}

AurStatus statusOf(std::vector<AurEntry> entries) {
  return {
      .link_templates =
          {
              {.label = "View on AUR", .url = "https://aur.archlinux.org/packages/{name}"},
              {.label = "View PKGBUILD", .url = "https://aur.archlinux.org/cgit/aur.git/tree/PKGBUILD?h={base}"},
              {.label = "Plain", .url = "http://example.org/{name}"},
          },
      .entries = std::move(entries),
  };
}

AurStatus everyClassification() {
  return statusOf({
      entry("dev-git", AurClassification::Development),
      entry("gone", AurClassification::NotFound),
      entry("newer", AurClassification::InstalledNewer),
      entry("same", AurClassification::UpToDate),
      entry("unknown", std::nullopt),
      entry("update", AurClassification::AurUpdate),
  });
}

class ForeignStatusTest : public ::testing::Test {
 protected:
  ForeignStatusTest() : sources_(&client_), presenter_(&sources_) { client_.setDescriptors(listSourcesFixture()); }

  [[nodiscard]] QString text(const QString& name, const QString& version = QStringLiteral("1.0-1")) const {
    return presenter_.status(name, version).value(QStringLiteral("statusText")).toString();
  }

  FakeSourcesClient client_;
  SourceListModel sources_;
  ForeignStatusPresenter presenter_;
};

TEST_F(ForeignStatusTest, TheLabelIsAurForFourClassificationsAndForeignOtherwise) {
  EXPECT_EQ(presenter_.originLabel(QStringLiteral("update")), QStringLiteral("Foreign"));  // no status file yet
  presenter_.setStatus(everyClassification());

  for (const char* name : {"update", "same", "newer", "dev-git"}) {
    EXPECT_EQ(presenter_.originLabel(QString::fromLatin1(name)), QStringLiteral("AUR")) << name;
  }
  for (const char* name : {"gone", "unknown", "not-in-file"}) {
    EXPECT_EQ(presenter_.originLabel(QString::fromLatin1(name)), QStringLiteral("Foreign")) << name;
  }

  auto disabled = listSourcesFixture();
  disabled.back().available = false;
  disabled.back().unavailable_reason = "AUR is disabled";
  client_.setDescriptors(disabled);
  EXPECT_EQ(presenter_.originLabel(QStringLiteral("update")), QStringLiteral("Foreign"));
  EXPECT_EQ(text(QStringLiteral("update")), QStringLiteral("AUR is disabled"));
}

TEST_F(ForeignStatusTest, EveryStatusTextOfDesignEight) {
  auto status = everyClassification();
  status.entries.push_back(entry("failed", std::nullopt));
  status.entries.back().last_error = "request timeout";
  presenter_.setStatus(status);

  EXPECT_EQ(text(QStringLiteral("update")), QStringLiteral("Update available 1.0-1 → 2.0-1"));
  EXPECT_EQ(text(QStringLiteral("same")), QStringLiteral("Up to date"));
  EXPECT_EQ(text(QStringLiteral("newer")), QStringLiteral("Installed version newer"));
  EXPECT_EQ(text(QStringLiteral("dev-git")), QStringLiteral("Development package, not compared"));
  EXPECT_EQ(text(QStringLiteral("gone")), QStringLiteral("Not found in AUR"));
  EXPECT_EQ(text(QStringLiteral("unknown")), QStringLiteral("Not checked yet"));
  EXPECT_EQ(text(QStringLiteral("not-in-file")), QStringLiteral("Not checked yet"));
  EXPECT_EQ(text(QStringLiteral("failed")), QStringLiteral("Not checked: request timeout"));
  EXPECT_EQ(text(QStringLiteral("same"), QStringLiteral("1.1-1")),
            QStringLiteral("Installed version changed since the last lookup"));
}

TEST_F(ForeignStatusTest, MaintainerOutOfDateStaleAndHttpsLinks) {
  auto status = statusOf({entry("orphaned", AurClassification::UpToDate), entry("stale", AurClassification::UpToDate)});
  status.entries[0].maintainer.reset();
  status.entries[0].out_of_date = 1'764'000'000;
  status.entries[0].package_base = "orphaned base";
  status.entries[1].last_error = "HTTP 503";
  presenter_.setStatus(status);

  const QVariantMap orphaned = presenter_.status(QStringLiteral("orphaned"), QStringLiteral("1.0-1"));
  EXPECT_EQ(orphaned.value(QStringLiteral("maintainerText")).toString(), QStringLiteral("Orphan"));
  EXPECT_TRUE(
      orphaned.value(QStringLiteral("outOfDateText")).toString().startsWith(QStringLiteral("Out of date since ")));
  EXPECT_FALSE(orphaned.value(QStringLiteral("stale")).toBool());
  const QVariantList links = orphaned.value(QStringLiteral("links")).toList();
  ASSERT_EQ(links.size(), 2);  // the http template is dropped
  EXPECT_EQ(links[0].toMap().value(QStringLiteral("url")).toString(),
            QStringLiteral("https://aur.archlinux.org/packages/orphaned"));
  EXPECT_EQ(links[1].toMap().value(QStringLiteral("url")).toString(),
            QStringLiteral("https://aur.archlinux.org/cgit/aur.git/tree/PKGBUILD?h=orphaned%20base"));

  const QVariantMap stale = presenter_.status(QStringLiteral("stale"), QStringLiteral("1.0-1"));
  EXPECT_EQ(stale.value(QStringLiteral("maintainerText")).toString(), QStringLiteral("Maintainer: someone"));
  EXPECT_TRUE(stale.value(QStringLiteral("stale")).toBool());
  EXPECT_TRUE(stale.value(QStringLiteral("lastCheckedText")).toString().endsWith(QStringLiteral("HTTP 503)")));
}

TEST_F(ForeignStatusTest, OpeningDetailsMakesNoRequest) {
  presenter_.setStatus(everyClassification());

  for (const char* name : {"update", "same", "newer", "dev-git", "gone", "unknown", "not-in-file"}) {
    (void)presenter_.status(QString::fromLatin1(name), QStringLiteral("1.0-1"));
  }

  EXPECT_TRUE(client_.searches().empty());
  EXPECT_TRUE(client_.detailsCalls().empty());
  EXPECT_EQ(client_.activations(), 0);
}

TEST(AurStatusReaderTest, ReadsTheFileAndFollowsItsReplacement) {
  QTemporaryDir dir;
  ASSERT_TRUE(dir.isValid());
  const std::filesystem::path file = std::filesystem::path(dir.path().toStdString()) / "aur-status.json";
  holonight_packages_persistence::JsonAurStatusStore writer(file);
  AurStatusReader reader(std::make_shared<const holonight_packages_persistence::JsonAurStatusStore>(file), file,
                         std::chrono::milliseconds{10});
  QSignalSpy changed(&reader, &AurStatusReader::statusChanged);

  reader.start();
  QTest::qWait(100);
  EXPECT_FALSE(reader.latest().has_value());  // absent: no status
  EXPECT_EQ(changed.count(), 0);

  ASSERT_TRUE(writer.save(everyClassification()).has_value());
  ASSERT_TRUE(QTest::qWaitFor([&] { return reader.latest().has_value(); }, 5000));
  EXPECT_EQ(reader.latest()->entries.size(), 6U);
}

}  // namespace
