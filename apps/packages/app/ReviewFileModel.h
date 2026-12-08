#pragma once

#include "holonight_packages_domain/build_types.h"

#include <QAbstractListModel>
#include <QtQmlIntegration/qqmlintegration.h>

#include <cstdint>
#include <vector>

// aur-build-workflow DESIGN 5.7, REQ-F-019, REQ-F-020: the files of a review in the service's order (install files and
// the PKGBUILD first); a diff review lists the changed files first. A binary entry has its size and SHA-256 and no
// content. Every string is data from the recipe and is shown as plain text (REQ-F-061).
class ReviewFileModel : public QAbstractListModel {
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE("ReviewFileModel is provided by the application")
  Q_PROPERTY(int count READ count NOTIFY countChanged)

 public:
  // NOLINTNEXTLINE(cppcoreguidelines-use-enum-class): Qt model role constants.
  enum Role : std::uint16_t {
    PathRole = Qt::UserRole + 1,
    KindRole,
    ChangeRole,
    SizeRole,
    Sha256Role,
    DetailRole,
    BinaryRole,
    ChangedRole,
    IndexRole,  // the entry's index in the service's list (GetReviewText)
  };

  explicit ReviewFileModel(QObject* parent = nullptr);

  // `changed_first` (a diff review): changed entries first, each part in the service order (REQ-F-020).
  void setFiles(const std::vector<holonight_packages_domain::ReviewFileInfo>& files, bool changed_first = false);
  // The service index of the first row that has a text (not a binary entry), or -1.
  [[nodiscard]] int firstIndex() const;

  [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
  [[nodiscard]] QHash<int, QByteArray> roleNames() const override;
  [[nodiscard]] int count() const { return static_cast<int>(rows_.size()); }

 signals:
  void countChanged();

 private:
  struct Row {
    holonight_packages_domain::ReviewFileInfo file;
    std::size_t index = 0;

    bool operator==(const Row&) const = default;
  };
  std::vector<Row> rows_;
};
