#pragma once

#include "holonight_packages_domain/aur_status.h"
#include "holonight_packages_domain/aur_status_store.h"
#include "holonight_packages_domain/foreign_package_source.h"

#include <QMetaType>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace holonight_packages_aur {

class AurClient;

// external-sources-aur (DESIGN 5.5): the lookup of every installed foreign package, run on the AUR worker thread.
struct AurLookupOptions {
  std::shared_ptr<holonight_packages_domain::ForeignPackageSource> foreign;
  std::shared_ptr<holonight_packages_domain::AurStatusStore> store;
  holonight_packages_domain::VersionCompare compare;  // alpmVersionCompare in production
  std::function<bool()> enabled;                      // read before the lookup and before each request (D-10)
  std::function<std::int64_t()> now;                  // Unix seconds
};

struct LookupReport {
  std::map<std::string, std::uint32_t> external_updates;  // {"aur": n}; empty when disabled or n is 0 (REQ-F-011)
  bool wrote = false;                                     // aur-status.json was replaced
  std::string detail;                                     // for the log
};

// Not a QObject: AurEngine drives it with an AurClient on the same thread. One run at a time.
class AurLookupRunner {
 public:
  explicit AurLookupRunner(AurLookupOptions options);

  // REQ-F-023: at most kAurMaxNamesPerRequest names, and an info URL under kAurMaxUrlBytes less a 256-byte margin.
  [[nodiscard]] static std::vector<std::vector<std::string>> batches(std::span<const std::string> names);

  // Asynchronous: the batches are sent one after another; `done` runs once from the event loop.
  void run(AurClient& client, std::function<void(LookupReport)> done);
  // The counts of the stored file, without a request or a write; empty while disabled.
  [[nodiscard]] LookupReport loadStored() const;
  // REQ-F-054 (D-17), no request: reclassifies the stored entries against the current foreign packages and saves
  // the result. nullopt, with no write, when AUR is disabled, the list or the file cannot be read, or nothing changed.
  [[nodiscard]] std::optional<LookupReport> reevaluate();

 private:
  struct Run;
  void sendNext(const std::shared_ptr<Run>& run);
  void finish(const std::shared_ptr<Run>& run);

  AurLookupOptions options_;
};

}  // namespace holonight_packages_aur

Q_DECLARE_METATYPE(holonight_packages_aur::LookupReport)
