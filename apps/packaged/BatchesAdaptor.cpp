#include "BatchesAdaptor.h"

#include <QDBusConnectionInterface>

#include <utility>

using holonight_packages_domain::BuildResult;

BatchesAdaptor::BatchesAdaptor(QObject* parent, BatchesService* service, ConnectionGetter connection, QString path)
    : QDBusAbstractAdaptor(parent), service_(service), connection_(std::move(connection)), path_(std::move(path)) {
  builds_wire::registerBuildsWireTypes();
  batches_wire::registerBatchesWireTypes();
  setAutoRelaySignals(false);
  installer_watcher_.setWatchMode(QDBusServiceWatcher::WatchForUnregistration);
  connect(&installer_watcher_, &QDBusServiceWatcher::serviceUnregistered, this, [this](const QString& caller) {
    service_->clientLeft(caller);
    installer_watcher_.removeWatchedService(caller);
  });
}

void BatchesAdaptor::sendBatchChanged(const holonight_packages_domain::BatchSummary& batch) const {
  QDBusMessage signal = QDBusMessage::createSignal(path_, QString::fromLatin1(batches_wire::kInterfaceName),
                                                   QStringLiteral("BatchChanged"));
  signal.setArguments(batches_wire::batchChangedArguments(batch));
  connection_().send(signal);
}

void BatchesAdaptor::reply(const QDBusMessage& message, const QVariantList& arguments) const {
  connection_().send(message.createReply(arguments));
}

bool BatchesAdaptor::accepted(const QDBusMessage& message, const BatchesService::Refusal& refusal) const {
  if (refusal) {
    connection_().send(
        message.createErrorReply(QString::fromLatin1(builds_wire::kInvalidArgumentError), refusal->message));
    return false;
  }
  return true;
}

std::function<void(BuildResult)> BatchesAdaptor::resultReply(const QDBusMessage& message) const {
  return [this, message](const BuildResult& result) { reply(message, builds_wire::resultArguments(result)); };
}

void BatchesAdaptor::ListCandidates(const QDBusMessage& message) {
  message.setDelayedReply(true);
  service_->listCandidates([this, message](const std::vector<holonight_packages_domain::CandidateSummary>& rows) {
    reply(message, batches_wire::candidatesArguments(rows));
  });
}

void BatchesAdaptor::Begin(const QStringList& pkgbases, const QDBusMessage& message) {
  message.setDelayedReply(true);
  (void)accepted(message, service_->begin(pkgbases, [this, message](const batches_wire::BeginData& data) {
    reply(message, batches_wire::beginArguments(data));
  }));
}

void BatchesAdaptor::Plan(const QString& batch_id, const QDBusMessage& message) {
  message.setDelayedReply(true);
  (void)accepted(message, service_->plan(batch_id, resultReply(message)));
}

void BatchesAdaptor::Decide(const QString& batch_id, const QString& pkgbase, const QString& decision,
                            const QString& commit, const QDBusMessage& message) {
  message.setDelayedReply(true);
  (void)accepted(message, service_->decide(batch_id, pkgbase, decision, commit, resultReply(message)));
}

void BatchesAdaptor::Continue(const QString& batch_id, const QDBusMessage& message) {
  message.setDelayedReply(true);
  (void)accepted(message, service_->continueReview(batch_id, [this, message](const batches_wire::ContinueData& data) {
    reply(message, batches_wire::continueArguments(data));
  }));
}

void BatchesAdaptor::StartBuilds(const QString& batch_id, const QDBusMessage& message) {
  message.setDelayedReply(true);
  (void)accepted(message, service_->startBuilds(batch_id, resultReply(message)));
}

void BatchesAdaptor::End(const QString& batch_id, const QString& reason, const QDBusMessage& message) {
  message.setDelayedReply(true);
  (void)accepted(message, service_->end(batch_id, reason, resultReply(message)));
}

void BatchesAdaptor::Skip(const QString& batch_id, const QDBusMessage& message) {
  message.setDelayedReply(true);
  (void)accepted(message, service_->skip(batch_id, resultReply(message)));
}

void BatchesAdaptor::Cancel(const QString& batch_id, const QDBusMessage& message) {
  message.setDelayedReply(true);
  (void)accepted(message, service_->cancel(batch_id, resultReply(message)));
}

void BatchesAdaptor::Get(const QString& batch_id, const QDBusMessage& message) {
  message.setDelayedReply(true);
  const auto data = service_->get(batch_id);
  if (!data) {
    (void)accepted(message, data.error());
    return;
  }
  reply(message, batches_wire::getArguments(*data));
}

void BatchesAdaptor::List(const QDBusMessage& message) {
  message.setDelayedReply(true);
  reply(message, batches_wire::listArguments(service_->list()));
}

void BatchesAdaptor::BeginInstall(const QString& batch_id, const QStringList& selected, const QDBusMessage& message) {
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
                     batch_id, selected, caller, [this, message](const BuildsService::BeginInstallOutcome& outcome) {
                       reply(message, builds_wire::beginInstallArguments(outcome.result, outcome.files));
                     }));
}

void BatchesAdaptor::EndInstall(const QString& batch_id, const QString& outcome, const QDBusMessage& message) {
  message.setDelayedReply(true);
  (void)accepted(message, service_->endInstall(batch_id, outcome, message.service(), resultReply(message)));
}

void BatchesAdaptor::Discard(const QString& batch_id, const QDBusMessage& message) {
  message.setDelayedReply(true);
  (void)accepted(message, service_->discard(batch_id, resultReply(message)));
}

void BatchesAdaptor::GetCleanup(const QString& batch_id, const QDBusMessage& message) {
  message.setDelayedReply(true);
  (void)accepted(message, service_->cleanup(batch_id, [this, message](const std::vector<std::string>& names) {
    reply(message, builds_wire::namesArguments(names));
  }));
}

void BatchesAdaptor::DismissCleanup(const QString& batch_id, const QDBusMessage& message) {
  message.setDelayedReply(true);
  (void)accepted(message, service_->dismissCleanup(batch_id, [this, message](bool /*done*/) { reply(message, {}); }));
}
