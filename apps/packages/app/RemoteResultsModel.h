#pragma once

#include "holonight_packages_domain/external_source.h"

#include <QAbstractListModel>
#include <QSet>
#include <QString>
#include <QVariantMap>
#include <QtQmlIntegration/qqmlintegration.h>

#include <cstdint>
#include <vector>

// external-sources-aur (DESIGN 5.7, REQ-F-035, REQ-F-036, REQ-F-043): one result set of a remote source with the
// common columns. Rows are ordered by rank (popularity) descending, then name, and capped at 250. Every marker comes
// from the typed common fields and the local foreign names; extras never reach this model (REQ-F-007).
class RemoteResultsModel : public QAbstractListModel {
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE("RemoteResultsModel is provided by the application")
  Q_PROPERTY(int count READ count NOTIFY resultChanged)
  Q_PROPERTY(int totalCount READ totalCount NOTIFY resultChanged)
  Q_PROPERTY(QString capText READ capText NOTIFY resultChanged)

 public:
  static constexpr int kMaxRows = 250;

  // NOLINTNEXTLINE(cppcoreguidelines-use-enum-class): Qt model role constants.
  enum Role : std::uint16_t {
    NameRole = Qt::UserRole + 1,
    VersionRole,
    DescriptionRole,
    TrustRole,
    SourceLabelRole,
    OutOfDateRole,
    OrphanRole,
    InstalledRole,
    LinksRole,
    RecordIdRole,
  };

  using QAbstractListModel::QAbstractListModel;

  void setResult(holonight_packages_domain::ExternalSearchResult result, const QString& source_label);
  void clear();
  // Names of the local foreign packages; a community record with one of these names is marked Installed (OQ-A5).
  void setLocalForeignNames(QSet<QString> names);

  [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
  [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

  [[nodiscard]] int count() const { return static_cast<int>(records_.size()); }
  [[nodiscard]] int totalCount() const { return total_; }
  [[nodiscard]] QString capText() const;
  [[nodiscard]] const holonight_packages_domain::ExternalRecord* record(int row) const;
  // The typed fields of one row as the QML reads them (the role names as keys).
  [[nodiscard]] QVariantMap rowMap(int row) const;
  [[nodiscard]] bool installed(const holonight_packages_domain::ExternalRecord& record) const;

 signals:
  void resultChanged();

 private:
  std::vector<holonight_packages_domain::ExternalRecord> records_;
  int total_ = 0;
  QString source_label_;
  QSet<QString> local_foreign_names_;
};
