#pragma once

#include "holonight_packages_domain/local_package_facts.h"
#include "holonight_packages_platform/fact_collector.h"
#include "holonight_packages_platform/fact_roots.h"
#include "holonight_packages_platform/systemd_port.h"

#include <cstdint>
#include <memory>
#include <span>
#include <stop_token>
#include <string>
#include <vector>

namespace holonight_packages_platform {

// Runs the collectors in order. Never throws: a collector that fails or throws adds a coverage note, and the rest
// still run (REQ-F-036).
class HostFactsCollector {
 public:
  explicit HostFactsCollector(std::vector<std::unique_ptr<FactCollector>> collectors);

  [[nodiscard]] holonight_packages_advisor::HostFacts collect(
      CollectPurpose purpose, std::span<const holonight_packages_advisor::Change> changes,
      std::stop_token stop = {}) const;

 private:
  std::vector<std::unique_ptr<FactCollector>> collectors_;
};

struct SystemCollectorConfig {
  FactRoots roots;
  std::string kernel_release;  // uname -r, injected (DESIGN D-10)
  std::uint32_t uid = 0;       // the current user, injected
  std::shared_ptr<const holonight_packages_domain::LocalPackageFactsSource> packages;  // required
  std::shared_ptr<SystemdPort> systemd;                                                // null: no systemd (REQ-F-041)
};

// The production collector set, in the order of DESIGN 5.3: packages, kernel, modules, dkms, processes, systemd.
[[nodiscard]] std::unique_ptr<HostFactsCollector> makeSystemCollector(SystemCollectorConfig config);

// The individual collectors, for tests.
[[nodiscard]] std::unique_ptr<FactCollector> makeLocalPackagesCollector(
    std::shared_ptr<const holonight_packages_domain::LocalPackageFactsSource> packages);
[[nodiscard]] std::unique_ptr<FactCollector> makeKernelCollector(std::filesystem::path modules_root,
                                                                 std::string release);
[[nodiscard]] std::unique_ptr<FactCollector> makeModulesCollector(std::filesystem::path proc_root,
                                                                  std::filesystem::path sys_root);
[[nodiscard]] std::unique_ptr<FactCollector> makeDkmsCollector(std::filesystem::path src_root);
[[nodiscard]] std::unique_ptr<FactCollector> makeProcessCollector(std::filesystem::path proc_root, std::uint32_t uid);
[[nodiscard]] std::unique_ptr<FactCollector> makeSystemdCollector(std::shared_ptr<SystemdPort> port);

[[nodiscard]] bool matchesProcess(const std::filesystem::path& proc_root, std::uint32_t uid,
                                  const holonight_packages_advisor::ProcessTarget& process);

// dkms.conf: the module names a DKMS tree installs (DESIGN D-15).
[[nodiscard]] std::vector<std::string> dkmsModuleNames(std::string_view text);

}  // namespace holonight_packages_platform
