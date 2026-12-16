#include "ExternalUpdatesModel.h"

#include "SourceListModel.h"
#include "UpdateStatusPresentation.h"

#include <QVariantMap>

#include <utility>

using holonight_packages_domain::AurClassification;
using holonight_packages_domain::AurEntry;

namespace {

constexpr auto kAurId = "aur";

}  // namespace

// Only AUR updates are listed; InstalledNewer, Development and NotFound offer nothing (REQ-F-017).
void ExternalUpdatesModel::addAurItems(Group& group, const holonight_packages_domain::AurStatus& status) {
  QString stale_error;
  for (const AurEntry& entry : status.entries) {
    if (entry.classification != AurClassification::AurUpdate) {
      continue;
    }
    group.items.push_back(QVariantMap{
        {QStringLiteral("name"), QString::fromStdString(entry.name)},
        {QStringLiteral("installedVersion"), QString::fromStdString(entry.installed_version)},
        {QStringLiteral("newVersion"), QString::fromStdString(entry.aur_version)},
        {QStringLiteral("stale"), !entry.last_error.empty()},
        {QStringLiteral("action"), group.action},
    });
    if (stale_error.isEmpty() && !entry.last_error.empty()) {
      stale_error = QString::fromStdString(entry.last_error);
    }
  }
  if (!stale_error.isEmpty()) {
    group.stale_text = QStringLiteral("Some %1 data may be out of date: %2").arg(group.label, stale_error);
  }
}

ExternalUpdatesModel::ExternalUpdatesModel(UpdateStatusPresentation* status, SourceListModel* sources, QObject* parent)
    : QAbstractListModel(parent), status_client_(status), sources_(sources) {
  if (status_client_) {
    connect(status_client_, &UpdateStatusPresentation::externalUpdatesChanged, this, &ExternalUpdatesModel::rebuild);
  }
  if (sources_) {
    connect(sources_, &SourceListModel::sourcesChanged, this, &ExternalUpdatesModel::rebuild);
  }
  rebuild();
}

void ExternalUpdatesModel::setStatus(std::optional<holonight_packages_domain::AurStatus> status) {
  if (status == aur_status_) {
    return;
  }
  aur_status_ = std::move(status);
  rebuild();
}

void ExternalUpdatesModel::rebuild() {
  std::vector<Group> next;
  if (status_client_) {
    const auto& counts = status_client_->externalUpdates();
    for (auto it = counts.cbegin(); it != counts.cend(); ++it) {
      if (it.value() == 0) {
        continue;  // REQ-F-011: a source with no update has no group
      }
      Group group{.source_id = it.key(), .label = it.key(), .count = it.value()};
      if (const auto descriptor = sources_ ? sources_->find(it.key().toStdString()) : std::nullopt) {
        group.label = QString::fromStdString(descriptor->label);
        group.note = QString::fromStdString(descriptor->updates_note);
        if (descriptor->can_install) {
          group.action = QLatin1String(kUpdateAction);
        }
      }
      if (it.key() == QLatin1String(kAurId) && aur_status_) {
        addAurItems(group, *aur_status_);
        if (!group.action.isEmpty() && !group.items.isEmpty()) {
          group.bulk_action = QLatin1String(kBulkAction);
        }
      }
      next.push_back(std::move(group));
    }
  }
  const bool count_changed = next.size() != groups_.size();
  beginResetModel();
  groups_ = std::move(next);
  endResetModel();
  if (count_changed) {
    emit countChanged();
  }
}

int ExternalUpdatesModel::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : count(); }

QVariant ExternalUpdatesModel::data(const QModelIndex& index, int role) const {
  if (!index.isValid() || index.row() < 0 || index.row() >= count()) {
    return {};
  }
  const Group& group = groups_[static_cast<std::size_t>(index.row())];
  switch (role) {
    case SourceIdRole:
      return group.source_id;
    case Qt::DisplayRole:
    case LabelRole:
      return group.label;
    case CountRole:
      return group.count;
    case NoteRole:
      return group.note;
    case StaleRole:
      return !group.stale_text.isEmpty();
    case StaleTextRole:
      return group.stale_text;
    case ActionRole:
      return group.action;
    case ItemsRole:
      return group.items;
    case BulkActionRole:
      return group.bulk_action;
    default:
      return {};
  }
}

QHash<int, QByteArray> ExternalUpdatesModel::roleNames() const {
  return {
      {SourceIdRole, "sourceId"}, {LabelRole, "label"},   {CountRole, "count"},
      {NoteRole, "note"},         {StaleRole, "stale"},   {StaleTextRole, "staleText"},
      {ItemsRole, "items"},       {ActionRole, "action"}, {BulkActionRole, "bulkAction"},
  };
}
