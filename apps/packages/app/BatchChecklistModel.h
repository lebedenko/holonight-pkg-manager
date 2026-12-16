#pragma once

#include "holonight_packages_domain/batch_types.h"

#include <QAbstractListModel>
#include <QStringList>
#include <QtQmlIntegration/qqmlintegration.h>

#include <cstdint>
#include <vector>

// aur-bulk-update DESIGN 5.4 (REQ-F-002 to REQ-F-006, REQ-F-045): the checklist of a batch, one row per installed
// pkgbase with an AUR update. Every enabled row starts checked; a row with a waiting artifact is disabled and never
// counted. The model counts pkgbases and the package files they rebuild and shows no size (REQ-F-004).
class BatchChecklistModel : public QAbstractListModel {
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE("BatchChecklistModel is provided by BatchController")
  Q_PROPERTY(int count READ count NOTIFY countChanged)
  Q_PROPERTY(int checkedCount READ checkedCount NOTIFY checkedChanged)
  Q_PROPERTY(int fileCount READ fileCount NOTIFY checkedChanged)
  Q_PROPERTY(bool overLimit READ overLimit NOTIFY checkedChanged)
  Q_PROPERTY(QStringList checkedPkgbases READ checkedPkgbases NOTIFY checkedChanged)

 public:
  // The helper's local-package request limit and the bus's descriptor limit (REQ-F-045).
  static constexpr int kMaxFiles = 16;
  static constexpr int kMaxPkgbases = 16;

  // NOLINTNEXTLINE(cppcoreguidelines-use-enum-class): Qt model role constants.
  enum Role : std::uint16_t {
    PkgbaseRole = Qt::UserRole + 1,
    PkgnamesRole,
    InstalledVersionRole,
    AurVersionRole,
    CheckedRole,
    EligibleRole,  // "eligible": false for a row with a waiting artifact (REQ-F-006)
    ReasonTextRole,
  };

  explicit BatchChecklistModel(QObject* parent = nullptr);

  void setCandidates(const std::vector<holonight_packages_domain::CandidateSummary>& candidates);
  Q_INVOKABLE void setChecked(int row, bool checked);

  [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
  [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

  [[nodiscard]] int count() const { return static_cast<int>(rows_.size()); }
  [[nodiscard]] int checkedCount() const;
  [[nodiscard]] int fileCount() const;
  [[nodiscard]] bool overLimit() const { return fileCount() > kMaxFiles || checkedCount() > kMaxPkgbases; }
  // In checklist order (REQ-F-011).
  [[nodiscard]] QStringList checkedPkgbases() const;
  [[nodiscard]] std::vector<std::string> checkedList() const;

 signals:
  void countChanged();
  void checkedChanged();

 private:
  struct Row {
    holonight_packages_domain::CandidateSummary candidate;
    bool checked = false;
  };

  std::vector<Row> rows_;
};
