#pragma once

#include "holonight_packages_domain/aur_status.h"

#include <QAbstractListModel>
#include <QPointer>
#include <QVariantList>
#include <QtQmlIntegration/qqmlintegration.h>

#include <cstdint>
#include <optional>
#include <vector>

class SourceListModel;
class UpdateStatusPresentation;

// external-sources-aur (DESIGN 5.7, 6.5, REQ-F-010, REQ-F-012, REQ-F-017): the informational groups of the Updates
// page, one per external source with a non-zero count in ExternalUpdates. A group carries its source's note and the
// AUR updates read from aur-status.json. It has no action role: nothing here can start a change, and the system
// upgrade never reads this model.
class ExternalUpdatesModel : public QAbstractListModel {
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE("ExternalUpdatesModel is provided by the application")
  Q_PROPERTY(int count READ count NOTIFY countChanged)

 public:
  // NOLINTNEXTLINE(cppcoreguidelines-use-enum-class): Qt model role constants.
  enum Role : std::uint16_t {
    SourceIdRole = Qt::UserRole + 1,
    LabelRole,
    CountRole,
    NoteRole,
    StaleRole,
    StaleTextRole,
    ItemsRole,
  };

  ExternalUpdatesModel(UpdateStatusPresentation* status, SourceListModel* sources, QObject* parent = nullptr);

  void setStatus(std::optional<holonight_packages_domain::AurStatus> status);

  [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
  [[nodiscard]] QHash<int, QByteArray> roleNames() const override;
  [[nodiscard]] int count() const { return static_cast<int>(groups_.size()); }

 signals:
  void countChanged();

 private:
  struct Group {
    QString source_id;
    QString label;
    uint count = 0;
    QString note;
    QString stale_text;  // empty unless a shown item is stale
    QVariantList items;
  };

  void rebuild();
  static void addAurItems(Group& group, const holonight_packages_domain::AurStatus& status);

  QPointer<UpdateStatusPresentation> status_client_;
  QPointer<SourceListModel> sources_;
  std::optional<holonight_packages_domain::AurStatus> aur_status_;
  std::vector<Group> groups_;
};
