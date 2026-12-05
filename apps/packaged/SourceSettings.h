#pragma once

#include "holonight_packages_application/update_path_watcher.h"

#include <QObject>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>

// external-sources-aur (DESIGN 5.6, 6.4, D-10): the `[aur] enabled` setting of holonight-packaged. Main thread.
// aurEnabled() is a lock-free snapshot that any thread may read; reload() re-reads the file on every watcher event and
// emits changed() only when the value differs, so one edit produces one SourcesChanged (REQ-F-009).
class SourceSettings : public QObject {
  Q_OBJECT

 public:
  explicit SourceSettings(std::optional<std::filesystem::path> config,
                          std::chrono::milliseconds debounce = std::chrono::milliseconds{500},
                          QObject* parent = nullptr);

  // Starts watching the file (and its missing ancestors).
  void start();

  [[nodiscard]] bool aurEnabled() const { return aur_enabled_->load(); }
  // The snapshot as a callable that outlives this object (for AurSource on any thread).
  [[nodiscard]] std::function<bool()> aurEnabledSnapshot() const;
  // Re-reads the file on every call, from any thread (D-10: read before each outbound request).
  [[nodiscard]] std::function<bool()> aurEnabledProbe() const;

 public slots:
  void reload();

 signals:
  void changed();

 private:
  std::optional<std::filesystem::path> config_;
  std::shared_ptr<std::atomic<bool>> aur_enabled_;
  std::unique_ptr<holonight_packages_application::UpdatePathWatcher> watcher_;
  std::string last_warning_;
};
