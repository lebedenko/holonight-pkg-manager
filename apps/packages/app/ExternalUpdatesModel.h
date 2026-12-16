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
// AUR updates read from aur-status.json. The system upgrade never reads this model. aur-build-workflow (DESIGN 5.8,
// REQ-F-052): a group of a source that can install has the action "update", and so has each of its items; the action
// starts a build through BuildsController for one package, never a repository transaction. aur-bulk-update (DESIGN
// 5.5, REQ-F-001): the AUR group with at least one AUR update also has the bulk action "updateAll", which opens the
// batch checklist through BatchController.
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
    ActionRole,
    BulkActionRole,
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
    QString action;       // "update" or empty
    QString bulk_action;  // "updateAll" for the AUR group with an AUR update, or empty (aur-bulk-update REQ-F-001)
  };

  void rebuild();
  static void addAurItems(Group& group, const holonight_packages_domain::AurStatus& status);
  static constexpr auto kUpdateAction = "update";
  static constexpr auto kBulkAction = "updateAll";

  QPointer<UpdateStatusPresentation> status_client_;
  QPointer<SourceListModel> sources_;
  std::optional<holonight_packages_domain::AurStatus> aur_status_;
  std::vector<Group> groups_;
};
