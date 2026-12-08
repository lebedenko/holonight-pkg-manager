#include "ReviewFileModel.h"

#include <algorithm>
#include <utility>

ReviewFileModel::ReviewFileModel(QObject* parent) : QAbstractListModel(parent) {}

void ReviewFileModel::setFiles(const std::vector<holonight_packages_domain::ReviewFileInfo>& files,
                               bool changed_first) {
  std::vector<Row> rows;
  rows.reserve(files.size());
  for (std::size_t index = 0; index < files.size(); ++index) {
    rows.push_back({.file = files[index], .index = index});
  }
  if (changed_first) {
    std::ranges::stable_partition(rows, [](const Row& row) { return row.file.change != "unchanged"; });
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
}

int ReviewFileModel::firstIndex() const {
  const auto row = std::ranges::find_if(rows_, [](const Row& each) { return each.file.kind != "binary"; });
  return row == rows_.end() ? -1 : static_cast<int>(row->index);
}

int ReviewFileModel::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : count(); }

QVariant ReviewFileModel::data(const QModelIndex& index, int role) const {
  if (!index.isValid() || index.row() < 0 || index.row() >= count()) {
    return {};
  }
  const Row& row = rows_[static_cast<std::size_t>(index.row())];
  const auto& file = row.file;
  switch (role) {
    case Qt::DisplayRole:
    case PathRole:
      return QString::fromStdString(file.path);
    case KindRole:
      return QString::fromStdString(file.kind);
    case ChangeRole:
      return QString::fromStdString(file.change);
    case SizeRole:
      return QVariant::fromValue(static_cast<qulonglong>(file.size));
    case Sha256Role:
      return QString::fromStdString(file.sha256);
    case DetailRole:
      return QString::fromStdString(file.detail);
    case BinaryRole:
      return file.kind == "binary";
    case ChangedRole:
      return file.change != "unchanged";
    case IndexRole:
      return static_cast<int>(row.index);
    default:
      return {};
  }
}

QHash<int, QByteArray> ReviewFileModel::roleNames() const {
  return {
      {PathRole, "path"},     {KindRole, "kind"},       {ChangeRole, "change"},
      {SizeRole, "size"},     {Sha256Role, "sha256"},   {DetailRole, "detail"},
      {BinaryRole, "binary"}, {ChangedRole, "changed"}, {IndexRole, "serviceIndex"},
  };
}
