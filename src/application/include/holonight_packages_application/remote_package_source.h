#pragma once

#include "holonight_packages_domain/external_source.h"

#include <chrono>
#include <cstddef>
#include <expected>
#include <functional>
#include <optional>
#include <string>

class QObject;

namespace holonight_packages_application {

// external-sources-aur (DESIGN 5.3): the outcomes of the interactive calls of a source.
using SearchOutcome =
    std::expected<holonight_packages_domain::ExternalSearchResult, holonight_packages_domain::SourceError>;
using DetailsOutcome =
    std::expected<holonight_packages_domain::ExternalDetails, holonight_packages_domain::SourceError>;

// Acknowledged on the service thread. A refusal has no start timestamp.
using TransportAdmission = std::function<void(std::optional<std::chrono::steady_clock::time_point>)>;

// Applied by the service only to a source whose descriptor says remote (REQ-F-008, REQ-F-025, REQ-F-027).
struct InteractivePolicy {
  std::chrono::milliseconds min_spacing{0};  // between the starts of two interactive requests of the source
  std::size_t min_query_length = 0;          // shorter queries are refused with InvalidArgument, without a call
};

// The port of every non-local source. AurSource is the only implementation in src and apps (REQ-F-003); the fake
// source is defined under tests/ only.
class RemotePackageSource {
 public:
  RemotePackageSource() = default;
  RemotePackageSource(const RemotePackageSource&) = delete;
  RemotePackageSource(RemotePackageSource&&) = delete;
  RemotePackageSource& operator=(const RemotePackageSource&) = delete;
  RemotePackageSource& operator=(RemotePackageSource&&) = delete;
  virtual ~RemotePackageSource();

  // Thread-safe snapshot.
  [[nodiscard]] virtual holonight_packages_domain::SourceDescriptor descriptor() const = 0;
  [[nodiscard]] virtual InteractivePolicy interactivePolicy() const { return {}; }

  // Both return immediately. `done` is invoked exactly once, queued onto the event loop of `reply_context`'s thread,
  // never from inside the call (REQ-F-002). A disabled or unavailable source completes with the error and makes no
  // request.
  virtual void search(std::string query, QObject* reply_context, std::function<void(SearchOutcome)> done,
                      TransportAdmission admission = {}) = 0;
  virtual void details(std::string record_id, QObject* reply_context, std::function<void(DetailsOutcome)> done,
                       TransportAdmission admission = {}) = 0;
};

}  // namespace holonight_packages_application
