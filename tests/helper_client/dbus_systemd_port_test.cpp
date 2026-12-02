// deterministic-advisor T-035: the read-only systemd port on a private bus, and the GUI's work runner.
#include "DBusSystemdPort.h"
#include "QtConcurrentWorkRunner.h"
#include "helper_bus_fixture.h"

#include <QDBusArgument>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusVirtualObject>
#include <QRegularExpression>
#include <QThread>

#include <gtest/gtest.h>
#include <thread>

namespace {

using holonight_packages_platform::SystemdError;
using holonight_packages_platform::SystemdScope;

struct FakeUnit {  // (ssssssouso)
  QString name;
  QString active_state;
  QString sub_state;
};

QDBusArgument& operator<<(QDBusArgument& argument, const FakeUnit& unit) {
  argument.beginStructure();
  argument << unit.name << QStringLiteral("description") << QStringLiteral("loaded") << unit.active_state
           << unit.sub_state << QString() << QDBusObjectPath("/org/freedesktop/systemd1/unit/x") << 0U << QString()
           << QDBusObjectPath("/");
  argument.endStructure();
  return argument;
}
const QDBusArgument& operator>>(const QDBusArgument& argument, FakeUnit& /*unit*/) { return argument; }

}  // namespace

Q_DECLARE_METATYPE(FakeUnit)

namespace {

// Answers ListUnitsByPatterns like systemd's manager: units whose name matches a pattern, or the failed ones.
class FakeSystemdManager final : public QDBusVirtualObject {
 public:
  QList<FakeUnit> units;
  QList<QVariantList> calls;

  [[nodiscard]] QString introspect(const QString& /*path*/) const override { return {}; }
  bool handleMessage(const QDBusMessage& message, const QDBusConnection& connection) override {
    if (message.member() != QLatin1String("ListUnitsByPatterns")) {
      return false;
    }
    calls.push_back(message.arguments());
    const QStringList states = message.arguments().at(0).toStringList();
    const QStringList patterns = message.arguments().at(1).toStringList();
    QList<FakeUnit> answer;
    for (const auto& unit : units) {
      const bool state_ok = states.isEmpty() || states.contains(unit.active_state);
      const bool name_ok = patterns.isEmpty() || std::ranges::any_of(patterns, [&unit](const QString& pattern) {
                             return QRegularExpression(QRegularExpression::wildcardToRegularExpression(pattern))
                                 .match(unit.name)
                                 .hasMatch();
                           });
      if (state_ok && name_ok) {
        answer.push_back(unit);
      }
    }
    connection.send(message.createReply(QVariant::fromValue(answer)));
    return true;
  }
};

class DBusSystemdPortTest : public holonight_packages_testing::HelperBusFixture {
 public:
  void SetUp() override {
    HelperBusFixture::SetUp();
    qDBusRegisterMetaType<FakeUnit>();
    qDBusRegisterMetaType<QList<FakeUnit>>();
  }
  void startManager() {
    manager_connection_ = std::make_unique<QDBusConnection>(connect(QStringLiteral("systemd")));
    ASSERT_TRUE(manager_connection_->registerVirtualObject(QStringLiteral("/org/freedesktop/systemd1"), &manager_,
                                                           QDBusConnection::SingleNode));
    ASSERT_TRUE(manager_connection_->registerService(QStringLiteral("org.freedesktop.systemd1")));
  }
  DBusSystemdPort port() {
    return DBusSystemdPort([address = bus_.address()](SystemdScope, const QString& name) {
      return QDBusConnection::connectToBus(address, name);
    });
  }

  // The port blocks, so the fake manager answers from this thread while a worker thread calls.
  template <typename Call>
  auto onWorker(Call call) {
    std::optional<decltype(call())> result;
    std::thread worker([&] { result.emplace(call()); });
    EXPECT_TRUE(QTest::qWaitFor([&result] { return result.has_value(); }, 5000));
    worker.join();
    return std::move(*result);
  }

  FakeSystemdManager manager_;
  std::unique_ptr<QDBusConnection> manager_connection_;
};

TEST_F(DBusSystemdPortTest, UnitsAreListedByPatternWithTheirStates) {
  startManager();
  manager_.units = {
      {
          .name = QStringLiteral("sshd.service"),
          .active_state = QStringLiteral("active"),
          .sub_state = QStringLiteral("running"),
      },
      {
          .name = QStringLiteral("other.service"),
          .active_state = QStringLiteral("active"),
          .sub_state = QStringLiteral("running"),
      },
  };
  auto port = this->port();
  const std::vector<std::string> patterns{"sshd.service"};
  const auto units = onWorker([&] { return port.units(SystemdScope::System, patterns); });
  ASSERT_TRUE(units.has_value());
  ASSERT_EQ(units->size(), 1U);
  EXPECT_EQ(units->at(0).name, "sshd.service");
  EXPECT_EQ(units->at(0).active_state, "active");
  EXPECT_EQ(units->at(0).sub_state, "running");
}

TEST_F(DBusSystemdPortTest, FailedUnitsAskForTheFailedState) {
  startManager();
  manager_.units = {
      {
          .name = QStringLiteral("a.service"),
          .active_state = QStringLiteral("failed"),
          .sub_state = QStringLiteral("failed"),
      },
      {
          .name = QStringLiteral("b.service"),
          .active_state = QStringLiteral("active"),
          .sub_state = QStringLiteral("running"),
      },
  };
  auto port = this->port();
  const auto failed = onWorker([&] { return port.failedUnits(SystemdScope::User); });
  ASSERT_TRUE(failed.has_value());
  ASSERT_EQ(failed->size(), 1U);
  EXPECT_EQ(failed->at(0).name, "a.service");
  ASSERT_EQ(manager_.calls.size(), 1);
  EXPECT_EQ(manager_.calls[0].at(0).toStringList(), QStringList{QStringLiteral("failed")});
}

TEST_F(DBusSystemdPortTest, AMissingManagerIsNotRunningAndAMissingBusIsNoBus) {
  auto port = this->port();
  const auto missing = onWorker([&] { return port.failedUnits(SystemdScope::System); });
  ASSERT_FALSE(missing.has_value());
  EXPECT_EQ(missing.error().kind, SystemdError::Kind::NotRunning);
  DBusSystemdPort no_bus([](SystemdScope, const QString& name) {
    return QDBusConnection::connectToBus(QStringLiteral("unix:path=/nonexistent/holonight-test-bus"), name);
  });
  const auto unreachable = no_bus.failedUnits(SystemdScope::System);
  ASSERT_FALSE(unreachable.has_value());
  EXPECT_EQ(unreachable.error().kind, SystemdError::Kind::NoBus);
}

TEST(QtConcurrentWorkRunner, WorkRunsOnAPoolThreadAndDoneOnTheOwnerThread) {
  QtConcurrentWorkRunner runner;
  std::thread::id work_thread;
  QThread* done_thread = nullptr;
  bool finished = false;
  runner.run([&] { work_thread = std::this_thread::get_id(); },
             [&] {
               done_thread = QThread::currentThread();
               finished = true;
             });
  ASSERT_TRUE(QTest::qWaitFor([&finished] { return finished; }, 5000));
  EXPECT_NE(work_thread, std::this_thread::get_id());
  EXPECT_EQ(done_thread, QThread::currentThread());
}

}  // namespace
