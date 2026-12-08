#pragma once

#include "holonight_packages_application/update_check_ports.h"
#include "holonight_packages_build/process_runner.h"
#include "holonight_packages_build/sandbox_command.h"
#include "holonight_packages_build_runner/sandbox_runner.h"
#include "holonight_packages_domain/build_ports.h"

#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace holonight_packages_build_runner {

struct ProbeConfig {
  std::filesystem::path work;    // the cache's builds directory; the probe box is made below it
  std::filesystem::path canary;  // a file below the real home that the unit must not see
  std::filesystem::path host_tmp = "/tmp";
  std::uint32_t cpu_count = 1;
  holonight_packages_build::BuildLimits limits;
  SandboxClient client;
  std::function<std::string()> new_probe_id;  // 8 lowercase hex characters
};

// aur-build-workflow DESIGN 5.4, REQ-F-029: runs the fixed probe script in a unit with the build's properties and
// maps its result. The answer is cached for limits.probe_cache. It is the only gate before makepkg runs.
class SandboxProbe {
 public:
  SandboxProbe(std::shared_ptr<holonight_packages_build::ProcessRunner> processes,
               std::shared_ptr<holonight_packages_domain::UserUnitManager> units,
               std::shared_ptr<const holonight_packages_application::Clock> clock, ProbeConfig config);

  // nullopt when the sandbox works; otherwise the refusal (sandbox_unavailable, sandbox_property_rejected naming the
  // property, sandbox_namespaces_unavailable or sandbox_limits_unverifiable).
  [[nodiscard]] std::optional<holonight_packages_build::SandboxFailure> check();
  void invalidate() { cached_at_.reset(); }
  [[nodiscard]] int runs() const { return runs_; }

 private:
  [[nodiscard]] std::optional<holonight_packages_build::SandboxFailure> probe();

  std::shared_ptr<holonight_packages_build::ProcessRunner> processes_;
  std::shared_ptr<holonight_packages_domain::UserUnitManager> units_;
  std::shared_ptr<const holonight_packages_application::Clock> clock_;
  ProbeConfig config_;
  std::optional<std::chrono::system_clock::time_point> cached_at_;
  std::optional<holonight_packages_build::SandboxFailure> cached_;
  int runs_ = 0;
};

}  // namespace holonight_packages_build_runner
