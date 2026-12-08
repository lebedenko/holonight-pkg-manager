#pragma once

#include "holonight_packages_build/process_runner.h"
#include "holonight_packages_build/sandbox_command.h"
#include "holonight_packages_domain/build_ports.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace holonight_packages_build_runner {

// What the systemd-run client itself needs to reach the user manager; the unit never sees it (DESIGN 5.4: the unit's
// environment is the env -i allow-list of the command line).
struct SandboxClient {
  std::vector<std::string> environment;  // PATH, XDG_RUNTIME_DIR, DBUS_SESSION_BUS_ADDRESS of the service
};

// aur-build-workflow DESIGN 5.4: starts the build unit and stops it through the user manager.
class SandboxRunner {
 public:
  SandboxRunner(std::shared_ptr<holonight_packages_build::ProcessRunner> processes,
                std::shared_ptr<holonight_packages_domain::UserUnitManager> units, SandboxClient client);

  [[nodiscard]] static std::string unitName(std::string_view buildId);

  // Starts `systemd-run --user --pipe --wait ...makepkg` with stdout and stderr merged; the events carry the log.
  [[nodiscard]] std::shared_ptr<holonight_packages_build::RunningProcess> start(
      const holonight_packages_build::SandboxSettings& settings, std::string_view buildId, std::string_view pkgbase,
      holonight_packages_build::ProcessEvents events) const;

  [[nodiscard]] bool stop(std::string_view unit) const { return units_->stop(unit); }
  [[nodiscard]] bool exists(std::string_view unit) const { return units_->exists(unit); }

 private:
  std::shared_ptr<holonight_packages_build::ProcessRunner> processes_;
  std::shared_ptr<holonight_packages_domain::UserUnitManager> units_;
  SandboxClient client_;
};

}  // namespace holonight_packages_build_runner
