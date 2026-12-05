#pragma once

#include "holonight_packages_domain/aur_status.h"

#include <QObject>
#include <QPointer>
#include <QString>
#include <QVariantMap>

#include <filesystem>
#include <memory>
#include <optional>

class SourceListModel;
namespace holonight_packages_application {
class UpdatePathWatcher;
}

// external-sources-aur (DESIGN 5.7, 8, REQ-F-032, REQ-F-033, REQ-F-038): the presentation of a foreign package's AUR
// status on the Installed page. It reads the cached status (set from AurStatusReader) alongside local settings and the
// source list; it holds no client, so opening the details of a package can never make a request.
class ForeignStatusPresenter : public QObject {
  Q_OBJECT

 public:
  explicit ForeignStatusPresenter(SourceListModel* sources = nullptr, QObject* parent = nullptr);
  ~ForeignStatusPresenter() override;
  ForeignStatusPresenter(const ForeignStatusPresenter&) = delete;
  ForeignStatusPresenter& operator=(const ForeignStatusPresenter&) = delete;
  ForeignStatusPresenter(ForeignStatusPresenter&&) = delete;
  ForeignStatusPresenter& operator=(ForeignStatusPresenter&&) = delete;

  void watchSettings(const std::optional<std::filesystem::path>& config);
  void setStatus(std::optional<holonight_packages_domain::AurStatus> status);

  // "AUR" for AurUpdate, UpToDate, InstalledNewer and Development; "Foreign" otherwise, also while the AUR is disabled
  // or without a status file. Official packages are not asked.
  [[nodiscard]] QString originLabel(const QString& name) const;
  // originLabel, statusText, maintainerText, outOfDateText, lastCheckedText, stale and links ({label, url}, https
  // only).
  [[nodiscard]] QVariantMap status(const QString& name, const QString& local_version) const;

 signals:
  void changed();

 private:
  [[nodiscard]] const holonight_packages_domain::AurEntry* entry(const QString& name) const;
  // The reason while the service lists the AUR as unavailable; empty otherwise.
  [[nodiscard]] QString unavailableReason() const;

  void setAurEnabled(bool enabled);

  std::unique_ptr<holonight_packages_application::UpdatePathWatcher> settings_watcher_;
  bool aur_enabled_ = true;
  QPointer<SourceListModel> sources_;
  std::optional<holonight_packages_domain::AurStatus> status_;
};
