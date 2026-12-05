#pragma once

#include "holonight_packages_domain/external_source.h"

#include <QAbstractListModel>
#include <QPointer>
#include <QtQmlIntegration/qqmlintegration.h>

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

class SourcesClient;

// external-sources-aur (DESIGN 5.2, 5.7, REQ-F-034, REQ-C-005): the Explore source selector. Always starts with
// "repositories": the service's own entry when it sends one, otherwise a synthesised entry, so an absent or older
// service leaves exactly one segment and no error.
class SourceListModel : public QAbstractListModel {
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE("SourceListModel is provided by the application")
  Q_PROPERTY(int count READ count NOTIFY countChanged)

 public:
  static constexpr std::string_view kRepositoriesId = "repositories";

  // NOLINTNEXTLINE(cppcoreguidelines-use-enum-class): Qt model role constants.
  enum Role : std::uint16_t {
    SourceIdRole = Qt::UserRole + 1,
    LabelRole,
    AvailableRole,
    UnavailableReasonRole,
    TrustRole,
    RemoteRole,
    HasDetailsRole,
    CanInstallRole,
    TrustNoticeRole,
    UpdatesNoteRole,
    InstallNoteRole,
  };

  explicit SourceListModel(SourcesClient* client, QObject* parent = nullptr);

  [[nodiscard]] static holonight_packages_domain::SourceDescriptor repositoriesDescriptor();

  [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
  [[nodiscard]] QHash<int, QByteArray> roleNames() const override;
  [[nodiscard]] int count() const { return static_cast<int>(descriptors_.size()); }

  [[nodiscard]] const std::vector<holonight_packages_domain::SourceDescriptor>& descriptors() const {
    return descriptors_;
  }
  [[nodiscard]] std::optional<holonight_packages_domain::SourceDescriptor> find(std::string_view source_id) const;

 signals:
  void countChanged();
  void sourcesChanged();

 private:
  void reload();

  QPointer<SourcesClient> client_;
  std::vector<holonight_packages_domain::SourceDescriptor> descriptors_;
};
