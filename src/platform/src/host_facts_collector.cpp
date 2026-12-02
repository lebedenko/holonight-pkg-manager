#include "holonight_packages_platform/host_facts_collector.h"

#include <exception>
#include <string>
#include <utility>

namespace holonight_packages_platform {

FactCollector::~FactCollector() = default;
SystemdPort::~SystemdPort() = default;

HostFactsCollector::HostFactsCollector(std::vector<std::unique_ptr<FactCollector>> collectors)
    : collectors_(std::move(collectors)) {}

holonight_packages_advisor::HostFacts HostFactsCollector::collect(
    CollectPurpose purpose, std::span<const holonight_packages_advisor::Change> changes, std::stop_token stop) const {
  holonight_packages_advisor::HostFacts host;
  CollectContext context{.purpose = purpose, .changes = changes, .host = &host, .stop = std::move(stop)};
  for (const auto& collector : collectors_) {
    if (!collector->wanted(purpose)) {
      continue;
    }
    std::string failure;
    try {
      if (auto done = collector->collect(context); !done) {
        failure = std::move(done.error().message);
      }
    } catch (const std::exception&) {
      failure = "the collector failed";
    }
    if (!failure.empty()) {
      host.coverage.push_back({.source = std::string(collector->id()), .text = std::move(failure)});
    }
  }
  return host;
}

std::unique_ptr<HostFactsCollector> makeSystemCollector(SystemCollectorConfig config) {
  std::vector<std::unique_ptr<FactCollector>> collectors;
  collectors.push_back(makeLocalPackagesCollector(std::move(config.packages)));
  collectors.push_back(makeKernelCollector(config.roots.modules, std::move(config.kernel_release)));
  collectors.push_back(makeModulesCollector(config.roots.proc, config.roots.sys));
  collectors.push_back(makeDkmsCollector(config.roots.src));
  collectors.push_back(makeProcessCollector(config.roots.proc, config.uid));
  collectors.push_back(makeSystemdCollector(std::move(config.systemd)));
  return std::make_unique<HostFactsCollector>(std::move(collectors));
}

}  // namespace holonight_packages_platform
