#include "holonight_packages_build/sandbox_command.h"

#include <algorithm>
#include <array>

namespace holonight_packages_build {
namespace {

using holonight_packages_domain::BuildReason;

constexpr int kNamespaceExitStatus = 226;  // systemd's EXIT_NAMESPACE

constexpr std::string_view kProbeScript = R"script(set -u
[ -e "$CANARY" ] && exit 11
grep -q '^NoNewPrivs:[[:space:]]*1' /proc/self/status || exit 12
: > "$BOX/probe-ok" || exit 13
( : > "${CANARY%/*}/probe-write" ) 2>/dev/null && exit 13
: > /tmp/holonight-probe-marker || exit 14
cg=/sys/fs/cgroup$(sed -n 's/^0:://p' /proc/self/cgroup)
[ -r "$cg/memory.max" ] && [ -r "$cg/pids.max" ] && [ -r "$cg/cpu.max" ] || exit 18
[ "$(cat "$cg/memory.max")" = "$EXPECT_MEM" ] || exit 15
[ "$(cat "$cg/pids.max")" = "$EXPECT_PIDS" ] || exit 16
[ "$(cat "$cg/cpu.max")" = "$EXPECT_CPU" ] || exit 17
count=0
for entry in /proc/[0-9]*; do count=$((count + 1)); done
[ "$count" -le "$MAX_PIDS_SEEN" ] || exit 19
exit 0
)script";

std::vector<std::string> unitPrefix(const SandboxSettings& settings, const std::string& unit,
                                    const std::string& description, const std::filesystem::path& workingDirectory) {
  std::vector<std::string> arguments{
      "/usr/bin/systemd-run",
      "--user",
      "--pipe",
      "--wait",
      "--collect",
      "--quiet",
      // The probe script uses ${CANARY%/*}; without this systemd expands it to an empty string.
      "--expand-environment=no",
      "--unit=" + unit,
      "--description=" + description,
      "--working-directory=" + workingDirectory.string(),
  };
  for (const std::string& property : sandboxProperties(settings)) {
    arguments.push_back("--property=" + property);
  }
  arguments.emplace_back("--");
  return arguments;
}

// The property name after `prefix` on the first line that starts with it, when "=" follows the name.
std::string afterPrefix(std::string_view text, std::string_view prefix) {
  while (!text.empty()) {
    const auto end = text.find('\n');
    const std::string_view line = text.substr(0, end);
    text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
    if (line.starts_with(prefix)) {
      const std::string_view rest = line.substr(prefix.size());
      const auto equals = rest.find('=');
      return equals == std::string_view::npos ? std::string() : std::string(rest.substr(0, equals));
    }
  }
  return {};
}

bool isPropertyName(std::string_view name) {
  return !name.empty() && std::ranges::all_of(name, [](char symbol) {
    return (symbol >= 'A' && symbol <= 'Z') || (symbol >= 'a' && symbol <= 'z') || (symbol >= '0' && symbol <= '9');
  });
}

}  // namespace

std::uint32_t cpuQuotaPercent(const SandboxSettings& settings) {
  return std::max(settings.limits.cpu_quota_minimum_percent,
                  settings.limits.cpu_quota_percent_per_cpu * std::max<std::uint32_t>(settings.cpu_count, 1));
}

std::vector<std::string> sandboxProperties(const SandboxSettings& settings) {
  const std::string box = settings.box.string();
  const BuildLimits& limits = settings.limits;
  return {
      "ProtectHome=tmpfs",
      "BindPaths=" + box,
      "ProtectSystem=strict",
      "ReadWritePaths=" + box,
      "PrivateTmp=yes",
      "PrivateDevices=yes",
      "PrivatePIDs=yes",
      "NoNewPrivileges=yes",
      "MemoryMax=" + std::to_string(limits.memory_max),
      "CPUQuota=" + std::to_string(cpuQuotaPercent(settings)) + "%",
      "TasksMax=" + std::to_string(limits.tasks_max),
      "RuntimeMaxSec=" + std::to_string(limits.unit_runtime_max.count()),
      "TimeoutStopSec=" + std::to_string(limits.unit_stop_timeout.count()),
      "Nice=" + std::to_string(limits.nice),
  };
}

std::vector<std::string> buildUnitCommand(const SandboxSettings& settings, std::string_view buildId,
                                          std::string_view pkgbase) {
  const std::filesystem::path& box = settings.box;
  auto arguments = unitPrefix(settings, "holonight-build-" + std::string(buildId),
                              "HoloNight AUR build " + std::string(pkgbase), box / "src");
  const std::array<std::string, 22> tail{
      "/usr/bin/env",
      "-i",
      "PATH=/usr/local/sbin:/usr/local/bin:/usr/bin",
      "LANG=C.UTF-8",
      "LC_ALL=C.UTF-8",
      "TMPDIR=/tmp",
      "HOME=" + (box / "home").string(),
      "XDG_CACHE_HOME=" + (box / "home" / ".cache").string(),
      "XDG_CONFIG_HOME=" + (box / "home" / ".config").string(),
      "XDG_DATA_HOME=" + (box / "home" / ".local" / "share").string(),
      "BUILDDIR=" + (box / "build").string(),
      "SRCDEST=" + (box / "srcdest").string(),
      "PKGDEST=" + (box / "pkgdest").string(),
      "SRCPKGDEST=" + (box / "srcpkgdest").string(),
      "LOGDEST=" + (box / "logdest").string(),
      "GNUPGHOME=" + (box / "gnupg").string(),
      "FAKEROOTDONTTRYCHOWN=1",
      "/usr/bin/makepkg",
      "--config",
      (box / "makepkg.conf").string(),
      "--nocolor",
      "--noprogressbar",
  };
  arguments.insert(arguments.end(), tail.begin(), tail.end());
  return arguments;
}

std::string makepkgConfText(const std::filesystem::path& box) {
  const auto line = [&box](std::string_view name, std::string_view directory) {
    return std::string(name) + "='" + (box / directory).string() + "'\n";
  };
  return "source /etc/makepkg.conf\n" + line("BUILDDIR", "build") + line("SRCDEST", "srcdest") +
         line("PKGDEST", "pkgdest") + line("SRCPKGDEST", "srcpkgdest") + line("LOGDEST", "logdest");
}

std::string_view probeScript() { return kProbeScript; }

std::vector<std::string> probeUnitCommand(const SandboxSettings& settings, std::string_view probeId,
                                          const std::filesystem::path& canary) {
  auto arguments =
      unitPrefix(settings, "holonight-probe-" + std::string(probeId), "HoloNight build sandbox probe", settings.box);
  const std::array<std::string, 12> tail{
      "/usr/bin/env",
      "-i",
      "PATH=/usr/bin",
      "CANARY=" + canary.string(),
      "EXPECT_MEM=" + std::to_string(settings.limits.memory_max),
      "EXPECT_PIDS=" + std::to_string(settings.limits.tasks_max),
      "EXPECT_CPU=" + std::to_string(cpuQuotaPercent(settings) * 1000) + " 100000",
      "MAX_PIDS_SEEN=" + std::to_string(settings.limits.probe_max_processes),
      "BOX=" + settings.box.string(),
      "/bin/sh",
      "-c",
      std::string(kProbeScript),
  };
  arguments.insert(arguments.end(), tail.begin(), tail.end());
  return arguments;
}

std::optional<SandboxFailure> probeExitFailure(int exitCode) {
  const auto rejected = [](std::string property) {
    return SandboxFailure{.reason = BuildReason::SandboxPropertyRejected, .property = std::move(property)};
  };
  switch (exitCode) {
    case 0:
      return std::nullopt;
    case 11:
      return rejected("ProtectHome");
    case 12:
      return rejected("NoNewPrivileges");
    case 13:
      return rejected("ProtectSystem");
    case 14:
      return rejected("PrivateTmp");
    case 15:
      return rejected("MemoryMax");
    case 16:
      return rejected("TasksMax");
    case 17:
      return rejected("CPUQuota");
    case 18:
      return SandboxFailure{.reason = BuildReason::SandboxLimitsUnverifiable, .property = {}};
    case 19:
      return rejected("PrivatePIDs");
    case kNamespaceExitStatus:
      return SandboxFailure{.reason = BuildReason::SandboxNamespacesUnavailable, .property = {}};
    default:
      return SandboxFailure{.reason = BuildReason::SandboxUnavailable, .property = {}};
  }
}

std::optional<SandboxFailure> parseSystemdRunFailure(bool started, int exitCode, std::string_view stderrText) {
  if (!started) {
    return SandboxFailure{.reason = BuildReason::SandboxUnavailable, .property = {}};
  }
  for (const std::string_view prefix :
       {std::string_view("Unknown assignment: "), std::string_view("Failed to parse ")}) {
    const std::string name = afterPrefix(stderrText, prefix);
    if (isPropertyName(name)) {
      return SandboxFailure{.reason = BuildReason::SandboxPropertyRejected, .property = name};
    }
  }
  if (stderrText.starts_with("Failed to connect to bus") || stderrText.contains("\nFailed to connect to bus") ||
      stderrText.starts_with("Failed to start transient service") ||
      stderrText.contains("\nFailed to start transient service")) {
    return SandboxFailure{.reason = BuildReason::SandboxUnavailable, .property = {}};
  }
  if (exitCode == kNamespaceExitStatus) {
    return SandboxFailure{.reason = BuildReason::SandboxNamespacesUnavailable, .property = {}};
  }
  return std::nullopt;
}

}  // namespace holonight_packages_build
