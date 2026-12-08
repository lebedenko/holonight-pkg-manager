#include "BuildOutputModel.h"

#include <algorithm>
#include <utility>

BuildOutputModel::BuildOutputModel(QObject* parent) : QAbstractListModel(parent) {}

void BuildOutputModel::setOutputs(std::vector<holonight_packages_domain::BuildOutput> outputs,
                                  const std::vector<std::string>& selected) {
  std::vector<Row> rows;
  rows.reserve(outputs.size());
  for (auto& output : outputs) {
    const bool chosen = std::ranges::find(selected, output.pkgname) != selected.end();
    rows.push_back({.output = std::move(output), .selected = chosen});
  }
  if (rows == rows_) {
    return;
  }
  const bool count_changed = rows.size() != rows_.size();
  beginResetModel();
  rows_ = std::move(rows);
  endResetModel();
  if (count_changed) {
    emit countChanged();
  }
  emit selectionChanged();
}

void BuildOutputModel::setSelected(int row, bool selected) {
  if (row < 0 || row >= count()) {
    return;
  }
  emit selectionRequested(QString::fromStdString(rows_[static_cast<std::size_t>(row)].output.pkgname), selected);
}

int BuildOutputModel::selectedCount() const {
  return static_cast<int>(std::ranges::count(rows_, true, &Row::selected));
}

int BuildOutputModel::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : count(); }

QVariant BuildOutputModel::data(const QModelIndex& index, int role) const {
  if (!index.isValid() || index.row() < 0 || index.row() >= count()) {
    return {};
  }
  const Row& row = rows_[static_cast<std::size_t>(index.row())];
  switch (role) {
    case Qt::DisplayRole:
    case NameRole:
      return QString::fromStdString(row.output.pkgname);
    case VersionRole:
      return QString::fromStdString(row.output.version);
    case ArchRole:
      return QString::fromStdString(row.output.arch);
    case DebugRole:
      return row.output.kind == holonight_packages_domain::OutputKind::Debug;
    case InstalledRole:
      return row.output.installed;
    case SizeRole:
      return QVariant::fromValue(static_cast<qulonglong>(row.output.size));
    case SelectedRole:
      return row.selected;
    case PreselectedRole:
      return row.output.preselected;
    default:
      return {};
  }
}

QHash<int, QByteArray> BuildOutputModel::roleNames() const {
  return {
      {NameRole, "name"},         {VersionRole, "version"},         {ArchRole, "arch"},
      {DebugRole, "debug"},       {InstalledRole, "installed"},     {SizeRole, "size"},
      {SelectedRole, "selected"}, {PreselectedRole, "preselected"},
  };
}
