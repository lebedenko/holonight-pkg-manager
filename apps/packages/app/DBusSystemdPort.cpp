#include "DBusSystemdPort.h"

#include <QAtomicInteger>
#include <QDBusArgument>
#include <QDBusError>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QList>

namespace {

using holonight_packages_platform::SystemdError;
using holonight_packages_platform::SystemdScope;
using holonight_packages_platform::SystemdUnit;

constexpr auto kSystemdService = "org.freedesktop.systemd1";
constexpr auto kSystemdPath = "/org/freedesktop/systemd1";
constexpr auto kManagerInterface = "org.freedesktop.systemd1.Manager";
constexpr auto kListUnitsByPatterns = "ListUnitsByPatterns";

// One entry of ListUnits*: (ssssssouso). Only the name and the two states are kept.
struct UnitEntry {
  QString name;
  QString description;
  QString load_state;
  QString active_state;
  QString sub_state;
  QString followed;
  QDBusObjectPath path;
  uint job_id = 0;
  QString job_type;
  QDBusObjectPath job_path;
};

const QDBusArgument& operator>>(const QDBusArgument& argument, UnitEntry& entry) {
  argument.beginStructure();
  argument >> entry.name >> entry.description >> entry.load_state >> entry.active_state >> entry.sub_state >>
      entry.followed >> entry.path >> entry.job_id >> entry.job_type >> entry.job_path;
  argument.endStructure();
  return argument;
}

QDBusConnection defaultConnection(SystemdScope scope, const QString& name) {
  return QDBusConnection::connectToBus(
      scope == SystemdScope::System ? QDBusConnection::SystemBus : QDBusConnection::SessionBus, name);
}

SystemdError errorOf(const QDBusMessage& reply) {
  const QString name = reply.errorName();
  if (name == QLatin1String("org.freedesktop.DBus.Error.ServiceUnknown") ||
      name == QLatin1String("org.freedesktop.DBus.Error.NameHasNoOwner")) {
    return {.kind = SystemdError::Kind::NotRunning, .detail = name.toStdString()};
  }
  if (name == QLatin1String("org.freedesktop.DBus.Error.NoServer") ||
      name == QLatin1String("org.freedesktop.DBus.Error.Disconnected")) {
    return {.kind = SystemdError::Kind::NoBus, .detail = name.toStdString()};
  }
  return {.kind = SystemdError::Kind::Failed, .detail = name.toStdString()};
}

QStringList toQStringList(std::span<const std::string> values) {
  QStringList list;
  for (const auto& value : values) {
    list.push_back(QString::fromStdString(value));
  }
  return list;
}

}  // namespace

DBusSystemdPort::DBusSystemdPort() : DBusSystemdPort(&defaultConnection) {}

DBusSystemdPort::DBusSystemdPort(ConnectionFactory connect, int timeout_ms)
    : connect_(std::move(connect)), timeout_ms_(timeout_ms) {}

std::expected<std::vector<SystemdUnit>, SystemdError> DBusSystemdPort::units(SystemdScope scope,
                                                                             std::span<const std::string> patterns) {
  return listUnits(scope, {}, toQStringList(patterns));
}

std::expected<std::vector<SystemdUnit>, SystemdError> DBusSystemdPort::failedUnits(SystemdScope scope) {
  return listUnits(scope, {QStringLiteral("failed")}, {});
}

std::expected<std::vector<SystemdUnit>, SystemdError> DBusSystemdPort::listUnits(SystemdScope scope,
                                                                                 const QStringList& states,
                                                                                 const QStringList& patterns) {
  static QAtomicInteger<quint64> counter;
  const QString name = QStringLiteral("holonight-advisor-systemd-%1").arg(counter.fetchAndAddRelaxed(1));
  std::expected<std::vector<SystemdUnit>, SystemdError> result = std::vector<SystemdUnit>{};
  {
    const QDBusConnection connection = connect_(scope, name);
    if (!connection.isConnected()) {
      result = std::unexpected(SystemdError{.kind = SystemdError::Kind::NoBus, .detail = {}});
    } else {
      QDBusMessage message =
          QDBusMessage::createMethodCall(QLatin1String(kSystemdService), QLatin1String(kSystemdPath),
                                         QLatin1String(kManagerInterface), QLatin1String(kListUnitsByPatterns));
      message.setArguments({states, patterns});
      message.setAutoStartService(false);
      const QDBusMessage reply = connection.call(message, QDBus::Block, timeout_ms_);
      if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().size() != 1) {
        result = std::unexpected(errorOf(reply));
      } else {
        const auto argument = reply.arguments().at(0).value<QDBusArgument>();
        if (argument.currentSignature() != QLatin1String("a(ssssssouso)")) {
          result = std::unexpected(SystemdError{.kind = SystemdError::Kind::Failed, .detail = "unexpected reply"});
        } else {
          QList<UnitEntry> entries;
          argument.beginArray();
          while (!argument.atEnd()) {
            UnitEntry entry;
            argument >> entry;
            entries.push_back(entry);
          }
          argument.endArray();
          for (const auto& entry : entries) {
            result->push_back(SystemdUnit{
                .name = entry.name.toStdString(),
                .active_state = entry.active_state.toStdString(),
                .sub_state = entry.sub_state.toStdString(),
            });
          }
        }
      }
    }
  }
  QDBusConnection::disconnectFromBus(name);
  return result;
}
