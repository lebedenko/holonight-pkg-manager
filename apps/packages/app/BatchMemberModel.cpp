#include "BatchMemberModel.h"

#include <QString>
#include <QStringList>

#include <algorithm>
#include <utility>

namespace {

bool contains(const std::vector<std::string>& names, const std::string& name) {
  return std::ranges::find(names, name) != names.end();
}

}  // namespace

BatchMemberModel::BatchMemberModel(QObject* parent) : QAbstractListModel(parent) {}

void BatchMemberModel::setMembers(const holonight_packages_domain::BatchSummary& batch,
                                  const std::vector<std::string>& checked, const std::vector<std::string>& flagged) {
  std::vector<Row> rows;
  rows.reserve(batch.members.size());
  for (const auto& member : batch.members) {
    rows.push_back({
        .member = member,
        .current = !batch.current.empty() && member.pkgbase == batch.current,
        .checked = contains(checked, member.pkgbase),
        .flagged = contains(flagged, member.pkgbase),
    });
  }
  if (rows == rows_) {
    return;
  }
  if (rows.size() == rows_.size()) {
    rows_ = std::move(rows);
    emit dataChanged(index(0), index(count() - 1));
    emit membersChanged();
    return;
  }
  beginResetModel();
  rows_ = std::move(rows);
  endResetModel();
  emit countChanged();
  emit membersChanged();
}

QVariantMap BatchMemberModel::stateCounts() const {
  QVariantMap counts;
  for (const Row& row : rows_) {
    const auto name = QString::fromStdString(std::string(holonight_packages_domain::memberStateName(row.member.state)));
    counts[name] = counts.value(name).toInt() + 1;
  }
  return counts;
}

QString BatchMemberModel::stateText(holonight_packages_domain::MemberState state) {
  using holonight_packages_domain::MemberState;
  switch (state) {
    case MemberState::Queued:
      return tr("Waiting");
    case MemberState::Checking:
      return tr("Checking");
    case MemberState::Refused:
      return tr("Refused");
    case MemberState::Pending:
      return tr("Waiting for review");
    case MemberState::Approved:
      return tr("Approved");
    case MemberState::Dropped:
      return tr("Dropped");
    case MemberState::Building:
      return tr("Building");
    case MemberState::Built:
      return tr("Built");
    case MemberState::Failed:
      return tr("Failed");
    case MemberState::Skipped:
      return tr("Skipped");
    case MemberState::Cancelled:
      return tr("Cancelled");
    case MemberState::Installing:
      return tr("Installing");
    case MemberState::Installed:
      return tr("Installed");
  }
  return {};
}

void BatchMemberModel::setChecked(int row, bool checked) {
  if (row >= 0 && row < count()) {
    emit checkRequested(QString::fromStdString(rows_[static_cast<std::size_t>(row)].member.pkgbase), checked);
  }
}

int BatchMemberModel::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : count(); }

QVariant BatchMemberModel::data(const QModelIndex& index, int role) const {
  if (!index.isValid() || index.row() < 0 || index.row() >= count()) {
    return {};
  }
  const Row& row = rows_[static_cast<std::size_t>(index.row())];
  switch (role) {
    case Qt::DisplayRole:
    case PkgbaseRole:
      return QString::fromStdString(row.member.pkgbase);
    case PkgnamesRole: {
      QStringList names;
      names.reserve(static_cast<qsizetype>(row.member.pkgnames.size()));
      for (const std::string& name : row.member.pkgnames) {
        names.push_back(QString::fromStdString(name));
      }
      return names;
    }
    case StateRole:
      return QString::fromStdString(std::string(holonight_packages_domain::memberStateName(row.member.state)));
    case StateTextRole:
      return stateText(row.member.state);
    case ReasonTextRole:
      return QString::fromStdString(row.member.reason_text);
    case InstalledVersionRole:
      return QString::fromStdString(row.member.installed_version);
    case NewVersionRole:
      return QString::fromStdString(row.member.new_version);
    case CurrentRole:
      return row.current;
    case CheckedRole:
      return row.checked;
    case FlaggedRole:
      return row.flagged;
    default:
      return {};
  }
}

QHash<int, QByteArray> BatchMemberModel::roleNames() const {
  return {
      {PkgbaseRole, "pkgbase"},       {PkgnamesRole, "pkgnames"},     {StateRole, "memberState"},
      {StateTextRole, "stateText"},   {ReasonTextRole, "reasonText"}, {InstalledVersionRole, "installedVersion"},
      {NewVersionRole, "newVersion"}, {CurrentRole, "current"},       {CheckedRole, "checked"},
      {FlaggedRole, "flagged"},
  };
}
