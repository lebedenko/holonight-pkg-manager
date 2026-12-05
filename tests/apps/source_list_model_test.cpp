// external-sources-aur T-029 (REQ-F-034, REQ-C-005): the Explore source selector model.
#include "SourceListModel.h"
#include "fake_sources_client.h"

#include <QSignalSpy>

#include <algorithm>
#include <gtest/gtest.h>

namespace {

using holonight_packages_testing::FakeSourcesClient;
using holonight_packages_testing::listSourcesFixture;

QString idAt(const SourceListModel& model, int row) {
  return model.data(model.index(row), SourceListModel::SourceIdRole).toString();
}

TEST(SourceListModelTest, WithoutAServiceRepositoriesIsTheOnlyRow) {
  const SourceListModel without_client(nullptr);
  FakeSourcesClient client;
  const SourceListModel with_empty_client(&client);

  for (const SourceListModel* model : {&without_client, &with_empty_client}) {
    ASSERT_EQ(model->count(), 1);
    EXPECT_EQ(idAt(*model, 0), QStringLiteral("repositories"));
    EXPECT_EQ(model->data(model->index(0), SourceListModel::LabelRole).toString(), QStringLiteral("Repositories"));
    EXPECT_FALSE(model->data(model->index(0), SourceListModel::RemoteRole).toBool());
    EXPECT_TRUE(model->data(model->index(0), SourceListModel::AvailableRole).toBool());
  }
}

TEST(SourceListModelTest, RepositoriesComesFirstWhateverTheServiceOrder) {
  FakeSourcesClient client;
  const SourceListModel model(&client);
  auto reversed = listSourcesFixture();
  std::ranges::reverse(reversed);

  client.setDescriptors(reversed);

  ASSERT_EQ(model.count(), 2);
  EXPECT_EQ(idAt(model, 0), QStringLiteral("repositories"));
  EXPECT_EQ(idAt(model, 1), QStringLiteral("aur"));
}

TEST(SourceListModelTest, AListWithoutRepositoriesGetsTheSynthesisedEntryFirst) {
  FakeSourcesClient client;
  const SourceListModel model(&client);

  client.setDescriptors({listSourcesFixture().back()});

  ASSERT_EQ(model.count(), 2);
  EXPECT_EQ(idAt(model, 0), QStringLiteral("repositories"));
  EXPECT_EQ(idAt(model, 1), QStringLiteral("aur"));
}

TEST(SourceListModelTest, RolesCarryTheDescriptorFields) {
  FakeSourcesClient client;
  const SourceListModel model(&client);
  auto descriptors = listSourcesFixture();
  descriptors.back().available = false;
  descriptors.back().unavailable_reason = "AUR is disabled";
  client.setDescriptors(descriptors);

  const QModelIndex aur = model.index(1);
  EXPECT_EQ(model.data(aur, SourceListModel::LabelRole).toString(), QStringLiteral("AUR"));
  EXPECT_FALSE(model.data(aur, SourceListModel::AvailableRole).toBool());
  EXPECT_EQ(model.data(aur, SourceListModel::UnavailableReasonRole).toString(), QStringLiteral("AUR is disabled"));
  EXPECT_EQ(model.data(aur, SourceListModel::TrustRole).toString(), QStringLiteral("community"));
  EXPECT_TRUE(model.data(aur, SourceListModel::RemoteRole).toBool());
  EXPECT_TRUE(model.data(aur, SourceListModel::HasDetailsRole).toBool());
  EXPECT_FALSE(model.data(aur, SourceListModel::CanInstallRole).toBool());
  EXPECT_FALSE(model.data(aur, SourceListModel::TrustNoticeRole).toString().isEmpty());
  EXPECT_FALSE(model.data(aur, SourceListModel::UpdatesNoteRole).toString().isEmpty());
  EXPECT_FALSE(model.data(aur, SourceListModel::InstallNoteRole).toString().isEmpty());
  EXPECT_EQ(model.roleNames().value(SourceListModel::SourceIdRole), QByteArrayLiteral("sourceId"));
}

TEST(SourceListModelTest, AChangedListResetsTheRowsAndAnEmptyOneFallsBackToRepositories) {
  FakeSourcesClient client;
  const SourceListModel model(&client);
  QSignalSpy count_changed(&model, &SourceListModel::countChanged);
  QSignalSpy sources_changed(&model, &SourceListModel::sourcesChanged);

  client.setDescriptors(listSourcesFixture());
  client.setDescriptors({});

  EXPECT_EQ(count_changed.count(), 2);
  EXPECT_EQ(sources_changed.count(), 2);
  ASSERT_EQ(model.count(), 1);
  EXPECT_FALSE(model.find("aur").has_value());
  EXPECT_TRUE(model.find("repositories").has_value());
}

}  // namespace
