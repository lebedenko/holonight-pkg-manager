#pragma once

#include "holonight_packages_build/log_buffer.h"
#include "holonight_packages_build_runner/build_engine.h"
#include "holonight_packages_domain/build_types.h"

#include <QObject>
#include <QString>
#include <QThread>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The log lines that Attach returns (DESIGN 5.1).
struct AttachLines {
  std::uint64_t next_seq = 0;
  std::uint32_t dropped = 0;
  std::vector<holonight_packages_domain::BuildLogLine> lines;
  bool live = false;
};

// aur-build-workflow DESIGN 5.5, 7: owns the "build" thread and the BuildEngine on it (the pattern of AurService).
// Every engine call is queued to that thread and answered on the main thread. The engine's state changes and log lines
// also update a snapshot under a mutex, so ListBuilds, Attach and GetArtifacts answer at once even while a git step
// blocks the build thread (REQ-F-062).
class BuildHost : public QObject {
  Q_OBJECT

 public:
  using Engine = holonight_packages_build_runner::BuildEngine;

  explicit BuildHost(holonight_packages_build_runner::BuildEngineOptions options, QObject* parent = nullptr);
  ~BuildHost() override;  // stops a running unit, deletes the engine on its thread, joins
  BuildHost(const BuildHost&) = delete;
  BuildHost& operator=(const BuildHost&) = delete;
  BuildHost(BuildHost&&) = delete;
  BuildHost& operator=(BuildHost&&) = delete;

  // Step 8: recovery and the first snapshot, on the build thread; returns when done (before any call is served).
  void recover();

  // Runs `work` on the build thread and `done` with its value on the main thread.
  template <typename T>
  void call(std::function<T(Engine&)> work, std::function<void(T)> done);
  // For engine calls that answer later (Plan): `work` gets a reply function to call on the build thread.
  template <typename T>
  void callLater(std::function<void(Engine&, std::function<void(T)>)> work, std::function<void(T)> done);
  // Thread-safe: interrupts the git step of the active build.
  void interrupt();

  // The snapshot (main thread).
  [[nodiscard]] std::vector<holonight_packages_domain::BuildSummary> summaries() const;
  [[nodiscard]] std::optional<holonight_packages_domain::BuildSummary> summary(std::string_view build) const;
  // nullopt for an unknown build. The running build's buffer, else the tail of its kept log.
  [[nodiscard]] std::optional<AttachLines> attach(std::string_view build, std::uint64_t after) const;
  // The outputs of a ready or installing build; nullopt when there are none.
  [[nodiscard]] std::optional<std::vector<holonight_packages_domain::BuildOutput>> outputs(
      std::string_view build) const;

 signals:
  // Main thread, after the snapshot was updated.
  void stateChanged(const holonight_packages_domain::BuildSummary& summary);
  void logLine(const QString& build, const holonight_packages_domain::BuildLogLine& line);

 private:
  void post(std::function<void()> work);
  void onStateChanged(const holonight_packages_domain::BuildRecord& record);              // build thread
  void onLogLine(std::string_view build, const holonight_packages_build::LogLine& line);  // build thread
  void refreshSnapshot();                                                                 // build thread

  holonight_packages_build::BuildLimits limits_;
  std::shared_ptr<holonight_packages_domain::BuildStore> store_;
  QThread thread_;
  QObject* context_;  // lives on thread_; deleted there
  std::unique_ptr<Engine> engine_;

  mutable std::mutex mutex_;
  std::map<std::string, holonight_packages_domain::BuildSummary, std::less<>> summaries_;
  std::map<std::string, std::vector<holonight_packages_domain::BuildOutput>, std::less<>> outputs_;
  std::string live_build_;
  std::unique_ptr<holonight_packages_build::LogBuffer> live_log_;
};

template <typename T>
void BuildHost::call(std::function<T(Engine&)> work, std::function<void(T)> done) {
  post([this, work = std::move(work), done = std::move(done)] {
    auto value = std::make_shared<T>(work(*engine_));
    refreshSnapshot();  // a call may prune or sweep records without a state change
    QMetaObject::invokeMethod(this, [done, value] { done(std::move(*value)); }, Qt::QueuedConnection);
  });
}

template <typename T>
void BuildHost::callLater(std::function<void(Engine&, std::function<void(T)>)> work, std::function<void(T)> done) {
  post([this, work = std::move(work), done = std::move(done)] {
    work(*engine_, [this, done](T answer) {
      auto value = std::make_shared<T>(std::move(answer));
      QMetaObject::invokeMethod(this, [done, value] { done(std::move(*value)); }, Qt::QueuedConnection);
    });
  });
}
