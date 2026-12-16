#include "DBusBatchesClient.h"

#include "BatchesProtocol.h"
#include "DBusOwnerTracker.h"
#include "DBusPipelineReplies.h"

#include <QDBusArgument>
#include <QDBusPendingCallWatcher>
#include <QMetaObject>
#include <QStringList>
#include <QVariantMap>

#include <memory>
#include <utility>

using holonight_packages_domain::BatchBeginReply;
using holonight_packages_domain::BatchContinueReply;
using holonight_packages_domain::BatchGetReply;
using holonight_packages_domain::BatchSummary;
using holonight_packages_domain::BuildBeginInstallReply;
using holonight_packages_domain::BuildResult;
using holonight_packages_domain::CandidateSummary;
using holonight_packages_domain::PipelineFailure;
using pipeline_replies::decoded;

namespace {

constexpr auto kServiceName = "org.holonight.Packages1";
constexpr auto kObjectPath = "/org/holonight/Packages1";
constexpr auto kProperties = "org.freedesktop.DBus.Properties";

QString interfaceName() {
  return QString::fromLatin1(batches_wire::kInterfaceName.data(),
                             static_cast<qsizetype>(batches_wire::kInterfaceName.size()));
}

QString text(const std::string& value) { return QString::fromStdString(value); }
QString text(std::string_view value) { return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size())); }

QStringList texts(const std::vector<std::string>& values) {
  QStringList list;
  list.reserve(static_cast<qsizetype>(values.size()));
  for (const std::string& value : values) {
    list.push_back(text(value));
  }
  return list;
}

}  // namespace

DBusBatchesClient::DBusBatchesClient(std::shared_ptr<DBusOwnerTracker> tracker, Sender sender, QObject* parent)
    : DBusBatchesClient(std::move(tracker), std::move(sender), Timeouts{}, parent) {}

DBusBatchesClient::DBusBatchesClient(std::shared_ptr<DBusOwnerTracker> tracker, Sender sender, Timeouts timeouts,
                                     QObject* parent)
    : QObject(parent), tracker_(std::move(tracker)), sender_(std::move(sender)), timeouts_(timeouts) {
  batches_wire::registerBatchesWireTypes();
  if (!sender_) {
    sender_ = [connection = tracker_->connection()](const QDBusMessage& message, int timeout_ms) mutable {
      return connection.asyncCall(message, timeout_ms);
    };
  }
  connect(tracker_.get(), &DBusOwnerTracker::changed, this, &DBusBatchesClient::onOwnerChanged);
  onOwnerChanged();
}

DBusBatchesClient::~DBusBatchesClient() { unsubscribe(); }

void DBusBatchesClient::onOwnerChanged() {
  unsubscribe();
  setAvailable(false);
  if (tracker_->owner().isEmpty()) {
    return;
  }
  // ProtocolVersion first: a service without the Batches interface or with another version has no batches.
  QDBusMessage get_all = QDBusMessage::createMethodCall(tracker_->owner(), QLatin1String(kObjectPath),
                                                        QLatin1String(kProperties), QStringLiteral("GetAll"));
  get_all.setAutoStartService(false);
  get_all << interfaceName();
  send(get_all, timeouts_.status_ms, [this, generation = tracker_->generation()](const QDBusMessage& reply) {
    if (tracker_->generation() != generation || reply.type() != QDBusMessage::ReplyMessage ||
        reply.arguments().size() != 1) {
      return;
    }
    const auto properties = qdbus_cast<QVariantMap>(reply.arguments().first());
    const QVariant version = properties.value(QStringLiteral("ProtocolVersion"));
    if (version.metaType() != QMetaType::fromType<uint>() ||
        version.toUInt() != batches_wire::kBatchesProtocolVersion) {
      return;
    }
    subscribe();
    setAvailable(true);  // the flow lists the batches and shows the open one again (REQ-F-033)
  });
}

void DBusBatchesClient::setAvailable(bool available) {
  if (available == available_) {
    return;
  }
  available_ = available;
  if (events_.availability_changed) {
    events_.availability_changed(available);
  }
}

QDBusMessage DBusBatchesClient::methodCall(const QString& method, const QVariantList& arguments) const {
  const QString destination = tracker_->owner().isEmpty() ? QLatin1String(kServiceName) : tracker_->owner();
  QDBusMessage message =
      QDBusMessage::createMethodCall(destination, QLatin1String(kObjectPath), interfaceName(), method);
  message.setArguments(arguments);
  message.setAutoStartService(false);
  return message;
}

void DBusBatchesClient::send(const QDBusMessage& message, int timeout_ms,
                             std::function<void(const QDBusMessage&)> done) {
  auto watcher = std::make_unique<QDBusPendingCallWatcher>(sender_(message, timeout_ms), this);
  connect(watcher.get(), &QDBusPendingCallWatcher::finished, this,
          [done = std::move(done)](QDBusPendingCallWatcher* finished) {
            finished->deleteLater();
            done(finished->reply());
          });
  static_cast<void>(watcher.release());  // the QObject parent owns the pending call
}

template <typename T>
void DBusBatchesClient::refuse(Done<T> done, PipelineFailure failure) {
  // Never inside the call (BatchPipelinePort).
  QMetaObject::invokeMethod(
      this, [done = std::move(done), failure] { done(std::unexpected(failure)); }, Qt::QueuedConnection);
}

template <typename T>
void DBusBatchesClient::call(const QString& method, const QVariantList& arguments, int timeout_ms, bool auto_start,
                             const Decoder<T>& decode, Done<T> done) {
  // Without a version-1 Batches interface only the activating call goes out.
  if (!available_ && !(auto_start && tracker_->owner().isEmpty())) {
    refuse(std::move(done), PipelineFailure::Unavailable);
    return;
  }
  QDBusMessage message = methodCall(method, arguments);
  message.setAutoStartService(auto_start && tracker_->owner().isEmpty());  // only to activate the service
  send(message, timeout_ms, [decode, done = std::move(done)](const QDBusMessage& reply) { done(decode(reply)); });
}

void DBusBatchesClient::result(const QString& method, const QVariantList& arguments, int timeout_ms,
                               Done<BuildResult> done) {
  call<BuildResult>(method, arguments, timeout_ms, false, pipeline_replies::resultReply, std::move(done));
}

void DBusBatchesClient::listCandidates(Done<std::vector<CandidateSummary>> done) {
  call<std::vector<CandidateSummary>>(
      QStringLiteral("ListCandidates"), {}, timeouts_.status_ms, true,
      [](const QDBusMessage& reply) {
        return decoded<std::vector<CandidateSummary>>(reply, batches_wire::candidatesFromArguments);
      },
      std::move(done));
}

void DBusBatchesClient::begin(const std::vector<std::string>& pkgbases, Done<BatchBeginReply> done) {
  call<BatchBeginReply>(
      QStringLiteral("Begin"), {texts(pkgbases)}, timeouts_.begin_ms, false,
      [](const QDBusMessage& reply) { return decoded<BatchBeginReply>(reply, batches_wire::beginFromArguments); },
      std::move(done));
}

void DBusBatchesClient::plan(const holonight_packages_domain::BatchRef& batch, Done<BuildResult> done) {
  result(QStringLiteral("Plan"), {text(batch)}, timeouts_.call_ms, std::move(done));
}

void DBusBatchesClient::decide(const holonight_packages_domain::BatchRef& batch, const std::string& pkgbase,
                               holonight_packages_domain::MemberDecision decision, const std::string& commit,
                               Done<BuildResult> done) {
  result(QStringLiteral("Decide"),
         {text(batch), text(pkgbase), text(holonight_packages_domain::memberDecisionName(decision)), text(commit)},
         timeouts_.call_ms, std::move(done));
}

void DBusBatchesClient::continueReview(const holonight_packages_domain::BatchRef& batch,
                                       Done<BatchContinueReply> done) {
  call<BatchContinueReply>(
      QStringLiteral("Continue"), {text(batch)}, timeouts_.call_ms, false,
      [](const QDBusMessage& reply) { return decoded<BatchContinueReply>(reply, batches_wire::continueFromArguments); },
      std::move(done));
}

void DBusBatchesClient::startBuilds(const holonight_packages_domain::BatchRef& batch, Done<BuildResult> done) {
  result(QStringLiteral("StartBuilds"), {text(batch)}, timeouts_.call_ms, std::move(done));
}

void DBusBatchesClient::end(const holonight_packages_domain::BatchRef& batch,
                            holonight_packages_domain::BatchEndReason reason, Done<BuildResult> done) {
  result(QStringLiteral("End"), {text(batch), text(holonight_packages_domain::batchEndReasonName(reason))},
         timeouts_.call_ms, std::move(done));
}

void DBusBatchesClient::skip(const holonight_packages_domain::BatchRef& batch, Done<BuildResult> done) {
  result(QStringLiteral("Skip"), {text(batch)}, timeouts_.cancel_ms, std::move(done));
}

void DBusBatchesClient::cancel(const holonight_packages_domain::BatchRef& batch, Done<BuildResult> done) {
  result(QStringLiteral("Cancel"), {text(batch)}, timeouts_.cancel_ms, std::move(done));
}

void DBusBatchesClient::get(const holonight_packages_domain::BatchRef& batch, Done<BatchGetReply> done) {
  call<BatchGetReply>(
      QStringLiteral("Get"), {text(batch)}, timeouts_.status_ms, false,
      [](const QDBusMessage& reply) { return decoded<BatchGetReply>(reply, batches_wire::getFromArguments); },
      std::move(done));
}

void DBusBatchesClient::list(Done<std::vector<BatchSummary>> done) {
  call<std::vector<BatchSummary>>(
      QStringLiteral("List"), {}, timeouts_.status_ms, false,
      [](const QDBusMessage& reply) {
        return decoded<std::vector<BatchSummary>>(reply, batches_wire::listFromArguments);
      },
      std::move(done));
}

void DBusBatchesClient::beginInstall(const holonight_packages_domain::BatchRef& batch,
                                     const std::vector<std::string>& pkgbases, Done<BuildBeginInstallReply> done) {
  call<BuildBeginInstallReply>(QStringLiteral("BeginInstall"), {text(batch), texts(pkgbases)}, timeouts_.call_ms, false,
                               pipeline_replies::beginInstallReply, std::move(done));
}

void DBusBatchesClient::endInstall(const holonight_packages_domain::BatchRef& batch,
                                   holonight_packages_domain::BatchInstallEnd end, Done<BuildResult> done) {
  result(QStringLiteral("EndInstall"), {text(batch), text(holonight_packages_domain::batchInstallEndName(end))},
         timeouts_.call_ms, std::move(done));
}

void DBusBatchesClient::discard(const holonight_packages_domain::BatchRef& batch, Done<BuildResult> done) {
  result(QStringLiteral("Discard"), {text(batch)}, timeouts_.call_ms, std::move(done));
}

void DBusBatchesClient::cleanup(const holonight_packages_domain::BatchRef& batch, Done<std::vector<std::string>> done) {
  call<std::vector<std::string>>(
      QStringLiteral("GetCleanup"), {text(batch)}, timeouts_.status_ms, false,
      [](const QDBusMessage& reply) {
        return decoded<std::vector<std::string>>(reply, builds_wire::namesFromArguments);
      },
      std::move(done));
}

void DBusBatchesClient::dismissCleanup(const holonight_packages_domain::BatchRef& batch, Done<void> done) {
  call<void>(QStringLiteral("DismissCleanup"), {text(batch)}, timeouts_.status_ms, false, pipeline_replies::emptyReply,
             std::move(done));
}

void DBusBatchesClient::onBatchChanged(const QDBusMessage& message) {
  if (message.service() != tracker_->owner() || !events_.batch_changed) {
    return;
  }
  if (auto batch = batches_wire::batchChangedFromArguments(message.arguments())) {
    events_.batch_changed(*batch);
  }
}

void DBusBatchesClient::subscribe() {
  subscribed_owner_ = tracker_->owner();
  auto connection = tracker_->connection();
  connection.connect(subscribed_owner_, QLatin1String(kObjectPath), interfaceName(), QStringLiteral("BatchChanged"),
                     this, SLOT(onBatchChanged(QDBusMessage)));
}

void DBusBatchesClient::unsubscribe() {
  if (subscribed_owner_.isEmpty()) {
    return;
  }
  auto connection = tracker_->connection();
  connection.disconnect(subscribed_owner_, QLatin1String(kObjectPath), interfaceName(), QStringLiteral("BatchChanged"),
                        this, SLOT(onBatchChanged(QDBusMessage)));
  subscribed_owner_.clear();
}
