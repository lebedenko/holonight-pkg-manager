// deterministic-advisor T-035: the read-only systemd port on a private bus, and the GUI's work runner.
#include "DBusSystemdPort.h"
#include "QtConcurrentWorkRunner.h"
#include "helper_bus_fixture.h"

#include <QDBusArgument>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusVirtualObject>
#include <QDir>
#include <QFile>
#include <QLocale>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QThread>

#include <atomic>
#include <gtest/gtest.h>
#include <thread>
#include <unistd.h>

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
  QString unit = QStringLiteral("wireplumber.service");
  QStringList aliases;
  std::function<void()> on_properties;
  bool suppress_pid_reply = false;
  QList<uint> pids;

  [[nodiscard]] QString introspect(const QString& /*path*/) const override { return {}; }
  bool handleMessage(const QDBusMessage& message, const QDBusConnection& connection) override {
    if (message.member() == QLatin1String("GetUnitByPID")) {
      pids.push_back(message.arguments().front().toUInt());
      if (!suppress_pid_reply) {
        connection.send(message.createReply(QVariant::fromValue(QDBusObjectPath("/org/freedesktop/systemd1/unit/x"))));
      }
      return true;
    }
    if (message.member() == QLatin1String("GetAll")) {
      if (on_properties) {
        on_properties();
      }
      const QVariantMap properties{{QStringLiteral("Id"), unit}, {QStringLiteral("Names"), aliases}};
      connection.send(message.createReply(QVariant::fromValue(properties)));
      return true;
    }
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
                                                           QDBusConnection::SubPath));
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
    std::atomic<bool> complete = false;
    std::thread worker([&] {
      result.emplace(call());
      complete.store(true);
    });
    EXPECT_TRUE(QTest::qWaitFor([&complete] { return complete.load(); }, 5000));
    worker.join();
    return std::move(*result);
  }

  static void writeFixture(const QString& path, const QByteArray& content) {
    QFile file(path);
    ASSERT_TRUE(file.open(QIODevice::WriteOnly));
    ASSERT_EQ(file.write(content), content.size());
  }

  static void setProcess(const QTemporaryDir& root, int ticks) {
    ASSERT_TRUE(QDir(root.path()).mkpath(QStringLiteral("42")));
    writeFixture(root.filePath(QStringLiteral("42/status")),
                 "Name:\twireplumber\nUid:\t" + QByteArray::number(getuid()) + "\n");
    writeFixture(root.filePath(QStringLiteral("42/stat")),
                 "42 (process name) S" + QByteArray(" 0").repeated(18) + " " + QByteArray::number(ticks));
  }

  auto resolve(const QTemporaryDir& root, const QStringList& dirs = {}) {
    auto adapter = port();
    return onWorker([&] {
      holonight_packages_advisor::AdvisorReport report;
      report.affected_processes.push_back(
          {.pid = 42, .start_ticks = 123, .name = "wireplumber", .file = "/usr/lib/libpipewire.so"});
      adapter.resolvePostTargets(report, root.path().toStdString(), getuid(), {}, dirs);
      return report;
    });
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

TEST_F(DBusSystemdPortTest, ResolvesWirePlumberThroughTheUserManager) {
  startManager();
  QTemporaryDir root;
  setProcess(root, 123);
  const auto report = resolve(root);
  ASSERT_EQ(report.restart_services.size(), 1U);
  EXPECT_EQ(report.restart_services[0].scope, holonight_packages_advisor::Scope::User);
  EXPECT_EQ(report.restart_services[0].unit, "wireplumber.service");
  EXPECT_TRUE(report.affected_processes[0].resolved);
  EXPECT_EQ(manager_.pids, QList<uint>{42});
}

TEST_F(DBusSystemdPortTest, LeavesExitedOrReusedProcessesAsEvidence) {
  startManager();
  QTemporaryDir root;
  EXPECT_FALSE(resolve(root).affected_processes[0].resolved);
  setProcess(root, 456);
  EXPECT_FALSE(resolve(root).affected_processes[0].resolved);
  EXPECT_TRUE(manager_.pids.empty());

  setProcess(root, 123);
  manager_.on_properties = [&] { setProcess(root, 456); };
  const auto report = resolve(root);
  EXPECT_FALSE(report.affected_processes[0].resolved);
  EXPECT_TRUE(report.restart_services.empty());
}

TEST_F(DBusSystemdPortTest, LeavesEvidenceWhenManagersAreMissingOrLookupTimesOut) {
  QTemporaryDir root;
  setProcess(root, 123);
  EXPECT_FALSE(resolve(root).affected_processes[0].resolved);
  DBusSystemdPort no_bus([](SystemdScope, const QString& name) {
    return QDBusConnection::connectToBus(QStringLiteral("unix:path=/nonexistent/holonight-test-bus"), name);
  });
  holonight_packages_advisor::AdvisorReport report;
  report.affected_processes.push_back(
      {.pid = 42, .start_ticks = 123, .name = "wireplumber", .file = "/usr/lib/libpipewire.so"});
  no_bus.resolvePostTargets(report, root.path().toStdString(), getuid(), {}, {});
  EXPECT_FALSE(report.affected_processes[0].resolved);

  startManager();
  manager_.suppress_pid_reply = true;
  EXPECT_FALSE(resolve(root).affected_processes[0].resolved);
  EXPECT_EQ(manager_.pids, QList<uint>{42});
}

TEST_F(DBusSystemdPortTest, DesktopAliasesNeedOneLaunchableIdentity) {
  startManager();
  QTemporaryDir root;
  setProcess(root, 123);
  manager_.unit = QStringLiteral("canonical.scope");
  manager_.aliases = {QStringLiteral("app-KDE-org.example.Reader-123.scope")};
  const auto entry = QByteArray("[Desktop Entry]\nType=Application\nName=Reader\nExec=reader\n");
  writeFixture(root.filePath(QStringLiteral("org.example.Reader.desktop")), entry);
  const auto alias = root.filePath(QStringLiteral("KDE-org.example.Reader.desktop"));
  writeFixture(alias, entry + "Hidden=true\n");
  const auto confirmed = resolve(root, {root.path()});
  ASSERT_EQ(confirmed.reopen_apps.size(), 1U);
  EXPECT_EQ(confirmed.reopen_apps[0].id, "org.example.Reader.desktop");
  EXPECT_EQ(confirmed.reopen_apps[0].name, "Reader");
  EXPECT_TRUE(confirmed.affected_processes[0].resolved);

  QTemporaryDir higher;
  writeFixture(higher.filePath(QStringLiteral("org.example.Reader.desktop")), entry + "Hidden=true\n");
  EXPECT_TRUE(resolve(root, {higher.path(), root.path()}).reopen_apps.empty());

  writeFixture(alias, entry);
  const auto ambiguous = resolve(root, {root.path()});
  EXPECT_TRUE(ambiguous.reopen_apps.empty());
  EXPECT_FALSE(ambiguous.affected_processes[0].resolved);
  EXPECT_TRUE(ambiguous.restart_services.empty());
}

TEST_F(DBusSystemdPortTest, DesktopNameUsesMessageLocaleWithCountryAndModifierFallbacks) {
  startManager();
  QTemporaryDir root;
  setProcess(root, 123);
  manager_.unit = QStringLiteral("app-org.example.Reader.service");

  const auto previous_all = qgetenv("LC_ALL");
  const auto previous_messages = qgetenv("LC_MESSAGES");
  const auto restore = qScopeGuard([&] {
    previous_all.isNull() ? qunsetenv("LC_ALL") : qputenv("LC_ALL", previous_all);
    previous_messages.isNull() ? qunsetenv("LC_MESSAGES") : qputenv("LC_MESSAGES", previous_messages);
  });
  const QLocale previous_locale;
  const auto restore_format = qScopeGuard([&] { QLocale::setDefault(previous_locale); });
  QLocale::setDefault(QLocale(QStringLiteral("de_DE")));
  qunsetenv("LC_ALL");
  qputenv("LC_MESSAGES", "sr_RS.UTF-8@latin");
  const auto file = root.filePath(QStringLiteral("org.example.Reader.desktop"));
  const QByteArray base = "[Desktop Entry]\nType=Application\nName=Reader\nName[de_DE]=Leser\nExec=reader\n";
  QByteArray names;
  for (const auto& [field, expected] : {std::pair{"Name[sr]=Language\n", "Language"},
                                        {"Name[sr@latin]=Modifier\n", "Modifier"},
                                        {"Name[sr_RS]=Country\n", "Country"},
                                        {"Name[sr_RS@latin]=Exact\n", "Exact"}}) {
    names += field;
    writeFixture(file, base + names);
    const auto result = resolve(root, {root.path()});
    ASSERT_EQ(result.reopen_apps.size(), 1U);
    EXPECT_EQ(result.reopen_apps.front().name, expected);
  }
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
