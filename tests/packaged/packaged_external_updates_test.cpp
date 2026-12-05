// external-sources-aur REQ-F-010, REQ-F-011 (DESIGN 5.1, 5.6, F-3): the ExternalUpdates property of
// org.holonight.Packages1.Updates, beside an untouched Count.
#include "packaged_sources_rig.h"

#include <QDBusArgument>
#include <QDBusMessage>
#include <QFile>
#include <QMap>

namespace holonight_packages_testing {
namespace {

using holonight_aur_testing::aurRecord;
using holonight_aur_testing::multiinfoOf;
using holonight_news_testing::ok;
using holonight_packages_application::CheckOrigin;

class StatusChangedCounter : public QObject {
  Q_OBJECT

 public:
  int count = 0;

 public slots:
  void onStatusChanged() { ++count; }
};

class PackagedExternalUpdatesTest : public PackagedSourcesRig {
 protected:
  QMap<QString, uint> externalUpdates() {
    const QVariant value = property(kRigUpdates, QStringLiteral("ExternalUpdates"));
    if (value.metaType() == QMetaType::fromType<QDBusArgument>()) {
      return qdbus_cast<QMap<QString, uint>>(value.value<QDBusArgument>());
    }
    return value.value<QMap<QString, uint>>();
  }

  void runCheck() {
    checker_->enqueue(rigSnapshot(2));
    check_->requestCheck(CheckOrigin::Automatic);
    finishCheck();
    ASSERT_TRUE(QTest::qWaitFor([&] { return lookups_ == 1; }, kRigWaitMs));
  }
};

TEST_F(PackagedExternalUpdatesTest, CountIgnoresAnAurUpdate) {
  foreign_->set({{.name = "yay", .version = "12.0-1"}});
  server_.script({ok(multiinfoOf({aurRecord("yay", "12.1-1")}))});
  build();
  runCheck();
  ASSERT_TRUE(QTest::qWaitFor([&] { return externalUpdates().value(QStringLiteral("aur")) == 1U; }, kRigWaitMs));
  ASSERT_TRUE(QTest::qWaitFor([&] { return monitor_->status().updateCount == 2; }, kRigWaitMs));
  EXPECT_EQ(property(kRigUpdates, QStringLiteral("Count")).toUInt(), 2U);
}

TEST_F(PackagedExternalUpdatesTest, OneAurUpdateReadsAsAurOneAndEmitsStatusChangedOnce) {
  foreign_->set({{.name = "yay", .version = "12.0-1"}});
  server_.script({ok(multiinfoOf({aurRecord("yay", "12.1-1")}))});
  build();
  StatusChangedCounter counter;
  ASSERT_TRUE(client_.connect(kRigService, kRigPath, kRigCheck, QStringLiteral("StatusChanged"), &counter,
                              SLOT(onStatusChanged())));

  runCheck();
  // One StatusChanged for the completed check, one for the ExternalUpdates change.
  ASSERT_TRUE(QTest::qWaitFor([&] { return counter.count == 2; }, kRigWaitMs)) << counter.count;
  EXPECT_EQ(externalUpdates(), (QMap<QString, uint>{{QStringLiteral("aur"), 1U}}));

  aur_->publishStored();  // the same counts again: no change, no signal
  QTest::qWait(300);
  EXPECT_EQ(counter.count, 2);
}

TEST_F(PackagedExternalUpdatesTest, NoAurUpdateReadsAnEmptyMap) {
  foreign_->set({{.name = "yay", .version = "12.0-1"}});
  server_.script({ok(multiinfoOf({aurRecord("yay", "12.0-1")}))});
  build();
  EXPECT_TRUE(externalUpdates().isEmpty());
  runCheck();
  EXPECT_TRUE(externalUpdates().isEmpty());
}

// REQ-F-054 end to end: a local evaluation after an AUR package was upgraded by hand clears ExternalUpdates over
// D-Bus, with no AUR request, although the repository status is unchanged.
TEST_F(PackagedExternalUpdatesTest, ALocalUpgradeClearsExternalUpdatesWithoutARequest) {
  foreign_->set({{.name = "yay", .version = "12.0-1"}});
  server_.script({ok(multiinfoOf({aurRecord("yay", "12.1-1")}))});
  build();
  runCheck();
  ASSERT_TRUE(QTest::qWaitFor([&] { return externalUpdates().value(QStringLiteral("aur")) == 1U; }, kRigWaitMs));
  const auto requests = server_.requests().size();

  foreign_->set({{.name = "yay", .version = "12.1-1"}});
  source_->enqueue(rigSnapshot(2));
  monitor_->refresh();

  ASSERT_TRUE(QTest::qWaitFor([&] { return externalUpdates().isEmpty(); }, kRigWaitMs));
  EXPECT_EQ(server_.requests().size(), requests);
  EXPECT_EQ(lookups_, 1);
}

// REQ-C-004: the Updates and UpdateCheck interfaces have exactly the members of the checked-in XML, which records
// ExternalUpdates as the only addition of this change.
TEST_F(PackagedExternalUpdatesTest, TheUpdatesInterfaceHasExactlyTheRecordedMembers) {
  build();
  QFile contract(QStringLiteral(HOLONIGHT_PACKAGED_DBUS_XML));
  ASSERT_TRUE(contract.open(QIODevice::ReadOnly));
  const QByteArray recorded = contract.readAll();
  const QDBusMessage reply = call(QStringLiteral("org.freedesktop.DBus.Introspectable"), QStringLiteral("Introspect"));
  ASSERT_EQ(reply.type(), QDBusMessage::ReplyMessage);
  const QByteArray live = reply.arguments().first().toString().toUtf8();

  for (const QString& interface_name : {kRigUpdates, kRigCheck}) {
    EXPECT_EQ(typedMembersOf(live, interface_name), typedMembersOf(recorded, interface_name))
        << interface_name.toStdString();
  }
  EXPECT_TRUE(typedMembersOf(live, kRigUpdates).contains(QStringLiteral("property ExternalUpdates a{su} read")));
}

}  // namespace
}  // namespace holonight_packages_testing

#include "packaged_external_updates_test.moc"
