#include "DBusUserUnitManager.h"

#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusVariant>
#include <QString>
#include <QVariant>

#include <csignal>
#include <thread>
#include <utility>

namespace {

const QString kService = QStringLiteral("org.freedesktop.systemd1");
const QString kPath = QStringLiteral("/org/freedesktop/systemd1");
const QString kManager = QStringLiteral("org.freedesktop.systemd1.Manager");
constexpr int kCallTimeoutMs = 10'000;

QString serviceName(std::string_view unit) {
  return QString::fromUtf8(unit.data(), static_cast<qsizetype>(unit.size())) + QStringLiteral(".service");
}

}  // namespace

DBusUserUnitManager::DBusUserUnitManager(QDBusConnection connection)
    : DBusUserUnitManager(std::move(connection), Timeouts{}) {}

DBusUserUnitManager::DBusUserUnitManager(QDBusConnection connection, Timeouts timeouts)
    : connection_(std::move(connection)), timeouts_(timeouts) {}

std::optional<bool> DBusUserUnitManager::active(std::string_view unit) const {
  QDBusMessage getUnit = QDBusMessage::createMethodCall(kService, kPath, kManager, QStringLiteral("GetUnit"));
  getUnit << serviceName(unit);
  const QDBusMessage reply = connection_.call(getUnit, QDBus::Block, kCallTimeoutMs);
  if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().size() != 1) {
    return reply.errorName() == u"org.freedesktop.systemd1.NoSuchUnit" ? std::optional{false} : std::nullopt;
  }
  const auto path = reply.arguments().front().value<QDBusObjectPath>();
  QDBusMessage get = QDBusMessage::createMethodCall(
      kService, path.path(), QStringLiteral("org.freedesktop.DBus.Properties"), QStringLiteral("Get"));
  get << QStringLiteral("org.freedesktop.systemd1.Unit") << QStringLiteral("ActiveState");
  const QDBusMessage state = connection_.call(get, QDBus::Block, kCallTimeoutMs);
  if (state.type() != QDBusMessage::ReplyMessage || state.arguments().size() != 1) {
    return std::nullopt;
  }
  const QString active = state.arguments().front().value<QDBusVariant>().variant().toString();
  if (active.isEmpty()) {
    return std::nullopt;
  }
  return active != u"inactive" && active != u"failed";
}

bool DBusUserUnitManager::exists(std::string_view unit) const { return active(unit).value_or(true); }

bool DBusUserUnitManager::waitGone(std::string_view unit, std::chrono::milliseconds limit) const {
  const auto deadline = std::chrono::steady_clock::now() + limit;
  while (exists(unit)) {
    if (std::chrono::steady_clock::now() >= deadline) {
      return false;
    }
    std::this_thread::sleep_for(timeouts_.poll);
  }
  return true;
}

bool DBusUserUnitManager::stop(std::string_view unit) {
  const auto status = active(unit);
  if (!status || !*status) {
    return status.has_value();
  }
  QDBusMessage stopUnit = QDBusMessage::createMethodCall(kService, kPath, kManager, QStringLiteral("StopUnit"));
  stopUnit << serviceName(unit) << QStringLiteral("replace");
  (void)connection_.call(stopUnit, QDBus::Block, kCallTimeoutMs);
  if (waitGone(unit, timeouts_.stop)) {
    return true;
  }
  QDBusMessage kill = QDBusMessage::createMethodCall(kService, kPath, kManager, QStringLiteral("KillUnit"));
  kill << serviceName(unit) << QStringLiteral("all") << SIGKILL;
  (void)connection_.call(kill, QDBus::Block, kCallTimeoutMs);
  return waitGone(unit, timeouts_.kill);
}
