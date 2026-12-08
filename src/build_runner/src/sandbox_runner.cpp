#include "holonight_packages_build_runner/sandbox_runner.h"

#include <utility>

namespace holonight_packages_build_runner {

SandboxRunner::SandboxRunner(std::shared_ptr<holonight_packages_build::ProcessRunner> processes,
                             std::shared_ptr<holonight_packages_domain::UserUnitManager> units, SandboxClient client)
    : processes_(std::move(processes)), units_(std::move(units)), client_(std::move(client)) {}

std::string SandboxRunner::unitName(std::string_view buildId) { return "holonight-build-" + std::string(buildId); }

std::shared_ptr<holonight_packages_build::RunningProcess> SandboxRunner::start(
    const holonight_packages_build::SandboxSettings& settings, std::string_view buildId, std::string_view pkgbase,
    holonight_packages_build::ProcessEvents events) const {
  return processes_->start(
      holonight_packages_build::ProcessSpec{
          .arguments = holonight_packages_build::buildUnitCommand(settings, buildId, pkgbase),
          .environment = client_.environment,
          .working_directory = settings.box,
          .merge_channels = true,
      },
      std::move(events));
}

}  // namespace holonight_packages_build_runner
