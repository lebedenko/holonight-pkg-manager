#include "BatchChecklistModel.h"

#include <QString>

#include <algorithm>
#include <numeric>

namespace {

QStringList toQStringList(const std::vector<std::string>& names) {
  QStringList list;
  list.reserve(static_cast<qsizetype>(names.size()));
  for (const std::string& name : names) {
    list.push_back(QString::fromStdString(name));
  }
  return list;
}

}  // namespace

BatchChecklistModel::BatchChecklistModel(QObject* parent) : QAbstractListModel(parent) {}

void BatchChecklistModel::setCandidates(const std::vector<holonight_packages_domain::CandidateSummary>& candidates) {
  const bool count_changed = candidates.size() != rows_.size();
  beginResetModel();
  rows_.clear();
  rows_.reserve(candidates.size());
  for (const auto& candidate : candidates) {
    rows_.push_back({.candidate = candidate, .checked = !candidate.candidate.disabled});  // REQ-F-003, REQ-F-006
  }
  endResetModel();
  if (count_changed) {
    emit countChanged();
  }
  emit checkedChanged();
}

void BatchChecklistModel::setChecked(int row, bool checked) {
  if (row < 0 || row >= count()) {
    return;
  }
  Row& entry = rows_[static_cast<std::size_t>(row)];
  if (entry.candidate.candidate.disabled || entry.checked == checked) {
    return;
  }
  entry.checked = checked;
  const QModelIndex changed = index(row);
  emit dataChanged(changed, changed, {CheckedRole});
  emit checkedChanged();
}

int BatchChecklistModel::checkedCount() const {
  return static_cast<int>(std::ranges::count(rows_, true, &Row::checked));
}

int BatchChecklistModel::fileCount() const {
  return std::accumulate(rows_.begin(), rows_.end(), 0, [](int sum, const Row& row) {
    return sum + (row.checked ? static_cast<int>(row.candidate.candidate.pkgnames.size()) : 0);
  });
}

std::vector<std::string> BatchChecklistModel::checkedList() const {
  std::vector<std::string> pkgbases;
  for (const Row& row : rows_) {
    if (row.checked) {
      pkgbases.push_back(row.candidate.candidate.pkgbase);
    }
  }
  return pkgbases;
}

QStringList BatchChecklistModel::checkedPkgbases() const { return toQStringList(checkedList()); }

int BatchChecklistModel::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : count(); }

QVariant BatchChecklistModel::data(const QModelIndex& index, int role) const {
  if (!index.isValid() || index.row() < 0 || index.row() >= count()) {
    return {};
  }
  const Row& row = rows_[static_cast<std::size_t>(index.row())];
  const auto& candidate = row.candidate.candidate;
  switch (role) {
    case Qt::DisplayRole:
    case PkgbaseRole:
      return QString::fromStdString(candidate.pkgbase);
    case PkgnamesRole:
      return toQStringList(candidate.pkgnames);
    case InstalledVersionRole:
      return QString::fromStdString(candidate.installed_version);
    case AurVersionRole:
      return QString::fromStdString(candidate.aur_version);
    case CheckedRole:
      return row.checked;
    case EligibleRole:
      return !candidate.disabled;
    case ReasonTextRole:
      return QString::fromStdString(row.candidate.reason_text);
    default:
      return {};
  }
}

QHash<int, QByteArray> BatchChecklistModel::roleNames() const {
  return {
      {PkgbaseRole, "pkgbase"},       {PkgnamesRole, "pkgnames"}, {InstalledVersionRole, "installedVersion"},
      {AurVersionRole, "aurVersion"}, {CheckedRole, "checked"},   {EligibleRole, "eligible"},
      {ReasonTextRole, "reasonText"},
  };
}
