#pragma once

#include "holonight_packages_build/build_limits.h"
#include "holonight_packages_domain/build_types.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The transient systemd user unit of a build and of the sandbox probe (aur-build-workflow DESIGN 5.4). Every value is
// one list entry; nothing is joined into a shell string.
namespace holonight_packages_build {

struct SandboxSettings {
  std::filesystem::path box;  // the only directory bound into the unit
  std::uint32_t cpu_count = 1;
  BuildLimits limits;
};

// CPUQuota in percent: max(minimum, per_cpu * cpu_count).
[[nodiscard]] std::uint32_t cpuQuotaPercent(const SandboxSettings& settings);

// "Name=value" for every hardening and limit property; the probe checks the same list.
[[nodiscard]] std::vector<std::string> sandboxProperties(const SandboxSettings& settings);

// The systemd-run argument list of a build: `buildId` is a validated build ref, `pkgbase` a validated package name.
[[nodiscard]] std::vector<std::string> buildUnitCommand(const SandboxSettings& settings, std::string_view buildId,
                                                        std::string_view pkgbase);

// The box's makepkg.conf: /etc/makepkg.conf first, then the output directories, so they win over the system file and
// over the environment (REQ-F-028).
[[nodiscard]] std::string makepkgConfText(const std::filesystem::path& box);

// The fixed probe script (no caller input) and its unit. `probeId` is 8 lowercase hex characters; `canary` is a file
// below the real home directory that the service created.
[[nodiscard]] std::string_view probeScript();
[[nodiscard]] std::vector<std::string> probeUnitCommand(const SandboxSettings& settings, std::string_view probeId,
                                                        const std::filesystem::path& canary);
inline constexpr std::string_view kProbeMarker = "/tmp/holonight-probe-marker";

struct SandboxFailure {
  holonight_packages_domain::BuildReason reason = holonight_packages_domain::BuildReason::SandboxUnavailable;
  std::string property;  // the rejected property for SandboxPropertyRejected

  bool operator==(const SandboxFailure&) const = default;
};

// The refusal a probe exit code stands for; nullopt for 0 (passed). An unknown code is SandboxUnavailable.
[[nodiscard]] std::optional<SandboxFailure> probeExitFailure(int exitCode);

// What a failed systemd-run start means (each phrase only at the start of a line, since the unit's output shares the
// stream): "Unknown assignment: <Name>=" or "Failed to parse <Name>= value" is
// SandboxPropertyRejected naming <Name>; "Failed to connect to bus", a start failure (`started` false) or another
// systemd-run error is SandboxUnavailable; exit status 226 is SandboxNamespacesUnavailable. nullopt when the output
// shows no systemd-run failure, so the exit status belongs to the program in the unit.
[[nodiscard]] std::optional<SandboxFailure> parseSystemdRunFailure(bool started, int exitCode,
                                                                   std::string_view stderrText);

}  // namespace holonight_packages_build
