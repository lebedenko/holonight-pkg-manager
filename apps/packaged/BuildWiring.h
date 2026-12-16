#pragma once

#include "BatchesAdaptor.h"
#include "BatchesService.h"
#include "BuildHost.h"
#include "BuildsAdaptor.h"
#include "BuildsService.h"

#include <QDBusConnection>
#include <QObject>

#include <filesystem>
#include <functional>
#include <memory>
#include <string>

class AurService;
class SourceSettings;
class UpdateStatusService;

// aur-build-workflow DESIGN 5.5: the Builds interface of holonight-packaged. It owns the host (and with it the "build"
// thread) and the request handler; the adaptor is a child of the exported object. Without a host every method answers
// build_unavailable. aur-bulk-update DESIGN 5.3: the Batches interface shares the host; without a batch store in the
// host its methods answer build_unavailable.
class BuildsInterface {
 public:
  using ConnectionGetter = std::function<QDBusConnection()>;

  // `exported` is the object at /org/holonight/Packages1; `host` may be null.
  BuildsInterface(QObject* exported, const ConnectionGetter& connection, std::unique_ptr<BuildHost> host,
                  LogTokenBucket bucket = LogTokenBucket());
  ~BuildsInterface();
  BuildsInterface(const BuildsInterface&) = delete;
  BuildsInterface& operator=(const BuildsInterface&) = delete;
  BuildsInterface(BuildsInterface&&) = delete;
  BuildsInterface& operator=(BuildsInterface&&) = delete;

  [[nodiscard]] BuildHost* host() const { return host_.get(); }
  [[nodiscard]] BuildsService* service() const { return service_.get(); }
  [[nodiscard]] BatchesService* batches() const { return batches_.get(); }

 private:
  std::unique_ptr<BuildHost> host_;
  std::unique_ptr<BuildsService> service_;
  std::unique_ptr<BatchesService> batches_;
  BuildsAdaptor* adaptor_ = nullptr;           // owned by the exported object
  BatchesAdaptor* batches_adaptor_ = nullptr;  // owned by the exported object
  std::unique_ptr<QObject> sweeper_;           // the artifact sweep timer
};

// The local-database adapters, made by main.cpp (the composition root that names libalpm, rule C-001).
struct BuildAdapters {
  std::shared_ptr<holonight_packages_domain::DependencyOracle> oracle;  // with its own connection cache
  std::shared_ptr<const holonight_packages_domain::InstallStateSource> installed;
  std::shared_ptr<const holonight_packages_domain::BuiltPackageReader> reader;
  holonight_packages_domain::VersionCompare compare;  // libalpm vercmp (aur-bulk-update REQ-F-010)
};

// The production wiring: the stores under the state and cache directories, the libalpm adapters (the oracle with its
// own connection cache), the sandbox probe, the unit manager over the session bus and the journal. `aur` null (no cache
// directory), no state directory or a rejected AUR override give the interface without a host.
[[nodiscard]] std::unique_ptr<BuildsInterface> wireBuilds(UpdateStatusService& service, AurService* aur,
                                                          const SourceSettings& settings, BuildAdapters adapters,
                                                          const QDBusConnection& bus);
