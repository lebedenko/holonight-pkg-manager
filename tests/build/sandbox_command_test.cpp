#include "holonight_packages_build/sandbox_command.h"

#include <algorithm>
#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <map>

namespace holonight_packages_build {
namespace {

using holonight_packages_domain::BuildReason;
using ::testing::Contains;
using ::testing::HasSubstr;
using ::testing::Not;

SandboxSettings settings(std::uint32_t cpus = 12) {
  return SandboxSettings{.box = "/cache/builds/id/box", .cpu_count = cpus, .limits = {}};
}

std::map<std::string, std::string> properties(const std::vector<std::string>& arguments) {
  std::map<std::string, std::string> result;
  for (const std::string& argument : arguments) {
    if (argument.starts_with("--property=")) {
      const std::string assignment = argument.substr(11);
      const auto equals = assignment.find('=');
      result[assignment.substr(0, equals)] = assignment.substr(equals + 1);
    }
  }
  return result;
}

const std::string kId(32, 'a');

// aur-build-workflow T-015, REQ-F-026.
TEST(SandboxCommandTest, EveryNamedPropertyHasAValue) {
  const auto command = buildUnitCommand(settings(), kId, "tool");
  const auto values = properties(command);
  const std::map<std::string, std::string> expected{
      {"ProtectHome", "tmpfs"},    {"BindPaths", "/cache/builds/id/box"},
      {"ProtectSystem", "strict"}, {"ReadWritePaths", "/cache/builds/id/box"},
      {"PrivateTmp", "yes"},       {"PrivateDevices", "yes"},
      {"PrivatePIDs", "yes"},      {"NoNewPrivileges", "yes"},
      {"MemoryMax", "8589934592"}, {"CPUQuota", "900%"},
      {"TasksMax", "4096"},        {"RuntimeMaxSec", "7260"},
      {"TimeoutStopSec", "30"},    {"Nice", "10"},
  };
  EXPECT_EQ(values, expected);
  EXPECT_EQ(command.front(), "/usr/bin/systemd-run");
  EXPECT_THAT(command, Contains("--user"));
  EXPECT_THAT(command, Contains("--pipe"));
  EXPECT_THAT(command, Contains("--wait"));
  EXPECT_THAT(command, Contains("--unit=holonight-build-" + kId));
  EXPECT_THAT(command, Contains("--working-directory=/cache/builds/id/box/src"));
  EXPECT_EQ(cpuQuotaPercent(settings(1)), 100U);  // never below one CPU
  EXPECT_EQ(cpuQuotaPercent(settings(2)), 150U);
}

TEST(SandboxCommandTest, MakepkgHasNoSyncdepsOrInstallOptions) {
  const auto command = buildUnitCommand(settings(), kId, "tool");
  const auto makepkg = std::ranges::find(command, "/usr/bin/makepkg");
  ASSERT_NE(makepkg, command.end());
  const std::vector<std::string> options(makepkg + 1, command.end());
  EXPECT_EQ(options, (std::vector<std::string>{"--config", "/cache/builds/id/box/makepkg.conf", "--nocolor",
                                               "--noprogressbar"}));
  for (const char* forbidden : {"-s", "--syncdeps", "-i", "--install", "-r", "--rmdeps", "--asdeps", "-si"}) {
    EXPECT_THAT(options, Not(Contains(forbidden))) << forbidden;
  }
}

TEST(SandboxCommandTest, FakerootSimulatesOwnershipChanges) {
  const auto command = buildUnitCommand(settings(), kId, "tool");
  const auto clean = std::ranges::find(command, "-i");
  const auto makepkg = std::ranges::find(command, "/usr/bin/makepkg");
  ASSERT_NE(makepkg, command.end());
  ASSERT_LT(clean, makepkg);
  EXPECT_THAT((std::vector<std::string>(clean + 1, makepkg)), Contains("FAKEROOTDONTTRYCHOWN=1"));
}

TEST(SandboxCommandTest, UserConfAndEnvironmentCannotMoveTheOutputs) {
  const auto command = buildUnitCommand(settings(), kId, "tool");
  const auto separator = std::ranges::find(command, "--");
  ASSERT_NE(separator, command.end());
  EXPECT_EQ(*(separator + 1), "/usr/bin/env");
  EXPECT_EQ(*(separator + 2), "-i");  // nothing of the user manager's environment reaches the unit
  EXPECT_THAT(command, Contains("PKGDEST=/cache/builds/id/box/pkgdest"));
  const std::string conf = makepkgConfText("/cache/builds/id/box");
  EXPECT_TRUE(conf.starts_with("source /etc/makepkg.conf\n"));  // the assignments come after the system file
  EXPECT_THAT(conf, HasSubstr("PKGDEST='/cache/builds/id/box/pkgdest'\n"));
  EXPECT_THAT(conf, HasSubstr("BUILDDIR='/cache/builds/id/box/build'\n"));
  EXPECT_THAT(conf, HasSubstr("SRCDEST='/cache/builds/id/box/srcdest'\n"));
  EXPECT_THAT(conf, HasSubstr("SRCPKGDEST='/cache/builds/id/box/srcpkgdest'\n"));
  EXPECT_THAT(conf, HasSubstr("LOGDEST='/cache/builds/id/box/logdest'\n"));
  EXPECT_THAT(conf, Not(HasSubstr("~")));
}

TEST(SandboxCommandTest, GnupghomeIsBelowTheBox) {
  const auto command = buildUnitCommand(settings(), kId, "tool");
  EXPECT_THAT(command, Contains("GNUPGHOME=/cache/builds/id/box/gnupg"));
  EXPECT_THAT(command, Contains("HOME=/cache/builds/id/box/home"));
  for (const std::string& argument : command) {
    if (argument.starts_with("HOME=") || argument.starts_with("XDG_") || argument.starts_with("GNUPGHOME=")) {
      EXPECT_TRUE(argument.contains("=/cache/builds/id/box/")) << argument;
    }
  }
}

// REQ-F-029.
TEST(SandboxCommandTest, UnknownAssignmentMapsToPropertyRejected) {
  EXPECT_EQ(parseSystemdRunFailure(true, 1, "Unknown assignment: PrivatePIDs=yes\n"),
            (SandboxFailure{.reason = BuildReason::SandboxPropertyRejected, .property = "PrivatePIDs"}));
  EXPECT_EQ(parseSystemdRunFailure(true, 1, "Failed to parse MemoryMax= value\n"),
            (SandboxFailure{.reason = BuildReason::SandboxPropertyRejected, .property = "MemoryMax"}));
  EXPECT_EQ(parseSystemdRunFailure(true, 1, "Failed to connect to bus: No medium found\n")->reason,
            BuildReason::SandboxUnavailable);
  EXPECT_EQ(parseSystemdRunFailure(false, -1, "")->reason, BuildReason::SandboxUnavailable);
  EXPECT_EQ(parseSystemdRunFailure(true, 226, "")->reason, BuildReason::SandboxNamespacesUnavailable);
  // makepkg's own output never reads as a sandbox failure.
  EXPECT_EQ(parseSystemdRunFailure(true, 4, "==> ERROR: A failure occurred in build().\n"), std::nullopt);
  EXPECT_EQ(parseSystemdRunFailure(true, 4, "configure: Failed to parse foo= bar\n"), std::nullopt);
}

TEST(SandboxCommandTest, ProbeCodesAndCommand) {
  EXPECT_EQ(probeExitFailure(0), std::nullopt);
  EXPECT_EQ(probeExitFailure(11)->property, "ProtectHome");
  EXPECT_EQ(probeExitFailure(19)->property, "PrivatePIDs");
  EXPECT_EQ(probeExitFailure(18)->reason, BuildReason::SandboxLimitsUnverifiable);
  EXPECT_EQ(probeExitFailure(226)->reason, BuildReason::SandboxNamespacesUnavailable);
  EXPECT_EQ(probeExitFailure(99)->reason, BuildReason::SandboxUnavailable);
  const auto probe = probeUnitCommand(settings(), "0123abcd", "/home/u/.cache/holonight-packages/probe-canary");
  EXPECT_THAT(probe, Contains("--unit=holonight-probe-0123abcd"));
  EXPECT_THAT(probe, Contains("EXPECT_CPU=900000 100000"));
  EXPECT_THAT(probe, Contains("EXPECT_MEM=8589934592"));
  EXPECT_THAT(probe, Contains("CANARY=/home/u/.cache/holonight-packages/probe-canary"));
  EXPECT_EQ(properties(probe), properties(buildUnitCommand(settings(), kId, "tool")));
  EXPECT_EQ(probe.back(), std::string(probeScript()));
}

// systemd expands ${...} in the command line of a unit, and `${CANARY%/*}` of the probe script became an empty
// string, so the canary-directory write check could not fail (VM gate, 2026-12-08). Both commands turn expansion off
// before the separator.
TEST(SandboxCommandTest, SystemdDoesNotExpandTheCommandLine) {
  EXPECT_THAT(probeScript(), HasSubstr("${CANARY%/*}"));
  for (const auto& command : {
           probeUnitCommand(settings(), "0123abcd", "/home/u/.cache/holonight-packages/probe-canary"),
           buildUnitCommand(settings(), kId, "tool"),
       }) {
    const auto separator = std::ranges::find(command, "--");
    const auto expand = std::ranges::find(command, "--expand-environment=no");
    ASSERT_NE(separator, command.end());
    EXPECT_LT(expand, separator);
  }
}

}  // namespace
}  // namespace holonight_packages_build
