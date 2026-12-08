// external-sources-aur T-034..T-038, T-040 (REQ-F-007, REQ-F-025, REQ-F-031, REQ-F-034..REQ-F-043, REQ-F-052,
// REQ-F-053, REQ-C-005, REQ-C-009): the Explore page with remote sources, in the compiled module and both styles.
#include "runtime_external_sources.h"

#include <QColor>

#include <expected>
#include <string>

namespace {

using holonight_packages_domain::ExploreSnapshot;
using holonight_packages_domain::ExternalDetails;
using holonight_packages_domain::ExternalRecord;
using holonight_packages_domain::ExternalSearchResult;
using holonight_packages_domain::Package;
using holonight_packages_domain::RecordExtra;
using holonight_packages_domain::SourceDescriptor;
using holonight_packages_domain::SourceError;
using holonight_packages_domain::SourceErrorCode;
using holonight_packages_domain::SourceTrust;
using holonight_packages_domain::SourceType;
using holonight_packages_testing::listSourcesFixture;
using holonight_runtime_testing::labelForText;
using holonight_runtime_testing::RuntimeExternalSources;
using holonight_runtime_testing::visualObject;
using State = ExploreSourcesController::State;

ExternalRecord aurRecord(const std::string& name, double rank = 1.0) {
  return {
      .name = name,
      .id = name,
      .version = "1.0-1",
      .description = name + " description",
      .rank = rank,
      .links =
          {
              {.label = "View on AUR", .url = "https://aur.archlinux.org/packages/" + name},
              {.label = "View PKGBUILD", .url = "https://aur.archlinux.org/cgit/aur.git/tree/PKGBUILD?h=" + name},
          },
  };
}

SourceDescriptor fakeDescriptor() {
  return {
      .id = "fake",
      .label = "Fake",
      .available = true,
      .unavailable_reason = {},
      .trust = SourceTrust::Community,
      .remote = true,
      .has_details = true,
      .can_install = false,
      .trust_notice = "Fake records are invented for tests.",
      .updates_note = "Fake updates are informational.",
      .install_note = "Fake packages cannot be installed here.",
  };
}

// The extras AurSource builds for a full record (DESIGN 5.4).
std::vector<RecordExtra> aurFacts() {
  return {
      {.key = "maintainer", .label = "Maintainer", .value = "alice"},
      {.key = "votes", .label = "Votes", .value = "2500"},
      {.key = "popularity", .label = "Popularity", .value = "12.34"},
      {.key = "first_submitted", .label = "First submitted", .value = "2015-01-02"},
      {.key = "last_modified", .label = "Last modified", .value = "2026-11-30"},
      {.key = "out_of_date", .label = "Out of date", .value = "2026-12-01"},
      {.key = "upstream_url", .label = "Upstream URL", .value = "https://github.com/example/yay"},
      {.key = "licenses", .label = "Licences", .value = "GPL-3.0-or-later"},
      {.key = "depends", .label = "Depends", .value = "pacman, git"},
      {.key = "makedepends", .label = "Make dependencies", .value = "go"},
      {.key = "optdepends", .label = "Optional dependencies", .value = "sudo: privilege elevation"},
  };
}

class RuntimeExploreSources : public RuntimeExternalSources {
 protected:
  std::vector<Package> installedPackages() override {
    return {
        Package{.name = "bash", .installedVersion = "5.2-1", .sourceType = SourceType::Official, .repository = "core"},
        Package{.name = "tool", .installedVersion = "1.0-1", .sourceType = SourceType::Foreign},
    };
  }

  void loadExplore(std::vector<SourceDescriptor> descriptors = listSourcesFixture()) {
    client_.setDescriptors(std::move(descriptors));
    ExploreSnapshot snapshot;
    snapshot.packages = {{.name = "fixture-app", .repository = "extra", .description = "fixture"}};
    snapshot.databasesFound = true;
    load(QStringLiteral("explore"), std::move(snapshot));
    page_ = item("explorePage");
    ASSERT_NE(page_, nullptr);
  }

  // Selects `source`, types `query` and answers the search with `records`.
  void searchWith(const QString& source, const QString& query, std::vector<ExternalRecord> records) {
    controller_.select(source);
    const std::size_t before = client_.searches().size();
    exploreModel().setSearchText(query);
    ASSERT_TRUE(QTest::qWaitFor([&] { return client_.searches().size() == before + 1; }, 2000));
    client_.finishLastSearch(ExternalSearchResult{.records = std::move(records), .dropped = 0});
    QCoreApplication::processEvents();
  }

  QQuickItem* row(int index) {
    auto* list = item("exploreRemoteList");
    QQuickItem* found = nullptr;
    EXPECT_TRUE(QTest::qWaitFor(
        [&] {
          QMetaObject::invokeMethod(list, "itemAtIndex", Q_RETURN_ARG(QQuickItem*, found), Q_ARG(int, index));
          return found != nullptr;
        },
        2000));
    return found;
  }
  static bool shows(QQuickItem* parent, const char* name) {
    auto* found = parent != nullptr ? visualObject(*parent, QString::fromLatin1(name)) : nullptr;
    return found != nullptr && found->isVisible();
  }

  QQuickItem* page_ = nullptr;
};

TEST_F(RuntimeExploreSources, ColdWorkspaceActivatesSourcesOnlyWhenExploreIsSelected) {
  client_.setDescriptors(listSourcesFixture());
  load(QStringLiteral("installed"));
  EXPECT_EQ(client_.activations(), 0);
  ASSERT_TRUE(view()->rootObject()->setProperty("currentPage", QStringLiteral("explore")));
  ASSERT_TRUE(QTest::qWaitFor([&] { return client_.activations() == 1; }, 2000));
}

TEST_F(RuntimeExploreSources, SelectorShowsThreeSegmentsInOrderAndDefaultsToRepositories) {
  auto descriptors = listSourcesFixture();
  descriptors.push_back(fakeDescriptor());
  loadExplore(descriptors);

  auto* repositories = item("exploreSourceSegment_repositories");
  auto* aur = item("exploreSourceSegment_aur");
  auto* fake = item("exploreSourceSegment_fake");
  ASSERT_TRUE(repositories != nullptr && aur != nullptr && fake != nullptr);
  EXPECT_LT(repositories->x(), aur->x());
  EXPECT_LT(aur->x(), fake->x());
  EXPECT_EQ(controller_.currentSource(), QStringLiteral("repositories"));
  EXPECT_TRUE(item("exploreSourceChip_repositories")->property("checked").toBool());
  EXPECT_FALSE(item("exploreSourceChip_aur")->property("checked").toBool());
  EXPECT_FALSE(item("exploreSourceChip_fake")->property("checked").toBool());
  EXPECT_GE(client_.activations(), 1);  // opening Explore asked for the sources (REQ-F-053)
}

TEST_F(RuntimeExploreSources, AnUnavailableSegmentIsDisabledWithItsReasonAsTooltip) {
  auto descriptors = listSourcesFixture();
  descriptors.back().available = false;
  descriptors.back().unavailable_reason = "AUR is disabled";
  loadExplore(descriptors);

  EXPECT_FALSE(item("exploreSourceChip_aur")->isEnabled());
  EXPECT_TRUE(item("exploreSourceChip_repositories")->isEnabled());
  EXPECT_EQ(item("exploreSourceSegment_aur")->property("toolTipText").toString(), QStringLiteral("AUR is disabled"));
  EXPECT_TRUE(item("exploreSourceSegment_repositories")->property("toolTipText").toString().isEmpty());
}

TEST_F(RuntimeExploreSources, ADisabledSourceShowsItsReason) {
  auto descriptors = listSourcesFixture();
  descriptors.back().available = false;
  descriptors.back().unavailable_reason = "AUR is disabled";
  loadExplore(descriptors);

  EXPECT_FALSE(visibleLabelsContaining(*page_, QStringLiteral("AUR is disabled")).empty());
  EXPECT_TRUE(shows(page_, "exploreSourceReason_aur"));
}

TEST_F(RuntimeExploreSources, QueryTooShortState) {
  loadExplore();
  controller_.select(QStringLiteral("aur"));

  exploreModel().setSearchText(QStringLiteral("y"));
  QTest::qWait(100);

  EXPECT_TRUE(client_.searches().empty());
  EXPECT_TRUE(shows(page_, "exploreRemoteTooShort"));
  EXPECT_EQ(item("exploreRemoteTooShort")->property("titleText").toString(),
            QStringLiteral("Enter at least 2 characters to search AUR."));
}

TEST_F(RuntimeExploreSources, MarkersAndTrustBadgesComeFromCommonFields) {
  loadExplore();
  auto flagged = aurRecord("flagged", 3.0);
  flagged.out_of_date = true;
  flagged.orphan = true;
  auto distribution = aurRecord("distributed", 2.0);
  distribution.trust = SourceTrust::Distribution;
  searchWith(QStringLiteral("aur"), QStringLiteral("fl"), {flagged, distribution, aurRecord("plain", 1.0)});
  ASSERT_EQ(controller_.state(), State::Results);

  auto* first = row(0);
  auto* second = row(1);
  auto* third = row(2);
  ASSERT_TRUE(first != nullptr && second != nullptr && third != nullptr);
  EXPECT_TRUE(shows(first, "exploreRemoteRowOutOfDate"));
  EXPECT_TRUE(shows(first, "exploreRemoteRowOrphan"));
  EXPECT_FALSE(shows(third, "exploreRemoteRowOutOfDate"));
  EXPECT_FALSE(shows(third, "exploreRemoteRowOrphan"));
  const auto colour = [](QQuickItem* parent) {
    return visualObject(*parent, QStringLiteral("exploreRemoteRowSource"))->property("accentColor").value<QColor>();
  };
  EXPECT_NE(colour(first), colour(second));  // community and distribution badges differ
  EXPECT_EQ(colour(first), colour(third));
  for (auto* each : {first, second, third}) {
    EXPECT_TRUE(visualObject(*each, QStringLiteral("exploreRemoteRowIcon"))->property("iconSource").toUrl().isEmpty());
  }
}

TEST_F(RuntimeExploreSources, TheInstalledMarkerIsOnTheMatchingRowOnly) {
  loadExplore();
  searchWith(QStringLiteral("aur"), QStringLiteral("tool"), {aurRecord("tool", 2.0), aurRecord("tool-git", 1.0)});

  EXPECT_TRUE(shows(row(0), "exploreRemoteRowInstalled"));
  EXPECT_FALSE(shows(row(1), "exploreRemoteRowInstalled"));
}

TEST_F(RuntimeExploreSources, MarkupInADescriptionIsShownLiterally) {
  loadExplore();
  auto record = aurRecord("markup");
  record.name = "<b>name</b>";
  record.version = "<b>version</b>";
  record.description = R"(<b>bold</b> <a href="x">link</a>)";
  searchWith(QStringLiteral("aur"), QStringLiteral("markup"), {record});

  auto* description = visualObject(*row(0), QStringLiteral("exploreRemoteRowDescription"));
  ASSERT_NE(description, nullptr);
  EXPECT_EQ(description->property("text").toString(), QString::fromStdString(record.description));
  EXPECT_EQ(description->property("textFormat").toInt(), Qt::PlainText);
  for (const auto& [name, expected] : {
           std::pair{"exploreRemoteNameTooltip", record.name},
           {"exploreRemoteDescriptionTooltip", record.description},
           {"exploreRemoteVersionTooltip", record.version},
       }) {
    auto* tooltip = row(0)->findChild<QObject*>(QString::fromLatin1(name));
    ASSERT_NE(tooltip, nullptr) << name;
    auto* label = tooltip->property("contentItem").value<QQuickItem*>();
    ASSERT_NE(label, nullptr) << name;
    EXPECT_EQ(label->property("text").toString(), QString::fromStdString(expected));
    EXPECT_EQ(label->property("textFormat").toInt(), Qt::PlainText);
  }
}

TEST_F(RuntimeExploreSources, DetailsShowEveryFactOfTheAurFixture) {
  loadExplore();
  searchWith(QStringLiteral("aur"), QStringLiteral("yay"), {aurRecord("yay")});
  controller_.selectRow(0);
  ASSERT_TRUE(QTest::qWaitFor([&] { return client_.detailsCalls().size() == 1; }, 2000));
  client_.finishLastDetails(ExternalDetails{.record = aurRecord("yay"), .extras = aurFacts()});
  QCoreApplication::processEvents();

  for (const RecordExtra& fact : aurFacts()) {
    const std::string name = "exploreRemoteFact_" + fact.key;
    QQuickItem* row_item = nullptr;
    ASSERT_TRUE(QTest::qWaitFor([&] { return (row_item = maybeItem(name.c_str())) != nullptr; }, 2000)) << name;
    EXPECT_TRUE(row_item->isVisible()) << name;
    auto* value = visualObject(*row_item, QStringLiteral("exploreRemoteFactValue"));
    ASSERT_NE(value, nullptr) << name;
    EXPECT_EQ(value->property("text").toString(), QString::fromStdString(fact.value)) << name;
    EXPECT_FALSE(labelForText(*row_item, QString::fromStdString(fact.label)) == nullptr) << name;
  }
}

TEST_F(RuntimeExploreSources, BothLinkButtonsAreShown) {
  loadExplore();
  searchWith(QStringLiteral("aur"), QStringLiteral("yay"), {aurRecord("yay")});
  controller_.selectRow(0);
  QCoreApplication::processEvents();

  auto* view_on_aur = item("exploreRemoteLink_0");
  auto* pkgbuild = item("exploreRemoteLink_1");
  ASSERT_TRUE(view_on_aur != nullptr && pkgbuild != nullptr);
  EXPECT_TRUE(view_on_aur->isVisible());
  EXPECT_TRUE(pkgbuild->isVisible());
  EXPECT_EQ(view_on_aur->property("text").toString(), QStringLiteral("View on AUR"));
  EXPECT_EQ(pkgbuild->property("text").toString(), QStringLiteral("View PKGBUILD"));
  ASSERT_TRUE(click(view_on_aur));
  ASSERT_TRUE(click(pkgbuild));
  ASSERT_EQ(opened_.size(), 2U);
  EXPECT_EQ(opened_[0], QUrl(QStringLiteral("https://aur.archlinux.org/packages/yay")));
  EXPECT_EQ(opened_[1], QUrl(QStringLiteral("https://aur.archlinux.org/cgit/aur.git/tree/PKGBUILD?h=yay")));
}

// aur-build-workflow T-053: the fixture descriptor cannot install and no build view-model is given, so the note shows
// and there is no Install; RuntimeBuildsActions.ExploreOffersInstallWhenTheSourceCanInstall covers the other case.
TEST_F(RuntimeExploreSources, NoInstallActionAndTheInstallNoteIsShown) {
  loadExplore();
  searchWith(QStringLiteral("aur"), QStringLiteral("yay"), {aurRecord("yay")});
  controller_.selectRow(0);
  QCoreApplication::processEvents();

  auto* note = item("exploreRemoteInstallNote");
  ASSERT_NE(note, nullptr);
  EXPECT_TRUE(note->isVisible());
  EXPECT_EQ(note->property("text").toString(),
            QStringLiteral("Installing from the AUR is not supported yet. Use an AUR helper."));
  std::vector<QQuickItem*> install_buttons;
  collect(
      *page_,
      [](QQuickItem& candidate) {
        return candidate.isVisible() && candidate.metaObject()->indexOfSignal("clicked()") >= 0 &&
               candidate.property("text").toString().contains(QStringLiteral("Install"));
      },
      install_buttons);
  EXPECT_TRUE(install_buttons.empty());
  EXPECT_EQ(maybeItem("packageDetailInstallButton"), nullptr);
}

TEST_F(RuntimeExploreSources, TheTrustNoticeComesFromTheDescriptorAndStaysWhileScrolling) {
  loadExplore();
  std::vector<ExternalRecord> records;
  records.reserve(120);
  for (int index = 0; index < 120; ++index) {
    records.push_back(aurRecord("pkg-" + std::to_string(index), 1000.0 - index));
  }
  searchWith(QStringLiteral("aur"), QStringLiteral("pkg"), records);

  auto* notice = item("exploreTrustNotice");
  ASSERT_NE(notice, nullptr);
  EXPECT_TRUE(notice->isVisible());
  EXPECT_EQ(notice->property("text").toString(), QString::fromStdString(listSourcesFixture().back().trust_notice));
  const QPointF before = notice->mapToScene(QPointF(0, 0));
  auto* list = item("exploreRemoteList");
  ASSERT_TRUE(QMetaObject::invokeMethod(list, "positionViewAtEnd"));
  QCoreApplication::processEvents();
  EXPECT_GT(list->property("contentY").toReal(), 0.0);
  EXPECT_TRUE(notice->isVisible());
  EXPECT_EQ(notice->mapToScene(QPointF(0, 0)), before);
}

TEST_F(RuntimeExploreSources, EachStateShowsOnlyItsOwnText) {
  loadExplore();
  const std::vector<const char*> names{
      "exploreRemoteIdle",      "exploreRemoteTooShort", "exploreRemoteLoading",
      "exploreRemoteNoMatches", "exploreRemoteError",    "exploreRemoteRateLimited",
  };
  const auto expectOnly = [&](const char* shown, const QString& text) {
    for (const char* name : names) {
      EXPECT_EQ(shows(page_, name), std::string(name) == shown) << name << " while " << shown;
    }
    EXPECT_FALSE(visibleLabelsContaining(*page_, text).empty()) << shown;
    EXPECT_FALSE(shows(page_, "exploreRemoteResults")) << shown;
  };
  controller_.select(QStringLiteral("aur"));
  QCoreApplication::processEvents();
  expectOnly("exploreRemoteIdle", QStringLiteral("Enter a search term to search AUR."));

  exploreModel().setSearchText(QStringLiteral("y"));
  QCoreApplication::processEvents();
  expectOnly("exploreRemoteTooShort", QStringLiteral("Enter at least 2 characters to search AUR."));

  exploreModel().setSearchText(QStringLiteral("yay"));
  ASSERT_TRUE(QTest::qWaitFor([&] { return client_.searches().size() == 1; }, 2000));
  QCoreApplication::processEvents();
  expectOnly("exploreRemoteLoading", QStringLiteral("Searching AUR…"));

  client_.finishLastSearch(ExternalSearchResult{});
  QCoreApplication::processEvents();
  expectOnly("exploreRemoteNoMatches", QStringLiteral("No packages match 'yay' in AUR."));

  exploreModel().setSearchText(QStringLiteral("paru"));
  ASSERT_TRUE(QTest::qWaitFor([&] { return client_.searches().size() == 2; }, 2000));
  client_.finishLastSearch(
      std::unexpected(SourceError{.code = SourceErrorCode::Network, .message = "request timeout", .retry_at = {}}));
  QCoreApplication::processEvents();
  expectOnly("exploreRemoteError", QStringLiteral("Couldn't search AUR"));
  EXPECT_FALSE(visibleLabelsContaining(*page_, QStringLiteral("request timeout")).empty());

  exploreModel().setSearchText(QStringLiteral("pamac"));
  ASSERT_TRUE(QTest::qWaitFor([&] { return client_.searches().size() == 3; }, 2000));
  client_.finishLastSearch(std::unexpected(
      SourceError{.code = SourceErrorCode::RateLimited, .message = "rate limited", .retry_at = 1'764'400'000}));
  QCoreApplication::processEvents();
  expectOnly("exploreRemoteRateLimited", QStringLiteral("AUR is limiting requests. Try again after "));
}

TEST_F(RuntimeExploreSources, RetryMakesOneNewSearchCall) {
  loadExplore();
  controller_.select(QStringLiteral("aur"));
  exploreModel().setSearchText(QStringLiteral("yay"));
  ASSERT_TRUE(QTest::qWaitFor([&] { return client_.searches().size() == 1; }, 2000));
  client_.finishLastSearch(
      std::unexpected(SourceError{.code = SourceErrorCode::Network, .message = "HTTP 500", .retry_at = {}}));
  QCoreApplication::processEvents();

  auto* retry = item("exploreRemoteRetryButton");
  ASSERT_NE(retry, nullptr);
  EXPECT_TRUE(retry->isVisible());
  ASSERT_TRUE(click(retry));
  QTest::qWait(100);

  ASSERT_EQ(client_.searches().size(), 2U);
  EXPECT_EQ(client_.searches().back().argument, QStringLiteral("yay"));
}

TEST_F(RuntimeExploreSources, AFailedActivationShowsRepositoriesOnly) {
  loadExplore({});  // activation failed: the client has no descriptors

  EXPECT_GE(client_.activations(), 1);
  EXPECT_NE(maybeItem("exploreSourceSegment_repositories"), nullptr);
  EXPECT_EQ(maybeItem("exploreSourceSegment_aur"), nullptr);
  EXPECT_EQ(controller_.sources()->count(), 1);
  EXPECT_TRUE(visibleLabelsContaining(*page_, QStringLiteral("not available")).empty());
  EXPECT_TRUE(visibleLabelsContaining(*page_, QStringLiteral("Couldn't")).empty());
}

TEST_F(RuntimeExploreSources, AFakeSourceCarriesItsOwnNoticeNoteAndLinks) {
  auto descriptors = listSourcesFixture();
  descriptors.push_back(fakeDescriptor());
  loadExplore(descriptors);
  ExternalRecord record{
      .name = "invented",
      .id = "invented-1",
      .version = "0.1",
      .description = "an invented record",
      .links = {{.label = "Open fake page", .url = "https://fake.example/invented"}},
  };
  searchWith(QStringLiteral("fake"), QStringLiteral("inv"), {record});
  controller_.selectRow(0);
  QCoreApplication::processEvents();

  EXPECT_EQ(item("exploreTrustNotice")->property("text").toString(),
            QStringLiteral("Fake records are invented for tests."));
  EXPECT_EQ(item("exploreRemoteInstallNote")->property("text").toString(),
            QStringLiteral("Fake packages cannot be installed here."));
  auto* link = item("exploreRemoteLink_0");
  ASSERT_NE(link, nullptr);
  EXPECT_EQ(link->property("text").toString(), QStringLiteral("Open fake page"));
  ASSERT_TRUE(click(link));
  ASSERT_EQ(opened_.size(), 1U);
  EXPECT_EQ(opened_.front(), QUrl(QStringLiteral("https://fake.example/invented")));
  EXPECT_EQ(client_.searches().front().source, QStringLiteral("fake"));
  EXPECT_TRUE(visibleLabelsContaining(*page_, QStringLiteral("AUR packages")).empty());
}

TEST_F(RuntimeExploreSources, AnOlderServiceShowsOneSegmentAndNoError) {
  loadExplore({});

  std::vector<QQuickItem*> segments;
  collect(
      *page_,
      [](QQuickItem& candidate) {
        return candidate.objectName().startsWith(QStringLiteral("exploreSourceSegment_")) && candidate.isVisible();
      },
      segments);
  ASSERT_EQ(segments.size(), 1U);
  EXPECT_EQ(segments.front()->objectName(), QStringLiteral("exploreSourceSegment_repositories"));
  EXPECT_FALSE(shows(page_, "exploreTrustNotice"));
  EXPECT_FALSE(shows(page_, "exploreRemoteError"));
}

TEST_F(RuntimeExploreSources, RepositoriesModeShowsNoNoticeAndNoAurText) {
  loadExplore();
  exploreModel().setSearchText(QStringLiteral("fixture"));
  QTRY_COMPARE(exploreModel().rowCount(), 1);
  QCoreApplication::processEvents();

  EXPECT_TRUE(controller_.localSelected());
  EXPECT_FALSE(shows(page_, "exploreTrustNotice"));
  EXPECT_TRUE(shows(page_, "exploreList"));
  EXPECT_FALSE(shows(page_, "exploreRemoteResults"));
  EXPECT_TRUE(client_.searches().empty());
  // Outside the selector, whose segment is labelled with the source's own name, no AUR text appears; the scope note
  // of the repositories page predates this feature and is unchanged (REQ-F-042).
  auto* selector = item("exploreSourceSelectorBar");
  ASSERT_NE(selector, nullptr);
  const QString scope_note = exploreModel().property("repositoryScopeNote").toString();
  ASSERT_FALSE(scope_note.isEmpty());
  for (auto* label : visibleLabelsContaining(*page_, QStringLiteral("AUR"))) {
    if (label->property("rawText").toString() == scope_note) {
      continue;
    }
    bool in_selector = false;
    for (auto* parent = label; parent != nullptr; parent = parent->parentItem()) {
      in_selector = in_selector || parent == selector;
    }
    EXPECT_TRUE(in_selector) << label->property("rawText").toString().toStdString();
  }
}

}  // namespace
