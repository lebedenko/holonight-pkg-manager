// external-sources-aur T-029, T-033 (REQ-F-025, REQ-F-028, REQ-F-034, REQ-F-038, REQ-F-041, REQ-F-042): the Explore
// glue for remote sources, against a FakeSourcesClient.
#include "ExploreSourcesController.h"
#include "LinkOpener.h"
#include "fake_sources_client.h"

#include <QSignalSpy>
#include <QTest>

#include <chrono>
#include <expected>
#include <gtest/gtest.h>
#include <string>
#include <vector>

namespace {

using holonight_packages_domain::ExternalDetails;
using holonight_packages_domain::ExternalRecord;
using holonight_packages_domain::ExternalSearchResult;
using holonight_packages_domain::RecordExtra;
using holonight_packages_domain::SourceError;
using holonight_packages_domain::SourceErrorCode;
using holonight_packages_testing::FakeSourcesClient;
using holonight_packages_testing::listSourcesFixture;
using State = ExploreSourcesController::State;

constexpr auto kDebounce = std::chrono::milliseconds{20};
constexpr int kSettleMs = 120;  // well past the debounce and the details delay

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

class ExploreSourcesTest : public ::testing::Test {
 protected:
  ExploreSourcesTest()
      : opener_([this](const QUrl& url) {
          opened_.push_back(url);
          return true;
        }),
        controller_(&client_, &opener_,
                    ExploreSourcesController::Timing{
                        .search_debounce = kDebounce,
                        .details_delay = std::chrono::milliseconds{10},
                    }) {
    client_.setDescriptors(listSourcesFixture());
  }

  // Selects the AUR, types `query` and answers the search with `records`.
  void searchAur(const QString& query, std::vector<ExternalRecord> records) {
    controller_.select(QStringLiteral("aur"));
    controller_.setQuery(query);
    const std::size_t before = client_.searches().size();
    ASSERT_TRUE(QTest::qWaitFor([&] { return client_.searches().size() == before + 1; }, 2000));
    ASSERT_EQ(controller_.state(), State::Loading);
    client_.finishLastSearch(ExternalSearchResult{.records = std::move(records), .dropped = 0});
  }

  FakeSourcesClient client_;
  std::vector<QUrl> opened_;
  LinkOpener opener_;
  ExploreSourcesController controller_;
};

TEST_F(ExploreSourcesTest, OneCharacterIsTooShortWithNoSearchCall) {
  controller_.select(QStringLiteral("aur"));
  QSignalSpy state_changed(&controller_, &ExploreSourcesController::stateChanged);

  controller_.setQuery(QStringLiteral("a"));

  EXPECT_EQ(controller_.state(), State::TooShort);  // at once, before any debounce
  EXPECT_EQ(controller_.stateText(), QStringLiteral("Enter at least 2 characters to search AUR."));
  EXPECT_GE(state_changed.count(), 1);
  controller_.setQuery(QStringLiteral(" a "));  // trimmed before the rule
  QTest::qWait(kSettleMs);
  EXPECT_TRUE(client_.searches().empty());
  EXPECT_EQ(controller_.state(), State::TooShort);
}

TEST_F(ExploreSourcesTest, TypingIsDebouncedIntoOneSearchOfTheTrimmedQuery) {
  controller_.select(QStringLiteral("aur"));
  controller_.setQuery(QStringLiteral("ya"));
  controller_.setQuery(QStringLiteral("yay"));
  controller_.setQuery(QStringLiteral(" yay-bin "));

  ASSERT_TRUE(QTest::qWaitFor([&] { return !client_.searches().empty(); }, 2000));
  QTest::qWait(kSettleMs);
  ASSERT_EQ(client_.searches().size(), 1U);
  EXPECT_EQ(client_.searches().front().source, QStringLiteral("aur"));
  EXPECT_EQ(client_.searches().front().argument, QStringLiteral("yay-bin"));
  EXPECT_EQ(controller_.stateText(), QStringLiteral("Searching AUR…"));
}

TEST_F(ExploreSourcesTest, SwitchingBackShowsTheLastResultsWithoutACall) {
  searchAur(QStringLiteral("yay"), {aurRecord("yay", 9.0), aurRecord("yay-bin", 4.0)});
  ASSERT_EQ(controller_.state(), State::Results);
  ASSERT_EQ(controller_.results()->count(), 2);

  controller_.select(QStringLiteral("repositories"));
  EXPECT_TRUE(controller_.localSelected());
  EXPECT_EQ(controller_.results()->count(), 0);
  controller_.select(QStringLiteral("aur"));
  QTest::qWait(kSettleMs);

  EXPECT_EQ(client_.searches().size(), 1U);
  EXPECT_EQ(controller_.state(), State::Results);
  ASSERT_EQ(controller_.results()->count(), 2);
  EXPECT_EQ(controller_.results()->data(controller_.results()->index(0), RemoteResultsModel::NameRole).toString(),
            QStringLiteral("yay"));
}

TEST_F(ExploreSourcesTest, AChangedQueryWhileOnRepositoriesSearchesAgainOnReturn) {
  searchAur(QStringLiteral("yay"), {aurRecord("yay")});
  controller_.select(QStringLiteral("repositories"));
  controller_.setQuery(QStringLiteral("paru"));
  QTest::qWait(kSettleMs);
  EXPECT_EQ(client_.searches().size(), 1U);  // repositories is searched in process, never through the client

  controller_.select(QStringLiteral("aur"));

  ASSERT_TRUE(QTest::qWaitFor([&] { return client_.searches().size() == 2; }, 2000));
  EXPECT_EQ(client_.searches().back().argument, QStringLiteral("paru"));
}

TEST_F(ExploreSourcesTest, PopulatingFromTheListSourcesFixtureMakesNoRequest) {
  FakeSourcesClient client;
  const ExploreSourcesController controller(&client, nullptr);

  client.setDescriptors(listSourcesFixture());
  QTest::qWait(kSettleMs);

  ASSERT_EQ(controller.sources()->count(), 2);
  EXPECT_EQ(controller.currentSource(), QStringLiteral("repositories"));
  EXPECT_TRUE(controller.localSelected());
  EXPECT_EQ(controller.state(), State::Idle);
  EXPECT_TRUE(client.searches().empty());
  EXPECT_TRUE(client.detailsCalls().empty());
  EXPECT_EQ(client.activations(), 0);
}

TEST_F(ExploreSourcesTest, ActivateIsForwardedOnlyWhenThePageOpens) {
  EXPECT_EQ(client_.activations(), 0);
  controller_.activate();
  EXPECT_EQ(client_.activations(), 1);
}

TEST_F(ExploreSourcesTest, SelectingTheAurShowsItsNoticesAndNoMatchesNamesTheQuery) {
  controller_.select(QStringLiteral("aur"));
  EXPECT_FALSE(controller_.localSelected());
  EXPECT_EQ(controller_.currentLabel(), QStringLiteral("AUR"));
  EXPECT_FALSE(controller_.trustNotice().isEmpty());
  EXPECT_EQ(controller_.installNote(),
            QStringLiteral("Installing from the AUR is not supported yet. Use an AUR helper."));
  EXPECT_EQ(controller_.stateText(), QStringLiteral("Enter a search term to search AUR."));

  searchAur(QStringLiteral("zzzz"), {});

  EXPECT_EQ(controller_.state(), State::NoMatches);
  EXPECT_EQ(controller_.stateText(), QStringLiteral("No packages match 'zzzz' in AUR."));
}

TEST_F(ExploreSourcesTest, AnErrorKeepsTheServiceMessageAndRetrySearchesAgain) {
  controller_.select(QStringLiteral("aur"));
  controller_.setQuery(QStringLiteral("yay"));
  ASSERT_TRUE(QTest::qWaitFor([&] { return client_.searches().size() == 1; }, 2000));
  client_.finishLastSearch(
      std::unexpected(SourceError{.code = SourceErrorCode::Network, .message = "request timeout", .retry_at = {}}));

  EXPECT_EQ(controller_.state(), State::Error);
  EXPECT_EQ(controller_.stateText(), QStringLiteral("Couldn't search AUR"));
  EXPECT_EQ(controller_.errorMessage(), QStringLiteral("request timeout"));

  controller_.retry();
  EXPECT_EQ(client_.searches().size(), 2U);  // at once: retry does not wait for the debounce
  EXPECT_EQ(controller_.state(), State::Loading);
}

TEST_F(ExploreSourcesTest, RateLimitedShowsTheRetryTime) {
  controller_.select(QStringLiteral("aur"));
  controller_.setQuery(QStringLiteral("yay"));
  ASSERT_TRUE(QTest::qWaitFor([&] { return client_.searches().size() == 1; }, 2000));
  client_.finishLastSearch(std::unexpected(
      SourceError{.code = SourceErrorCode::RateLimited, .message = "too many requests", .retry_at = 1'764'400'000}));

  EXPECT_EQ(controller_.state(), State::RateLimited);
  EXPECT_FALSE(controller_.retryAtText().isEmpty());
  EXPECT_TRUE(controller_.stateText().startsWith(QStringLiteral("AUR is limiting requests. Try again after ")));
}

TEST_F(ExploreSourcesTest, AStaleOrSupersededReplyChangesNothing) {
  controller_.select(QStringLiteral("aur"));
  controller_.setQuery(QStringLiteral("yay"));
  ASSERT_TRUE(QTest::qWaitFor([&] { return client_.searches().size() == 1; }, 2000));
  const quint64 first = client_.searches().front().token;
  controller_.setQuery(QStringLiteral("paru"));
  ASSERT_TRUE(QTest::qWaitFor([&] { return client_.searches().size() == 2; }, 2000));

  client_.finishSearch(first, ExternalSearchResult{.records = {aurRecord("yay")}, .dropped = 0});
  EXPECT_EQ(controller_.state(), State::Loading);
  client_.finishLastSearch(std::unexpected(
      SourceError{.code = SourceErrorCode::Superseded, .message = "superseded by a newer call", .retry_at = {}}));
  EXPECT_EQ(controller_.state(), State::Loading);
  EXPECT_EQ(controller_.results()->count(), 0);
}

TEST_F(ExploreSourcesTest, DetailsFollowTheRowAfterTheDelayAndAreKeptForTheResultSet) {
  searchAur(QStringLiteral("yay"), {aurRecord("yay", 2.0), aurRecord("paru", 1.0)});

  controller_.selectRow(0);
  EXPECT_EQ(controller_.currentRecord().value(QStringLiteral("name")).toString(), QStringLiteral("yay"));
  EXPECT_TRUE(client_.detailsCalls().empty());  // not before the delay
  ASSERT_TRUE(QTest::qWaitFor([&] { return client_.detailsCalls().size() == 1; }, 2000));
  EXPECT_TRUE(controller_.detailsLoading());
  client_.finishLastDetails(ExternalDetails{
      .record = aurRecord("yay"),
      .extras = {RecordExtra{.key = "votes", .label = "Votes", .value = "2500"}},
  });
  ASSERT_EQ(controller_.facts().size(), 1);
  EXPECT_EQ(controller_.facts().front().toMap().value(QStringLiteral("value")).toString(), QStringLiteral("2500"));

  controller_.selectRow(1);
  controller_.selectRow(0);  // arrow keys back before the delay: the kept facts, no new call
  QTest::qWait(kSettleMs);
  EXPECT_EQ(client_.detailsCalls().size(), 1U);
  EXPECT_EQ(controller_.facts().size(), 1);
}

TEST_F(ExploreSourcesTest, EmptyAndShortQueriesCancelDetails) {
  searchAur(QStringLiteral("yay"), {aurRecord("yay")});
  controller_.selectRow(0);
  controller_.setQuery(QStringLiteral("y"));
  QTest::qWait(kSettleMs);
  EXPECT_TRUE(client_.detailsCalls().empty());
  EXPECT_TRUE(controller_.currentRecord().isEmpty());

  searchAur(QStringLiteral("paru"), {aurRecord("paru")});
  controller_.selectRow(0);
  ASSERT_TRUE(QTest::qWaitFor([&] { return client_.detailsCalls().size() == 1; }, 2000));
  controller_.setQuery(QString());
  client_.finishLastDetails(ExternalDetails{.record = aurRecord("paru"), .extras = {}});
  EXPECT_FALSE(controller_.detailsLoading());
  EXPECT_TRUE(controller_.currentRecord().isEmpty());
  EXPECT_TRUE(controller_.facts().isEmpty());
}

TEST_F(ExploreSourcesTest, TheTwoLinksReachTheOpenerWithTheAurUrls) {
  searchAur(QStringLiteral("yay"), {aurRecord("yay")});
  controller_.selectRow(0);

  const QVariantList links = controller_.currentRecord().value(QStringLiteral("links")).toList();
  ASSERT_EQ(links.size(), 2);
  for (const QVariant& link : links) {
    EXPECT_TRUE(controller_.openLink(link.toMap().value(QStringLiteral("url")).toString()));
  }
  EXPECT_FALSE(controller_.openLink(QStringLiteral("http://aur.archlinux.org/packages/yay")));

  ASSERT_EQ(opened_.size(), 2U);
  EXPECT_EQ(opened_[0], QUrl(QStringLiteral("https://aur.archlinux.org/packages/yay")));
  EXPECT_EQ(opened_[1], QUrl(QStringLiteral("https://aur.archlinux.org/cgit/aur.git/tree/PKGBUILD?h=yay")));
  EXPECT_TRUE(client_.searches().size() == 1 && client_.detailsCalls().size() <= 1);  // opening links calls nothing
}

TEST_F(ExploreSourcesTest, AnUnavailableSelectedSourceFallsBackToRepositories) {
  controller_.select(QStringLiteral("aur"));
  auto descriptors = listSourcesFixture();
  descriptors.back().available = false;
  descriptors.back().unavailable_reason = "AUR is disabled";

  client_.setDescriptors(descriptors);

  EXPECT_EQ(controller_.currentSource(), QStringLiteral("repositories"));
  EXPECT_TRUE(controller_.localSelected());
  controller_.select(QStringLiteral("aur"));  // a disabled segment cannot be selected
  EXPECT_EQ(controller_.currentSource(), QStringLiteral("repositories"));
}

}  // namespace
