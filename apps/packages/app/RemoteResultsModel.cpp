#include "RemoteResultsModel.h"

#include <QVariantList>

#include <utility>

using holonight_packages_domain::ExternalRecord;
using holonight_packages_domain::ExternalSearchResult;
using holonight_packages_domain::RecordLink;
using holonight_packages_domain::SourceTrust;

void RemoteResultsModel::setResult(ExternalSearchResult result, const QString& source_label) {
  holonight_packages_domain::sortRecordsByRank(result.records);
  total_ = static_cast<int>(result.records.size());
  if (result.records.size() > static_cast<std::size_t>(kMaxRows)) {
    result.records.resize(static_cast<std::size_t>(kMaxRows));
  }
  beginResetModel();
  records_ = std::move(result.records);
  source_label_ = source_label;
  endResetModel();
  emit resultChanged();
}

void RemoteResultsModel::clear() { setResult({}, {}); }

void RemoteResultsModel::setLocalForeignNames(QSet<QString> names) {
  local_foreign_names_ = std::move(names);
  if (!records_.empty()) {
    emit dataChanged(index(0), index(count() - 1), {InstalledRole});
  }
}

QString RemoteResultsModel::capText() const {
  // REQ-F-036: exactly this text, only when the result holds more than the shown rows.
  return total_ > kMaxRows ? QStringLiteral("Showing %1 of %2 — refine your search").arg(kMaxRows).arg(total_)
                           : QString();
}

const ExternalRecord* RemoteResultsModel::record(int row) const {
  return row >= 0 && row < count() ? &records_[static_cast<std::size_t>(row)] : nullptr;
}

bool RemoteResultsModel::installed(const ExternalRecord& record) const {
  return record.installed ||
         (record.trust == SourceTrust::Community && local_foreign_names_.contains(QString::fromStdString(record.name)));
}

int RemoteResultsModel::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : count(); }

QVariant RemoteResultsModel::data(const QModelIndex& index, int role) const {
  const ExternalRecord* found = index.isValid() ? record(index.row()) : nullptr;
  if (found == nullptr) {
    return {};
  }
  switch (role) {
    case Qt::DisplayRole:
    case NameRole:
      return QString::fromStdString(found->name);
    case VersionRole:
      return QString::fromStdString(found->version);
    case DescriptionRole:
      return QString::fromStdString(found->description);
    case TrustRole:
      return found->trust == SourceTrust::Distribution ? QStringLiteral("distribution") : QStringLiteral("community");
    case SourceLabelRole:
      return source_label_;
    case OutOfDateRole:
      return found->out_of_date;
    case OrphanRole:
      return found->orphan;
    case InstalledRole:
      return installed(*found);
    case LinksRole: {
      QVariantList links;
      for (const RecordLink& link : found->links) {
        links.push_back(QVariantMap{
            {QStringLiteral("label"), QString::fromStdString(link.label)},
            {QStringLiteral("url"), QString::fromStdString(link.url)},
        });
      }
      return links;
    }
    case RecordIdRole:
      return QString::fromStdString(found->id);
    default:
      return {};
  }
}

QVariantMap RemoteResultsModel::rowMap(int row) const {
  QVariantMap map;
  if (record(row) == nullptr) {
    return map;
  }
  const auto names = roleNames();
  for (auto it = names.cbegin(); it != names.cend(); ++it) {
    map.insert(QString::fromUtf8(it.value()), data(index(row), it.key()));
  }
  return map;
}

QHash<int, QByteArray> RemoteResultsModel::roleNames() const {
  return {
      {NameRole, "name"},         {VersionRole, "version"},         {DescriptionRole, "description"},
      {TrustRole, "trust"},       {SourceLabelRole, "sourceLabel"}, {OutOfDateRole, "outOfDate"},
      {OrphanRole, "orphan"},     {InstalledRole, "installed"},     {LinksRole, "links"},
      {RecordIdRole, "recordId"},
  };
}
