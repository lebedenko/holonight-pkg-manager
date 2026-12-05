#include "DBusSourcesClient.h"

#include "DBusOwnerTracker.h"
#include "SourcesProtocol.h"

#include <QDBusArgument>
#include <QDBusPendingCallWatcher>
#include <QDBusVariant>
#include <QVariantMap>

#include <utility>

using holonight_packages_domain::SourceDescriptor;
using holonight_packages_domain::SourceError;
using holonight_packages_domain::SourceErrorCode;

namespace {

constexpr auto kServiceName = "org.holonight.Packages1";
constexpr auto kObjectPath = "/org/holonight/Packages1";
constexpr auto kProperties = "org.freedesktop.DBus.Properties";

QString interfaceName() {
  return QString::fromLatin1(sources_wire::kInterfaceName.data(),
                             static_cast<qsizetype>(sources_wire::kInterfaceName.size()));
}

// A failed call: the service's own error, or "the service went away" for a bus error (no reply, unknown method ...).
SourceError callError(const QDBusMessage& reply) {
  if (auto error = sources_wire::fromDBusError(reply.errorName(), reply.errorMessage())) {
    return *error;
  }
  if (reply.errorName() == QStringLiteral("org.freedesktop.DBus.Error.NoReply") ||
      reply.errorName() == QStringLiteral("org.freedesktop.DBus.Error.Timeout")) {
    return {.code = SourceErrorCode::Network, .message = "request timeout", .retry_at = {}};
  }
  return {.code = SourceErrorCode::Unavailable, .message = "the sources service is not available", .retry_at = {}};
}

}  // namespace

DBusSourcesClient::DBusSourcesClient(std::shared_ptr<DBusOwnerTracker> tracker, Sender sender, QObject* parent)
    : SourcesClient(parent), tracker_(std::move(tracker)), sender_(std::move(sender)) {
  sources_wire::registerSourcesWireTypes();
  if (!sender_) {
    sender_ = [connection = tracker_->connection()](const QDBusMessage& message) mutable {
      return connection.asyncCall(message, kCallTimeoutMs);
    };
  }
  connect(tracker_.get(), &DBusOwnerTracker::changed, this, &DBusSourcesClient::onOwnerChanged);
  onOwnerChanged();
}

DBusSourcesClient::~DBusSourcesClient() { unsubscribe(); }

void DBusSourcesClient::onOwnerChanged() {
  unsubscribe();
  setDescriptors({});
  if (tracker_->owner().isEmpty()) {
    return;
  }
  subscribe();
  // ProtocolVersion first: an older service without the interface, or another version, is "no sources service".
  QDBusMessage get_all = QDBusMessage::createMethodCall(tracker_->owner(), QLatin1String(kObjectPath),
                                                        QLatin1String(kProperties), QStringLiteral("GetAll"));
  get_all.setAutoStartService(false);
  get_all << interfaceName();
  send(get_all, [this, generation = tracker_->generation()](const QDBusMessage& reply) {
    if (tracker_->generation() != generation || reply.type() != QDBusMessage::ReplyMessage ||
        reply.arguments().size() != 1) {
      return;
    }
    const auto properties = qdbus_cast<QVariantMap>(reply.arguments().first());
    const QVariant version = properties.value(QStringLiteral("ProtocolVersion"));
    if (version.metaType() != QMetaType::fromType<uint>() || version.toUInt() != sources_wire::kProtocolVersion) {
      return;
    }
    listSources(false);
  });
}

void DBusSourcesClient::activate() {
  if (!tracker_->owner().isEmpty() || activation_sent_) {
    return;
  }
  activation_sent_ = true;  // one activation per client; a failure leaves the repositories-only list
  listSources(true);
}

void DBusSourcesClient::listSources(bool auto_start) {
  QDBusMessage message = methodCall(QStringLiteral("ListSources"), {});
  message.setAutoStartService(auto_start);
  const quint64 generation = tracker_->generation();
  send(message, [this, generation](const QDBusMessage& reply) {
    // A reply of a previous owner is dropped; the new owner is read again by onOwnerChanged().
    if (tracker_->generation() != generation || reply.type() != QDBusMessage::ReplyMessage ||
        reply.arguments().size() != 1) {
      return;
    }
    if (auto decoded = sources_wire::descriptorsFromVariant(reply.arguments().first())) {
      setDescriptors(std::move(*decoded));
    }
  });
}

quint64 DBusSourcesClient::search(const QString& source, const QString& query) {
  const quint64 token = ++next_token_;
  send(methodCall(QStringLiteral("Search"), {source, query}), [this, token](const QDBusMessage& reply) {
    if (reply.type() != QDBusMessage::ReplyMessage) {
      emit searchFinished(token, std::unexpected(callError(reply)));
      return;
    }
    emit searchFinished(token, sources_wire::searchResultFromArguments(reply.arguments()));
  });
  return token;
}

quint64 DBusSourcesClient::details(const QString& source, const QString& record_id) {
  const quint64 token = ++next_token_;
  send(methodCall(QStringLiteral("Details"), {source, record_id}), [this, token](const QDBusMessage& reply) {
    if (reply.type() != QDBusMessage::ReplyMessage) {
      emit detailsFinished(token, std::unexpected(callError(reply)));
      return;
    }
    emit detailsFinished(token, sources_wire::detailsFromArguments(reply.arguments()));
  });
  return token;
}

QDBusMessage DBusSourcesClient::methodCall(const QString& method, const QVariantList& arguments) const {
  const QString destination = tracker_->owner().isEmpty() ? QLatin1String(kServiceName) : tracker_->owner();
  QDBusMessage message =
      QDBusMessage::createMethodCall(destination, QLatin1String(kObjectPath), interfaceName(), method);
  message.setArguments(arguments);
  message.setAutoStartService(false);
  return message;
}

void DBusSourcesClient::send(const QDBusMessage& message, std::function<void(const QDBusMessage&)> done) {
  auto* watcher = new QDBusPendingCallWatcher(sender_(message), this);
  connect(watcher, &QDBusPendingCallWatcher::finished, this,
          [done = std::move(done)](QDBusPendingCallWatcher* finished) {
            finished->deleteLater();
            done(finished->reply());
          });
}

void DBusSourcesClient::onSourcesChanged(const QDBusMessage& message) {
  if (message.service() != tracker_->owner() || message.arguments().size() != 1) {
    return;
  }
  if (auto decoded = sources_wire::descriptorsFromVariant(message.arguments().first())) {
    setDescriptors(std::move(*decoded));
  }
}

void DBusSourcesClient::setDescriptors(std::vector<SourceDescriptor> descriptors) {
  if (descriptors == descriptors_) {
    return;
  }
  descriptors_ = std::move(descriptors);
  emit descriptorsChanged();
}

void DBusSourcesClient::subscribe() {
  subscribed_owner_ = tracker_->owner();
  auto connection = tracker_->connection();
  connection.connect(subscribed_owner_, QLatin1String(kObjectPath), interfaceName(), QStringLiteral("SourcesChanged"),
                     this, SLOT(onSourcesChanged(QDBusMessage)));
}

void DBusSourcesClient::unsubscribe() {
  if (subscribed_owner_.isEmpty()) {
    return;
  }
  auto connection = tracker_->connection();
  connection.disconnect(subscribed_owner_, QLatin1String(kObjectPath), interfaceName(),
                        QStringLiteral("SourcesChanged"), this, SLOT(onSourcesChanged(QDBusMessage)));
  subscribed_owner_.clear();
}
