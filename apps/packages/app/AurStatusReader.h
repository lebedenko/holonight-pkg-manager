#pragma once

#include "holonight_packages_domain/aur_status_store.h"

#include <QFileSystemWatcher>
#include <QFutureWatcher>
#include <QObject>
#include <QTimer>

#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>

// external-sources-aur (DESIGN 5.7): read-only view of aur-status.json, which only holonight-packaged writes. The
// pattern of SnapshotFileReader: the store is held const, so the GUI can never write the file; a missing or invalid
// file reads as no status. Loads run on a worker thread.
class AurStatusReader : public QObject {
  Q_OBJECT

 public:
  AurStatusReader(std::shared_ptr<const holonight_packages_domain::AurStatusStore> store, std::filesystem::path file,
                  std::chrono::milliseconds debounce = std::chrono::milliseconds{150}, QObject* parent = nullptr);

  // Arms the watcher and requests the first read.
  void start();
  void readNow();
  [[nodiscard]] const std::optional<holonight_packages_domain::AurStatus>& latest() const { return latest_; }

 signals:
  // The status changed, including to "none".
  void statusChanged();

 private:
  using Status = std::optional<holonight_packages_domain::AurStatus>;

  void armWatcher();
  void onReadFinished();
  void onFilesystemChanged();

  std::shared_ptr<const holonight_packages_domain::AurStatusStore> store_;
  std::filesystem::path file_;
  QFileSystemWatcher watcher_;
  QTimer debounce_;
  QFutureWatcher<Status> read_watcher_;
  Status latest_;
  bool reading_ = false;
  bool superseded_ = false;
};
