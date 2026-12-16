// external-sources-aur T-032 (REQ-F-010, REQ-F-012, REQ-F-017, REQ-C-005): the informational groups of the Updates
// page, read from holonight-packaged's ExternalUpdates on a private bus.
#include "ExternalUpdatesModel.h"
#include "SourceListModel.h"
#include "UpdateStatusClient.h"
#include "fake_package_list_refresh.h"
#include "fake_sources_client.h"
#include "fake_transaction_service.h"
#include "holonight_packages_application/transaction_flow.h"
#include "packaged_sources_rig.h"

#include <QDBusVirtualObject>

#include <memory>

namespace {

using holonight_packages_domain::AurClassification;
using holonight_packages_domain::AurEntry;
using holonight_packages_domain::AurStatus;
using holonight_packages_domain::PlanAction;
using holonight_packages_testing::FakeSourcesClient;
using holonight_packages_testing::kRigPath;
using holonight_packages_testing::kRigService;
using holonight_packages_testing::kRigWaitMs;
using holonight_packages_testing::listSourcesFixture;

AurEntry aurEntry(const std::string& name, AurClassification classification, std::string error = {}) {
  return {
      .name = name,
      .classification = classification,
      .installed_version = "1.0-1",
      .aur_version = classification == AurClassification::InstalledNewer ? "0.9-1" : "2.0-1",
      .package_base = {},
      .maintainer = "someone",
      .out_of_date = {},
      .last_lookup_at = 1'764'400'000,
      .last_error = std::move(error),
  };
}

class ExternalUpdatesModelTest : public holonight_packages_testing::PackagedSourcesRig {
 protected:
  void SetUp() override {
    PackagedSourcesRig::SetUp();
    sources_client_.setDescriptors(listSourcesFixture());
  }
  void TearDown() override {
    model_.reset();
    status_.reset();
    PackagedSourcesRig::TearDown();
  }

  // The GUI side: UpdateStatusClient on the rig's client connection and the model over it.
  void connectGui() {
    status_ = std::make_unique<UpdateStatusClient>(client_);
    model_ = std::make_unique<ExternalUpdatesModel>(status_.get(), &sources_);
    ASSERT_TRUE(QTest::qWaitFor([&] { return status_->available(); }, kRigWaitMs));
  }

  FakeSourcesClient sources_client_;
  SourceListModel sources_{&sources_client_};
  std::unique_ptr<UpdateStatusClient> status_;
  std::unique_ptr<ExternalUpdatesModel> model_;
};

TEST_F(ExternalUpdatesModelTest, TheUpgradeRequestCarriesNoExternalNames) {
  build({.with_aur = false});
  connectGui();
  service_->setExternalUpdates({{QStringLiteral("aur"), 2U}});
  model_->setStatus(AurStatus{
      .link_templates = {},
      .entries =
          {
              aurEntry("one", AurClassification::AurUpdate),
              aurEntry("two", AurClassification::AurUpdate, "HTTP 503"),
          },
  });
  ASSERT_TRUE(QTest::qWaitFor([&] { return model_->count() == 1; }, kRigWaitMs));

  const QModelIndex group = model_->index(0);
  EXPECT_EQ(model_->data(group, ExternalUpdatesModel::LabelRole).toString(), QStringLiteral("AUR"));
  EXPECT_EQ(model_->data(group, ExternalUpdatesModel::CountRole).toUInt(), 2U);
  EXPECT_EQ(model_->data(group, ExternalUpdatesModel::NoteRole).toString(),
            QString::fromStdString(listSourcesFixture().back().updates_note));
  EXPECT_EQ(model_->data(group, ExternalUpdatesModel::ItemsRole).toList().size(), 2);
  EXPECT_TRUE(model_->data(group, ExternalUpdatesModel::StaleRole).toBool());
  EXPECT_EQ(model_->data(group, ExternalUpdatesModel::StaleTextRole).toString(),
            QStringLiteral("Some AUR data may be out of date: HTTP 503"));
  EXPECT_EQ(status_->count(), 7);  // the repository count is untouched by the AUR updates
  // aur-build-workflow: the action role exists, and is empty for a source that cannot install (the fixture's AUR).
  EXPECT_TRUE(model_->roleNames().values().contains(QByteArrayLiteral("action")));
  EXPECT_TRUE(model_->data(group, ExternalUpdatesModel::ActionRole).toString().isEmpty());

  holonight_packages_testing::FakeTransactionService transactions;
  holonight_packages_testing::FakePackageListRefresh refresh;
  holonight_packages_application::TransactionFlow flow(transactions, refresh);
  ASSERT_TRUE(flow.requestUpgrade());
  ASSERT_EQ(transactions.calls().size(), 1U);
  EXPECT_EQ(transactions.calls().front().request.action, PlanAction::Upgrade);
  EXPECT_TRUE(transactions.calls().front().request.names.empty());
}

TEST_F(ExternalUpdatesModelTest, InstalledNewerOffersNoItem) {
  build({.with_aur = false});
  connectGui();
  service_->setExternalUpdates({{QStringLiteral("aur"), 1U}});
  model_->setStatus(AurStatus{
      .link_templates = {},
      .entries =
          {
              aurEntry("newer", AurClassification::InstalledNewer),
              aurEntry("dev-git", AurClassification::Development),
              aurEntry("gone", AurClassification::NotFound),
              aurEntry("update", AurClassification::AurUpdate),
          },
  });
  ASSERT_TRUE(QTest::qWaitFor([&] { return model_->count() == 1; }, kRigWaitMs));

  const QVariantList items = model_->data(model_->index(0), ExternalUpdatesModel::ItemsRole).toList();
  ASSERT_EQ(items.size(), 1);
  const QVariantMap item = items.front().toMap();
  EXPECT_EQ(item.value(QStringLiteral("name")).toString(), QStringLiteral("update"));
  EXPECT_EQ(item.value(QStringLiteral("installedVersion")).toString(), QStringLiteral("1.0-1"));
  EXPECT_EQ(item.value(QStringLiteral("newVersion")).toString(), QStringLiteral("2.0-1"));

  service_->setExternalUpdates({{QStringLiteral("aur"), 0U}});  // a zero count has no group
  ASSERT_TRUE(QTest::qWaitFor([&] { return model_->count() == 0; }, kRigWaitMs));
}

// aur-build-workflow T-047 (REQ-F-052, REQ-F-060): with an AUR source that can install, only an AurUpdate item has
// the update action; InstalledNewer, Development and UpToDate have neither an item nor an action, and the repository
// count stays the repository count.
TEST_F(ExternalUpdatesModelTest, InstalledNewerAndAnUpdateActionAreAbsent) {
  auto descriptors = listSourcesFixture();
  descriptors.back().can_install = true;
  sources_client_.setDescriptors(descriptors);
  build({.with_aur = false});
  connectGui();
  service_->setExternalUpdates({{QStringLiteral("aur"), 1U}});
  model_->setStatus(AurStatus{
      .link_templates = {},
      .entries =
          {
              aurEntry("newer", AurClassification::InstalledNewer),
              aurEntry("dev-git", AurClassification::Development),
              aurEntry("same", AurClassification::UpToDate),
              aurEntry("update", AurClassification::AurUpdate),
          },
  });
  ASSERT_TRUE(QTest::qWaitFor([&] { return model_->count() == 1; }, kRigWaitMs));
  EXPECT_EQ(model_->data(model_->index(0), ExternalUpdatesModel::ActionRole).toString(), QStringLiteral("update"));
  const QVariantList items = model_->data(model_->index(0), ExternalUpdatesModel::ItemsRole).toList();
  ASSERT_EQ(items.size(), 1);
  EXPECT_EQ(items.front().toMap().value(QStringLiteral("name")).toString(), QStringLiteral("update"));
  EXPECT_EQ(items.front().toMap().value(QStringLiteral("action")).toString(), QStringLiteral("update"));
  EXPECT_EQ(status_->count(), 7);

  descriptors.back().can_install = false;  // AUR support switched off: no action
  sources_client_.setDescriptors(descriptors);
  ASSERT_TRUE(QTest::qWaitFor(
      [&] { return model_->data(model_->index(0), ExternalUpdatesModel::ActionRole).toString().isEmpty(); },
      kRigWaitMs));
  const QVariantList after = model_->data(model_->index(0), ExternalUpdatesModel::ItemsRole).toList();
  ASSERT_EQ(after.size(), 1);
  EXPECT_TRUE(after.front().toMap().value(QStringLiteral("action")).toString().isEmpty());
}

// A service from before the external sources: Count and State only, no ExternalUpdates property.
// aur-bulk-update T-041 (REQ-F-001): two AUR updates show the bulk action on the AUR group; zero updates show none
// (the group stays for its count, without items).
TEST_F(ExternalUpdatesModelTest, TheBulkActionShowsForTwoAurUpdatesAndNotForZero) {
  auto descriptors = listSourcesFixture();
  descriptors.back().can_install = true;
  sources_client_.setDescriptors(descriptors);
  build({.with_aur = false});
  connectGui();
  service_->setExternalUpdates({{QStringLiteral("aur"), 2U}});
  model_->setStatus(AurStatus{
      .link_templates = {},
      .entries = {aurEntry("one", AurClassification::AurUpdate), aurEntry("two", AurClassification::AurUpdate)},
  });
  ASSERT_TRUE(QTest::qWaitFor([&] { return model_->count() == 1; }, kRigWaitMs));
  EXPECT_EQ(model_->data(model_->index(0), ExternalUpdatesModel::BulkActionRole).toString(),
            QStringLiteral("updateAll"));
  EXPECT_EQ(model_->roleNames().value(ExternalUpdatesModel::BulkActionRole), QByteArray("bulkAction"));

  model_->setStatus(AurStatus{
      .link_templates = {},
      .entries = {aurEntry("one", AurClassification::UpToDate), aurEntry("dev-git", AurClassification::Development)},
  });
  ASSERT_EQ(model_->count(), 1);
  EXPECT_TRUE(model_->data(model_->index(0), ExternalUpdatesModel::BulkActionRole).toString().isEmpty());
}

class OlderStatusService : public QDBusVirtualObject {
 public:
  [[nodiscard]] QString introspect(const QString& /*path*/) const override { return {}; }

  bool handleMessage(const QDBusMessage& message, const QDBusConnection& connection) override {
    if (message.member() != QLatin1String("GetAll")) {
      return false;
    }
    return connection.send(message.createReply(QVariantMap{
        {QStringLiteral("Count"), 3},
        {QStringLiteral("State"), QStringLiteral("ready")},
    }));
  }
};

TEST_F(ExternalUpdatesModelTest, AnOlderServiceHasNoExternalValueAndNoGroup) {
  OlderStatusService older;
  ASSERT_TRUE(service_connection_.registerVirtualObject(kRigPath, &older));
  ASSERT_TRUE(service_connection_.registerService(kRigService));
  connectGui();
  model_->setStatus(AurStatus{
      .link_templates = {},
      .entries = {aurEntry("update", AurClassification::AurUpdate)},
  });
  ASSERT_TRUE(QTest::qWaitFor([&] { return status_->count() == 3; }, kRigWaitMs));

  EXPECT_TRUE(status_->externalUpdates().isEmpty());
  EXPECT_EQ(model_->count(), 0);
  service_connection_.unregisterObject(kRigPath);
}

}  // namespace
