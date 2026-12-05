#include "SourceListModel.h"

#include "SourcesClient.h"

#include <algorithm>
#include <string>
#include <utility>

using holonight_packages_domain::SourceDescriptor;
using holonight_packages_domain::SourceTrust;

SourceListModel::SourceListModel(SourcesClient* client, QObject* parent)
    : QAbstractListModel(parent), client_(client), descriptors_{repositoriesDescriptor()} {
  if (client_) {
    connect(client_, &SourcesClient::descriptorsChanged, this, &SourceListModel::reload);
    reload();
  }
}

SourceDescriptor SourceListModel::repositoriesDescriptor() {
  return {
      .id = std::string(kRepositoriesId),
      .label = "Repositories",
      .available = true,
      .unavailable_reason = {},
      .trust = SourceTrust::Distribution,
      .remote = false,
      .has_details = false,
      .can_install = false,
      .trust_notice = {},
      .updates_note = {},
      .install_note = {},
  };
}

void SourceListModel::reload() {
  std::vector<SourceDescriptor> next = client_ ? client_->descriptors() : std::vector<SourceDescriptor>{};
  const auto repositories = std::ranges::find(next, kRepositoriesId, &SourceDescriptor::id);
  if (repositories == next.end()) {
    next.insert(next.begin(), repositoriesDescriptor());
  } else if (repositories != next.begin()) {
    std::rotate(next.begin(), repositories, std::next(repositories));  // repositories always first
  }
  if (next == descriptors_) {
    return;
  }
  const bool count_changed = next.size() != descriptors_.size();
  beginResetModel();
  descriptors_ = std::move(next);
  endResetModel();
  if (count_changed) {
    emit countChanged();
  }
  emit sourcesChanged();
}

std::optional<SourceDescriptor> SourceListModel::find(std::string_view source_id) const {
  const auto found = std::ranges::find(descriptors_, source_id, &SourceDescriptor::id);
  return found == descriptors_.end() ? std::nullopt : std::optional<SourceDescriptor>(*found);
}

int SourceListModel::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : count(); }

QVariant SourceListModel::data(const QModelIndex& index, int role) const {
  if (!index.isValid() || index.row() < 0 || index.row() >= count()) {
    return {};
  }
  const SourceDescriptor& source = descriptors_[static_cast<std::size_t>(index.row())];
  switch (role) {
    case SourceIdRole:
      return QString::fromStdString(source.id);
    case Qt::DisplayRole:
    case LabelRole:
      return QString::fromStdString(source.label);
    case AvailableRole:
      return source.available;
    case UnavailableReasonRole:
      return QString::fromStdString(source.unavailable_reason);
    case TrustRole:
      return source.trust == SourceTrust::Distribution ? QStringLiteral("distribution") : QStringLiteral("community");
    case RemoteRole:
      return source.remote;
    case HasDetailsRole:
      return source.has_details;
    case CanInstallRole:
      return source.can_install;
    case TrustNoticeRole:
      return QString::fromStdString(source.trust_notice);
    case UpdatesNoteRole:
      return QString::fromStdString(source.updates_note);
    case InstallNoteRole:
      return QString::fromStdString(source.install_note);
    default:
      return {};
  }
}

QHash<int, QByteArray> SourceListModel::roleNames() const {
  return {
      {SourceIdRole, "sourceId"},
      {LabelRole, "label"},
      {AvailableRole, "available"},
      {UnavailableReasonRole, "unavailableReason"},
      {TrustRole, "trust"},
      {RemoteRole, "remote"},
      {HasDetailsRole, "hasDetails"},
      {CanInstallRole, "canInstall"},
      {TrustNoticeRole, "trustNotice"},
      {UpdatesNoteRole, "updatesNote"},
      {InstallNoteRole, "installNote"},
  };
}
