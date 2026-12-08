#include "holonight_packages_build_runner/sandbox_probe.h"

#include "holonight_packages_persistence/state_locations.h"

#include <algorithm>
#include <fstream>
#include <system_error>
#include <utility>

namespace holonight_packages_build_runner {
namespace {

using holonight_packages_build::ProcessOutcome;
using holonight_packages_build::SandboxFailure;
using holonight_packages_domain::BuildReason;

SandboxFailure unavailable() { return SandboxFailure{.reason = BuildReason::SandboxUnavailable, .property = {}}; }

bool validProbeId(std::string_view probeId) {
  return probeId.size() == 8 && std::ranges::all_of(probeId, [](char letter) {
           return (letter >= '0' && letter <= '9') || (letter >= 'a' && letter <= 'f');
         });
}

}  // namespace

SandboxProbe::SandboxProbe(std::shared_ptr<holonight_packages_build::ProcessRunner> processes,
                           std::shared_ptr<holonight_packages_domain::UserUnitManager> units,
                           std::shared_ptr<const holonight_packages_application::Clock> clock, ProbeConfig config)
    : processes_(std::move(processes)),
      units_(std::move(units)),
      clock_(std::move(clock)),
      config_(std::move(config)) {}

std::optional<SandboxFailure> SandboxProbe::check() {
  const auto now = clock_->now();
  if (cached_at_ && now - *cached_at_ < config_.limits.probe_cache) {
    return cached_;
  }
  cached_ = probe();
  cached_at_ = now;
  return cached_;
}

std::optional<SandboxFailure> SandboxProbe::probe() {
  ++runs_;
  const std::string probeId = config_.new_probe_id ? config_.new_probe_id() : std::string();
  if (!validProbeId(probeId)) {
    return unavailable();
  }
  const auto box = config_.work / ("probe-" + probeId);
  const auto top = config_.work.parent_path();
  if (!holonight_packages_persistence::ensurePrivateDirectory(top, box)) {
    return unavailable();
  }
  std::error_code error;
  std::filesystem::create_directories(config_.canary.parent_path(), error);
  std::ofstream(config_.canary) << "probe canary\n";
  const auto marker = config_.host_tmp / std::filesystem::path(holonight_packages_build::kProbeMarker).filename();
  std::filesystem::remove(marker, error);

  const holonight_packages_build::SandboxSettings settings{
      .box = box,
      .cpu_count = config_.cpu_count,
      .limits = config_.limits,
  };
  const auto result = processes_->run(
      holonight_packages_build::ProcessSpec{
          .arguments = holonight_packages_build::probeUnitCommand(settings, probeId, config_.canary),
          .environment = config_.client.environment,
          .working_directory = box,
          .merge_channels = false,
      },
      holonight_packages_build::RunOptions{
          .timeout = std::chrono::duration_cast<std::chrono::milliseconds>(config_.limits.probe_timeout),
          .output_limit = std::size_t{64} * 1024,
          .error_limit = std::size_t{64} * 1024,
          .on_output = {},
      });

  std::optional<SandboxFailure> failure;
  switch (result.outcome) {
    case ProcessOutcome::Exited:
      failure = holonight_packages_build::parseSystemdRunFailure(true, result.exit_code, result.errors);
      if (!failure) {
        failure = holonight_packages_build::probeExitFailure(result.exit_code);
      }
      if (!failure && std::filesystem::exists(marker, error)) {
        failure = SandboxFailure{.reason = BuildReason::SandboxPropertyRejected, .property = "PrivateTmp"};
      }
      break;
    case ProcessOutcome::FailedToStart:
      failure = holonight_packages_build::parseSystemdRunFailure(false, -1, result.errors);
      break;
    default:  // timed out, crashed, interrupted: stop whatever is left of the unit
      units_->stop("holonight-probe-" + probeId);
      failure = unavailable();
      break;
  }
  std::filesystem::remove(marker, error);
  std::filesystem::remove(config_.canary, error);
  std::filesystem::remove_all(box, error);
  return failure;
}

}  // namespace holonight_packages_build_runner
