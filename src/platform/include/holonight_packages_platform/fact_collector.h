#pragma once

#include "holonight_packages_advisor/change.h"
#include "holonight_packages_advisor/host_facts.h"

#include <cstdint>
#include <expected>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>

namespace holonight_packages_platform {

enum class CollectPurpose : std::uint8_t { PreReport, Baseline, PostReport };

struct CollectContext {
  CollectPurpose purpose;
  std::span<const holonight_packages_advisor::Change> changes;
  holonight_packages_advisor::HostFacts* host;  // never null; collectors append, later ones read what earlier wrote
  std::stop_token stop;                         // checked between packages and between processes
};

// Becomes a coverage note; never an exception to the caller (REQ-F-036).
struct CollectorError {
  std::string message;
};

class FactCollector {
 public:
  FactCollector() = default;
  FactCollector(const FactCollector&) = default;
  FactCollector(FactCollector&&) = default;
  FactCollector& operator=(const FactCollector&) = default;
  FactCollector& operator=(FactCollector&&) = default;
  virtual ~FactCollector();

  [[nodiscard]] virtual std::string_view id() const noexcept = 0;  // the coverage note's source
  [[nodiscard]] virtual bool wanted(CollectPurpose purpose) const noexcept = 0;
  [[nodiscard]] virtual std::expected<void, CollectorError> collect(CollectContext& context) = 0;
};

}  // namespace holonight_packages_platform
