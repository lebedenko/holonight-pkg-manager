// external-sources-aur T-028 (REQ-F-001, REQ-F-053, REQ-C-005): DBusSourcesClient against holonight-packaged's real
// Sources interface on a private bus.
#include "DBusOwnerTracker.h"
#include "DBusSourcesClient.h"
#include "SourceListModel.h"
#include "packaged_sources_rig.h"

#include <QSignalSpy>

#include <memory>
#include <utility>
#include <vector>

namespace {

using holonight_packages_domain::ExternalRecord;
using holonight_packages_domain::ExternalSearchResult;
using holonight_packages_domain::SourceDescriptor;
using holonight_packages_domain::SourceTrust;
using holonight_packages_testing::FakeRemoteSource;
using holonight_packages_testing::kRigService;
using holonight_packages_testing::kRigWaitMs;

struct SentCall {
  QString member;
  bool auto_start = false;
};

SourceDescriptor fakeDescriptor() {
  return {
      .id = "fake",
      .label = "Fake",
      .available = true,
      .unavailable_reason = {},
      .trust = SourceTrust::Community,
      .remote = true,
      .has_details = false,
      .can_install = false,
      .trust_notice = {},
      .updates_note = {},
      .install_note = {},
  };
}

class DBusSourcesClientTest : public holonight_packages_testing::PackagedSourcesRig {
 protected:
  // A client on the rig's client connection whose every message is recorded before it is sent.
  std::unique_ptr<DBusSourcesClient> makeClient() {
    auto tracker = std::make_shared<DBusOwnerTracker>(client_, kRigService);
    return std::make_unique<DBusSourcesClient>(std::move(tracker), [this](const QDBusMessage& message) {
      sent_.push_back({.member = message.member(), .auto_start = message.autoStartService()});
      return client_.asyncCall(message, 5000);
    });
  }

  std::vector<SentCall> sent_;
};

TEST_F(DBusSourcesClientTest, OpeningExploreActivatesOnceAndOtherCallsDoNot) {
  auto client = makeClient();
  ASSERT_TRUE(sent_.empty());  // no owner: nothing is sent before Explore opens

  client->activate();
  client->activate();

  ASSERT_EQ(sent_.size(), 1U);
  EXPECT_EQ(sent_.front().member, QStringLiteral("ListSources"));
  EXPECT_TRUE(sent_.front().auto_start);

  auto fake = std::make_shared<FakeRemoteSource>(fakeDescriptor());
  fake->answerSearches(ExternalSearchResult{.records = {ExternalRecord{.name = "one", .id = "one"}}, .dropped = 0});
  build({.with_aur = false, .fake = fake});
  ASSERT_TRUE(QTest::qWaitFor([&] { return client->descriptors().size() == 3; }, kRigWaitMs));

  client->activate();  // an owner exists now: no second activation
  QSignalSpy finished(client.get(), &SourcesClient::searchFinished);
  const quint64 token = client->search(QStringLiteral("fake"), QStringLiteral("one"));
  ASSERT_TRUE(QTest::qWaitFor([&] { return finished.count() == 1; }, kRigWaitMs));
  EXPECT_EQ(finished.front().front().value<quint64>(), token);

  std::vector<QString> later;
  for (std::size_t index = 1; index < sent_.size(); ++index) {
    EXPECT_FALSE(sent_[index].auto_start) << sent_[index].member.toStdString();
    later.push_back(sent_[index].member);
  }
  EXPECT_EQ(later,
            (std::vector<QString>{QStringLiteral("GetAll"), QStringLiteral("ListSources"), QStringLiteral("Search")}));
  ASSERT_EQ(fake->searches().size(), 1U);
}

TEST_F(DBusSourcesClientTest, AnAbsentInterfaceDegradesSilentlyToRepositories) {
  build({.with_aur = false, .with_sources_interface = false});
  auto client = makeClient();
  QSignalSpy changed(client.get(), &SourcesClient::descriptorsChanged);
  const SourceListModel sources(client.get());

  ASSERT_TRUE(QTest::qWaitFor([&] { return !sent_.empty(); }, kRigWaitMs));
  QTest::qWait(300);  // the GetAll reply (an error) has arrived

  ASSERT_EQ(sent_.size(), 1U);  // GetAll only: without a version-1 interface ListSources is never called
  EXPECT_EQ(sent_.front().member, QStringLiteral("GetAll"));
  EXPECT_TRUE(client->descriptors().empty());
  EXPECT_EQ(changed.count(), 0);
  ASSERT_EQ(sources.count(), 1);
  EXPECT_EQ(sources.data(sources.index(0), SourceListModel::SourceIdRole).toString(), QStringLiteral("repositories"));
}

}  // namespace
