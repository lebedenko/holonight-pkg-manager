#pragma once

#include "holonight_packages_domain/build_types.h"

#include <QAbstractListModel>
#include <QString>
#include <QtQmlIntegration/qqmlintegration.h>

#include <cstdint>
#include <string>
#include <vector>

// aur-build-workflow DESIGN 5.7, REQ-F-041: the outputs of a ready build with a selection. The selection comes from
// the build flow (the service's preselection, and for an update the installed siblings); toggling a row asks the flow
// through selectionRequested.
class BuildOutputModel : public QAbstractListModel {
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE("BuildOutputModel is provided by the application")
  Q_PROPERTY(int count READ count NOTIFY countChanged)
  Q_PROPERTY(int selectedCount READ selectedCount NOTIFY selectionChanged)

 public:
  // NOLINTNEXTLINE(cppcoreguidelines-use-enum-class): Qt model role constants.
  enum Role : std::uint16_t {
    NameRole = Qt::UserRole + 1,
    VersionRole,
    ArchRole,
    DebugRole,
    InstalledRole,
    SizeRole,
    SelectedRole,
    PreselectedRole,
  };

  explicit BuildOutputModel(QObject* parent = nullptr);

  void setOutputs(std::vector<holonight_packages_domain::BuildOutput> outputs,
                  const std::vector<std::string>& selected);

  Q_INVOKABLE void setSelected(int row, bool selected);

  [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
  [[nodiscard]] QHash<int, QByteArray> roleNames() const override;
  [[nodiscard]] int count() const { return static_cast<int>(rows_.size()); }
  [[nodiscard]] int selectedCount() const;

 signals:
  void countChanged();
  void selectionChanged();
  void selectionRequested(const QString& pkgname, bool selected);

 private:
  struct Row {
    holonight_packages_domain::BuildOutput output;
    bool selected = false;

    bool operator==(const Row&) const = default;
  };
  std::vector<Row> rows_;
};
