#include "DBusSystemdPort.h"

#include "holonight_packages_advisor/unit_files.h"
#include "holonight_packages_platform/host_facts_collector.h"

#include <QAtomicInteger>
#include <QDBusArgument>
#include <QDBusError>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDeadlineTimer>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QList>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QVariantMap>

#include <algorithm>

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

namespace advisor = holonight_packages_advisor;

class WorkerBus {
 public:
  WorkerBus(const DBusSystemdPort::ConnectionFactory& connect, SystemdScope scope)
      : name_(QStringLiteral("holonight-advisor-pid-%1").arg(counter_.fetchAndAddRelaxed(1))),
        connection_(connect(scope, name_)) {}
  ~WorkerBus() { QDBusConnection::disconnectFromBus(name_); }
  WorkerBus(const WorkerBus&) = delete;
  WorkerBus& operator=(const WorkerBus&) = delete;
  WorkerBus(WorkerBus&&) = delete;
  WorkerBus& operator=(WorkerBus&&) = delete;

  QVariant call(const QString& path, const QString& interface, const QString& method, const QVariantList& args,
                QDeadlineTimer& deadline) const {
    if (!connection_.isConnected() || deadline.hasExpired()) {
      return {};
    }
    auto message = QDBusMessage::createMethodCall(QLatin1String(kSystemdService), path, interface, method);
    message.setArguments(args);
    message.setAutoStartService(false);
    const auto reply = connection_.call(message, QDBus::Block, static_cast<int>(deadline.remainingTime()));
    if (reply.errorName() == QLatin1String("org.freedesktop.DBus.Error.NoReply") ||
        reply.errorName() == QLatin1String("org.freedesktop.DBus.Error.Timeout")) {
      deadline.setRemainingTime(0);
    }
    return reply.type() == QDBusMessage::ReplyMessage && reply.arguments().size() == 1 ? reply.arguments().front()
                                                                                       : QVariant{};
  }

 private:
  inline static QAtomicInteger<quint64> counter_;
  QString name_;
  QDBusConnection connection_;
};

QStringList desktopIds(const QStringList& names) {
  static const QRegularExpression application(QStringLiteral(
      R"(^app-([A-Za-z0-9_.\\-]+)(?:@[A-Za-z0-9]+)?\.service$|^app-([A-Za-z0-9_.\\-]+)-[A-Za-z0-9]+\.scope$)"));
  static const QRegularExpression idPattern(QStringLiteral(R"(^[A-Za-z0-9_][A-Za-z0-9_.-]*$)"));
  QStringList ids;
  for (const auto& name : names) {
    const auto match = application.match(name);
    if (!match.hasMatch()) {
      continue;
    }
    const auto body = match.captured(1).isEmpty() ? match.captured(2) : match.captured(1);
    const auto add = [&ids](QString candidate) {
      candidate.replace(QStringLiteral("\\x2d"), QStringLiteral("-"), Qt::CaseInsensitive);
      if (idPattern.match(candidate).hasMatch()) {
        ids.push_back(candidate + QStringLiteral(".desktop"));
      }
    };
    add(body);
    if (const auto separator = body.indexOf(u'-'); separator > 0) {
      add(body.mid(separator + 1));
    }
  }
  ids.removeDuplicates();
  return ids;
}

QString desktopName(const QString& path) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly) || file.size() > 256 * 1024) {
    return {};
  }
  QMap<QString, QString> fields;
  bool in_entry = false;
  const auto lines = QString::fromUtf8(file.readAll()).split(u'\n');
  for (const auto& raw : lines) {
    const auto line = raw.trimmed();
    if (line.startsWith(u'[')) {
      if (in_entry) {
        break;
      }
      in_entry = line == QLatin1String("[Desktop Entry]");
    }
    if (in_entry && !line.startsWith(u'#')) {
      if (const auto equals = line.indexOf(u'='); equals > 0) {
        fields.insert(line.left(equals), line.mid(equals + 1));
      }
    }
  }
  const auto try_exec = fields.value(QStringLiteral("TryExec"));
  if (fields.value(QStringLiteral("Type")) != QLatin1String("Application") ||
      fields.value(QStringLiteral("Hidden")) == QLatin1String("true") ||
      (fields.value(QStringLiteral("Exec")).isEmpty() &&
       fields.value(QStringLiteral("DBusActivatable")) != QLatin1String("true")) ||
      (!try_exec.isEmpty() && QStandardPaths::findExecutable(try_exec).isEmpty())) {
    return {};
  }
  QString locale = qEnvironmentVariable("LC_ALL");
  if (locale.isEmpty()) {
    locale = qEnvironmentVariable("LC_MESSAGES");
  }
  if (locale.isEmpty()) {
    locale = qEnvironmentVariable("LANG");
  }
  const auto modifier_index = locale.indexOf(u'@');
  const QString modifier = modifier_index < 0 ? QString{} : locale.mid(modifier_index);
  const QString country_locale = locale.left(modifier_index).section(u'.', 0, 0);
  const QString language = country_locale.section(u'_', 0, 0);
  QStringList locales{country_locale + modifier, country_locale, language + modifier, language};
  locales.removeDuplicates();
  for (const auto& candidate : locales) {
    const auto localized = fields.constFind(QStringLiteral("Name[%1]").arg(candidate));
    if (localized != fields.cend()) {
      return *localized;
    }
  }
  return fields.value(QStringLiteral("Name"));
}

std::optional<advisor::DesktopTarget> desktopTarget(const QStringList& ids, const QStringList& directories,
                                                    const QDeadlineTimer& deadline) {
  QMap<QString, QString> paths;
  for (const auto& directory : directories) {
    QSet<QString> found;
    QDirIterator entries(directory, {QStringLiteral("*.desktop")}, QDir::Files, QDirIterator::Subdirectories);
    while (entries.hasNext() && !deadline.hasExpired()) {
      const auto path = entries.next();
      auto desktop_id = QDir(directory).relativeFilePath(path);
      desktop_id.replace(u'/', u'-');
      if (!ids.contains(desktop_id)) {
        continue;
      }
      if (found.contains(desktop_id)) {
        return std::nullopt;
      }
      if (!paths.contains(desktop_id)) {
        found.insert(desktop_id);
        paths.insert(desktop_id, path);
      }
    }
  }
  std::optional<advisor::DesktopTarget> target;
  for (auto it = paths.cbegin(); it != paths.cend() && !deadline.hasExpired(); ++it) {
    const auto name = desktopName(it.value());
    if (name.isEmpty()) {
      continue;
    }
    if (target) {
      return std::nullopt;
    }
    target = advisor::DesktopTarget{.id = it.key().toStdString(), .name = name.toStdString()};
  }
  return deadline.hasExpired() ? std::nullopt : target;
}

struct UnitProperties {
  advisor::Scope scope;
  QString name;
  QStringList aliases;
};

QVariantMap unitProperties(const WorkerBus& bus, std::int32_t pid, QDeadlineTimer& deadline) {
  const auto path = bus.call(QLatin1String(kSystemdPath), QLatin1String(kManagerInterface),
                             QStringLiteral("GetUnitByPID"), {static_cast<uint>(pid)}, deadline)
                        .value<QDBusObjectPath>()
                        .path();
  if (path.isEmpty() || path == QLatin1String("/")) {
    return {};
  }
  return qdbus_cast<QVariantMap>(bus.call(path, QStringLiteral("org.freedesktop.DBus.Properties"),
                                          QStringLiteral("GetAll"), {QStringLiteral("org.freedesktop.systemd1.Unit")},
                                          deadline));
}

std::optional<UnitProperties> processUnit(const advisor::ProcessTarget& process, const std::filesystem::path& proc_root,
                                          std::uint32_t uid, const std::stop_token& stop, QDeadlineTimer& deadline,
                                          const DBusSystemdPort::ConnectionFactory& connect,
                                          std::optional<WorkerBus>& user, std::optional<WorkerBus>& system) {
  for (const auto scope : {advisor::Scope::User, advisor::Scope::System}) {
    if (stop.stop_requested() || deadline.hasExpired() ||
        !holonight_packages_platform::matchesProcess(proc_root, uid, process)) {
      break;
    }
    const bool user_manager = scope == advisor::Scope::User;
    auto& bus = user_manager ? user : system;
    if (!bus) {
      bus.emplace(connect, user_manager ? SystemdScope::User : SystemdScope::System);
    }
    const auto properties = unitProperties(*bus, process.pid, deadline);
    auto unit = properties.value(QStringLiteral("Id")).toString();
    if (deadline.hasExpired() || !holonight_packages_platform::matchesProcess(proc_root, uid, process)) {
      break;
    }
    if (!unit.isEmpty()) {
      return UnitProperties{
          .scope = scope,
          .name = std::move(unit),
          .aliases = properties.value(QStringLiteral("Names")).toStringList(),
      };
    }
  }
  return std::nullopt;
}

bool addUnitTarget(advisor::AdvisorReport& report, advisor::Scope scope, const QString& unit, QStringList names,
                   const QStringList& application_dirs, const QDeadlineTimer& deadline) {
  names.push_back(unit);
  const bool user_manager = scope == advisor::Scope::User;
  if (user_manager &&
      std::ranges::any_of(names, [](const QString& name) { return name.startsWith(QLatin1String("app-")); })) {
    const auto ids = desktopIds(names);
    if (ids.isEmpty()) {
      return false;
    }
    auto app = desktopTarget(ids, application_dirs, deadline);
    if (!app) {
      return false;
    }
    if (std::ranges::find(report.reopen_apps, app->id, &advisor::DesktopTarget::id) == report.reopen_apps.end()) {
      report.reopen_apps.push_back(std::move(*app));
    }
    return true;
  }
  auto name = unit.toStdString();
  if (!advisor::isLiteralServiceUnit(name) || (!user_manager && name.starts_with("user@"))) {
    return false;
  }
  report.restart_services.push_back({.scope = scope, .unit = std::move(name)});
  return true;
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

void DBusSystemdPort::resolvePostTargets(advisor::AdvisorReport& report, const std::filesystem::path& proc_root,
                                         std::uint32_t uid, const std::stop_token& stop,
                                         const QStringList& application_dirs) {
  if (report.affected_processes.empty()) {
    return;
  }
  QDeadlineTimer deadline(1000, Qt::PreciseTimer);
  std::optional<WorkerBus> user;
  std::optional<WorkerBus> system;
  for (auto& process : report.affected_processes) {
    if (stop.stop_requested() || deadline.hasExpired()) {
      break;
    }
    if (auto unit = processUnit(process, proc_root, uid, stop, deadline, connect_, user, system)) {
      process.resolved =
          addUnitTarget(report, unit->scope, unit->name, std::move(unit->aliases), application_dirs, deadline);
    }
  }
}
