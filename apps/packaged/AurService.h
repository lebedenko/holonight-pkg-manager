#pragma once

#include "holonight_packages_application/remote_package_source.h"
#include "holonight_packages_backends/aur_lookup.h"
#include "holonight_packages_backends/aur_source.h"
#include "holonight_packages_domain/build_ports.h"

#include <QMap>
#include <QObject>
#include <QString>
#include <QThread>

#include <functional>
#include <memory>

struct AurServiceOptions {
  holonight_packages_aur::AurEngineOptions engine;  // engine.lookup.enabled re-reads the file (D-10)
  std::function<bool()> enabled;                    // the SourceSettings snapshot, for the descriptor
};

// external-sources-aur (DESIGN 5.6, 7): the AUR of holonight-packaged. Main thread; owns the "aur" worker thread with
// the AurEngine, so a lookup or a search never blocks D-Bus (REQ-F-002) and the repository check never waits for the
// AUR (REQ-F-024). The pattern of ArchNewsService.
class AurService : public QObject, public holonight_packages_domain::AurInfoPort {
  Q_OBJECT

 public:
  explicit AurService(AurServiceOptions options, QObject* parent = nullptr);  // starts the thread
  ~AurService() override;                                                     // aborts a request in flight, joins
  AurService(const AurService&) = delete;
  AurService& operator=(const AurService&) = delete;
  AurService(AurService&&) = delete;
  AurService& operator=(AurService&&) = delete;

  [[nodiscard]] std::shared_ptr<holonight_packages_application::RemotePackageSource> source() const { return source_; }

  // aur-build-workflow DESIGN 5.6 (lookupInfo): one multiinfo request per batch on the "aur" thread, through the same
  // AurClient and RequestLimiter as the lookup and the search, so the daily budget is shared. Callable from any thread
  // with an event loop; `done` runs on the caller's loop. Answers that the engine drops at shutdown are not sent.
  void lookup(std::vector<std::string> names, Done done) override;

 public slots:
  // Connected to UpdateCheckService::checkStarted: one lookup per started check; requests during a lookup coalesce
  // into one follow-up (REQ-F-022).
  void onCheckStarted();
  // Connected to UpdateMonitor::evaluationFinished: reclassifies the stored status against the installed foreign
  // packages, with no request, and republishes the counts when they changed (REQ-F-054, D-17).
  void onLocalPackagesChanged();
  // Once at start and on each settings change: the stored counts (empty while disabled), no request, no write.
  void publishStored();

 signals:
  void externalUpdatesChanged(const QMap<QString, uint>& counts);  // main thread
  void lookupFinished(const holonight_packages_aur::LookupReport& report);
  void reevaluated(const holonight_packages_aur::LookupReport& report);

 private:
  void publish(const holonight_packages_aur::LookupReport& report);

  QObject reply_relay_;
  std::function<bool()> enabled_;
  QThread thread_;
  holonight_packages_aur::AurEngine* engine_;  // lives on thread_; deleted there
  std::shared_ptr<holonight_packages_application::RemotePackageSource> source_;
};
