#include "UpdateStatusClient.h"

#include "DBusOwnerTracker.h"
#include "DBusUpdateSubscription.h"

#include <QDBusArgument>
#include <QDBusMetaType>

#include <utility>

UpdateStatusClient::UpdateStatusClient(QDBusConnection connection, QObject* parent)
    : UpdateStatusClient(std::make_shared<DBusOwnerTracker>(std::move(connection), QLatin1String(kServiceName)),
                         parent) {}

UpdateStatusClient::UpdateStatusClient(std::shared_ptr<DBusOwnerTracker> tracker, QObject* parent)
    : UpdateStatusPresentation(parent), tracker_(std::move(tracker)) {
  qDBusRegisterMetaType<QMap<QString, uint>>();
  connect(tracker_.get(), &DBusOwnerTracker::changed, this, &UpdateStatusClient::onOwnerChanged);
  onOwnerChanged();
}

UpdateStatusClient::~UpdateStatusClient() = default;

void UpdateStatusClient::onOwnerChanged() {
  subscription_.reset();
  setValues(false, 0, {});
  setExternalUpdates({});
  if (!tracker_->owner().isEmpty()) {
    subscription_ =
        std::make_unique<DBusUpdateSubscription>(*tracker_, QLatin1String(kObjectPath), QLatin1String(kInterfaceName),
                                                 [this](const QVariantMap& properties) { apply(properties); });
  }
}

void UpdateStatusClient::apply(const QVariantMap& properties) {
  // A change that does not name ExternalUpdates keeps it; an older service never names it, so it stays empty.
  if (const auto value = properties.constFind(QStringLiteral("ExternalUpdates")); value != properties.cend()) {
    setExternalUpdates(value->metaType() == QMetaType::fromType<QDBusArgument>()
                           ? qdbus_cast<QMap<QString, uint>>(value->value<QDBusArgument>())
                           : value->value<QMap<QString, uint>>());
  }
  setValues(true, properties.value(QStringLiteral("Count"), count()).toInt(),
            properties.value(QStringLiteral("State"), state()).toString());
}
