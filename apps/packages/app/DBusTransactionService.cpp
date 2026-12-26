#include "DBusTransactionService.h"

#include "DBusOwnerTracker.h"
#include "HelperWire.h"

#include <QDBusArgument>
#include <QDBusMessage>
#include <QDBusPendingCall>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusUnixFileDescriptor>
#include <QDBusVariant>
#include <QTimer>
#include <QVariantMap>
#include <QtConcurrentRun>

#include <map>
#include <string>
#include <utility>

namespace {

using holonight_packages_domain::CancelReply;
using holonight_packages_domain::ExecuteReply;
using holonight_packages_domain::PrepareReply;
using holonight_packages_domain::ServiceError;

QDBusMessage busDaemonCall(const QString& method) {
  auto message =
      QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.DBus"), QStringLiteral("/org/freedesktop/DBus"),
                                     QStringLiteral("org.freedesktop.DBus"), method);
  message << QString::fromLatin1(DBusTransactionService::kServiceName);
  return message;
}

QStringList toQStringList(const std::vector<std::string>& names) {
  QStringList list;
  list.reserve(static_cast<qsizetype>(names.size()));
  for (const std::string& name : names) {
    list.push_back(QString::fromStdString(name));
  }
  return list;
}

// A plain QVariant(QMap<QString, QString>) inside an a{sv} is not guaranteed to marshal as a{ss}; an explicit map is.
QVariant providersArgument(const std::map<std::string, std::string>& providers) {
  QDBusArgument map;
  map.beginMap(QMetaType::fromType<QString>(), QMetaType::fromType<QString>());
  for (const auto& [subject, chosen] : providers) {
    map.beginMapEntry();
    map << QString::fromStdString(subject) << QString::fromStdString(chosen);
    map.endMapEntry();
  }
  map.endMap();
  return QVariant::fromValue(map);
}

ServiceError unavailable() { return ServiceError{.kind = ServiceError::Kind::HelperUnavailable, .failure = {}}; }

}  // namespace

DBusTransactionService::DBusTransactionService(ConnectionFactory connect, QObject* parent)
    : DBusTransactionService(std::move(connect), Timeouts{}, parent) {}

DBusTransactionService::DBusTransactionService(ConnectionFactory connect, Timeouts timeouts, QObject* parent)
    : QObject(parent), connect_(std::move(connect)), timeouts_(timeouts) {
  helper_wire::registerHelperWireTypes();
  QObject::connect(&connection_watcher_, &QFutureWatcher<QDBusConnection>::finished, this,
                   &DBusTransactionService::onConnected);
}

DBusTransactionService::~DBusTransactionService() = default;

void DBusTransactionService::setProgressHandler(ProgressHandler handler) { progress_ = std::move(handler); }

QString DBusTransactionService::progressMatchRule() {
  return QStringLiteral("type='signal',sender='%1',path='%2',interface='%3',member='Progress'")
      .arg(QLatin1String(kServiceName), QLatin1String(kObjectPath), QLatin1String(kInterfaceName));
}

void DBusTransactionService::setCapabilityInvalidatedHandler(const std::function<void()>& handler) {
  capability_invalidated_ = handler;
}

void DBusTransactionService::withConnection(std::function<void()> operation) {
  if (bus_) {
    operation();
    return;
  }
  pending_operations_.push_back(std::move(operation));
  if (pending_operations_.size() == 1) {
    connection_watcher_.setFuture(
        QtConcurrent::run([factory = connect_] { return factory ? factory() : QDBusConnection(QString()); }));
  }
}

void DBusTransactionService::onConnected() {
  auto connection = connection_watcher_.future().takeResult();
  if (connection.isConnected()) {
    connection.connect(QLatin1String(kServiceName), QLatin1String(kObjectPath), QLatin1String(kInterfaceName),
                       QStringLiteral("Progress"), this,
                       SLOT(onProgress(QString, QString, uint, uint, QString, QDBusMessage)));
    connection.connect(QLatin1String(kServiceName), QLatin1String(kObjectPath), QLatin1String(kInterfaceName),
                       QStringLiteral("ExecutionFacts"), this, SLOT(onExecutionFacts(QDBusMessage)));
    bus_ = connection;
    owner_tracker_ = std::make_unique<DBusOwnerTracker>(connection, QLatin1String(kServiceName));
    connect(owner_tracker_.get(), &DBusOwnerTracker::changed, this, [this] {
      if (capability_invalidated_) {
        capability_invalidated_();
      }
    });
  }
  for (auto& operation : std::exchange(pending_operations_, {})) {
    operation();
  }
}

QDBusMessage DBusTransactionService::call(const QString& method) {
  return QDBusMessage::createMethodCall(QLatin1String(kServiceName), QLatin1String(kObjectPath),
                                        QLatin1String(kInterfaceName), method);
}

template <typename Reply, typename Done>
void DBusTransactionService::postUnavailable(Done done) {
  // Never call back from inside the call that started it (the port contract).
  QTimer::singleShot(0, this, [done = std::move(done)] { done(Reply(std::unexpected(unavailable()))); });
}

template <typename Reply, typename Done, typename Decode>
void DBusTransactionService::send(const QDBusMessage& message, int timeout_ms, Done done, Decode decode) {
  withConnection([this, message, timeout_ms, done = std::move(done), decode = std::move(decode)] mutable {
    if (!bus_) {
      postUnavailable<Reply>(std::move(done));
      return;
    }
    auto watcher = std::make_unique<QDBusPendingCallWatcher>(bus_->asyncCall(message, timeout_ms), this);
    connect(watcher.get(), &QDBusPendingCallWatcher::finished, this,
            [done = std::move(done), decode = std::move(decode)](QDBusPendingCallWatcher* finished) {
              const QDBusMessage reply = finished->reply();
              finished->deleteLater();
              done(decode(reply));
            });
    static_cast<void>(watcher.release());  // QObject parent owns the pending call.
  });
}

// aur-build-workflow REQ-F-048: each built file goes as a read-only descriptor with its expected identity; no path
// crosses the bus. The selection is the request's names. nullopt when a file has no descriptor.
std::optional<QDBusMessage> DBusTransactionService::localPlanMessage(
    const holonight_packages_domain::PlanRequest& request) {
  if (!request.local) {
    return std::nullopt;
  }
  QList<helper_wire::LocalFileWire> files;
  files.reserve(static_cast<qsizetype>(request.local->packages.size()));
  for (const auto& package : request.local->packages) {
    if (!package.descriptor || !package.descriptor->valid()) {
      return std::nullopt;
    }
    files.push_back({
        .name = QString::fromStdString(package.name),
        .base = QString::fromStdString(package.base),
        .version = QString::fromStdString(package.version),
        .arch = QString::fromStdString(package.arch),
        .sha256 = QString::fromStdString(package.sha256),
        .descriptor = QDBusUnixFileDescriptor(package.descriptor->get()),  // duplicated by Qt
    });
  }
  QDBusMessage message = call(QStringLiteral("PrepareLocalPlan"));
  message << QString::fromStdString(request.local->build) << QVariant::fromValue(files) << toQStringList(request.names)
          << QVariantMap{};
  return message;
}

void DBusTransactionService::preparePlan(const holonight_packages_domain::PlanRequest& request, PrepareDone done) {
  if (request.action == holonight_packages_domain::PlanAction::Upgrade) {
    const auto owner = std::exchange(upgrade_owner_, std::nullopt);
    if (!owner || !owner_tracker_ || owner->generation != owner_tracker_->generation() ||
        (!owner_tracker_->owner().isEmpty() && owner->name != owner_tracker_->owner())) {
      postUnavailable<PrepareReply>(std::move(done));
      return;
    }
    const auto confirm_owner = busDaemonCall(QStringLiteral("GetNameOwner"));
    auto* call = new QDBusPendingCallWatcher(bus_->asyncCall(confirm_owner, timeouts_.probe_ms), this);
    connect(call, &QDBusPendingCallWatcher::finished, this,
            [this, owner = *owner, done = std::move(done)](QDBusPendingCallWatcher* finished) mutable {
              const QDBusPendingReply<QString> reply = *finished;
              finished->deleteLater();
              if (!reply.isValid() || reply.value() != owner.name || owner_tracker_->generation() != owner.generation) {
                done(std::unexpected(unavailable()));
                return;
              }
              auto message =
                  QDBusMessage::createMethodCall(owner.name, QLatin1String(kObjectPath), QLatin1String(kInterfaceName),
                                                 QStringLiteral("PrepareUpgrade"));
              message.setAutoStartService(false);
              message << QVariantMap{};
              active_owner_ = owner.name;
              active_plan_id_.clear();
              send<PrepareReply>(message, timeouts_.upgrade_prepare_ms, std::move(done),
                                 [this](const QDBusMessage& response) {
                                   PrepareReply decoded = helper_wire::decodePrepareUpgradeReply(response);
                                   if (decoded) {
                                     active_plan_id_ = decoded->plan_id;
                                   }
                                   return decoded;
                                 });
            });
    return;
  }
  active_owner_.clear();
  const std::string action{holonight_packages_domain::planActionName(request.action)};
  QDBusMessage message;
  int timeout_ms = timeouts_.prepare_ms;
  if (request.action == holonight_packages_domain::PlanAction::InstallLocal) {
    auto local = localPlanMessage(request);
    if (!local) {
      postUnavailable<PrepareReply>(std::move(done));
      return;
    }
    message = std::move(*local);
    timeout_ms = timeouts_.prepare_local_ms;
  } else {
    message = call(QStringLiteral("PreparePlan"));
    // Exactly the declared arguments: an action, the names and the options map (REQ-C-004). The options are
    // install_reason for the build dependencies of plan (a) (aur-build-workflow REQ-F-047) and the provider answers of
    // an install (install-provider-choice REQ-F-001, ProtocolVersion 6); an explicit install without answers sends an
    // empty map, which every helper version accepts.
    QVariantMap options;
    if (request.action == holonight_packages_domain::PlanAction::Install &&
        request.reason == holonight_packages_domain::InstallReason::Dependency) {
      options.insert(QStringLiteral("install_reason"), QStringLiteral("dependency"));
    }
    if (request.action == holonight_packages_domain::PlanAction::Install && !request.providers.empty()) {
      options.insert(QStringLiteral("providers"), providersArgument(request.providers));
    }
    message << QString::fromStdString(action) << toQStringList(request.names) << options;
  }
  send<PrepareReply>(message, timeout_ms, std::move(done), [this, action](const QDBusMessage& reply) {
    PrepareReply decoded = helper_wire::decodePrepareReply(reply, action);
    if (decoded) {
      active_plan_id_ = decoded->plan_id;
    }
    return decoded;
  });
}

void DBusTransactionService::execute(const std::string& plan_id, ExecuteDone done) {
  if (pending_execute_) {
    postUnavailable<ExecuteReply>(std::move(done));
    return;
  }
  ++execute_generation_;
  pending_execute_.emplace(
      PendingExecute{.plan_id = plan_id, .owner = active_owner_, .done = std::move(done), .reply = {}, .facts = {}});
  withConnection([this] {
    if (pending_execute_->owner.isEmpty() && owner_tracker_) {
      pending_execute_->owner = owner_tracker_->owner();
    }
    if (!bus_ || !pending_execute_->owner.isEmpty()) {
      sendExecute();
      return;
    }

    // Qt strips the reply sender from a pending call. Address Execute to a unique owner so the facts can be
    // authenticated in either delivery order, even if the well-known name changes hands during the call.
    auto* watcher = new QDBusPendingCallWatcher(
        bus_->asyncCall(busDaemonCall(QStringLiteral("GetNameOwner")), timeouts_.probe_ms), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher* finished) {
      const QDBusPendingReply<QString> reply = *finished;
      finished->deleteLater();
      if (reply.isValid()) {
        pending_execute_->owner = reply.value();
      }
      // Without an owner, preserve the well-known call's activation and transport error handling.
      sendExecute();
    });
  });
}

void DBusTransactionService::sendExecute() {
  const auto& pending = *pending_execute_;
  QDBusMessage message = pending.owner.isEmpty()
                             ? call(QStringLiteral("Execute"))
                             : QDBusMessage::createMethodCall(pending.owner, QLatin1String(kObjectPath),
                                                              QLatin1String(kInterfaceName), QStringLiteral("Execute"));
  message << QString::fromStdString(pending.plan_id);
  send<ExecuteReply>(
      message, timeouts_.execute_ms,
      [this, generation = execute_generation_](ExecuteReply reply) {
        auto& waiting = *pending_execute_;
        waiting.reply = std::move(reply);
        if (!*waiting.reply || waiting.facts) {
          completeExecute();
          return;
        }
        QTimer::singleShot(50, Qt::PreciseTimer, this, [this, generation] {
          if (pending_execute_ && generation == execute_generation_) {
            completeExecute();
          }
        });
      },
      [](const QDBusMessage& reply) { return helper_wire::decodeExecuteReply(reply); });
}

void DBusTransactionService::completeExecute() {
  auto pending = std::exchange(pending_execute_, std::nullopt);
  auto reply = std::move(*pending->reply);
  if (reply && pending->facts) {
    reply->facts = std::move(*pending->facts);
  }
  pending->done(std::move(reply));
}

void DBusTransactionService::onExecutionFacts(const QDBusMessage& message) {
  if (!pending_execute_ || pending_execute_->owner.isEmpty() || pending_execute_->owner != message.service()) {
    return;
  }
  auto& pending = *pending_execute_;
  const auto wire = helper_wire::executionFactsFromArguments(message.arguments());
  if (!wire || wire->plan_id.toStdString() != pending.plan_id) {
    return;
  }
  if (auto facts = helper_wire::decodeExecutionFacts(*wire)) {
    pending.facts = std::move(*facts);
    if (pending.reply) {
      completeExecute();
    }
  }
}

void DBusTransactionService::cancel(const std::string& plan_id, CancelDone done) {
  const QString& owner =
      pending_execute_ && pending_execute_->plan_id == plan_id ? pending_execute_->owner : active_owner_;
  QDBusMessage message = owner.isEmpty()
                             ? call(QStringLiteral("Cancel"))
                             : QDBusMessage::createMethodCall(owner, QLatin1String(kObjectPath),
                                                              QLatin1String(kInterfaceName), QStringLiteral("Cancel"));
  message << QString::fromStdString(plan_id);
  send<CancelReply>(message, timeouts_.cancel_ms, std::move(done),
                    [](const QDBusMessage& reply) { return helper_wire::decodeCancelReply(reply); });
}

void DBusTransactionService::planTotals(const std::string& plan_id, const TotalsDone& done) {
  QDBusMessage message = active_owner_.isEmpty() ? call(QStringLiteral("GetPlanTotals"))
                                                 : QDBusMessage::createMethodCall(
                                                       active_owner_, QLatin1String(kObjectPath),
                                                       QLatin1String(kInterfaceName), QStringLiteral("GetPlanTotals"));
  message.setAutoStartService(false);  // a helper that went away has forgotten the plan anyway
  message << QString::fromStdString(plan_id);
  send<holonight_packages_domain::TotalsReply>(message, timeouts_.probe_ms, done, [](const QDBusMessage& reply) {
    return helper_wire::decodeTotalsReply(reply);
  });
}

QString DBusTransactionService::runningBuildId(const QDBusConnection& connection) {
  auto message =
      QDBusMessage::createMethodCall(QLatin1String(kServiceName), QLatin1String(kObjectPath),
                                     QStringLiteral("org.freedesktop.DBus.Properties"), QStringLiteral("Get"));
  message.setAutoStartService(false);
  message << QLatin1String(kInterfaceName) << QStringLiteral("BuildId");
  const auto reply = connection.call(message, QDBus::Block, 3000);
  if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().size() != 1) {
    return {};
  }
  return reply.arguments().front().value<QDBusVariant>().variant().toString();
}

void DBusTransactionService::queryIdle(const std::function<void(bool)>& done) {
  withConnection([this, idle_done = done] mutable {
    if (!bus_) {
      idle_done(false);
      return;
    }
    auto get = QDBusMessage::createMethodCall(QLatin1String(kServiceName), QLatin1String(kObjectPath),
                                              QStringLiteral("org.freedesktop.DBus.Properties"), QStringLiteral("Get"));
    get.setAutoStartService(false);
    get << QLatin1String(kInterfaceName) << QStringLiteral("Busy");
    auto* call = new QDBusPendingCallWatcher(bus_->asyncCall(get, timeouts_.probe_ms), this);
    connect(call, &QDBusPendingCallWatcher::finished, this,
            [done = std::move(idle_done)](QDBusPendingCallWatcher* finished) {
              const QDBusPendingReply<QDBusVariant> reply = *finished;
              finished->deleteLater();
              const QVariant busy = reply.isValid() ? reply.value().variant() : QVariant{};
              done((busy.typeId() == QMetaType::Bool && !busy.toBool()) ||
                   reply.error().name() == u"org.freedesktop.DBus.Error.NameHasNoOwner" ||
                   reply.error().name() == u"org.freedesktop.DBus.Error.ServiceUnknown");
            });
  });
}

void DBusTransactionService::queryProtocolVersion(holonight_packages_domain::ProbeMode mode, VersionDone done) {
  using holonight_packages_domain::ProbeMode;
  withConnection([this, mode, done = std::move(done)] mutable {
    if (mode == ProbeMode::AutoStart) {
      upgrade_owner_.reset();
    }
    findVersionOwner(mode, std::move(done), mode != ProbeMode::NoAutoStart);
  });
}

void DBusTransactionService::findVersionOwner(holonight_packages_domain::ProbeMode mode, VersionDone done,
                                              bool may_activate) {
  using holonight_packages_domain::VersionReply;
  if (!bus_) {
    postUnavailable<VersionReply>(std::move(done));
    return;
  }
  const auto request = busDaemonCall(QStringLiteral("GetNameOwner"));
  const auto generation = owner_tracker_->generation();
  const bool owner_was_unknown = owner_tracker_->owner().isEmpty();
  auto* call = new QDBusPendingCallWatcher(bus_->asyncCall(request, timeouts_.probe_ms), this);
  connect(call, &QDBusPendingCallWatcher::finished, this,
          [this, mode, done = std::move(done), may_activate, generation,
           owner_was_unknown](QDBusPendingCallWatcher* finished) mutable {
            const QDBusPendingReply<QString> reply = *finished;
            finished->deleteLater();
            if (reply.isValid()) {
              readVersion(reply.value(), mode, std::move(done), generation, owner_was_unknown);
              return;
            }
            if (!may_activate || reply.error().name() != QStringLiteral("org.freedesktop.DBus.Error.NameHasNoOwner")) {
              done(std::unexpected(unavailable()));
              return;
            }
            auto activate = busDaemonCall(QStringLiteral("StartServiceByName"));
            activate << uint{0};
            auto* started = new QDBusPendingCallWatcher(bus_->asyncCall(activate, timeouts_.probe_ms), this);
            connect(started, &QDBusPendingCallWatcher::finished, this,
                    [this, mode, done = std::move(done)](QDBusPendingCallWatcher* finished_activation) mutable {
                      const QDBusPendingReply<uint> reply = *finished_activation;
                      finished_activation->deleteLater();
                      if (reply.isValid()) {
                        findVersionOwner(mode, std::move(done), false);
                      } else {
                        done(std::unexpected(unavailable()));
                      }
                    });
          });
}

void DBusTransactionService::readVersion(const QString& owner, holonight_packages_domain::ProbeMode mode,
                                         VersionDone done, quint64 generation, bool owner_was_unknown) {
  using holonight_packages_domain::ProbeMode;
  using holonight_packages_domain::VersionReply;
  auto message = QDBusMessage::createMethodCall(
      owner, QLatin1String(kObjectPath), QStringLiteral("org.freedesktop.DBus.Properties"), QStringLiteral("Get"));
  message << QLatin1String(kInterfaceName) << QStringLiteral("ProtocolVersion");
  message.setAutoStartService(false);
  send<VersionReply, VersionDone>(
      message, timeouts_.probe_ms,
      [this, mode, owner, generation, owner_was_unknown, done = std::move(done)](VersionReply version) mutable {
        if (!version) {
          done(std::move(version));
          return;
        }
        // Confirm the well-known name still belongs to the replying peer, even if the watcher has not caught up.
        auto* confirmed = new QDBusPendingCallWatcher(
            bus_->asyncCall(busDaemonCall(QStringLiteral("GetNameOwner")), timeouts_.probe_ms), this);
        connect(confirmed, &QDBusPendingCallWatcher::finished, this,
                [this, mode, owner, generation, owner_was_unknown, version = *version,
                 done = std::move(done)](QDBusPendingCallWatcher* finished) {
                  const QDBusPendingReply<QString> reply = *finished;
                  finished->deleteLater();
                  const auto current_generation = owner_tracker_->generation();
                  // The first appearance may be the activation that this probe requested.
                  const bool appeared =
                      owner_was_unknown && current_generation == generation + 1 && owner_tracker_->owner() == owner;
                  if (!reply.isValid() || reply.value() != owner || (current_generation != generation && !appeared)) {
                    done(std::unexpected(unavailable()));
                    return;
                  }
                  if (mode == ProbeMode::AutoStart && version >= 2) {
                    upgrade_owner_ = UpgradeOwner{.name = owner, .generation = current_generation};
                  }
                  done(version);
                });
      },
      helper_wire::decodeProtocolVersionReply);
}

void DBusTransactionService::onProgress(const QString& plan_id, const QString& phase, uint current, uint total,
                                        const QString& item, const QDBusMessage& message) {
  if ((!active_owner_.isEmpty() && active_owner_ != message.service()) || !progress_ ||
      plan_id.toStdString() != active_plan_id_) {
    return;
  }
  if (const auto update = helper_wire::decodeProgress(phase, current, total, item)) {
    progress_(active_plan_id_, *update);
  }
}
