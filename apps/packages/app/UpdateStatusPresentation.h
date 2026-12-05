#pragma once

#include <QMap>
#include <QObject>
#include <QString>
#include <QtQmlIntegration/qqmlintegration.h>

#include <utility>

class UpdateStatusPresentation : public QObject {
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE("Update status is provided by the application")
  Q_PROPERTY(bool available READ available NOTIFY changed)
  Q_PROPERTY(int count READ count NOTIFY changed)
  Q_PROPERTY(QString state READ state NOTIFY changed)
  Q_PROPERTY(QString badgeText READ badgeText NOTIFY changed)

 public:
  using QObject::QObject;

  [[nodiscard]] bool available() const { return available_; }
  [[nodiscard]] int count() const { return count_; }
  [[nodiscard]] const QString& state() const { return state_; }
  [[nodiscard]] QString badgeText() const {
    return available_ && state_ == QStringLiteral("ready") && count_ > 0 ? QString::number(count_) : QString();
  }
  // external-sources-aur (DESIGN 5.7, REQ-F-010, REQ-C-005): informational updates of external sources, source id ->
  // count. Empty without a service and with an older service. Count, the badge and the system upgrade never read it.
  [[nodiscard]] const QMap<QString, uint>& externalUpdates() const { return external_updates_; }

 signals:
  void changed();
  void externalUpdatesChanged();

 protected:
  void setValues(bool available, int count, const QString& state) {
    if (available_ == available && count_ == count && state_ == state) {
      return;
    }
    available_ = available;
    count_ = count;
    state_ = state;
    emit changed();
  }

  void setExternalUpdates(QMap<QString, uint> counts) {
    if (counts == external_updates_) {
      return;
    }
    external_updates_ = std::move(counts);
    emit externalUpdatesChanged();
  }

 private:
  bool available_ = false;
  int count_ = 0;
  QString state_;
  QMap<QString, uint> external_updates_;
};
