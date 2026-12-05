// external-sources-aur T-030 (REQ-F-007, REQ-F-035, REQ-F-036, REQ-F-043, REQ-NF-001): the result set of a remote
// source.
#include "ExploreSourcesController.h"
#include "RemoteResultsModel.h"
#include "SourcesProtocol.h"
#include "fake_sources_client.h"

#include <QElapsedTimer>
#include <QTest>

#include <algorithm>
#include <chrono>
#include <gtest/gtest.h>
#include <string>
#include <vector>

namespace {

using holonight_packages_domain::ExternalDetails;
using holonight_packages_domain::ExternalRecord;
using holonight_packages_domain::ExternalSearchResult;
using holonight_packages_domain::SourceTrust;
using holonight_packages_testing::FakeSourcesClient;
using holonight_packages_testing::listSourcesFixture;

// `count` records whose rank is a permutation of 0..count-1, so the order is unambiguous and not the input order.
ExternalSearchResult rankedResult(int count) {
  ExternalSearchResult result;
  for (int index = 0; index < count; ++index) {
    const int rank = (index * 7919) % count;
    result.records.push_back({
        .name = "pkg-" + std::to_string(index),
        .id = "pkg-" + std::to_string(index),
        .version = "1.0-1",
        .description = "package " + std::to_string(index),
        .rank = static_cast<double>(rank),
        .links = {{.label = "View on AUR", .url = "https://aur.archlinux.org/packages/pkg-" + std::to_string(index)}},
    });
  }
  return result;
}

double rankAt(const RemoteResultsModel& model, int row) { return model.record(row)->rank; }

TEST(RemoteResultsTest, FourHundredRecordsGive250RowsInPopularityOrderAndTheCapText) {
  RemoteResultsModel model;

  model.setResult(rankedResult(400), QStringLiteral("AUR"));

  ASSERT_EQ(model.rowCount(), 250);
  EXPECT_EQ(model.totalCount(), 400);
  EXPECT_EQ(model.capText(), QStringLiteral("Showing 250 of 400 — refine your search"));
  EXPECT_EQ(rankAt(model, 0), 399.0);
  EXPECT_EQ(rankAt(model, 249), 150.0);  // the 250 most popular, highest first
  for (int row = 1; row < model.rowCount(); ++row) {
    EXPECT_GT(rankAt(model, row - 1), rankAt(model, row));
  }
}

TEST(RemoteResultsTest, FortyRecordsGiveFortyRowsAndNoCapText) {
  RemoteResultsModel model;

  model.setResult(rankedResult(40), QStringLiteral("AUR"));

  EXPECT_EQ(model.rowCount(), 40);
  EXPECT_EQ(model.totalCount(), 40);
  EXPECT_TRUE(model.capText().isEmpty());
  model.setResult(rankedResult(250), QStringLiteral("AUR"));
  EXPECT_TRUE(model.capText().isEmpty());  // only when there are more records than rows
}

TEST(RemoteResultsTest, ExtrasSayingOutdatedSetNoMarker) {
  // Extras are display-only facts of a Details reply: one saying "out of date" or "orphan" changes no marker.
  FakeSourcesClient client;
  client.setDescriptors(listSourcesFixture());
  ExploreSourcesController controller(&client, nullptr,
                                      ExploreSourcesController::Timing{
                                          .search_debounce = std::chrono::milliseconds{1},
                                          .details_delay = std::chrono::milliseconds{1},
                                      });
  controller.select(QStringLiteral("aur"));
  controller.setQuery(QStringLiteral("yay"));
  ASSERT_TRUE(QTest::qWaitFor([&] { return client.searches().size() == 1; }, 2000));
  const ExternalRecord record{.name = "yay", .id = "yay", .description = "Out-of-date orphan"};
  client.finishLastSearch(ExternalSearchResult{.records = {record}, .dropped = 0});
  controller.selectRow(0);
  ASSERT_TRUE(QTest::qWaitFor([&] { return client.detailsCalls().size() == 1; }, 2000));

  client.finishLastDetails(ExternalDetails{
      .record = record,
      .extras =
          {
              {.key = "out_of_date", .label = "Out of date", .value = "yes"},
              {.key = "maintainer", .label = "Maintainer", .value = "orphan"},
          },
  });

  ASSERT_EQ(controller.facts().size(), 2);
  const RemoteResultsModel& model = *controller.results();
  EXPECT_FALSE(model.data(model.index(0), RemoteResultsModel::OutOfDateRole).toBool());
  EXPECT_FALSE(model.data(model.index(0), RemoteResultsModel::OrphanRole).toBool());
  EXPECT_FALSE(controller.currentRecord().value(QStringLiteral("outOfDate")).toBool());
  EXPECT_FALSE(controller.currentRecord().value(QStringLiteral("orphan")).toBool());
}

TEST(RemoteResultsTest, MarkersComeFromTheTypedFieldsAndTheLocalForeignNames) {
  RemoteResultsModel model;
  ExternalSearchResult result;
  result.records = {
      {.name = "flagged", .id = "flagged", .out_of_date = true, .orphan = true},
      {.name = "local", .id = "local"},
      {.name = "repo", .id = "repo", .trust = SourceTrust::Distribution},
      {.name = "known", .id = "known", .installed = true},
  };
  model.setResult(std::move(result), QStringLiteral("AUR"));
  model.setLocalForeignNames({QStringLiteral("local"), QStringLiteral("repo")});

  auto installed = [&](const QString& name) {
    for (int row = 0; row < model.rowCount(); ++row) {
      if (model.data(model.index(row), RemoteResultsModel::NameRole).toString() == name) {
        return model.data(model.index(row), RemoteResultsModel::InstalledRole).toBool();
      }
    }
    ADD_FAILURE() << name.toStdString();
    return false;
  };
  EXPECT_TRUE(installed(QStringLiteral("local")));  // a community record named like a local foreign package
  EXPECT_FALSE(installed(QStringLiteral("repo")));  // distribution records are not matched by name
  EXPECT_TRUE(installed(QStringLiteral("known")));  // the source said so
  EXPECT_FALSE(installed(QStringLiteral("flagged")));
  const QVariantMap flagged = model.rowMap(0);
  EXPECT_EQ(flagged.value(QStringLiteral("sourceLabel")).toString(), QStringLiteral("AUR"));
  EXPECT_EQ(model.roleNames().size(), 10);
}

// REQ-NF-001: decode a 250-record reply, sort, cap, set and read every role of every row, five times; median < 50 ms.
TEST(RemoteResultsPerfTest, Build250RowsMedianUnder50ms) {
  const QVariantList reply = sources_wire::searchResultArguments(rankedResult(250));
  RemoteResultsModel model;
  const auto roles = model.roleNames().keys();
  std::vector<qint64> samples;
  for (int run = 0; run < 5; ++run) {
    QElapsedTimer timer;
    timer.start();
    auto decoded = sources_wire::searchResultFromArguments(reply);
    ASSERT_TRUE(decoded.has_value());
    model.setResult(std::move(*decoded), QStringLiteral("AUR"));
    int touched = 0;
    for (int row = 0; row < model.rowCount(); ++row) {
      for (const int role : roles) {
        touched += model.data(model.index(row), role).isValid() ? 1 : 0;
      }
    }
    samples.push_back(timer.nsecsElapsed());
    ASSERT_EQ(touched, 250 * static_cast<int>(roles.size()));
  }
  std::ranges::sort(samples);
  EXPECT_LT(samples[2], qint64{50'000'000}) << "median ns " << samples[2];
}

}  // namespace
