// deterministic-advisor REQ-F-009, 011, 012, 017, 019, 025, 026, 034, 036..041: the collectors over fixture trees.
#include "fakes.h"
#include "holonight_packages_platform/hook_classifier.h"
#include "holonight_packages_platform/host_facts_collector.h"
#include "proc_tree.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <unistd.h>

namespace {

using namespace holonight_packages_platform;  // NOLINT(google-build-using-namespace)
using namespace holonight_advisor_testing;    // NOLINT(google-build-using-namespace)
using holonight_packages_advisor::Change;
using holonight_packages_advisor::ChangeKind;
using holonight_packages_advisor::CoverageNote;
using holonight_packages_advisor::HostFacts;
using holonight_packages_advisor::PackageFacts;
using holonight_packages_advisor::Scope;
using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::UnorderedElementsAre;

const unsigned kMe = ::getuid();

Change upgradeOf(const std::string& name) {
  return Change{.name = name, .old_version = "1", .new_version = "2", .kind = ChangeKind::Upgrade, .replaced_by = {}};
}

HostFacts run(FactCollector& collector, CollectPurpose purpose, HostFacts host = {},
              const std::vector<Change>& changes = {}) {
  CollectContext context{.purpose = purpose, .changes = changes, .host = &host, .stop = {}};
  if (auto done = collector.collect(context); !done) {
    host.coverage.push_back({.source = std::string(collector.id()), .text = done.error().message});
  }
  return host;
}

std::vector<std::string> sources(const HostFacts& host) {
  std::vector<std::string> list;
  list.reserve(host.coverage.size());
  for (const auto& note : host.coverage) {
    list.push_back(note.source + ": " + note.text);
  }
  return list;
}

// ---- HostFactsCollector ----

class ScriptedCollector final : public FactCollector {
 public:
  ScriptedCollector(std::string name, bool fails, std::vector<std::string>* ran)
      : id_(std::move(name)), fails_(fails), ran_(ran) {}
  [[nodiscard]] std::string_view id() const noexcept override { return id_; }
  [[nodiscard]] bool wanted(CollectPurpose /*purpose*/) const noexcept override { return true; }
  [[nodiscard]] std::expected<void, CollectorError> collect(CollectContext& /*context*/) override {
    ran_->push_back(id_);
    if (fails_) {
      return std::unexpected(CollectorError{.message = "failed on purpose"});
    }
    return {};
  }

 private:
  std::string id_;
  bool fails_;
  std::vector<std::string>* ran_;
};

TEST(HostFactsCollector, AFailingCollectorAddsANoteAndTheNextOnesStillRun) {
  std::vector<std::string> ran;
  std::vector<std::unique_ptr<FactCollector>> collectors;
  collectors.push_back(std::make_unique<ScriptedCollector>("first", false, &ran));
  collectors.push_back(std::make_unique<ScriptedCollector>("second", true, &ran));
  collectors.push_back(std::make_unique<ScriptedCollector>("third", false, &ran));
  const HostFactsCollector collector(std::move(collectors));
  const auto host = collector.collect(CollectPurpose::PreReport, {});
  EXPECT_THAT(ran, ElementsAre("first", "second", "third"));
  EXPECT_THAT(host.coverage, ElementsAre(CoverageNote{.source = "second", .text = "failed on purpose"}));
}

// ---- kernel ----

TEST(KernelCollector, ThePkgbaseOfTheRunningReleaseResolvesAndAMissingDirectoryIsReported) {
  ProcTree tree;
  tree.write("modules/7.3.6-arch1-2/pkgbase", "linux\n");
  auto collector = makeKernelCollector(tree.roots().modules, "7.3.6-arch1-2");
  auto host = run(*collector, CollectPurpose::PreReport);
  EXPECT_EQ(host.kernel.release, "7.3.6-arch1-2");
  EXPECT_EQ(host.kernel.running_pkgbase, "linux");
  EXPECT_EQ(host.kernel.module_directory, holonight_packages_advisor::ModuleDirectoryState::Present);
  std::filesystem::remove_all(tree.base() / "modules/7.3.6-arch1-2");
  host = run(*collector, CollectPurpose::PostReport);
  EXPECT_EQ(host.kernel.module_directory, holonight_packages_advisor::ModuleDirectoryState::Missing);
  EXPECT_THAT(host.coverage, IsEmpty());
}

TEST(KernelCollector, AnInaccessibleModulePathDiffersFromMissingPkgbase) {
  ProcTree tree;
  tree.write("invalid-parent", "not a directory");
  auto bad_path = makeKernelCollector(tree.base() / "invalid-parent", "release");
  const auto unknown = run(*bad_path, CollectPurpose::PostReport);
  EXPECT_EQ(unknown.kernel.module_directory, holonight_packages_advisor::ModuleDirectoryState::Unknown);
  ASSERT_EQ(unknown.coverage.size(), 1U);
  EXPECT_EQ(unknown.coverage.front().source, "kernel");

  tree.write("modules/release/other", "");
  auto no_pkgbase = makeKernelCollector(tree.roots().modules, "release");
  const auto present = run(*no_pkgbase, CollectPurpose::PostReport);
  EXPECT_EQ(present.kernel.module_directory, holonight_packages_advisor::ModuleDirectoryState::Present);
  EXPECT_THAT(sources(present), ElementsAre("kernel: Cannot read pkgbase for the running kernel."));
}

TEST(KernelCollector, AnUnknownReleaseIsACoverageNote) {
  ProcTree tree;
  auto collector = makeKernelCollector(tree.roots().modules, "");
  EXPECT_THAT(sources(run(*collector, CollectPurpose::PreReport)),
              ElementsAre("kernel: The running kernel release is not known."));
}

// ---- modules ----

TEST(ModulesCollector, LoadedModulesAndTheirVersionFilesAreRead) {
  ProcTree tree;
  tree.write("proc/modules", "nvidia_uvm 4022272 0 - Live 0x0\nnvidia 14114816 1 nvidia_uvm, Live 0x0\n");
  tree.write("sys/module/nvidia/version", "620.73.04\n");
  tree.write("sys/module/nvidia_uvm/refcnt", "0\n");  // no version file: in-tree style
  auto collector = makeModulesCollector(tree.roots().proc, tree.roots().sys);
  const auto host = run(*collector, CollectPurpose::PreReport);
  EXPECT_THAT(host.loaded_modules, UnorderedElementsAre("nvidia", "nvidia_uvm"));
  EXPECT_EQ(host.module_versions.at("nvidia"), "620.73.04");
  EXPECT_FALSE(host.module_versions.contains("nvidia_uvm"));
  EXPECT_THAT(host.coverage, IsEmpty());
}

TEST(ModulesCollector, AnUnreadableModuleTreeIsANoteNamingTheModuleVersions) {
  ProcTree tree;
  tree.write("proc/modules", "nvidia 1 0 - Live 0x0\n");
  std::filesystem::permissions(tree.base() / "sys/module", std::filesystem::perms::none);
  auto collector = makeModulesCollector(tree.roots().proc, tree.roots().sys);
  const auto host = run(*collector, CollectPurpose::PreReport);
  EXPECT_THAT(host.loaded_modules, ElementsAre("nvidia"));
  ASSERT_EQ(host.coverage.size(), 1U);
  EXPECT_THAT(host.coverage[0].text, ::testing::HasSubstr("module versions"));
}

// ---- DKMS ----

TEST(DkmsConf, BuiltAndDestinationNamesAreReadWithVariablesExpanded) {
  EXPECT_THAT(dkmsModuleNames("PACKAGE_NAME=\"example\"\nPACKAGE_VERSION=1.0\nBUILT_MODULE_NAME[0]=\"$PACKAGE_NAME\"\n"
                              "BUILT_MODULE_NAME[1]=helper\nDEST_MODULE_NAME[1]=\"renamed\"\n"),
              ElementsAre("example", "renamed"));
  EXPECT_THAT(dkmsModuleNames("PACKAGE_NAME=onlyname\nPACKAGE_VERSION=2\n"), ElementsAre("onlyname"));
  EXPECT_THAT(dkmsModuleNames("# nothing\n"), IsEmpty());
}

TEST(DkmsCollector, TheTreesOfCollectedPackagesAreReadFromTheSrcRoot) {
  ProcTree tree;
  tree.write("src/example-1.0/dkms.conf", "PACKAGE_NAME=example\nBUILT_MODULE_NAME[0]=example\n");
  HostFacts host;
  host.packages = {
      PackageFacts{
          .name = "example-dkms",
          .version = "1.0-1",
          .files = {"usr/src/example-1.0/dkms.conf", "usr/src/example-1.0/example.c"},
          .depends = {},
          .provides = {},
          .dkms_trees = {},
      },
  };
  auto collector = makeDkmsCollector(tree.roots().src);
  host = run(*collector, CollectPurpose::PreReport, host);
  ASSERT_EQ(host.packages[0].dkms_trees.size(), 1U);
  EXPECT_EQ(host.packages[0].dkms_trees[0].directory, "usr/src/example-1.0");
  EXPECT_THAT(host.packages[0].dkms_trees[0].modules, ElementsAre("example"));
}

// ---- processes ----

TEST(ProcessCollector, OnlyTheUsersProcessesAreInspectedAndTheirMapsInterned) {
  ProcTree tree;
  tree.process(100, kMe, "kate", {"usr/lib/libc.so.6", "usr/bin/kate"});
  tree.process(101, kMe, "konsole", {"usr/lib/libc.so.6"}, {"usr/lib/libold.so"});
  tree.process(200, kMe + 1, "someone-else", {"usr/lib/secret.so"});
  auto collector = makeProcessCollector(tree.roots().proc, kMe);
  const auto host = run(*collector, CollectPurpose::PreReport);
  const auto& table = host.processes;
  EXPECT_TRUE(table.mapped_collected);
  EXPECT_THAT(table.paths, ElementsAre("usr/bin/kate", "usr/lib/libc.so.6", "usr/lib/libold.so"));
  ASSERT_EQ(table.processes.size(), 2U);
  for (const auto& process : table.processes) {
    EXPECT_NE(process.name, "someone-else");
    if (process.pid == 101) {
      EXPECT_EQ(process.start_ticks, 1000U);
      ASSERT_EQ(process.deleted.size(), 1U);
      EXPECT_EQ(table.paths[process.deleted[0]], "usr/lib/libold.so");
    }
  }
  EXPECT_THAT(host.coverage, IsEmpty());
}

TEST(ProcessCollector, MissingMapsAreCountedAsNotInspected) {
  ProcTree tree;
  tree.process(100, kMe, "fine", {"usr/bin/fine"});
  tree.process(101, kMe, "no-maps", {}, {}, false);
  tree.process(102, kMe, "vanished", {}, {}, false);
  auto collector = makeProcessCollector(tree.roots().proc, kMe);
  const auto host = run(*collector, CollectPurpose::PreReport);
  EXPECT_EQ(host.processes.processes.size(), 1U);
  EXPECT_EQ(host.processes.not_inspected, 2U);
  EXPECT_THAT(sources(host), ElementsAre("processes: 2 processes not inspected."));
}

TEST(ProcessCollector, TheBaselineAndPostScansKeepOnlyDeletedMaps) {
  ProcTree tree;
  tree.process(100, kMe, "kate", {"usr/bin/kate"}, {"usr/lib/libfoo.so.1"});
  auto collector = makeProcessCollector(tree.roots().proc, kMe);
  const auto host = run(*collector, CollectPurpose::PostReport);
  EXPECT_FALSE(host.processes.mapped_collected);
  ASSERT_EQ(host.processes.processes.size(), 1U);
  EXPECT_THAT(host.processes.processes[0].mapped, IsEmpty());
  ASSERT_EQ(host.processes.processes[0].deleted.size(), 1U);
}

// ---- systemd ----

std::shared_ptr<FakeSystemdPort> portWith(SystemdScope scope, std::vector<SystemdUnit> units) {
  auto port = std::make_shared<FakeSystemdPort>();
  port->units_of[scope] = std::move(units);
  return port;
}

HostFacts hostShipping(std::vector<std::string> files) {
  HostFacts host;
  host.packages = {
      PackageFacts{
          .name = "p",
          .version = "1",
          .files = std::move(files),
          .depends = {},
          .provides = {},
          .dkms_trees = {},
      },
  };
  return host;
}

TEST(SystemdCollector, BothManagersAreAskedForTheShippedUnits) {
  auto port =
      portWith(SystemdScope::System, {{.name = "sshd.service", .active_state = "active", .sub_state = "running"}});
  port->units_of[SystemdScope::User] = {{.name = "pipewire.service", .active_state = "active", .sub_state = "running"}};
  auto collector = makeSystemdCollector(port);
  const auto host = run(*collector, CollectPurpose::PreReport,
                        hostShipping({
                            "usr/lib/systemd/system/sshd.service",
                            "usr/lib/systemd/user/pipewire.service",
                            "usr/lib/systemd/system/getty@.service",
                        }));
  ASSERT_EQ(port->asked.size(), 2U);
  EXPECT_EQ(port->asked[0].first, SystemdScope::System);
  EXPECT_THAT(port->asked[0].second, ElementsAre("getty@*.service", "sshd.service"));
  EXPECT_EQ(port->asked[1].first, SystemdScope::User);
  ASSERT_EQ(host.systemd.units.size(), 2U);
  EXPECT_EQ(host.systemd.units[1].scope, Scope::User);
  EXPECT_THAT(host.systemd.failed, IsEmpty());
}

TEST(SystemdCollector, NoSystemBusIsANoteAndTheUserManagerIsStillAsked) {
  auto port =
      portWith(SystemdScope::User, {{.name = "pipewire.service", .active_state = "active", .sub_state = "running"}});
  port->error_of[SystemdScope::System] = SystemdError{.kind = SystemdError::Kind::NoBus, .detail = {}};
  auto collector = makeSystemdCollector(port);
  const auto host = run(*collector, CollectPurpose::PreReport,
                        hostShipping({"usr/lib/systemd/system/sshd.service", "usr/lib/systemd/user/pipewire.service"}));
  EXPECT_THAT(sources(host), ElementsAre("systemd: no system bus"));
  ASSERT_EQ(host.systemd.units.size(), 1U);
  EXPECT_EQ(host.systemd.units[0].name, "pipewire.service");
}

TEST(SystemdCollector, WithoutSystemdThereIsANoteAndNoQuery) {
  auto collector = makeSystemdCollector(nullptr);
  const auto host = run(*collector, CollectPurpose::PreReport, hostShipping({"usr/lib/systemd/system/sshd.service"}));
  EXPECT_THAT(sources(host), ElementsAre("systemd: systemd is not available."));
  EXPECT_THAT(host.systemd.units, IsEmpty());
}

TEST(SystemdCollector, TheBaselineAsksForFailedUnitsOnly) {
  auto port = std::make_shared<FakeSystemdPort>();
  port->failed_of[SystemdScope::System] = {{.name = "a.service", .active_state = "failed", .sub_state = "failed"}};
  auto collector = makeSystemdCollector(port);
  const auto host = run(*collector, CollectPurpose::Baseline, hostShipping({"usr/lib/systemd/system/sshd.service"}));
  EXPECT_THAT(port->asked, IsEmpty());
  ASSERT_EQ(host.systemd.failed.size(), 1U);
  EXPECT_EQ(host.systemd.failed[0].name, "a.service");
  EXPECT_THAT(host.systemd.failed_queried, ::testing::UnorderedElementsAre(Scope::System, Scope::User));

  port->error_of[SystemdScope::System] = SystemdError{.kind = SystemdError::Kind::NoBus};
  const auto partial = run(*collector, CollectPurpose::Baseline);
  EXPECT_THAT(partial.systemd.failed, IsEmpty());
  EXPECT_THAT(partial.systemd.failed_queried, ElementsAre(Scope::User));
  EXPECT_THAT(sources(partial), ElementsAre("systemd: no system bus"));
}

// ---- hooks ----

constexpr const char* kMkinitcpioHook = R"([Trigger]
Type = Path
Operation = Install
Operation = Upgrade
Operation = Remove
Target = usr/lib/initcpio/*
Target = usr/lib/firmware/*
Target = usr/lib/modules/*/extramodules/
Target = usr/src/*/dkms.conf

[Trigger]
Type = Path
Operation = Install
Operation = Upgrade
Target = usr/lib/modules/*/vmlinuz

[Action]
Description = Updating linux initcpios...
When = PostTransaction
Exec = /usr/share/libalpm/scripts/mkinitcpio install
NeedsTargets
)";

TEST(HookClassifier, TheRealMkinitcpioHookIsAnInitramfsHook) {
  const auto hook = parseHookFile(kMkinitcpioHook);
  EXPECT_EQ(hook.exec, "/usr/share/libalpm/scripts/mkinitcpio install");
  EXPECT_EQ(classifyHookFile(hook), holonight_packages_advisor::HookKind::InitramfsOrBootloader);
}

TEST(HookClassifier, AGenericHookIsGenericAndAnUnreadableFileIsUnclassified) {
  const auto generic = parseHookFile(
      "[Trigger]\nType = Path\nTarget = usr/share/icons/*\n[Action]\nExec = /usr/bin/gtk-update-icon-cache\n");
  EXPECT_EQ(classifyHookFile(generic), holonight_packages_advisor::HookKind::Generic);
  const HookFileReader none = [](const std::filesystem::path&) { return std::optional<std::string>(); };
  EXPECT_FALSE(classifyHook("/etc/pacman.d/hooks/x.hook", none).has_value());
  EXPECT_FALSE(readHookFile("relative/x.hook").has_value());
  EXPECT_FALSE(readHookFile("/etc/passwd").has_value());
}

TEST(HookClassifier, FailedHooksAreClassifiedInPlace) {
  holonight_packages_advisor::ExecutionFacts facts;
  facts.failed_hooks = {
      {.name = "a.hook", .file_path = "/h/a.hook", .kind = {}, .classified = false},
      {.name = "b.hook", .file_path = "/h/b.hook", .kind = {}, .classified = false},
  };
  classifyFailedHooks(facts, [](const std::filesystem::path& path) -> std::optional<std::string> {
    if (path == "/h/a.hook") {
      return std::string(kMkinitcpioHook);
    }
    return std::nullopt;
  });
  EXPECT_TRUE(facts.failed_hooks[0].classified);
  EXPECT_EQ(facts.failed_hooks[0].kind, holonight_packages_advisor::HookKind::InitramfsOrBootloader);
  EXPECT_FALSE(facts.failed_hooks[1].classified);
}

// ---- the whole production set over one fixture tree (REQ-F-034) ----

TEST(SystemCollector, AFullCollectionOverTheFourRootsProducesTheExpectedFacts) {
  ProcTree tree;
  tree.write("modules/7.3.6-arch1-2/pkgbase", "linux\n");
  tree.write("proc/modules", "nvidia 1 0 - Live 0x0\n");
  tree.write("sys/module/nvidia/version", "620.73.04\n");
  tree.process(100, kMe, "kate", {"usr/lib/libnvidia.so"});
  auto source = std::make_shared<FakeLocalPackageFactsSource>();
  source->result.packages = {
      {
          .name = "nvidia-utils",
          .version = "620.73.04-1",
          .files = {"usr/lib/libnvidia.so", "usr/lib/systemd/system/nvidia-persistenced.service"},
          .depends = {},
          .provides = {},
          .install_date = 1764720000,
      },
  };
  source->result.pinners = {
      {
          .name = "nvidia-open",
          .version = "620.73.04-3",
          .files = {"usr/lib/modules/7.3.6-arch1-2/extramodules/nvidia.ko.zst"},
          .depends =
              {
                  {
                      .name = "nvidia-utils",
                      .op = holonight_packages_domain::DependencyOp::Equal,
                      .version = "620.73.04",
                  },
              },
          .provides = {},
      },
  };
  auto port = portWith(SystemdScope::System,
                       {{.name = "nvidia-persistenced.service", .active_state = "active", .sub_state = "running"}});
  auto collector = makeSystemCollector(
      {.roots = tree.roots(), .kernel_release = "7.3.6-arch1-2", .uid = kMe, .packages = source, .systemd = port});
  const std::vector<Change> changes{upgradeOf("nvidia-utils")};
  const auto host = collector->collect(CollectPurpose::PreReport, changes);
  EXPECT_THAT(host.coverage, IsEmpty());
  EXPECT_EQ(host.kernel.running_pkgbase, "linux");
  EXPECT_THAT(host.loaded_modules, ElementsAre("nvidia"));
  EXPECT_EQ(host.module_versions.at("nvidia"), "620.73.04");
  ASSERT_EQ(host.packages.size(), 2U);
  EXPECT_EQ(host.packages[1].depends[0].op, holonight_packages_advisor::DependencyOp::Equal);
  EXPECT_EQ(host.packages[0].install_date, 1764720000);  // arch-news-matching D-8: copied to the advisor
  EXPECT_EQ(host.packages[1].install_date, 0);
  EXPECT_EQ(host.processes.processes.size(), 1U);
  EXPECT_EQ(host.systemd.units.size(), 1U);
  EXPECT_THAT(source->asked, ElementsAre(ElementsAre("nvidia-utils")));
}

}  // namespace
