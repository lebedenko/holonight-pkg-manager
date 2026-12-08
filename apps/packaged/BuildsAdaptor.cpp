#include "BuildsAdaptor.h"

#include "BuildsService.h"

#include <QDBusConnectionInterface>

#include <utility>

using holonight_packages_domain::BuildResult;

BuildsAdaptor::BuildsAdaptor(QObject* parent, BuildsService* service, ConnectionGetter connection, QString path)
    : QDBusAbstractAdaptor(parent), service_(service), connection_(std::move(connection)), path_(std::move(path)) {
  builds_wire::registerBuildsWireTypes();
  setAutoRelaySignals(false);
  installer_watcher_.setWatchMode(QDBusServiceWatcher::WatchForUnregistration);
  connect(&installer_watcher_, &QDBusServiceWatcher::serviceUnregistered, this, [this](const QString& caller) {
    service_->clientLeft(caller);
    installer_watcher_.removeWatchedService(caller);
  });
  // A client that leaves the bus gets no more LogLine signals (DESIGN 5.5). The watcher takes the connection with the
  // first attached client: the adaptor exists before the service owns its name and has a connection.
  watcher_.setWatchMode(QDBusServiceWatcher::WatchForUnregistration);
  connect(&watcher_, &QDBusServiceWatcher::serviceUnregistered, this, [this](const QString& client) {
    service_->clientLeft(client);
    watcher_.removeWatchedService(client);
  });
}

void BuildsAdaptor::sendStateChanged(const builds_wire::StateChangedData& change) const {
  QDBusMessage signal = QDBusMessage::createSignal(path_, QString::fromLatin1(builds_wire::kInterfaceName),
                                                   QStringLiteral("StateChanged"));
  signal.setArguments(builds_wire::stateChangedArguments(change));
  connection_().send(signal);
}

void BuildsAdaptor::sendLogLine(const QString& client, const builds_wire::LogLineData& line) const {
  QDBusMessage signal = QDBusMessage::createTargetedSignal(
      client, path_, QString::fromLatin1(builds_wire::kInterfaceName), QStringLiteral("LogLine"));
  signal.setArguments(builds_wire::logLineArguments(line));
  connection_().send(signal);
}

void BuildsAdaptor::reply(const QDBusMessage& message, const QVariantList& arguments) const {
  connection_().send(message.createReply(arguments));
}

void BuildsAdaptor::refuse(const QDBusMessage& message, const QString& text) const {
  connection_().send(message.createErrorReply(QString::fromLatin1(builds_wire::kInvalidArgumentError), text));
}

bool BuildsAdaptor::accepted(const QDBusMessage& message, const std::optional<InvalidBuildsArgument>& refusal) const {
  if (refusal) {
    refuse(message, refusal->message);
    return false;
  }
  return true;
}

void BuildsAdaptor::CheckToolchain(const QDBusMessage& message) {
  message.setDelayedReply(true);
  service_->checkToolchain([this, message](const std::vector<std::string>& missing) {
    reply(message, builds_wire::namesArguments(missing));
  });
}

void BuildsAdaptor::Plan(const QString& pkgname, const QString& intent, const QDBusMessage& message) {
  message.setDelayedReply(true);
  (void)accepted(message, service_->plan(pkgname, intent, [this, message](const builds_wire::PlanReplyData& data) {
    reply(message, builds_wire::planArguments(data));
  }));
}

void BuildsAdaptor::GetReviewPlan(const QString& build_id, const QDBusMessage& message) {
  message.setDelayedReply(true);
  (void)accepted(message, service_->reviewPlan(build_id, [this, message](const builds_wire::PlanReplyData& data) {
    reply(message, builds_wire::planArguments(data));
  }));
}

void BuildsAdaptor::GetReviewFiles(const QString& build_id, const QDBusMessage& message) {
  message.setDelayedReply(true);
  (void)accepted(message, service_->reviewFiles(build_id, [this, message](const builds_wire::ReviewFilesData& data) {
    reply(message, builds_wire::reviewFilesArguments(data));
  }));
}

void BuildsAdaptor::GetReviewText(const QString& build_id, uint file_index, const QString& view,
                                  const QDBusMessage& message) {
  message.setDelayedReply(true);
  (void)accepted(message, service_->reviewText(build_id, file_index, view,
                                               [this, message](const builds_wire::ReviewTextData& data) {
                                                 reply(message, builds_wire::reviewTextArguments(data));
                                               }));
}

void BuildsAdaptor::Approve(const QString& build_id, const QString& commit, const QDBusMessage& message) {
  message.setDelayedReply(true);
  (void)accepted(message, service_->approve(build_id, commit, [this, message](const BuildResult& result) {
    reply(message, builds_wire::resultArguments(result));
  }));
}

void BuildsAdaptor::Start(const QString& build_id, const QDBusMessage& message) {
  message.setDelayedReply(true);
  (void)accepted(message, service_->start(build_id, [this, message](const BuildResult& result) {
    reply(message, builds_wire::resultArguments(result));
  }));
}

void BuildsAdaptor::Cancel(const QString& build_id, const QDBusMessage& message) {
  message.setDelayedReply(true);
  (void)accepted(message, service_->cancel(build_id, [this, message](const BuildResult& result) {
    reply(message, builds_wire::resultArguments(result));
  }));
}

void BuildsAdaptor::Attach(const QString& build_id, qulonglong after_seq, const QDBusMessage& message) {
  message.setDelayedReply(true);
  const QString client = message.service();
  const auto data = service_->attach(build_id, after_seq, client);
  if (!data) {
    refuse(message, data.error().message);
    return;
  }
  if (!client.isEmpty() && service_->attachedClients().contains(client)) {
    if (watcher_.watchedServices().isEmpty()) {
      watcher_.setConnection(connection_());
    }
    watcher_.addWatchedService(client);
  }
  reply(message, builds_wire::attachArguments(*data));
}

void BuildsAdaptor::Detach(const QString& build_id, const QDBusMessage& message) {
  message.setDelayedReply(true);
  if (accepted(message, service_->detach(build_id, message.service()))) {
    if (!service_->attachedClients().contains(message.service())) {
      watcher_.removeWatchedService(message.service());
    }
    reply(message, {});
  }
}

void BuildsAdaptor::ListBuilds(const QDBusMessage& message) {
  message.setDelayedReply(true);
  reply(message, builds_wire::listArguments(service_->list()));
}

void BuildsAdaptor::GetArtifacts(const QString& build_id, const QDBusMessage& message) {
  message.setDelayedReply(true);
  const auto data = service_->artifacts(build_id);
  if (!data) {
    refuse(message, data.error().message);
    return;
  }
  reply(message, builds_wire::artifactsArguments(*data));
}

void BuildsAdaptor::BeginInstall(const QString& build_id, const QStringList& selected, const QDBusMessage& message) {
  message.setDelayedReply(true);
  const QString caller = message.service();
  const auto bus = connection_();
  if (installer_watcher_.watchedServices().isEmpty()) {
    installer_watcher_.setConnection(bus);
  }
  installer_watcher_.addWatchedService(caller);
  const auto present = bus.interface()->isServiceRegistered(caller);
  if (!present.isValid()) {
    const BuildResult unavailable{
        .reason = holonight_packages_domain::BuildReason::BuildUnavailable,
        .text = "Could not verify the install caller",
    };
    reply(message, builds_wire::beginInstallArguments(unavailable, {}));
    return;
  }
  if (!present.value()) {
    service_->clientLeft(caller);
    installer_watcher_.removeWatchedService(caller);
    return;
  }
  (void)accepted(message,
                 service_->beginInstall(
                     build_id, selected, caller, [this, message](const BuildsService::BeginInstallOutcome& outcome) {
                       reply(message, builds_wire::beginInstallArguments(outcome.result, outcome.files));
                     }));
}

void BuildsAdaptor::EndInstall(const QString& build_id, const QString& outcome, const QDBusMessage& message) {
  message.setDelayedReply(true);
  (void)accepted(message,
                 service_->endInstall(build_id, outcome, message.service(), [this, message](const BuildResult& result) {
                   reply(message, builds_wire::resultArguments(result));
                 }));
}

void BuildsAdaptor::Discard(const QString& build_id, const QDBusMessage& message) {
  message.setDelayedReply(true);
  (void)accepted(message, service_->discard(build_id, [this, message](const BuildResult& result) {
    reply(message, builds_wire::resultArguments(result));
  }));
}

void BuildsAdaptor::GetCleanup(const QString& build_id, const QDBusMessage& message) {
  message.setDelayedReply(true);
  (void)accepted(message, service_->cleanup(build_id, [this, message](const std::vector<std::string>& names) {
    reply(message, builds_wire::namesArguments(names));
  }));
}

void BuildsAdaptor::DismissCleanup(const QString& build_id, const QDBusMessage& message) {
  message.setDelayedReply(true);
  (void)accepted(message, service_->dismissCleanup(build_id, [this, message](bool /*done*/) { reply(message, {}); }));
}
