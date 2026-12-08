#pragma once

#include "holonight_packages_application/remote_package_source.h"
#include "holonight_packages_backends/aur_client.h"
#include "holonight_packages_backends/aur_lookup.h"
#include "holonight_packages_backends/aur_rpc_parser.h"
#include "holonight_packages_domain/aur_status.h"
#include "holonight_packages_domain/external_source.h"

#include <QObject>
#include <QPointer>

#include <chrono>
#include <expected>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace holonight_packages_aur {

struct InfoRequest;  // one lookupInfo call in flight

// external-sources-aur (DESIGN 5.4, 8): everything about the AUR that a user reads is produced here, as data.
inline constexpr std::string_view kAurLabel = "AUR";
inline constexpr std::string_view kAurDisabledReason = "AUR is disabled";
inline constexpr std::string_view kAurNoCacheReason = "AUR needs a cache directory";
// aur-build-workflow DESIGN 8 (D-21, REQ-F-022): the four facts of the trust notice.
inline constexpr std::string_view kAurTrustNotice =
    "AUR packages are user-written build recipes. They are not reviewed by Arch Linux. Install scripts (.install "
    "files) and package files run or install as root when the package is installed. The build sandbox does not "
    "protect the install step. Read the recipe before you approve it.";
inline constexpr std::string_view kAurUpdatesNote =
    "Not part of Update system…. Update one package at a time from this list.";
inline constexpr std::string_view kAurInstallNote = "Building from the AUR is not available right now.";
inline constexpr std::chrono::milliseconds kAurMinSpacing{1000};  // REQ-F-027
inline constexpr std::size_t kAurMinQueryLength = 2;              // REQ-F-025

// The two links, stored once in aur-status.json (D-7); "{name}" and "{base}" are substituted percent-encoded.
[[nodiscard]] std::vector<holonight_packages_domain::AurLinkTemplate> aurLinkTemplates();
[[nodiscard]] holonight_packages_domain::SourceDescriptor aurDescriptor(bool has_cache_directory, bool enabled);
// The common fields of a record (DESIGN 5.4 "Record mapping").
[[nodiscard]] holonight_packages_domain::ExternalRecord toExternalRecord(const AurPackage& package);
// The display-only facts of Details (DESIGN 5.4 "Extras"); no code branches on them (REQ-F-007).
[[nodiscard]] std::vector<holonight_packages_domain::RecordExtra> aurExtras(const AurPackage& package);
// AurClient failures in the vocabulary of SourceError.
[[nodiscard]] holonight_packages_domain::SourceError toSourceError(const AurRequestFailure& failure);

struct AurEngineOptions {
  AurClientOptions client;
  AurLookupOptions lookup;  // lookup.enabled is also read before each interactive request (D-10)
};

// Lives on the AUR worker thread (DESIGN 5.6, 7). Lookups and interactive requests share one AurClient, so they share
// one RequestLimiter and one daily budget (REQ-NF-002). At most one lookup runs; requests during it coalesce into one
// follow-up lookup.
class AurEngine : public QObject {
  Q_OBJECT

 public:
  explicit AurEngine(AurEngineOptions options, QObject* parent = nullptr);
  ~AurEngine() override;
  AurEngine(const AurEngine&) = delete;
  AurEngine& operator=(const AurEngine&) = delete;
  AurEngine(AurEngine&&) = delete;
  AurEngine& operator=(AurEngine&&) = delete;

  // Engine thread only. `done` runs on the engine thread.
  void search(const std::string& query, std::function<void(holonight_packages_application::SearchOutcome)> done,
              TransportAdmission admission = {});
  void details(const std::string& record_id, std::function<void(holonight_packages_application::DetailsOutcome)> done,
               TransportAdmission admission = {});
  // aur-build-workflow DESIGN 5.6: the info records of `names` for a build plan, in batches sent one after another
  // through the shared client and limiter. `done` runs once on the engine thread; the error is the failure text.
  using InfoOutcome = std::expected<std::vector<AurPackage>, std::string>;
  void lookupInfo(std::vector<std::string> names, std::function<void(InfoOutcome)> done);

 public slots:
  void runLookup();
  // The stored counts (empty while disabled), with no request and no write; answered through storedLoaded.
  void loadStored();
  // REQ-F-054 (D-17): reclassifies the stored status after a local package change, without a request. Emits
  // reevaluated only when the status changed. During a lookup it runs once after the lookup finished.
  void reevaluate();

 signals:
  void lookupFinished(const holonight_packages_aur::LookupReport& report);
  void storedLoaded(const holonight_packages_aur::LookupReport& report);
  void reevaluated(const holonight_packages_aur::LookupReport& report);

 private:
  [[nodiscard]] bool enabled() const;
  void nextInfoBatch(const std::shared_ptr<InfoRequest>& request);

  std::function<bool()> enabled_;
  AurClient* client_ = nullptr;  // child of this
  AurLookupRunner runner_;
  bool lookup_running_ = false;
  bool lookup_pending_ = false;
  bool reevaluate_pending_ = false;
};

// The thread-safe facade over AurEngine, and the only RemotePackageSource in src and apps (REQ-F-003).
class AurSource final : public holonight_packages_application::RemotePackageSource {
 public:
  // `engine` is null when there is no cache directory: the source is then unavailable and never requests.
  AurSource(AurEngine* engine, std::function<bool()> enabled, QObject* relay, std::function<bool()> live_enabled = {});

  [[nodiscard]] holonight_packages_domain::SourceDescriptor descriptor() const override;
  [[nodiscard]] holonight_packages_application::InteractivePolicy interactivePolicy() const override;
  void search(std::string query, QObject* reply_context,
              std::function<void(holonight_packages_application::SearchOutcome)> done,
              TransportAdmission admission = {}) override;
  void details(std::string record_id, QObject* reply_context,
               std::function<void(holonight_packages_application::DetailsOutcome)> done,
               TransportAdmission admission = {}) override;

 private:
  template <typename Outcome, typename Call>
  void request(std::string argument, QObject* reply_context, std::function<void(Outcome)> done,
               TransportAdmission admission, Call call);

  QPointer<AurEngine> engine_;
  QPointer<QObject> relay_;
  std::function<bool()> live_enabled_;
  std::function<bool()> enabled_;
};

}  // namespace holonight_packages_aur
