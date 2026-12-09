// aur-build-workflow T-033, REQ-F-026, REQ-F-030 (DESIGN 5.4): the sandbox properties on the real user manager. The
// tests skip, naming the reason, when there is no user manager or the namespaces are missing; with
// HOLONIGHT_REQUIRE_USERNS=1 (the VM gate and CI images that have them) they fail instead.
#include "holonight_packages_build/sandbox_command.h"
#include "holonight_packages_build_runner/qt_process_runner.h"

#include <QDir>
#include <QFileInfo>
#include <QRandomGenerator>
#include <QTemporaryDir>
#include <QTemporaryFile>

#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <map>
#include <string>
#include <unistd.h>
#include <vector>

namespace holonight_packages_build_runner {
namespace {

using holonight_packages_build::ProcessResult;
using holonight_packages_build::ProcessSpec;

bool required() {
  const char* value = std::getenv("HOLONIGHT_REQUIRE_USERNS");  // NOLINT(concurrency-mt-unsafe): read at test start
  return value != nullptr && std::string_view(value) == "1";
}

std::vector<std::string> clientEnvironment() {
  std::vector<std::string> environment;
  for (const char* name : {"PATH", "XDG_RUNTIME_DIR", "DBUS_SESSION_BUS_ADDRESS"}) {
    if (const char* value = std::getenv(name)) {  // NOLINT(concurrency-mt-unsafe)
      environment.push_back(std::string(name) + "=" + value);
    }
  }
  return environment;
}

ProcessResult run(std::vector<std::string> arguments) {
  QtProcessRunner runner(std::chrono::milliseconds(500));
  return runner.run(
      ProcessSpec{
          .arguments = std::move(arguments),
          .environment = clientEnvironment(),
          .working_directory = {},
          .merge_channels = true,
      },
      holonight_packages_build::RunOptions{
          .timeout = std::chrono::seconds(60),
          .output_limit = 64 * 1024,
          .error_limit = 64 * 1024,
          .on_output = {},
      });
}

// Empty when the user manager answers; otherwise why it cannot be used.
std::string_view userManagerMissing() {
  if (!std::filesystem::exists("/usr/bin/systemd-run") || !std::filesystem::exists("/usr/bin/systemctl")) {
    return "systemd-run or systemctl is not installed";
  }
  if (std::getenv("XDG_RUNTIME_DIR") == nullptr) {  // NOLINT(concurrency-mt-unsafe)
    return "XDG_RUNTIME_DIR is not set";
  }
  if (!run({"/usr/bin/systemctl", "--user", "show-environment"}).succeeded()) {
    return "the user service manager does not answer";
  }
  return {};
}

// The skip or failure text when the user manager cannot run the sandbox.
std::string unavailable(const std::string& reason) {
  return required() ? "HOLONIGHT_REQUIRE_USERNS=1, but " + reason : reason;
}

std::string unitName() { return std::format("holonight-test-{:08x}", QRandomGenerator::global()->generate()); }

std::vector<std::string> unitCommand(const holonight_packages_build::SandboxSettings& settings, const std::string& unit,
                                     bool wait) {
  std::vector<std::string> arguments{"/usr/bin/systemd-run", "--user", "--quiet", "--collect", "--unit=" + unit};
  if (wait) {
    arguments.insert(arguments.end(), {"--pipe", "--wait"});
  }
  for (const std::string& property : holonight_packages_build::sandboxProperties(settings)) {
    arguments.push_back("--property=" + property);
  }
  return arguments;
}

// "2h 1min", "30s": how systemctl shows a whole number of seconds.
std::string shownSeconds(std::uint64_t seconds) {
  std::string text;
  const auto part = [&](std::uint64_t value, const char* suffix) {
    if (value != 0) {
      text += (text.empty() ? "" : " ") + std::to_string(value) + suffix;
    }
  };
  part(seconds / 3600, "h");
  part(seconds % 3600 / 60, "min");
  part(seconds % 60, "s");
  return text.empty() ? "0" : text;
}

// The `systemctl show` name and value of one "Name=value" property.
std::pair<std::string, std::string> shown(const std::string& property) {
  const auto equals = property.find('=');
  const std::string name = property.substr(0, equals);
  const std::string value = property.substr(equals + 1);
  if (name == "CPUQuota") {
    return {"CPUQuotaPerSecUSec", std::format("{:.6f}s", std::stod(value) / 100.0)};
  }
  if (name == "RuntimeMaxSec") {
    return {"RuntimeMaxUSec", shownSeconds(std::stoull(value))};
  }
  if (name == "TimeoutStopSec") {
    return {"TimeoutStopUSec", shownSeconds(std::stoull(value))};
  }
  if (name == "BindPaths") {
    return {name, value + ":" + value + ":rbind"};
  }
  return {name, value};
}

TEST(RealUnitTest, ShowReportsTheSameValues) {
  if (const std::string missing{userManagerMissing()}; !missing.empty()) {
    if (required()) {
      FAIL() << unavailable(missing);
    }
    GTEST_SKIP() << unavailable(missing);
  }
  QTemporaryDir box;
  ASSERT_TRUE(box.isValid());
  const holonight_packages_build::SandboxSettings settings{
      .box = box.path().toStdString(),
      .cpu_count = 2,
      .limits = {},
  };
  const std::string unit = unitName();
  auto start = unitCommand(settings, unit, false);
  start.insert(start.end(), {"/usr/bin/sleep", "30"});
  const ProcessResult started = run(start);
  if (!started.succeeded()) {
    if (required()) {
      FAIL() << unavailable("the user manager did not start the unit: " + started.output);
    }
    GTEST_SKIP() << unavailable("the user manager did not start the unit: " + started.output);
  }
  std::vector<std::string> show{"/usr/bin/systemctl", "--user", "show", unit + ".service"};
  std::map<std::string, std::string> expected;
  for (const std::string& property : holonight_packages_build::sandboxProperties(settings)) {
    const auto [name, value] = shown(property);
    expected[name] = value;
    show.push_back("--property=" + name);
  }
  const ProcessResult reported = run(show);
  // Under PrivatePIDs the sleep is PID 1 and ignores SIGTERM: kill it instead of waiting TimeoutStopSec.
  (void)run({"/usr/bin/systemctl", "--user", "kill", "--signal=SIGKILL", unit + ".service"});
  ASSERT_TRUE(reported.succeeded()) << reported.output;

  std::map<std::string, std::string> actual;
  std::size_t begin = 0;
  while (begin < reported.output.size()) {
    const auto end = reported.output.find('\n', begin);
    const std::string line = reported.output.substr(begin, end - begin);
    if (const auto equals = line.find('='); equals != std::string::npos) {
      actual[line.substr(0, equals)] = line.substr(equals + 1);
    }
    begin = end == std::string::npos ? reported.output.size() : end + 1;
  }
  EXPECT_EQ(actual, expected);
}

TEST(RealUnitTest, ThePkgbuildCannotReadTheHomeCanary) {
  if (const std::string missing{userManagerMissing()}; !missing.empty()) {
    if (required()) {
      FAIL() << unavailable(missing);
    }
    GTEST_SKIP() << unavailable(missing);
  }
  // The canary sits in the real home, as the probe's does; it is removed with the test.
  QTemporaryFile canary(QDir::homePath() + QStringLiteral("/.holonight-canary-XXXXXX"));
  ASSERT_TRUE(canary.open());
  const QByteArray secret = "canary-" + QByteArray::number(QRandomGenerator::global()->generate64(), 16);
  canary.write(secret);
  canary.flush();
  QTemporaryDir box;
  ASSERT_TRUE(box.isValid());
  const holonight_packages_build::SandboxSettings settings{
      .box = box.path().toStdString(),
      .cpu_count = 1,
      .limits = {},
  };
  auto command = unitCommand(settings, unitName(), true);
  command.insert(command.end(), {
                                    "/usr/bin/env",
                                    "-i",
                                    "PATH=/usr/bin",
                                    "/bin/sh",
                                    "-c",
                                    R"(echo started; cat -- "$1" && echo READABLE)",
                                    "sh",
                                    canary.fileName().toStdString(),
                                });
  const ProcessResult result = run(command);
  if (!result.output.contains("started")) {
    if (required()) {
      FAIL() << unavailable("the sandbox unit did not run: " + result.output);
    }
    GTEST_SKIP() << unavailable("the sandbox unit did not run: " + result.output);
  }
  EXPECT_EQ(result.output.find(secret.toStdString()), std::string::npos) << result.output;
  EXPECT_EQ(result.output.find("READABLE"), std::string::npos) << result.output;
  EXPECT_NE(result.exit_code, 0);
}

TEST(RealUnitTest, MakepkgPreservesArchiveOwnership) {
  if (const std::string missing{userManagerMissing()}; !missing.empty()) {
    if (required()) {
      FAIL() << unavailable(missing);
    }
    GTEST_SKIP() << unavailable(missing);
  }
  QTemporaryDir temporary;
  ASSERT_TRUE(temporary.isValid());
  const std::filesystem::path box = temporary.path().toStdString();
  const holonight_packages_build::SandboxSettings settings{.box = box, .cpu_count = 1, .limits = {}};
  auto probe = unitCommand(settings, unitName(), true);
  probe.emplace_back("/usr/bin/true");
  const ProcessResult probed = run(probe);
  if (!probed.succeeded()) {
    if (required()) {
      FAIL() << unavailable("the sandbox unit did not run: " + probed.output);
    }
    GTEST_SKIP() << unavailable("the sandbox unit did not run: " + probed.output);
  }

  for (const char* directory : {"src", "home", "build", "srcdest", "pkgdest", "srcpkgdest", "logdest", "gnupg"}) {
    ASSERT_TRUE(std::filesystem::create_directory(box / directory));
  }
  const auto source = box / "src";
  for (const char* name : {"root-owned", "nonroot-owned"}) {
    ASSERT_TRUE(std::ofstream(box / name) << name << '\n');
  }
  const auto archive = (source / "ownership.tar").string();
  const auto root = run({
      "/usr/bin/bsdtar",
      "-cf",
      archive,
      "--format=ustar",
      "--uid",
      "0",
      "--gid",
      "0",
      "-C",
      box.string(),
      "root-owned",
  });
  ASSERT_TRUE(root.succeeded()) << root.output;
  const auto nonroot =
      run({"/usr/bin/bsdtar", "-rf", archive, "--uid", "12345", "--gid", "23456", "-C", box.string(), "nonroot-owned"});
  ASSERT_TRUE(nonroot.succeeded()) << nonroot.output;
  ASSERT_TRUE(std::ofstream(source / "PKGBUILD") << R"(pkgname=holonight-ownership-fixture
pkgver=1
pkgrel=1
pkgdesc='Archive ownership fixture'
arch=(any)
license=(MIT)
source=(ownership.tar)
sha256sums=(SKIP)
options=(!strip !debug)
package() {
  bsdtar -xf "${srcdir}/ownership.tar" -C "${pkgdir}"
}
)");
  ASSERT_TRUE(std::ofstream(box / "makepkg.conf")
              << holonight_packages_build::makepkgConfText(box) << "PKGEXT='.pkg.tar'\n");

  const auto built = run(holonight_packages_build::buildUnitCommand(settings, unitName(), "ownership-fixture"));
  ASSERT_TRUE(built.succeeded()) << built.output;
  const auto package = box / "pkgdest/holonight-ownership-fixture-1-1-any.pkg.tar";
  const auto listing = run({"/usr/bin/bsdtar", "-tvf", package.string(), "--numeric-owner"});
  ASSERT_TRUE(listing.succeeded()) << listing.output;
  EXPECT_THAT(listing.output, ::testing::ContainsRegex(" 0 +0 +[^\n]+ root-owned\n"));
  EXPECT_THAT(listing.output, ::testing::ContainsRegex(" 12345 +23456 +[^\n]+ nonroot-owned\n"));
  for (const char* name : {"root-owned", "nonroot-owned"}) {
    const auto staged = box / "build/holonight-ownership-fixture/pkg/holonight-ownership-fixture" / name;
    const QFileInfo file(QString::fromStdString(staged.string()));
    ASSERT_TRUE(file.isFile()) << staged;
    EXPECT_EQ(file.ownerId(), getuid()) << staged;
    EXPECT_EQ(file.groupId(), getgid()) << staged;
  }
}

}  // namespace
}  // namespace holonight_packages_build_runner
