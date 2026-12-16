#pragma once

#include "fake_aur_info.h"
#include "fake_built_package_reader.h"
#include "fake_clock.h"
#include "fake_dependency_oracle.h"
#include "fake_install_state.h"
#include "fake_process_runner.h"
#include "fake_user_unit_manager.h"
#include "git_fixture.h"
#include "holonight_packages_build_runner/build_engine.h"
#include "holonight_packages_persistence/artifact_store.h"
#include "holonight_packages_persistence/json_build_store.h"

#include <QCryptographicHash>
#include <QTemporaryDir>
#include <QTest>

#include <filesystem>
#include <fstream>
#include <functional>
#include <gtest/gtest.h>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace holonight_packages_testing {

inline std::string buildIdOf(int number) {
  std::string digits = std::to_string(number);
  return std::string(32 - digits.size(), '0') + digits;
}

inline std::string readFile(const std::filesystem::path& path) {
  std::ifstream input(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

// aur-build-workflow DESIGN 10.1: a BuildEngine over a temporary home. git runs for real on file:// fixtures; the
// systemd-run of a build is scripted: it writes `packages` into PKGDEST, prints `unit_lines` and exits `unit_exit`,
// or stalls until it is stopped.
// Records every journal entry.
class FakeJournal final : public holonight_packages_domain::BuildJournal {
 public:
  void write(const holonight_packages_domain::BuildJournalEntry& entry) override { entries.push_back(entry); }
  std::vector<holonight_packages_domain::BuildJournalEntry> entries;
};

class BuildEngineRig {
 public:
  struct Package {
    std::string file;
    holonight_packages_domain::BuiltPackageInfo info;
    std::string content;
  };

  BuildEngineRig() {
    oracle->installed["git"] = {.package = "git", .repository = {}};
    oracle->installed["make"] = {.package = "make", .repository = {}};
    oracle->members["base-devel"] = {"make"};
    processes->on_start = [this](const holonight_packages_build::ProcessSpec& spec) { return script(spec); };
  }

  [[nodiscard]] holonight_packages_build_runner::BuildEngineOptions options() {
    return holonight_packages_build_runner::BuildEngineOptions{
        .processes = processes,
        .units = units,
        .store = store,
        .artifacts = artifacts,
        .oracle = oracle,
        .installed = installed,
        .reader = reader,
        .aur = &aur,
        .aur_enabled = [this] { return aur_enabled; },
        .probe = [this] -> std::optional<holonight_packages_build::SandboxFailure> {
          ++probe_calls;
          return probe_failure;
        },
        .git_base = fixture.base(),
        .cache_dir = cache,
        .limits = limits,
        .clock = clock,
        .new_id = [this] { return buildIdOf(++next_id); },
        .cpu_count = 2,
        .client = {},
        .journal = journal,
        .free_space = [this](const std::filesystem::path&) { return free_bytes; },
    };
  }

  holonight_packages_build_runner::BuildEngine& engine() {
    if (!engine_) {
      engine_ = std::make_unique<holonight_packages_build_runner::BuildEngine>(
          options(), holonight_packages_build_runner::BuildEngineEvents{
                         .state_changed =
                             [this](const auto& record) {
                               states.push_back(record);
                               if (on_state) {
                                 on_state(record);
                               }
                             },
                         .log_line = [this](std::string_view, const auto& line) { lines.push_back(line); },
                     });
    }
    return *engine_;
  }
  void restart() { engine_.reset(); }

  holonight_packages_build_runner::PlanReply plan(
      const std::string& name,
      holonight_packages_domain::BuildKind intent = holonight_packages_domain::BuildKind::Install) {
    std::optional<holonight_packages_build_runner::PlanReply> reply;
    engine().plan(name, intent,
                  [&reply](holonight_packages_build_runner::PlanReply answer) { reply = std::move(answer); });
    EXPECT_TRUE(QTest::qWaitFor([&] { return reply.has_value(); }, 30000));
    return reply.value_or(holonight_packages_build_runner::PlanReply{});
  }

  // A recipe in the fixture AUR, known to the AUR lookup.
  std::string recipe(const std::string& pkgbase, const std::string& pkgver = "1.0",
                     const std::vector<std::string>& extra = {}) {
    aur.add(pkgbase);
    return fixture.commit(pkgbase, {
                                       {"PKGBUILD", GitFixture::pkgbuild(pkgbase, pkgver)},
                                       {".SRCINFO", GitFixture::srcinfo(pkgbase, pkgver, "x86_64", extra)},
                                   });
  }

  // What the fake makepkg writes on success.
  void builds(const std::string& name, const std::string& version = "1.0-1", const std::string& arch = "x86_64",
              const std::string& base = {}) {
    packages.push_back(Package{
        .file = name + "-" + version + "-" + arch + ".pkg.tar.zst",
        .info = {.name = name, .base = base.empty() ? name : base, .version = version, .arch = arch},
        .content = "package " + name + " " + version,
    });
  }

  // Plan, approve and start; returns the build id or an empty string.
  std::string startBuild(const std::string& name,
                         holonight_packages_domain::BuildKind intent = holonight_packages_domain::BuildKind::Install) {
    const auto planned = plan(name, intent);
    EXPECT_TRUE(planned.result.ok()) << planned.result.text;
    if (!planned.result.ok()) {
      return {};
    }
    const std::string build = planned.build->id;
    EXPECT_TRUE(engine().approve(build, planned.build->commit).ok());
    const auto started = engine().start(build);
    EXPECT_TRUE(started.ok()) << started.text;
    return started.ok() ? build : std::string();
  }

  [[nodiscard]] std::optional<holonight_packages_domain::BuildRecord> record(const std::string& build) {
    for (const auto& kept : engine().list()) {
      if (kept.id == build) {
        return kept;
      }
    }
    return std::nullopt;
  }

  bool waitForState(const std::string& build, holonight_packages_domain::BuildState state, int timeout = 10000) {
    return QTest::qWaitFor([&] { return record(build) && record(build)->state == state; }, timeout);
  }

  // A stored build with its artifact, as a finished build leaves it (state ready or installing).
  void keepWithArtifact(const holonight_packages_domain::BuildRecord& record) {
    ASSERT_TRUE(store->saveBuild(record).has_value());
    const auto file = root / (record.pkgname + "-1-1-x86_64.pkg.tar.zst");
    std::ofstream(file) << "package " << record.pkgname;
    auto moved = artifacts->moveIn(record.id, {file});
    ASSERT_TRUE(moved.has_value());
    moved->front().pkgname = record.pkgname;
    moved->front().pkgbase = record.pkgbase;
    moved->front().version = "1-1";
    moved->front().arch = "x86_64";
    ASSERT_TRUE(
        artifacts
            ->commit({
                .build = record.id,
                .pkgbase = record.pkgbase,
                .commit = std::string(40, 'c'),
                .created_at = std::chrono::duration_cast<std::chrono::seconds>(clock->now().time_since_epoch()).count(),
                .files = *moved,
            })
            .has_value());
  }

  [[nodiscard]] std::filesystem::path work(const std::string& build) const { return cache / "builds" / build; }

  static std::string sha256(const std::string& content) {
    return QCryptographicHash::hash(QByteArrayView(content.data(), static_cast<qsizetype>(content.size())),
                                    QCryptographicHash::Sha256)
        .toHex()
        .toStdString();
  }

  QTemporaryDir temp;
  std::filesystem::path root = std::filesystem::path(temp.path().toStdString());
  std::filesystem::path state = root / "state" / "holonight-packages";
  std::filesystem::path cache = root / "cache" / "holonight-packages";
  GitFixture fixture{root / "fixtures"};
  std::shared_ptr<FakeProcessRunner> processes = std::make_shared<FakeProcessRunner>();
  std::shared_ptr<FakeUserUnitManager> units = std::make_shared<FakeUserUnitManager>();
  std::shared_ptr<holonight_packages_persistence::JsonBuildStore> store =
      std::make_shared<holonight_packages_persistence::JsonBuildStore>(state);
  std::shared_ptr<holonight_packages_persistence::ArtifactStore> artifacts =
      std::make_shared<holonight_packages_persistence::ArtifactStore>(cache / "artifacts");
  std::shared_ptr<FakeDependencyOracle> oracle = std::make_shared<FakeDependencyOracle>();
  std::shared_ptr<FakeInstallState> installed = std::make_shared<FakeInstallState>();
  std::shared_ptr<FakeBuiltPackageReader> reader = std::make_shared<FakeBuiltPackageReader>();
  FakeAurInfo aur;
  std::shared_ptr<FakeJournal> journal = std::make_shared<FakeJournal>();
  std::shared_ptr<FakeClock> clock = std::make_shared<FakeClock>();
  holonight_packages_build::BuildLimits limits;
  bool aur_enabled = true;
  std::optional<holonight_packages_build::SandboxFailure> probe_failure;
  int probe_calls = 0;
  std::uint64_t free_bytes = std::uint64_t{100} * 1024 * 1024 * 1024;
  int next_id = 0;
  std::vector<Package> packages;
  std::vector<std::string> unit_chunks;
  int unit_exit = 0;
  bool unit_stall = false;
  std::vector<holonight_packages_domain::BuildRecord> states;
  std::vector<holonight_packages_build::LogLine> lines;
  // aur-bulk-update: per-pkgbase makepkg outcomes, the batch engine's hook and the unit order.
  std::map<std::string, std::vector<Package>> packages_of;  // replaces `packages` for that pkgbase
  std::set<std::string> failing;                            // exits 1
  std::set<std::string> stalling;                           // runs until stopped
  int unit_delay_ms = 0;
  std::function<void(const holonight_packages_domain::BuildRecord&)> on_state;
  std::vector<std::string> unit_bases;  // the pkgbase of every started unit, in order
  int overlaps = 0;                     // starts while an earlier unit still ran
  std::function<void(const std::string& pkgbase)> on_unit;

 private:
  FakeScript script(const holonight_packages_build::ProcessSpec& spec) {
    std::filesystem::path pkgdest;
    std::string pkgbase;
    for (const std::string& argument : spec.arguments) {
      if (argument.starts_with("PKGDEST=")) {
        pkgdest = argument.substr(std::string_view("PKGDEST=").size());
      }
      if (argument.starts_with("--unit=holonight-build-")) {
        const auto built = store->loadBuild(argument.substr(std::string_view("--unit=holonight-build-").size()));
        pkgbase = built ? built->pkgbase : std::string();
      }
    }
    // The process being started is the last one; every earlier one must have ended.
    for (std::size_t index = 0; index + 1 < processes->started.size(); ++index) {
      overlaps += processes->started[index]->running() ? 1 : 0;
    }
    unit_bases.push_back(pkgbase);
    if (on_unit) {
      on_unit(pkgbase);
    }
    const bool stall = unit_stall || stalling.contains(pkgbase);
    const int exit = failing.contains(pkgbase) ? 1 : unit_exit;
    const auto own = packages_of.find(pkgbase);
    const std::vector<Package>& made = own != packages_of.end() ? own->second : packages;
    if (exit == 0 && !stall) {
      for (const Package& package : made) {
        std::ofstream(pkgdest / package.file, std::ios::binary) << package.content;
        reader->identities[package.file] = package.info;
      }
    }
    // A stalled unit exists until it is stopped; a unit that ends by itself is gone when its client exits.
    for (const std::string& argument : spec.arguments) {
      if (stall && argument.starts_with("--unit=")) {
        units->running.insert(argument.substr(std::string_view("--unit=").size()));
      }
    }
    return FakeScript{
        .chunks = unit_chunks,
        .result =
            {
                .outcome = holonight_packages_build::ProcessOutcome::Exited,
                .exit_code = exit,
                .output = {},
                .errors = {},
            },
        .stall = stall,
        .delay_ms = unit_delay_ms,
    };
  }

  std::unique_ptr<holonight_packages_build_runner::BuildEngine> engine_;
};

}  // namespace holonight_packages_testing
