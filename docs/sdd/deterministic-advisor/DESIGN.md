# Deterministic update advisor (Phase 5a) — DESIGN (HoloNight Packages)

Status: Draft, 2026-12-01. This design implements `docs/sdd/deterministic-advisor/SPEC.md` (55 REQ-F, 4 REQ-NF, 12 REQ-C) and settles its open questions OQ-A1 to OQ-A9 (section 16). It adds a pure rule engine, plain-C++ fact collectors, one additive D-Bus signal of the helper, and an advisor card in the GUI. It changes no existing D-Bus method or signal, no argument type, and nothing in `apps/packaged`.

## 1. Intent in one paragraph

The helper reports what only it can see while a transaction runs: the `.pacnew` and `.pacsave` paths that libalpm created and the hooks and package operations that logged an error. It sends them in one new targeted signal, `ExecutionFacts`, just before the `Execute` reply. Everything else is computed in the GUI process, unprivileged. When a preview opens, an application-layer `AdvisorService` runs plain-C++ collectors on a worker thread (local package database, running kernel, loaded modules, the user's process maps, systemd unit states) and calls the pure function `advise()` of `src/advisor`, which returns an `AdvisorReport`. At Apply the service captures a baseline of failed units, process maps and the old file lists. After the helper replies, the same service collects fresh facts and calls `advise()` again with the baseline and the execution facts. An `AdvisorCard` composite shows the report on the confirm page, the upgrade preview page and the result page. The advisor never blocks a transaction and never changes a package.

## 2. Findings that shape the design

These come from reading the code. Each one changes something the SPEC does not state.

| # | Finding | Consequence |
|---|---------|-------------|
| F-1 | `src/advisor/CMakeLists.txt` is an INTERFACE library that links `holonight_packages_domain Qt6::Core Qt6::Network`. `holonight_packages_domain` links `Qt6::Core` PRIVATE, and CMake propagates a private link dependency of a static library to its consumers as `$<LINK_ONLY:...>`. | The advisor must link no other target at all. It cannot link `holonight_packages_domain`, or REQ-C-001's link check ("no Qt target") would see Qt through the domain (D-2, D-3). |
| F-2 | `src/platform/CMakeLists.txt` is an INTERFACE library that links `Qt6::Core Qt6::Gui Qt6::DBus`. | The collectors become a plain C++23 static library. The QtDBus systemd adapter moves to `apps/packages/app` (D-9). |
| F-3 | The helper derives its only hook signal, `WarningToken::HookFailed`, with `logMentions(session.logLines(), "command failed to execute correctly")` in `ExecutionDriver::commit()` (`execution_driver.cpp`) and `UpgradeDriver::commitStep()` (`upgrade_driver.cpp`). `AlpmSession::logTrampoline` keeps only `ALPM_LOG_ERROR` and `ALPM_LOG_WARNING` lines in `logLines_`, with no ordering against events. | REQ-F-030 (no text matching) means these two call sites are replaced by the bracketing recorder (D-5). `HookFailed` is then derived from the recorded facts. The other `logMentions` users (`required key missing`, `.sig'`, in `failure_reporter.cpp`, `sync_refresher.cpp`, `upgrade_driver.cpp`) classify key-import failures and stay (section 15, item 1). |
| F-4 | `AlpmSession` has an event trampoline and a download and progress handler, but the log callback is private to `AlpmSession`. `ExecutionDriver::onEvent` and `EventMapper::onEvent` already receive every event, including `ALPM_EVENT_HOOK_RUN_START`, `ALPM_EVENT_HOOK_RUN_DONE`, `ALPM_EVENT_PACKAGE_OPERATION_START/DONE`. `ALPM_EVENT_PACNEW_CREATED` and `ALPM_EVENT_PACSAVE_CREATED` are ignored. | One new `setLogHandler` on `AlpmSession` (level only, no text) plus one recorder fed from the existing event lambda. Event and log callbacks run on the same libalpm thread, so their order is the order libalpm made them. |
| F-5 | `/usr/include/alpm.h` (libalpm 16.0.1, pacman 7.1.0): `alpm_event_pacnew_created_t.file` and `alpm_event_pacsave_created_t.file` are documented as "Filename of the file without the .pacnew / .pacsave suffix". `alpm_event_hook_run_t` has `name`, `desc`, `position`, `total` and no file path. `ALPM_EVENT_SCRIPTLET_INFO` carries one output line and has no start or done event. | The helper appends the suffix itself. The hook file path is resolved by the helper from its hook directories (`AlpmSession::hookDirectories`). A scriptlet has no bracket of its own: its bracket is the package operation (`PACKAGE_OPERATION_START` to `DONE`), inside which libalpm runs `pre_*` and `post_*` scriptlets. |
| F-6 | libalpm source is not available on this machine. The header does not state in which bracket the error log of a failed hook or scriptlet is emitted. The existing test `userns_hook_test.cpp` shows only that a failing post-transaction hook leaves an `ALPM_LOG_ERROR` line in the session log. | The bracketing premise of REQ-F-030 is an assumption (R-1). Task T-001 is a spike that records the ordered event and log stream from real libalpm before any other code is written (section 11). |
| F-7 | Hook and scriptlet execution needs `chroot`. The repository runs those tests in `tests/transaction/userns_*` (`test_holonight_transaction_userns`, with `userns_skip_policy` and `userns_require_policy`). `.pacnew` and `.pacsave` creation needs no chroot and runs in the ordinary fixture-root tests (`tests/transaction/execution_test.cpp`). `tests/support/package_spec.h` has a `backup` list but no install-script field. | The hook and scriptlet fixture tests of REQ-F-030 live in the userns executable. `PackageSpec` gains an optional install script (new; T-003). |
| F-8 | `HelperService::execute` replies from the helper's own thread, in a lambda that receives the whole `ExecutionResult`; `Progress` is sent with `QDBusMessage::createTargetedSignal` from the same thread through the same `connection_`. The GUI subscribes to `Progress` with `connection.connect(... SLOT(onProgress(...)))` and decodes the `Execute` reply strictly (`helper_wire::decodeExecuteReply` returns `NoReply` for a wrong signature). | A new out argument of `Execute` would make an older GUI read a successful transaction as "unknown". A signal does not (OQ-A1, D-4). |
| F-9 | `check-layering.py` rule Y-004 (with `--base`) fails on any change under `apps/helper/dbus`. It comes from transaction-history REQ-F-035. `Taskfile.yml` calls the script without `--base`, so it is dormant, but a policy fixture exercises it. `scripts/check-helper-artifacts.py` A-001 fixes the method set, not the signal set. `README.md` of the helper says "A reply never contains free text". | Y-004's clause on `apps/helper/dbus` is replaced by an "added lines only" check (section 14). The README contract gains the new signal (T-004). |
| F-10 | `TransactionFlow::confirm()` goes `Previewed -> Authorizing`. `TransactionController::onFlowChanged()` is the one place that sees every state change and where `previewRows` are set when `flow_.prepared()` appears. `Page::Confirm` is the page of both an install/remove preview (`TransactionConfirmPage.qml`) and an upgrade preview (`UpgradePreviewPage.qml`); the dialog picks the page. `TransactionFlow::onExecuted` stores `changed_` and `warnings_` from the `ExecutionResult`. | The advisor hooks into `TransactionController`, not into the flow's state machine. The flow only keeps the execution facts (section 9). |
| F-11 | `holonight_packages_application::WorkRunner` is a Qt-free port: `work` runs on a worker, `done` runs on the service thread. `QtWorkRunner` exists only in `apps/helper`; `ManualWorkRunner` (`tests/support/manual_work_runner.h`) runs it inline or on demand. | The advisor service reuses `WorkRunner`. The GUI gets its own `QtConcurrent` runner in `apps/packages/app`. |
| F-12 | `AlpmPackageSource::enumerateInstalledPackages` opens a fresh `alpm_initialize` handle per call and reads `alpm_pkg_get_files` only for desktop entries. No port returns file lists, `depends` or `provides`. | A new read-only domain port and a backends adapter (OQ-A3, D-8). |
| F-13 | Rule U-001 of `check-layering.py` matches `call(QStringLiteral("<name>"))` in `apps/packages` and allows only the helper's four methods. Rule T-001 matches the helper's bus name outside `DBusTransactionService` and `HelperWire`. | The new `DBusSystemdPort` builds its messages with `QDBusMessage::createMethodCall` and constants, never with the `call(QStringLiteral(...))` spelling, and never names the helper bus. A policy fixture confirms both. |
| F-14 | `HnStatusIndicator` has the values neutral, info, success, warning and error (holonight-qt `docs/shared-controls-usage-guide.md`); the existing `UpdatesInlineNotice.qml` uses `HnStatusIndicator.Info/Warning/Error`. The existing transaction pages use `HnLabel` and `HoloniightPalette.*`, and `Controls.Popup` for the dialog. | The "notice", "warning" and "error" roles of REQ-F-052 map to `Info`, `Warning` and `Error`; muted text is `HoloniightPalette.textMuted` (D-18). |
| F-15 | The History feature (`HistoryModel`) reads on `QtConcurrent::run` with a `QFutureWatcher`, and exposes `loading`, `loaded`, and a model to QML. | The same pattern is used for the card's state; no new threading primitive. |

## 3. Components and module placement

### 3.1 Diagram and dependency direction

```
 holonight-packages (GUI process, unprivileged)                      holonight-package-helper (root)
 +------------------------------------------------------------+      +----------------------------------------+
 | qml/advisor  AdvisorCard, AdvisorReportDialog, ...          |      | src/transaction                        |
 | qml/transactions pages (card on top), qml/updates          |      |   execution_facts_recorder.{h,cpp}     |
 |        |                                                   |      |   AlpmSession::setLogHandler           |
 | apps/packages/app                                          |      |   ExecutionDriver / UpgradeDriver      |
 |   AdvisorController, AdvisorReportView, models             |      |      -> ExecutionResult.facts          |
 |   DBusSystemdPort (QtDBus -> org.freedesktop.systemd1)     |      | apps/helper                            |
 |   QtConcurrentWorkRunner                                   |      |   HelperService::sendExecutionFacts    |
 |   DBusTransactionService (+ ExecutionFacts subscription)   |<-----+   signal ExecutionFacts (targeted)     |
 |        |  AdvisorPort                                      |      +----------------------------------------+
 | src/application  AdvisorService, advisor_inputs            |
 |        |  uses                    |  uses                  |
 | src/platform  collectors,         src/advisor  advise(),   |
 |   SystemdPort (interface)           types, rules           |
 |        |  uses (port)                                      |
 | src/domain  LocalPackageFactsSource, ExecutionFacts        |
 |        ^  implements                                       |
 | src/backends  AlpmLocalPackageFactsSource (read-only)      |
 +------------------------------------------------------------+
 shared by both processes: src/helper_protocol (wire structs, QtDBus marshalling)
```

Dependency direction: `qml` -> `apps/packages/app` -> `src/application` -> (`src/platform` -> `src/advisor`) and `src/domain` <- `src/backends`. `src/advisor` depends on nothing (no target, no Qt, no libalpm, no domain). `src/platform` depends on `src/advisor` (types) and `src/domain` (the local-facts port) and on no Qt target. `apps/packages/app/PackagesApplication.cpp` (the composition root) is the only place that names `AlpmLocalPackageFactsSource`, `DBusSystemdPort`, the real host roots and `uname`.

### 3.2 New and changed files

| Path | Owner target | New/changed | Content |
|------|--------------|-------------|---------|
| `src/advisor/CMakeLists.txt` | `holonight_packages_advisor` | changed | STATIC library, links nothing (`target_compile_features cxx_std_23` only). |
| `src/advisor/include/holonight_packages_advisor/level.h` | same | new | `Level`, `Severity`, `levelName` |
| `.../report.h` | same | new | `EvidenceRow`, `Finding`, `Task`, `CoverageNote`, `AdvisorReport`, `Phase` |
| `.../change.h` | same | new | `ChangeKind`, `Change` |
| `.../host_facts.h` | same | new | `PackageFacts`, `Dependency`, `KernelFacts`, `ProcessTable`, `ProcessEntry`, `UnitState`, `SystemdFacts`, `HostFacts` |
| `.../baseline.h` | same | new | `Baseline` |
| `.../execution_facts.h` | same | new | `ExecutionFacts`, `FailedHook`, `FailedScriptlet`, `HookKind` |
| `.../advisor.h` | same | new | `advise()`, `RuleContext`, `RuleOutput`, `ExtraRule` |
| `.../unit_files.h` | same | new | `shippedUnits()` (pure; used by U1 and by the systemd collector) |
| `src/advisor/src/advise.cpp`, `change_index.{h,cpp}`, `report_builder.cpp` | same | new | orchestration, set-based index, aggregation and wording |
| `src/advisor/src/rule_k1.cpp`, `rule_k2.cpp`, `rule_g1.cpp`, `rule_b1.cpp`, `rule_no_safe_restart.cpp`, `rule_l1.cpp`, `rule_u1.cpp`, `rule_p1.cpp` ... `rule_p5.cpp`, `rules.h` | same | new | one function per rule; `kRules` table in `rules.cpp` |
| `src/platform/CMakeLists.txt` | `holonight_packages_platform` | changed | STATIC library; links `holonight_packages_advisor` and `holonight_packages_domain`; no Qt target. |
| `src/platform/include/holonight_packages_platform/fact_roots.h` | same | new | `FactRoots` (no default values) |
| `.../fact_collector.h`, `host_facts_collector.h` | same | new | `FactCollector`, `CollectContext`, `HostFactsCollector`, `makeSystemCollector` |
| `.../systemd_port.h` | same | new | `SystemdPort`, `SystemdUnit`, `SystemdError`, `SystemdScope` |
| `.../hook_classifier.h` | same | new | `parseHookFile`, `classifyHook`, `HookFileReader` |
| `src/platform/src/*.cpp` | same | new | `local_packages_collector`, `kernel_collector`, `modules_collector`, `dkms_collector` (+ `dkms_conf.cpp`), `process_collector`, `systemd_collector`, `host_facts_collector`, `hook_classifier` |
| `src/domain/include/holonight_packages_domain/execution_facts.h` | `holonight_packages_domain` | new | wire-level `ExecutionFacts` |
| `src/domain/include/holonight_packages_domain/transaction_result.h` | same | changed | `ExecutionResult::facts` |
| `src/domain/include/holonight_packages_domain/local_package_facts.h` (+ `src/local_package_facts.cpp`) | same | new | `LocalPackageFacts`, `LocalPackageFactsSource` port |
| `src/backends/include/holonight_packages_backends/alpm_local_package_facts_source.h`, `src/alpm_local_package_facts_source.cpp` | `holonight_packages_backends` | new | read-only adapter |
| `src/application/include/holonight_packages_application/advisor_port.h`, `advisor_service.h`, `advisor_inputs.h`; `src/advisor_service.cpp`, `src/advisor_inputs.cpp` | `holonight_packages_application` | new | port, service, plan/result/facts conversion |
| `src/application/include/.../transaction_flow.h`, `src/transaction_flow.cpp` | same | changed | keeps `ExecutionFacts` of the last result (`facts()`); no state or transition changes |
| `src/transaction/src/execution_facts_recorder.{h,cpp}` | `holonight_packages_transaction` | new | bracketing state machine and event adapter |
| `src/transaction/src/alpm_session.{h,cpp}` | same | changed | `setLogHandler(LogHandler)` |
| `src/transaction/src/execution_driver.{h,cpp}`, `upgrade_driver.{h,cpp}` | same | changed | feed the recorder; set `result.facts`; derive `HookFailed` from facts; remove two `logMentions` calls |
| `src/helper_protocol/HelperProtocol.{h,cpp}` | `holonight_packages_helper_protocol` | changed | `HookFailureWire`, `ScriptletFailureWire`, `ExecutionFactsWire`, marshalling operators |
| `apps/helper/dbus/org.holonight.PackageHelper1.xml` | helper | changed (added lines only) | signal `ExecutionFacts`; version comment |
| `apps/helper/HelperIdentity.h`, `HelperService.{h,cpp}`, `WireTypes.{h,cpp}` | helper | changed | `kProtocolVersion = 3`; `sendExecutionFacts`; `toWire(ExecutionFacts)` |
| `apps/helper/README.md` | helper | changed | client contract item for the signal; VM gate record (REQ-C-011) |
| `apps/packages/app/HelperWire.{h,cpp}`, `DBusTransactionService.{h,cpp}` | `holonight-packages` | changed | `decodeExecutionFacts`, subscription, attach to the `Execute` result |
| `apps/packages/app/DBusSystemdPort.{h,cpp}` | same | new | QtDBus implementation of `SystemdPort` |
| `apps/packages/app/QtConcurrentWorkRunner.{h,cpp}` | same | new | `WorkRunner` on the global thread pool, `done` posted to the owner thread |
| `apps/packages/app/AdvisorController.{h,cpp}`, `AdvisorReportView.{h,cpp}` | same | new | view-model |
| `apps/packages/app/TransactionController.{h,cpp}` | same | changed | `advisor` property, calls into `AdvisorController` from `onFlowChanged()` and `confirm()` |
| `apps/packages/app/PackagesApplication.{h,cpp}`, `apps/packages/CMakeLists.txt` | same | changed | wiring; QML_ELEMENT headers added to `qt_add_qml_module SOURCES` |
| `qml/advisor/AdvisorCard.qml`, `AdvisorTaskRow.qml`, `AdvisorReportDialog.qml` | QML module `HolonightPackages` | new | picked up by the `GLOB_RECURSE` on `qml/*.qml` |
| `qml/transactions/TransactionConfirmPage.qml`, `UpgradePreviewPage.qml`, `TransactionResultPage.qml`, `qml/updates/UpdatesView.qml` | same | changed | card at the top; "Last update report" button |
| `scripts/check-layering.py`, `tests/policy/test_layering_policy.py`, `scripts/check-helper-artifacts.py` | policy | changed | rules A-101 to A-109 and the Y-004 change (section 14) |
| `tests/...`, `Taskfile.yml` | tests, tooling | new/changed | section 12; `bench:advisor` |

`apps/packaged`, the polkit policy, the bus policy and the systemd unit of the helper do not change (REQ-C-007).

## 4. Data model

### 4.1 Advisor types (`src/advisor`, namespace `holonight_packages_advisor`, std types only)

```cpp
enum class Level : std::uint8_t {                       // REQ-F-003; the order is the numeric order
  None, RestartApplication, RestartServices, LogOut, RebootRecommended, RebootStronglyRecommended, ManualIntervention };
[[nodiscard]] std::string_view levelName(Level level) noexcept;  // "Restart application", ..., "Manual intervention required"
enum class Severity : std::uint8_t { Info, Action };    // Info: shown, never raises the overall level (REQ-F-004)
enum class Phase : std::uint8_t { Pre, Post };

struct EvidenceRow { std::string label; std::string value; };
struct Finding {
  std::string rule_id;                                  // "K1", "G1", "P3", ...; stable, shown nowhere by default
  Severity severity = Severity::Action;
  Level level = Level::None;                            // None when severity == Info
  std::string title;                                    // without the "Expected:"/"Detected:" prefix; the engine adds it
  std::string explanation;
  std::vector<EvidenceRow> evidence;
};
struct Task { std::string kind; std::string text; std::string copy_text; };  // kind "pacnew" | "pacsave"
struct CoverageNote { std::string source; std::string text; };  // source: "kernel", "modules", "processes", "systemd", ...
struct AdvisorReport {
  Phase phase = Phase::Pre;
  Level overall = Level::None;
  std::string headline;
  std::vector<Finding> findings;                        // ordered: level descending, then rule table order
  std::vector<Task> tasks;
  std::vector<CoverageNote> coverage;
  [[nodiscard]] bool partial() const noexcept { return !coverage.empty(); }
};

enum class ChangeKind : std::uint8_t { Install, Upgrade, Remove, Replace };
struct Change {                                          // REQ-F-002
  std::string name;               // the installed package for Upgrade, Remove, Replace; the new package for Install
  std::string old_version;        // empty for Install
  std::string new_version;        // empty for Remove
  ChangeKind kind = ChangeKind::Install;
  std::string replaced_by;        // Replace only: the package that takes over (new_version belongs to it)
};
```

`Change::replaced_by` is a small addition to the SPEC's four fields. A replacement removes an installed package and installs another, and the installed one is the one whose local file list is read (D-17).

```cpp
struct Dependency { std::string name; DependencyOp op = DependencyOp::None; std::string version; };  // DependencyOp: None, Equal, ...
struct PackageFacts {
  std::string name;
  std::string version;                         // the installed version when the facts were read
  std::vector<std::string> files;              // relative to the root, no leading or trailing '/', directories omitted
  std::vector<Dependency> depends;
  std::vector<std::string> provides;           // names only
  std::vector<DkmsTree> dkms_trees;            // filled by the DKMS collector: { directory "usr/src/<name>-<ver>", module names }
};
struct KernelFacts {
  bool identified = false;                     // the running release was found under modulesRoot
  std::string release;                         // uname -r, injected
  std::string running_pkgbase;                 // contents of <modulesRoot>/<release>/pkgbase
  ModuleDirectoryState module_directory = ModuleDirectoryState::Unknown;  // Present, Missing, or Unknown
};
struct ProcessEntry {
  std::int32_t pid = 0;
  std::uint64_t start_ticks = 0;               // /proc/<pid>/stat field 22: with the pid it identifies the process
  std::string name;                            // /proc/<pid>/comm
  std::vector<std::uint32_t> mapped;           // ids into ProcessTable::paths; empty in deleted-only mode
  std::vector<std::uint32_t> deleted;          // ids of paths whose map line ends in " (deleted)"
};
struct ProcessTable {                          // interned: each distinct path is stored once
  bool collected = false;
  bool mapped_collected = false;               // false for baselines and post scans (deleted-only)
  std::vector<std::string> paths;              // sorted, unique, relative to the root
  std::vector<ProcessEntry> processes;         // only processes of the current user whose maps were read
  std::uint32_t not_inspected = 0;
};
enum class Scope : std::uint8_t { System, User };
struct UnitState { std::string name; Scope scope = Scope::System; std::string active_state; std::string sub_state; };
struct SystemdFacts { std::vector<UnitState> units; std::vector<UnitState> failed; };
struct HostFacts {
  KernelFacts kernel;
  std::set<std::string> loaded_modules;        // names with '-' mapped to '_'
  std::map<std::string, std::string> module_versions;  // /sys/module/<m>/version, when the file exists
  std::vector<PackageFacts> packages;          // installed changed packages, plus installed packages that pin one of them
  ProcessTable processes;
  SystemdFacts systemd;
  std::vector<CoverageNote> coverage;          // every collector failure and limit, in collection order
};
struct Baseline {                              // REQ-F-042, D-12
  std::vector<UnitState> failed_units;
  std::set<Scope> failed_queried;  // managers whose baseline failed-unit query succeeded
  ProcessTable processes;                      // deleted-only
  std::shared_ptr<const std::vector<PackageFacts>> old_packages;   // old file lists of the changed packages
  std::vector<CoverageNote> coverage;
};
enum class HookKind : std::uint8_t { Generic, InitramfsOrBootloader };
struct FailedHook { std::string name; std::string file_path; HookKind kind = HookKind::Generic; bool classified = false; };
struct FailedScriptlet { std::string package; std::string operation; };
struct ExecutionFacts {                        // advisor-side mirror of the wire facts, after classification
  bool reported = false;                       // false: the helper did not send facts (old helper, or lost)
  bool commit_started = false;                 // libalpm's commit began (D-16)
  std::vector<std::string> pacnew, pacsave;
  std::vector<FailedHook> failed_hooks;
  std::vector<FailedScriptlet> failed_scriptlets;
};
```

### 4.2 Domain types (`src/domain`, Qt-free, shared by the helper and the GUI)

```cpp
// execution_facts.h — what the helper observed; no classification (REQ-F-028).
struct FailedHookFact { std::string name; std::string file_path; };
struct FailedScriptletFact { std::string package; std::string operation; };   // "install", "upgrade", "remove", ...
struct ExecutionFacts {
  bool reported = false;                       // set by the GUI decoder when a facts signal was received
  bool commit_started = false;                 // the engine called alpm_trans_commit (set by the drivers, D-16)
  std::vector<std::string> pacnew;             // absolute path, with the ".pacnew" suffix
  std::vector<std::string> pacsave;
  std::vector<FailedHookFact> failed_hooks;
  std::vector<FailedScriptletFact> failed_scriptlets;
  [[nodiscard]] bool empty() const noexcept;   // no list entry and !commit_started
  bool operator==(const ExecutionFacts&) const = default;
};
// transaction_result.h: ExecutionResult gains `ExecutionFacts facts;`

// local_package_facts.h
enum class DependencyOp : std::uint8_t { None, Equal, GreaterEqual, LessEqual, Greater, Less };
struct LocalDependency { std::string name; DependencyOp op = DependencyOp::None; std::string version; };
struct LocalPackageFacts { std::string name, version; std::vector<std::string> files; std::vector<LocalDependency> depends;
                           std::vector<std::string> provides; };
struct LocalFactsError { std::string message; };
struct LocalFactsResult { std::vector<LocalPackageFacts> packages;   // installed members of `names`
                          std::vector<LocalPackageFacts> pinners; }; // installed packages not in `names` with a '=' dependency on a member or its provides
class LocalPackageFactsSource {
 public:
  /* special members as PackageSource; virtual ~LocalPackageFactsSource() in the .cpp */
  // Read-only and blocking: for a worker thread. A name that is not installed is absent from the result.
  // Checks local/ and ALPM_DB_VERSION before opening a fresh handle.
  // Package-cache, lookup and package data errors propagate, except ordinary package absence.
  [[nodiscard]] virtual std::expected<LocalFactsResult, LocalFactsError> read(std::span<const std::string> names) const = 0;
};
```

`DependencyOp` is defined in both libraries because the advisor links nothing. The application-layer conversion (`advisor_inputs.cpp`) maps one to the other with an exhaustive switch. The same holds for `ExecutionFacts`: two small types and one tested converter replace a cross-library include (D-2).

## 5. Interfaces

### 5.1 Engine entry point and rule seam (`advisor.h`)

```cpp
// Pure: no file, process, D-Bus, clock or network access (REQ-F-001). `baseline` and `execution` may be null.
// The report's finding titles carry "Expected: " for Phase::Pre and "Detected: " for Phase::Post (REQ-F-007).
[[nodiscard]] AdvisorReport advise(Phase phase, std::span<const Change> changes, const HostFacts& host,
                                   const Baseline* baseline = nullptr, const ExecutionFacts* execution = nullptr,
                                   std::span<const ExtraRule> extra_rules = {});

class ChangeIndex;                                     // built once per report (REQ-NF-003), see 8.2
struct RuleContext {
  Phase phase;
  std::span<const Change> changes;
  const HostFacts& host;
  const Baseline* baseline;
  const ExecutionFacts* execution;
  const ChangeIndex& index;
};
class RuleOutput {                                     // a rule only appends
 public:
  void finding(Finding finding);
  void task(Task task);
  void coverage(CoverageNote note);
};
using RuleFunction = void (*)(const RuleContext&, RuleOutput&);
using ExtraRule = std::function<void(const RuleContext&, RuleOutput&)>;   // REQ-F-008: Phase 5b adds the Arch News rule here
```

`advise()` builds the index, runs the table rules of the phase in table order, then the extra rules, then aggregates: the overall level is the maximum level over findings with `severity == Action`; findings are ordered by level (descending), then by rule order; `AdvisorReport::coverage` is the host's notes, the baseline's notes (Post), and the engine's own (a Post call whose `execution` is null or not `reported` adds `{"execution", "The helper did not report .pacnew files or hook failures."}`); the headline is built last (8.4). An exception in a rule is caught by the engine, the finding set of the other rules is kept, and a coverage note names the rule (REQ-F-036).

### 5.2 Rule table (`rules.h`, `rules.cpp`)

```cpp
enum class PhaseMask : std::uint8_t { Pre = 1, Post = 2, Both = 3 };
struct RuleSpec { std::string_view id; PhaseMask phases; RuleFunction run; };
inline constexpr std::array<RuleSpec, 12> kRules{{
    {"K1", PhaseMask::Pre, &ruleK1},          {"K2", PhaseMask::Pre, &ruleK2},
    {"G1", PhaseMask::Pre, &ruleG1},          {"B1", PhaseMask::Pre, &ruleB1},
    {"NoSafeRestart", PhaseMask::Pre, &ruleNoSafeRestart},
    {"L1", PhaseMask::Pre, &ruleL1},          {"U1", PhaseMask::Both, &ruleU1},
    {"P1", PhaseMask::Post, &ruleP1},         {"P2", PhaseMask::Post, &ruleP2},
    {"P3", PhaseMask::Post, &ruleP3},         {"P4", PhaseMask::Post, &ruleP4},
    {"P5", PhaseMask::Post, &ruleP5},
}};
```

The array holds twelve entries and a test asserts the ids and their order. Each `rule*` function lives in its own `.cpp`. The two irreducible lists are each defined once, in the file of their rule, with the comment REQ-C-006 asks for:

```cpp
// rule_b1.cpp
// KNOWN FRAGILITY (deterministic-advisor SPEC REQ-F-015, REQ-C-006): this irreducible list of microcode and firmware
// packages is incomplete by nature. It is the only definition; it is not revised in Phase 5a (SPEC R-4).
inline constexpr std::array<std::string_view, 2> kMicrocodePackages{"intel-ucode", "amd-ucode"};
inline constexpr std::string_view kFirmwarePrefix = "linux-firmware";
// rule_no_safe_restart.cpp   (REQ-F-016, REQ-C-006)
inline constexpr std::array<std::string_view, 2> kMessageBusPackages{"dbus", "dbus-broker"};
```

### 5.3 Collectors (`src/platform`)

```cpp
// fact_roots.h — no defaults anywhere (REQ-C-004). The production values are built in PackagesApplication.cpp.
struct FactRoots {
  std::filesystem::path proc;      // /proc
  std::filesystem::path sys;       // /sys
  std::filesystem::path modules;   // /usr/lib/modules
  std::filesystem::path src;       // /usr/src (dkms.conf), a fourth root; see section 15 item 8
};
enum class CollectPurpose : std::uint8_t { PreReport, Baseline, PostReport };
struct CollectContext {
  CollectPurpose purpose;
  std::span<const holonight_packages_advisor::Change> changes;
  holonight_packages_advisor::HostFacts& host;        // collectors append; later collectors read what earlier ones wrote
  std::stop_token stop;                               // checked between processes and between packages
};
struct CollectorError { std::string message; };       // becomes a coverage note; never an exception to the caller
class FactCollector {
 public:
  /* special members as PackageSource */
  [[nodiscard]] virtual std::string_view id() const noexcept = 0;                    // the coverage source name
  [[nodiscard]] virtual bool wanted(CollectPurpose purpose) const noexcept = 0;
  [[nodiscard]] virtual std::expected<void, CollectorError> collect(CollectContext& context) = 0;
};
class HostFactsCollector {
 public:
  explicit HostFactsCollector(std::vector<std::unique_ptr<FactCollector>> collectors);   // order = collection order
  // Never throws. Runs every wanted collector; a failed one adds {id, message} to host.coverage, and the rest still run.
  [[nodiscard]] holonight_packages_advisor::HostFacts collect(
      CollectPurpose purpose, std::span<const holonight_packages_advisor::Change> changes, std::stop_token stop) const;
};
struct SystemCollectorConfig {
  FactRoots roots;
  std::string kernel_release;                          // uname -r, injected (D-10)
  std::uint32_t uid = 0;                               // the current user, injected
  std::shared_ptr<const holonight_packages_domain::LocalPackageFactsSource> packages;   // required
  std::shared_ptr<SystemdPort> systemd;                // null: no systemd (REQ-F-041)
};
[[nodiscard]] std::unique_ptr<HostFactsCollector> makeSystemCollector(SystemCollectorConfig config);
```

Collection order and what each one adds (a collector that is not `wanted` for the purpose is skipped):

| Collector (`id`) | Pre | Baseline | Post | Reads | Adds to HostFacts |
|---|---|---|---|---|---|
| `LocalPackagesCollector` ("packages") | yes | yes (old lists) | yes (new lists) | `LocalPackageFactsSource::read(changed names)` | `packages` |
| `KernelCollector` ("kernel") | yes | no | yes | `modules/<release>/pkgbase`, existence of `modules/<release>` | `kernel` |
| `ModulesCollector` ("modules") | yes | no | no | `proc/modules`, `sys/module/<m>/version` | `loaded_modules`, `module_versions`; note when `sys/module` is unreadable (REQ-F-039) |
| `DkmsCollector` ("dkms") | yes | no | no | `src/<name>-<ver>/dkms.conf` for the dkms trees of `packages` | `packages[].dkms_trees` |
| `ProcessCollector` ("processes") | full | deleted-only | deleted-only | `proc/<pid>/{status,stat,comm,maps}` | `processes`; note `N processes not inspected` (REQ-F-037) |
| `SystemdCollector` ("systemd") | units | failed | units + failed | `SystemdPort` | `systemd`; notes `no system bus`, `no user bus`, `systemd is not available` (REQ-F-040, REQ-F-041) |

`ProcessCollector` inspects a process only when `status` shows the injected real uid. It reads each `maps` file once, keeps lines whose last field starts with `/`, strips the leading `/`, drops a trailing ` (deleted)` into the `deleted` id list, and interns the path (an `std::unordered_map<std::string_view, std::uint32_t>` over a deque of strings, then one sort at the end that remaps ids). A missing or unreadable `maps`, or a vanished directory, adds one to `not_inspected`. A cancelled `stop_token` ends the scan and returns an error; the service discards the result.

`SystemdCollector` takes the unit names from `shippedUnits()` of the advisor over `packages[].files` and asks `SystemdPort::units` once per scope with the patterns (a template `foo@.service` becomes the pattern `foo@*.service`). For `Baseline` and the failed part of `PostReport` it calls `failedUnits`.

### 5.4 Systemd port (`systemd_port.h`)

```cpp
enum class SystemdScope : std::uint8_t { System, User };
struct SystemdUnit { std::string name, active_state, sub_state; };
struct SystemdError { enum class Kind : std::uint8_t { NoBus, NotRunning, Failed } kind; std::string detail; };
class SystemdPort {
 public:
  /* special members as PackageSource */
  // Both calls are read-only and blocking, made from one worker thread at a time (the collector serialises them).
  // units: ListUnitsByPatterns([], patterns).  failedUnits: ListUnitsByPatterns(["failed"], []).
  [[nodiscard]] virtual std::expected<std::vector<SystemdUnit>, SystemdError> units(
      SystemdScope scope, std::span<const std::string> patterns) = 0;
  [[nodiscard]] virtual std::expected<std::vector<SystemdUnit>, SystemdError> failedUnits(SystemdScope scope) = 0;
};
```

`DBusSystemdPort` (`apps/packages/app`) opens `QDBusConnection::connectToBus` for the system bus and the session bus on the calling worker thread under unique connection names, calls `org.freedesktop.systemd1` at `/org/freedesktop/systemd1`, interface `org.freedesktop.systemd1.Manager`, method `ListUnitsByPatterns(as, as)` with `QDBus::Block` and a 1.5 s timeout, and disconnects when done. The user manager is the one on the session bus. A missing bus socket is `NoBus`; `org.freedesktop.DBus.Error.ServiceUnknown` or `NameHasNoOwner` is `NotRunning`. `ListUnitsByPatterns` exists since systemd 230; an `UnknownMethod` error is `Failed` with a coverage note. The port is an app-layer class, not a collector, so REQ-C-002 ("collectors send no D-Bus request") holds literally (section 15, item 2).

### 5.5 Hook classifier (`hook_classifier.h`)

```cpp
struct HookFile { std::vector<std::string> targets; std::string exec; };
[[nodiscard]] HookFile parseHookFile(std::string_view text) noexcept;            // Target = ... and Exec = ... lines
using HookFileReader = std::function<std::optional<std::string>(const std::filesystem::path&)>;
// nullopt: the file could not be read (not classified; the caller adds a coverage note).
[[nodiscard]] std::optional<holonight_packages_advisor::HookKind> classifyHook(const std::filesystem::path& hook_file,
                                                                               const HookFileReader& read);
```

Rule (D-11): a hook is `InitramfsOrBootloader` when one of its `Target` strings is, or begins with, `usr/lib/modules/*/vmlinuz`, `boot/`, `usr/lib/initcpio/` or `usr/lib/dracut/`, or when its `Exec` command contains `mkinitcpio`, `dracut`, `kernel-install`, `bootctl` or `grub-mkconfig`. The five `Exec` words are the third irreducible list and carry the same comment as the other two (SPEC REQ-C-006 names two lists; this one is added by the design). The reader is the only file access; the production reader opens the file read-only and accepts only an absolute path that ends in `.hook`.

### 5.6 Application layer (`src/application`)

```cpp
// advisor_port.h — Qt-free; the GUI controller depends on this, tests inject a fake.
using ChangeSet = std::vector<holonight_packages_advisor::Change>;
class AdvisorPort {
 public:
  using ReportDone = std::function<void(holonight_packages_advisor::AdvisorReport)>;   // service thread, at most once
  using BaselineDone = std::function<void()>;                                          // service thread, at most once
  /* special members as PackageSource */
  virtual void startPreReport(ChangeSet changes, ReportDone done) = 0;
  virtual void abandonPreReport() = 0;                       // the pending result is discarded (REQ-F-044)
  virtual void captureBaseline(ChangeSet changes, BaselineDone done) = 0;
  virtual void abandonBaseline() = 0;
  virtual void startPostReport(ChangeSet changes, holonight_packages_domain::ExecutionFacts facts, ReportDone done) = 0;
  virtual void abandonPostReport() = 0;
};

// advisor_service.h
class AdvisorService final : public AdvisorPort {
 public:
  AdvisorService(WorkRunner& runner, std::shared_ptr<const holonight_packages_platform::HostFactsCollector> collector,
                 HookFileReader hook_reader);
  /* AdvisorPort overrides */
 private:
  struct Job { std::stop_source stop; std::uint64_t generation; };
  std::uint64_t pre_generation_ = 0, baseline_generation_ = 0, post_generation_ = 0;     // service thread only
  std::optional<Baseline> baseline_;                  // taken by the next startPostReport, then cleared
  std::shared_ptr<bool> alive_;                       // callbacks check it, as TransactionFlow's Alive does
};

// advisor_inputs.h — pure, tested in the checks executable
[[nodiscard]] ChangeSet changesFromPlan(const holonight_packages_domain::ResolvedPlan& plan);             // install/remove and upgrade
[[nodiscard]] ChangeSet changesFromResult(std::span<const holonight_packages_domain::ChangedPackage> changed);
[[nodiscard]] holonight_packages_advisor::ExecutionFacts toAdvisorFacts(const holonight_packages_domain::ExecutionFacts& facts);
[[nodiscard]] holonight_packages_advisor::PackageFacts toAdvisorPackage(const holonight_packages_domain::LocalPackageFacts& facts);
```

`changesFromPlan`: `PlannedChange` with an empty `old_version` is Install, with an empty `new_version` is Remove, otherwise Upgrade; for a plan with `upgrade` set, `upgrades` are Upgrade, `new_dependencies` are Install and `replacements` are Replace (`name = old_name`, `replaced_by = new_name`, `new_version` of the new package). `changesFromResult`: `ChangeAction::Remove` is Remove, `Install` with an empty `old_version` is Install, otherwise Upgrade.

### 5.7 GUI view-model (`apps/packages/app`)

```cpp
class AdvisorReportView : public QObject {             // one card's data: three instances (pre, post, last)
  Q_OBJECT  QML_NAMED_ELEMENT(AdvisorReportView)  QML_UNCREATABLE("Provided by AdvisorController")
  Q_PROPERTY(State state READ state NOTIFY changed)                    // Idle, Analysing, Ready
  Q_PROPERTY(bool cardVisible READ cardVisible NOTIFY changed)         // REQ-F-045 for pre; Idle hides the others
  Q_PROPERTY(int level READ level NOTIFY changed)                      // advisor::Level as an integer, 0..6
  Q_PROPERTY(QString levelName READ levelName NOTIFY changed)
  Q_PROPERTY(QString statusKind READ statusKind NOTIFY changed)        // "neutral" | "notice" | "warning" | "error"
  Q_PROPERTY(QString headline READ headline NOTIFY changed)            // or "Analysing…" while Analysing
  Q_PROPERTY(QString reasonLine READ reasonLine NOTIFY changed)        // the title of the highest-level finding
  Q_PROPERTY(int moreCount READ moreCount NOTIFY changed)              // findings.size() - 1, 0 when none
  Q_PROPERTY(bool partial READ partial NOTIFY changed)
  Q_PROPERTY(QVariantList detailRows READ detailRows NOTIFY changed)     // groups, findings, evidence, tasks, coverage
 public:
  enum class State : quint8 { Idle, Analysing, Ready };  Q_ENUM(State)
  AdvisorReportView(bool hide_when_empty, QObject* parent = nullptr);
  void setIdle();  void setAnalysing();  void setReport(const holonight_packages_advisor::AdvisorReport& report);
};
class AdvisorController : public QObject {
  Q_OBJECT  QML_NAMED_ELEMENT(AdvisorController)  QML_UNCREATABLE("Provided by the application")
  Q_PROPERTY(AdvisorReportView* pre READ pre CONSTANT)                 // hide_when_empty = true
  Q_PROPERTY(AdvisorReportView* post READ post CONSTANT)               // hide_when_empty = false
  Q_PROPERTY(AdvisorReportView* last READ last CONSTANT)               // the most recent finished post-report
  Q_PROPERTY(bool lastAvailable READ lastAvailable NOTIFY lastChanged)
 public:
  AdvisorController(holonight_packages_application::AdvisorPort& port, QObject* parent = nullptr);
  Q_INVOKABLE void copyText(const QString& text);                      // QClipboard; the card's only action
  // C++ only, called by TransactionController:
  void planPreviewed(const holonight_packages_domain::ResolvedPlan& plan);     // starts the pre-report, state Analysing
  void planClosed();                                                           // abandons pre, baseline; clears pre and post
  void apply(std::function<void()> proceed);                                   // abandons pre; baseline, then proceed()
  void transactionCommitted(std::span<const holonight_packages_domain::ChangedPackage> changed,
                            const holonight_packages_domain::ExecutionFacts& facts);   // starts the post-report
  void transactionEnded();                                                     // no commit began (refusal, early failure, unknown): post stays Idle
};
```

`TransactionController` gains `Q_PROPERTY(AdvisorController* advisor READ advisor CONSTANT)` and `void setAdvisor(AdvisorController*)` (non-owning; the composition root owns the controller). Without an advisor (every existing test) the property is null and every call is skipped. `QML_UNCREATABLE` types are registered for tests in `tests/support/register_transaction_qml.h`.

## 6. D-Bus wire (OQ-A1)

New signal in `apps/helper/dbus/org.holonight.PackageHelper1.xml`, inside the existing interface, added lines only:

```xml
<!-- 3: version 2 plus ExecutionFacts. Sent to the unique name of the plan's owner immediately before the Execute reply
     of a transaction that ran, on the same connection, so the bus delivers it first. version is the schema of this
     signal (1). commit_started: libalpm's commit began, so the system may have changed. pacnew and pacsave: absolute paths with their suffix. failed_hooks: (hook name, hook file).
     failed_scriptlets: (package, operation). Execute's result is unchanged. -->
<signal name="ExecutionFacts">
  <arg name="plan_id" type="s"/>
  <arg name="version" type="u"/>
  <arg name="commit_started" type="b"/>
  <arg name="pacnew" type="as"/>
  <arg name="pacsave" type="as"/>
  <arg name="failed_hooks" type="a(ss)"/>
  <arg name="failed_scriptlets" type="a(ss)"/>
</signal>
```

Shared codec (`src/helper_protocol/HelperProtocol.{h,cpp}`, used by the helper through `apps/helper/WireTypes` and by the GUI through `apps/packages/app/HelperWire`):

```cpp
struct HookFailureWire { QString name; QString file; };               // (ss)
struct ScriptletFailureWire { QString package; QString operation; };  // (ss)
struct ExecutionFactsWire {                                           // the signal's seven arguments, as one value
  QString plan_id; uint version = 1; bool commit_started = false; QStringList pacnew, pacsave;
  QList<HookFailureWire> failed_hooks; QList<ScriptletFailureWire> failed_scriptlets;
};
// QDBusArgument operators for the two structs; Q_DECLARE_METATYPE for both and their QList; both registered in
// registerHelperWireTypes().
```

Decoder (GUI): `[[nodiscard]] std::optional<domain::ExecutionFacts> decodeExecutionFacts(const ExecutionFactsWire&)` returns `std::nullopt` for a `version` the GUI does not know, and clamps each list to 4096 entries. The helper encodes with `toWire(const domain::ExecutionFacts&, planId)`.

**Why a signal and not a new out argument (D-4).**

1. Signals from one sender on one connection are delivered by the bus in the order sent. The helper sends the signal and then the reply from the same function (`HelperService::execute`) on the same thread through the same `connection_`; it already relies on this ordering model for `Progress`.
2. A new out argument changes the reply signature. `helper_wire::decodeExecuteReply` is strict, so a running GUI of protocol 2 against a helper of protocol 3 would show "Unknown" for a transaction that succeeded. This window is real: the installer replaces both programs while the GUI may run. A signal is ignored by an old client.
3. REQ-F-031 accepts either. The introspection diff is two added lines plus a comment.

**In-process ordering defence (D-4).** `DBusTransactionService` holds pending state for the active Execute request. It addresses Execute to the unique helper owner when known and joins facts and the decoded reply by plan ID and helper sender, whichever arrives first and for every decoded outcome. On a reply without matching facts, it starts a 50 ms timer and completes with unreported facts if it expires. Transport errors complete immediately. Completion clears pending state before calling the client. The wire signatures and protocol version stay compatible with existing clients.

**When the helper sends it.** `HelperService::execute` sends `ExecutionFacts` before `reply()` when `result.outcome == Succeeded` (possibly empty lists) or when `!result.facts.empty()`, which includes `commit_started`. It sends nothing for refusals and failures before the commit (`NotAuthorized`, `PlanExpired`, `PlanChanged`, `Busy`, prepare, download and verification failures). **Where `commit_started` is set:** `ExecutionDriver` sets it at libalpm's commit point (the first `PreTransaction` hook or `TRANSACTION_START`, where `stage_` becomes `AtCommitPoint`), not immediately before `alpm_trans_commit`: a single-package commit downloads inside `alpm_trans_commit`, and a download failure there changed nothing (revised during T-006); `UpgradeDriver::commitStep()` sets it immediately before its `alpm_trans_commit` (the fault seam and the tag come first). It stays true for every later outcome: `Succeeded`; `Failed` after the commit started (for example `TransactionFailed`, file conflicts found by the commit, `UpgradePartiallyApplied`); and `Cancelled` when a cancel won the race at `TRANSACTION_START` and `alpm_trans_interrupt` ended a commit that had begun (pre-transaction hooks may already have run). The code of the failure is not needed to decide: the GUI reads `commit_started` and the outcome, nothing else. Single-package and system-upgrade execution use the same code path, because both go through `Execute` and `ExecutionResult`. `kProtocolVersion` becomes 3; the GUI does not gate on it (the absence of a signal already means "not reported").

**Journal.** The existing "plan N ended" line gains only the counts of the facts, not their text (REQ-F-033 keeps hook names and paths out of the helper's own files; libalpm's pacman log line is not ours).

## 7. Threading

| Thread | Work |
|---|---|
| GUI main thread | `TransactionController`, `AdvisorController`, `AdvisorReportView` and the models; `AdvisorService` bookkeeping (generation counters, `baseline_`); delivery of every `done`. |
| Worker (global thread pool through `QtConcurrentWorkRunner`) | `HostFactsCollector::collect`, `LocalPackageFactsSource::read`, `DBusSystemdPort` (its own bus connections, created and destroyed on the worker), hook classification, `advise()`. |
| libalpm thread of the helper | event and log callbacks feed `ExecutionFactsRecorder`; nothing crosses a thread. |

**Abandonment.** Every call that starts work takes a `Job{std::stop_source, generation}` and stores the generation in the service. The `done` closure that `WorkRunner::run` calls on the service thread starts with `if (!alive.lock() || job->generation != current_generation_) return;`. `abandonPreReport()` increments the generation and requests stop on the job's `stop_source`; the collectors check the token between processes and packages, so an abandoned job ends in milliseconds and does not hold the pool thread (the baseline and the abandoned pre-report are separate pool tasks, so the baseline never queues behind it). Three counters (pre, baseline, post) keep the three activities independent. A late pre-report result after Apply is therefore dropped in the service, and the controller's own `epoch_` guard drops anything the service might still deliver (REQ-F-044's GTest covers both, with `ManualWorkRunner::deferred = true`).

**Why the baseline gates the Apply (D-13).** `TransactionController::confirm()` calls `advisor_->apply(proceed)`. `apply()` first abandons the pre-report and discards its result, so Apply never waits for it (REQ-F-044). It then captures the baseline on the worker and calls `proceed()` (`flow_.confirm()`) when the baseline is done, or after a deadline of 500 ms from a `QTimer` on the main thread, whichever comes first, exactly once. A late baseline after the deadline is dropped and the post-report records the coverage note "the baseline was not captured". REQ-NF-002 budgets 200 ms for this wait; the deadline is the guard against a hung D-Bus call or a slow `/proc`. The Apply button stays disabled while the wait runs (`confirmEnabled` is false while `apply_pending_`), so a second click cannot start a second request, and `dismiss()` during the wait abandons the baseline and does not proceed.

## 8. Rule catalogue implementation

### 8.1 Rules

Each rule is one function `void ruleXx(const RuleContext&, RuleOutput&)` in its own file. Titles below omit the prefix. "Local database only" (REQ-F-020) holds automatically: a change whose package has no entry in `host.packages` matches nothing.

| Rule | Level | Condition | Evidence rows |
|---|---|---|---|
| K1 | Reboot recommended | `host.kernel.identified`, and a change of kind Upgrade, Remove or Replace names the package whose `files` contain `usr/lib/modules/<release>/pkgbase` (`release = host.kernel.release`); falls back to `change.name == running_pkgbase` when no package lists that file | Running kernel (the release), Installed version, New version (or "removed"), "Module directory of the running kernel will disappear: module loading and hot-plug stop working until reboot" |
| K2 | info | a change affects a package whose `files` contain `usr/lib/modules/*/pkgbase` or `usr/lib/modules/*/vmlinuz` and which is not the K1 package | Package, Old version, New version |
| G1 | Reboot strongly recommended | see 8.3 | Loaded module, Module version (`module_versions`, row omitted when absent), Changed package, New version, Lock group |
| B1 | Reboot recommended | change name is in `kMicrocodePackages`, or starts with `kFirmwarePrefix` | Package, Old version, New version |
| NoSafeRestart | Reboot recommended | change name is in `kMessageBusPackages` | Package, "The message bus cannot be restarted safely" |
| L1 | Restart application, or Log out and back in | see 8.2 | one row per process: Process (name and pid), Mapped file |
| U1 | Restart affected services | a changed package ships `usr/lib/systemd/system/*.service` or `usr/lib/systemd/user/*.service` (from `shippedUnits()`) and `host.systemd.units` reports that unit with `active_state` `active` or `reloading` in the matching scope | per unit: Unit, Manager (system or user), State |
| P1 | none (tasks) | `execution->pacnew` and `pacsave` | one `Task{kind, "Merge <path>", <path>}` per path |
| P2 | Manual intervention required | a failed hook or failed scriptlet in `execution` | Hook (name), Hook file; or Package, Operation. A hook with `kind == InitramfsOrBootloader` adds "do not reboot until fixed" to the explanation; a hook that could not be classified adds a coverage note and no sentence |
| P3 | Restart affected services | a unit in `host.systemd.failed` absent from `baseline->failed_units` whose scope is in `baseline->failed_queried` | Newly failed, Already failed before the update (the pre-existing units, as evidence of the same finding) |
| P4 | Restart application | a process in `host.processes` with a newly deleted path from a baseline file list of an actually changed package | per process: Process, Replaced file |
| P5 | Reboot recommended | `host.kernel.module_directory == ModuleDirectoryState::Missing` | Running kernel, Missing directory (`usr/lib/modules/<release>`) |

Details that the table leaves out:

- **P3 with partial coverage.** The baseline records which failed-unit queries succeeded independently of whether they returned any units. P3 shows failed units with unknown prior state in an informational finding.
- **P4 baseline.** Only actual changes are considered, and only old lists can establish ownership of a replaced file. Missing required lists produce coverage notes. A deleted map already present in the process baseline is skipped using the process identity `(pid, start_ticks)`.
- **Kernel directory.** A missing directory is a distinct state from a status error. When reading `pkgbase` fails, the collector keeps the directory state Present and adds a kernel ownership coverage note.
- **P2 wording.** The scriptlet finding says "libalpm reported an error while <operation> <package>; the package's install script usually failed" because the bracket is the package operation and not the script itself (R-2).
- **U1 after the transaction** applies the same function to `host.packages` read after the transaction (the new file lists) and the states read then (REQ-F-027). A removed package contributes no unit.
- **Headline.** Section 8.4.

### 8.2 `ChangeIndex` and L1 (REQ-NF-003)

`ChangeIndex` is built once at the start of `advise()` from the changes and `host.packages`: `by_name` (`unordered_map<string_view, size_t>`), the set of changed files (`unordered_map<string_view, uint32_t>` from file to change index), and, when `host.processes.collected`, `owner_of_path_id` (`vector<int32_t>`, size `processes.paths.size()`, `-1` for a path that no changed package owns). Filling `owner_of_path_id` costs one hash lookup per distinct mapped path. L1 and P4 then loop over each process's id vectors and index into `owner_of_path_id`: the cost is linear in the number of map entries, and no string is compared per process.

L1: for each process with `mapped_collected` and at least one id with an owner, record it. Let `N` be the count of inspected processes (`processes.processes.size()`) and `A` the affected ones. If `A == 0`, no finding. If `N >= kLogOutMinimumProcesses` and `A * kLogOutShareDenominator >= N * kLogOutShareNumerator`, the level is Log out and back in, otherwise Restart application (OQ-A6, D-11):

```cpp
inline constexpr std::size_t kLogOutMinimumProcesses = 10;
inline constexpr std::size_t kLogOutShareNumerator = 9;     // 90 %
inline constexpr std::size_t kLogOutShareDenominator = 10;
```

Integer arithmetic keeps the boundary exact: 9 of 10 escalates, 8 of 10 does not, 10 of 9 inspected cannot occur, and 9 of 9 inspected does not escalate (below the minimum).

### 8.3 G1: loaded-module packages and lock groups

1. For each package `p` in `host.packages` that is not a kernel package (its `files` have no `usr/lib/modules/*/pkgbase` and no `usr/lib/modules/*/vmlinuz`; REQ-F-014): the module names of `p` are the normalized basenames of its files under `usr/lib/modules/` that end in `.ko` or contain `.ko.` (REQ-F-011), plus, for each of its DKMS trees (`usr/src/<name>-<ver>/dkms.conf`), the names from `dkms_trees[].modules` (REQ-F-012). `p` is a loaded-module package when at least one of those names is in `host.loaded_modules`.
2. Its lock group is `p` and every `name` of its `depends` entries with `op == Equal` (an exact pin), resolved to a package name through `provides` of the changed packages (the pin `nvidia-utils=620.73.04` names a package; a pin on a virtual name is matched through `provides`). A dependency with any other operator, for example `nvidia-utils>=620`, adds nothing (REQ-F-013).
3. If any member of the group is among the changes, emit one finding at Reboot strongly recommended; evidence per loaded module of `p`.

`host.packages` already holds the packages that matter: the collector asks the port for the changed names, and the port also returns the installed packages that pin one of them (`pinners`), so a change of `nvidia-utils` alone finds `nvidia-open`, which pins it and loads the module. A DKMS module name unmatched against `loaded_modules` produces no finding for that package (OQ-A8). The rule code names no GPU vendor (REQ-F-013): every string comes from `/proc/modules`, `/sys/module` and the package data.

### 8.4 Aggregation and wording (`report_builder.cpp`)

- The engine prefixes each finding title with `Expected: ` (Pre) or `Detected: ` (Post) after the rules ran, in one place.
- `overall` = the maximum `level` of findings with `severity == Action`; `Level::None` when there are none (REQ-F-003, REQ-F-004).
- Tasks never enter the overall level (REQ-F-005).
- Headline: when `overall != None`, `levelName(overall)`. When `overall == None`: "No action needed" with full coverage, "No action detected" with partial coverage. An info finding does not change this; the card is still shown because the report has a finding. This reads REQ-F-007's "no finding" as "no finding at a level" (section 15, item 14).
- Coverage is partial exactly when `coverage` is not empty (REQ-F-006); the notes are copied verbatim.

## 9. Data flow

```
 Preview opens (Page::Confirm, install/remove or upgrade)
   TransactionController::onFlowChanged: flow_.prepared() newly set
     -> advisor_->planPreviewed(plan)  -> pre view: Analysing -> service.startPreReport(changesFromPlan(plan))
        worker: collector.collect(PreReport) -> advise(Pre, changes, host) -> done(report) on the GUI thread
        -> pre view: Ready.   (cardVisible is false for a Ready, no-finding, full-coverage pre report)

 Apply (Confirm button)
   TransactionController::confirm -> advisor_->apply(proceed)
     -> service.abandonPreReport()                 (result discarded; Apply does not wait for it)
     -> service.captureBaseline(changes)           (worker: collect(Baseline) -> Baseline stored in the service)
     -> proceed() = flow_.confirm()                (when the baseline is done, or after 500 ms)
   ... Authorizing -> Executing: the helper runs the transaction, sends ExecutionFacts, then the Execute reply

 Result
   DBusTransactionService attaches the facts to ExecutionResult::facts; TransactionFlow stores facts()
   TransactionController::onFlowChanged: state Succeeded, Failed or Cancelled
     -> result page shows the outcome (and its failure text) at once
     -> if state == Succeeded or flow_.facts().commit_started:
        advisor_->transactionCommitted(flow_.changed(), flow_.facts())  -> post view: Analysing
        service.startPostReport(changesFromResult(changed), facts)
        worker: collect(PostReport) -> classify failed hooks -> advise(Post, changes, host, &baseline, &facts)
        -> post view: Ready; last view: the same report (kept in memory)
   other end states (refusals and failures before the commit, Unknown): advisor_->transactionEnded() (post stays Idle; last keeps the previous report)

 Updates page: "Last update report" is enabled when last.state == Ready; it opens AdvisorReportDialog with the last view.
```

`TransactionFlow` keeps the facts of every result. The post-report is built when the outcome is `Succeeded` or `commit_started` is true (D-16). For a `Failed` or `Cancelled` result `changed` may be empty or partial (`result.changed` is set for `TransactionFailed` after a change and for `UpgradePartiallyApplied`); the rules that depend on the changes then find less, while P1, P2, P3 and P5 still run on the facts and the system state. For an upgrade, the two libalpm steps share one recorder, so a `.pacnew` created in the keyring step is in the final result. The post-report's file lists come from the local database read after the transaction; the old lists come from the baseline captured at Apply (D-12). The post-report receives the actual change list even when empty.

## 10. Presentation

### 10.1 Card (`qml/advisor/AdvisorCard.qml`)

```qml
HnSurfaceFrame {
    id: root
    required property AdvisorReportView report     // null leaves the card hidden
    property bool expanded: false
    objectName: "advisorCard"
    visible: root.report !== null && root.report.cardVisible
}
```

- Collapsed: `HnStatusIndicator` (status from `report.statusKind`: `neutral` -> `HnStatusIndicator.Neutral`, `notice` -> `Info`, `warning` -> `Warning`, `error` -> `Error`), the headline (`HnLabel`, `HnTypographyRole.Heading`), one reason line, and `"+%1 more"` when `moreCount > 0`. While `state == Analysing` it shows the text "Analysing…" and no findings.
- Level to status: None and info are `neutral`; Restart application, Restart affected services and Log out and back in are `notice`; Reboot recommended and Reboot strongly recommended are `warning`; Manual intervention required is `error` (REQ-F-052). The mapping lives once in `AdvisorReportView::statusKind()` and once in the card's `HnStatusIndicator` binding; no colour literal is written in `qml/advisor`.
- Expanded: a single `ListView` virtualizes level headers, findings, evidence, tasks with copy actions, and muted coverage notes. Its preferred height is capped at 240 and it can shrink alongside the transaction lists. The summary, transaction actions, and popup Close button stay outside the details viewport.
- The card contains exactly two kinds of control: the expand toggle and the copy buttons. No control is bound to a transaction, reboot, logout, service or merge action (REQ-F-053). `Apply` and the other confirm actions never read the report.

### 10.2 Placement

- `TransactionConfirmPage.qml` and `UpgradePreviewPage.qml`: `AdvisorCard { report: root.controller.advisor ? root.controller.advisor.pre : null }` is the first child of the `ColumnLayout`, above the title's following content and above `TransactionActionRow` (REQ-F-049: above the page's first action).
- `TransactionResultPage.qml`: the same card with `report: ...advisor.post`, placed below the title, the message (the failure text on a failed result) and the notice, and above the changed-package list; it is visible whenever `post.state != Idle` (REQ-F-047).
- `UpdatesView.qml`: a `Controls.Button { objectName: "lastUpdateReportButton"; text: qsTr("Last update report") }` next to "Update system…", enabled when `transactionController.advisor.lastAvailable`; `onClicked` opens `AdvisorReportDialog`, a `Controls.Popup` that hosts `AdvisorCard { report: ...advisor.last; expanded: true }`. The popup takes focus on open and is capped to the overlay height. The toolbar moves only the report action to a right-aligned second row when the visible controls’ implicit widths exceed its width.
- All new QML imports `QtQuick.Controls as Controls` and qualifies instances, enums and attached properties as `AGENTS.md` requires; the new files are covered by the policy fixtures of `task qml-lint` (REQ-F-055).

### 10.3 Behaviour table

| State | pre card | post card |
|---|---|---|
| no preview | not present | Idle: hidden |
| preview, analysing | "Analysing…" (shown) | Idle |
| preview, ready, zero findings, full coverage | hidden (REQ-F-045) | Idle |
| preview, ready, zero findings, partial coverage | shown, "No action detected", notes expanded on demand | Idle |
| preview, ready, findings | shown | Idle |
| result, commit began (Succeeded; Failed or Cancelled with `commit_started`), post analysing | n/a | "Analysing…" below the outcome and failure text (REQ-F-046) |
| result, commit began, post ready | n/a | shown always, "No action needed" when empty (REQ-F-047) |
| result, no commit (refusal, failure before the commit, Unknown) | n/a | Idle: hidden (REQ-F-047) |

## 11. Spikes

### 11.1 S-1 (task T-001, first): where libalpm logs a hook or scriptlet failure (R-1)

This is the first task, before the recorder, the wire or any rule. It decides REQ-F-030.

Method: in `tests/transaction/userns_*` (needs chroot; skip policy as for the other userns tests) run real libalpm transactions against a fixture root, with a recording `EventHandler` and the new `AlpmSession::setLogHandler`, and write the ordered stream `(kind, detail)` to the test log. Cases:

1. a post-transaction hook that exits non-zero (`marker /marker fail`, as in `userns_hook_test.cpp`) and one that succeeds;
2. a pre-transaction hook with `AbortOnFail` that exits non-zero;
3. a package whose `post_install` fails, and one whose `pre_install` fails; a removal whose `post_remove` fails (`PackageSpec` gains an install-script field for this);
4. a successful transaction with one `.pacnew` and one `.pacsave` (records the `file` strings and whether they are absolute under the fixture root);
5. the exact `name` string of `HOOK_RUN_START` (with or without `.hook`).

Pass criteria: for 1 and 2, an `ALPM_LOG_ERROR` arrives after `HOOK_RUN_START` and before the matching `HOOK_RUN_DONE`, and none arrives there for the passing hook; for 3, an `ALPM_LOG_ERROR` arrives between `PACKAGE_OPERATION_START` and `PACKAGE_OPERATION_DONE` of that package; no `ALPM_LOG_ERROR` arrives outside every bracket in a clean transaction.

Recorded as an assumption in this design: libalpm's `_alpm_hook_run_hook` and `_alpm_runscriptlet` both go through `_alpm_run_chroot`, which logs "command failed to execute correctly" at `ALPM_LOG_ERROR` on a non-zero exit, and hooks emit `HOOK_RUN_START` and `HOOK_RUN_DONE` around the call. `add.c` and `remove.c` run `pre_*` and `post_*` scriptlets inside the package operation events. Nothing in `/usr/include/alpm.h` confirms the position of the error line; the spike does.

Fallbacks if a criterion fails. They change REQ-F-030 and need a new decision recorded in `docs/sdd/deterministic-advisor/SPIKES.md`, not a silent change:

- (a) The error is logged after `HOOK_RUN_DONE` and before the next event: attribute an error log that arrives after a `HOOK_RUN_DONE` and before the next start event to the hook that just finished (trailing attribution). Same text-free rule.
- (b) The error is logged outside any bracket in a way that cannot be attributed: keep the whole-run `HookFailed` warning (an error log occurred after `HOOK_START`) as a generic fact "a hook or script failed", drop the hook and package names, and show it as a Manual intervention required finding without names. The text-matching `logMentions` stays removed.
- (c) Scriptlet failures cannot be told from other operation errors: keep the wording of 8.1 (already generic) and name the package only.

### 11.2 S-2 (task T-002): cost of the local database reads and the map scan

Before the engine is wired, measure on the developer host with a throwaway program: `alpm_pkg_get_files` for 300 packages, one `alpm_pkg_get_depends` pass over all installed packages for the pin scan, and a scan of all maps of the user's processes into the interned table. Targets: 300 ms, 100 ms and 250 ms respectively, so the pre-report stays inside REQ-NF-001's 1000 ms. If the pin scan or the map scan is over budget, the options are, in this order: restrict the pin scan to packages that depend on a changed name (already the design), read `maps` in two worker threads, and skip the pin scan when `loaded_modules` contains no module outside the in-tree set. The result is recorded in `SPIKES.md`.

## 12. Test strategy

Policy: every test uses fixture trees under a temporary directory through the injected roots and the fake systemd port (REQ-C-004), `file://` repositories for helper tests (REQ-C-005), and no pointer or focus input. Only the benchmark executable reads the host's `/proc` and `/sys`.

### 12.1 Support code

- `tests/support/advisor_fixtures.h`: builders for `HostFacts`, `PackageFacts`, `Change`, `ProcessTable` (interned), and `Baseline`; `FakeSystemdPort` (scripted per scope, with `NoBus` and `NotRunning`); `RecordingCollector` (stores `std::this_thread::get_id()`); `FakeLocalPackageFactsSource`.
- `tests/support/proc_tree.h`: writes a fixture `procRoot`, `sysRoot`, `modulesRoot` and `srcRoot` under a temporary directory (pid directories with `status`, `stat`, `comm`, `maps`).
- `tests/support/fake_advisor_port.h` (application tests and runtime acceptance): `AdvisorPort` that holds `done` until released.
- `PackageSpec` gains an optional install script; `RepoBuilder` packs it as `.INSTALL`.

### 12.2 Executables

| Executable | New or changed | Contents |
|---|---|---|
| `test_holonight_packages_advisor` | new (`tests/advisor/`) | engine, rules, aggregation, wording; links only `holonight_packages_advisor` and GTest. A CTest `advisor_links_no_qt` runs `ldd` on it and fails on `libQt6` or `libalpm` (REQ-C-001's link check). |
| `test_holonight_packages_platform` | new (`tests/platform/`) | collectors, `dkms.conf` parser, hook classifier, systemd collector with the fake port. |
| `test_holonight_packages_checks` | changed | `application/advisor_service_test.cpp`, `advisor_inputs_test.cpp`, `advisor_no_persistence_test.cpp`, `domain/execution_facts_test.cpp`, `application/transaction_flow_test.cpp` (facts kept). Libalpm-free and QtDBus-free as today. |
| `test_holonight_packages` | changed | `backends/alpm_local_package_facts_source_test.cpp` (fixture local database and a fixture `.files` sync database with different lists). |
| `test_holonight_transaction` | changed | `execution_facts_recorder_test.cpp` (state machine, no libalpm), `execution_facts_test.cpp` (pacnew and pacsave through `AlpmTransactionEngine`). |
| `test_holonight_transaction_userns` | changed | `userns_facts_test.cpp` (hook and scriptlet failures; the S-1 recording test becomes its regression). |
| `test_holonight_package_helper` | changed | `wire_types_test.cpp` (facts round trip), `helper_dbus_test.cpp` (the signal precedes the reply; sent only to the owner; not sent for refusals). |
| `test_holonight_packages_helper_client` | changed | `dbus_transaction_service_test.cpp` and `helper_contract_test.cpp` on the real test bus: facts arrive before the reply and are attached; no facts leaves `reported == false`. `protocol_v3_signals.txt` lists the new signal, and `FakeHelperObject` can emit it. |
| `test_holonight_packages_advisor_ui` | new (`tests/advisor_ui/`) | `AdvisorReportView`, models, `AdvisorController` with `FakeAdvisorPort`, QML tests of the card. |
| `test_holonight_packages_transactions` | changed | `TransactionController` with an advisor: pre-report started on preview, `apply` order, post-report on success. |
| `test_runtime_controls` | changed (`tests/runtime/test_advisor_card.cpp`) | dual-style acceptance with `MockPackageSource` and a fake advisor. |
| `test_holonight_advisor_bench` | new, Release, not a CTest gate | REQ-NF-001, NF-002, NF-004 timings and the live read-only host check; `task bench:advisor`. |

### 12.3 Mapping of SPEC acceptance criteria

| REQ | Test (executable: file, case) |
|---|---|
| F-001 | advisor: `engine_aggregation_test` runs `advise()` with fixtures and no platform target in the binary; policy fixture A-101 (a `<filesystem>`, `<fstream>`, `<QFile>` or `<alpm.h>` include under `src/advisor` fails) |
| F-002 | advisor: one change of each kind; an Install of a package with no entry yields no file-list finding |
| F-003, F-004, F-005 | advisor: level order, aggregation, info severity, two pacnew tasks and level None |
| F-006, F-007 | advisor: coverage propagation; four headline combinations and both title prefixes |
| F-008 | advisor: an `ExtraRule` adds a Manual intervention required finding with evidence |
| F-009 | advisor: K1 upgrade, remove, negative; platform: `kernel_collector_test` (`pkgbase` `linux` resolves) |
| F-010 | advisor: `linux-lts` yields one info finding, overall None |
| F-011, F-012 | advisor: loaded and not loaded, DKMS loaded and not loaded; platform: `modules_collector_test` (`/proc/modules`, version file), `dkms_conf_test` |
| F-013 | advisor: exact pin positive, `>=` negative; bench: live check of a synthetic `nvidia-open` upgrade; policy A-105 (GPU vendor names absent from non-test `src/advisor` and `src/platform`) |
| F-014 | advisor: `linux` upgrade with `amdgpu` loaded gives one finding (K1) |
| F-015, F-016 | advisor: positive and negative cases; policy A-106 (each list defined once, with the SPEC comment) |
| F-017, F-018 | advisor: positive, negative, boundary values of the three constants (9 of 10, 8 of 10, 9 of 9, one of fifty); platform: other-uid process not inspected |
| F-019 | advisor: active and inactive; platform: `systemd_collector_test` (both scopes asked) |
| F-020 | advisor: Install of an unknown package; backends: local versus `.files` database |
| F-021 | advisor: two tasks; transaction: `execution_facts_test` (one `.pacnew` for a modified backup file) |
| F-022, F-023 | advisor: failed hook, failed scriptlet, none, initramfs and generic wording; platform: `hook_classifier_test` (the real `90-mkinitcpio-install.hook` text is a fixture) |
| F-024 | advisor: baseline versus post failed units, both cases |
| F-025 | platform: `(deleted)` fixture; advisor: negative and with-baseline delta |
| F-026 | platform: removed release directory; advisor: evidence rows |
| F-027 | advisor: fake port active after the transaction, `Detected:` prefix; VM gate |
| F-028 | transaction: the facts of a fixture upgrade and nothing else; policy A-103 (no advisor header under `apps/helper` or `src/transaction`) |
| F-029 | transaction: `.pacnew` for a modified backup on upgrade, `.pacsave` on removal |
| F-030 | userns: failing hook and failing scriptlet; transaction: state machine cases (error outside a bracket, hook without error); policy A-104 (the literal "command failed" absent from `src/transaction` and `apps/helper`) |
| F-031 | package_helper: `wire_types_test` round trip; policy A-107 (introspection diff has added lines only) |
| F-032 | `tests/apps/helper_wire_test`: a result without a signal decodes to empty facts, `reported == false`, no error |
| F-033 | userns/transaction: directory snapshot of the scratch and state directories after the result |
| F-034 | platform: `host_facts_collector_test` with all four roots under a temporary directory; policy A-102 (no helper client or D-Bus in `src/advisor`, `src/platform`) |
| F-035 | checks: `advisor_service_test` with `RecordingCollector` and a real thread runner: no recorded thread is the main thread |
| F-036 | advisor/platform: failing process collector keeps K1 and B1; runtime: coverage note shown, no dialog |
| F-037, F-038, F-039 | platform: vanishing directory and missing `maps`; missing `version`; unreadable `sys/module` |
| F-040, F-041 | platform: fake port without a system bus and an active user unit; absent port |
| F-042 | checks: baseline equals the fixture's failed units and process set; runtime: capture before the fake client's request |
| F-043, F-044 | runtime: blocked fake advisor shows "Analysing…", Apply reaches the fake client at once; checks: late result discarded |
| F-045 | runtime: hidden for zero findings with full coverage, shown with "No action detected" for one note |
| F-046, F-047, F-048 | runtime: blocked post-report, "No action needed", card below the failure text for a failed commit, hidden for a refusal; "Last update report" opens the report; checks: a new `AdvisorController` holds no report; transactions: post-report started for Succeeded, for Failed and Cancelled with `commit_started` and for `UpgradePartiallyApplied`, not for `NotAuthorized`, `PlanExpired`, `Busy` or `Unknown`; transaction/userns: `commit_started` false when a cancel wins before the commit, true after it |
| F-049, F-050, F-051 | advisor_ui: three pages hold one card above the first action; runtime: collapsed content with "+2 more"; expanded order; copy handler and clipboard |
| F-052 | advisor_ui: role token per level (seven cases); policy A-108 (no literal colour in `qml/advisor`) |
| F-053, F-054 | advisor_ui: control enumeration; runtime: Apply stays enabled at Manual intervention required; muted note and no dialog |
| F-055, C-008 | `task qml-lint`, QML policy fixtures, `runtime_controls_Holonight` and `runtime_controls_Fusion` |
| NF-001, NF-002, NF-004 | bench: medians of five runs on the developer host, recorded in the change description |
| NF-003 | advisor: fixture with the host's process and map counts and a full `-Syu`-sized change set inside the NF-001 budget |
| C-001 | policy A-101, A-102; `advisor_links_no_qt` |
| C-002 | policy A-102; grep |
| C-003 | checks: `advisor_no_persistence_test` (directory listing and contents unchanged); review |
| C-004 | policy A-109 (no literal `/proc`, `/sys`, `/usr/lib/modules` in advisor and platform tests; `FactRoots` has no default); the suite passes without host `/sys/module/nvidia` |
| C-005 | root-under-temp assertions in the helper tests; the existing C-010 rule |
| C-006 | policy A-106 |
| C-007 | empty diff of `apps/packaged`; the existing packaged tests |
| C-009 | `task format-check`, `task tidy` |
| C-010 | `task check:integration` |
| C-011 | manual VM gate; entry in `apps/helper/README.md` |
| C-012 | review of this table against the test list |

### 12.4 As built (2026-12-01)

The tests landed in these files; where they differ from 12.2, this table is authoritative.

| Planned | As built |
|---|---|
| `test_holonight_packages_advisor` (`tests/advisor/`) | `advisor_engine_test.cpp`, `advisor_pre_rules_test.cpp`, `advisor_post_rules_test.cpp`; `advisor_links_no_qt` CTest |
| `test_holonight_packages_platform` (`tests/platform/`) | `collectors_test.cpp` (HostFactsCollector, kernel, modules, DKMS, processes, systemd, hook classifier, full collection); fixtures `tests/support/proc_tree.h`, `tests/platform/fakes.h` |
| `checks`: `advisor_service_test`, `advisor_inputs_test`, `advisor_no_persistence_test` | one file, `tests/application/advisor_service_test.cpp`; `tests/domain/execution_facts_test.cpp` |
| `test_holonight_packages`: `alpm_local_package_facts_source_test.cpp` | as planned |
| `test_holonight_transaction`: `execution_facts_recorder_test.cpp`, `execution_facts_test.cpp` | `execution_facts_recorder_test.cpp`; the pacnew, pacsave and `commit_started` cases are in `execution_test.cpp` |
| `test_holonight_transaction_userns`: `userns_facts_test.cpp` | as planned; the S-1 spike test is not kept (layering C-005), SPIKES.md records it |
| `test_holonight_package_helper`: `wire_types_test.cpp`, `helper_dbus_test.cpp` | as planned |
| `test_holonight_packages_helper_client` | `dbus_transaction_service_test.cpp`, `helper_contract_test.cpp`, `dbus_systemd_port_test.cpp` (the systemd port and `QtConcurrentWorkRunner`), `protocol_v3_signals.txt` |
| `test_holonight_packages_advisor_ui` | not a separate executable: `tests/transactions/advisor_controller_test.cpp` in `test_holonight_packages_transactions` |
| `test_runtime_controls`: `tests/runtime/test_advisor_card.cpp` | the `RuntimeAdvisorCard` cases in `tests/runtime/test_transaction_dialogs.cpp`, which reuse its fixture |
| `test_holonight_advisor_bench` | `tests/bench/advisor_bench_test.cpp`, run by `task bench:advisor` |

## 13. Key decisions, alternatives, risks

### 13.1 Decisions

| # | Decision | Rationale |
|---|----------|-----------|
| D-1 | Engine in the GUI process, on a worker thread; inputs assembled by `AdvisorService` in `src/application` (OQ-A2). | The helper reports facts only (REQ-F-028) and `holonight-packaged` must not change (REQ-C-007). The collectors read user-visible state. |
| D-2 | `src/advisor` is a static library that links no target. The advisor owns `Change`, `HostFacts`, `Baseline`, its own `ExecutionFacts` and the report; the domain owns the wire-level `ExecutionFacts` and the local-facts port types; `advisor_inputs.cpp` converts (OQ-A7). | F-1: linking the domain would make Qt visible to REQ-C-001's link check. Two small types and one tested converter cost less than a cross-include. |
| D-3 | `src/advisor` stays pure: no `<filesystem>`, `<fstream>`, `<chrono>` `now()`, `<thread>`, `<cstdio>`, Qt or libalpm include. Strings are `std::string`; sets are `std::set` and `std::unordered_map`. | REQ-F-001, policy A-101. |
| D-4 | Execution facts travel in a new targeted signal `ExecutionFacts` sent just before the `Execute` reply; the reply is unchanged; `kProtocolVersion` becomes 3 (OQ-A1). The client attaches the facts by plan ID and tolerates a missing signal. | F-8, section 6. Additive for old clients; one codec for single-package and upgrade execution. |
| D-5 | Hook and scriptlet failures come from `ExecutionFactsRecorder`, a small state machine fed with hook start and done, package operation start and done, and the log level of each libalpm log call. An error between a start and its done is recorded against that hook or that package operation. The two `logMentions("command failed ...")` calls are removed and `HookFailed` becomes "the facts hold a failed hook or scriptlet". | REQ-F-030 forbids text matching. The recorder is libalpm-free and testable without a chroot. The premise is verified first (S-1). |
| D-6 | The recorder lives in `src/transaction` (Qt-free, libalpm only in the thin adapter); the helper resolves the hook file path from `AlpmSession::hookDirs()`. | The helper knows its hook directories; the GUI does not. The path lets the GUI classify without a name list (OQ-A5). |
| D-7 | `AlpmSession::setLogHandler` receives the level only (`alpm_loglevel_t`), never the text. | The recorder needs the order and the level, and a handler that never sees text cannot match it. |
| D-8 | File lists, `depends` and `provides` come from a new read-only domain port `LocalPackageFactsSource`, implemented in `src/backends` by a fresh libalpm handle per call (OQ-A3). The result includes `pinners`: installed packages that pin a changed package with `=`. | No second libalpm user in the GUI, the boundary with libalpm stays in `src/backends`, and a fresh handle sees the new database after the transaction. `pinners` is what makes a change of `nvidia-utils` alone find `nvidia-open`. |
| D-9 | `src/platform` is plain C++ (no Qt target) and holds the collectors and the `SystemdPort` interface. The QtDBus implementation `DBusSystemdPort` lives in `apps/packages/app`, next to the other D-Bus adapters. | REQ-C-002: collectors and advisor send no D-Bus request; only an app-layer adapter does, and only to `org.freedesktop.systemd1`, read-only. The layering rules for D-Bus adapters already target `apps/packages`. |
| D-10 | Kernel identity (OQ-A4): a kernel package is one whose file list has `usr/lib/modules/<rel>/pkgbase` or `.../vmlinuz`. The running kernel's package is the one whose list has `usr/lib/modules/<uname -r>/pkgbase`, falling back to a name equal to the contents of `<modulesRoot>/<uname -r>/pkgbase`. `uname -r` is injected (`SystemCollectorConfig::kernel_release`, taken from `uname(2)` in the composition root). | A file match survives split packages and a pkgbase that differs from the package name; the name match is the cheap fallback. Injection keeps tests off the host. |
| D-11 | Hook classification (OQ-A5) by `Target` strings first, then a five-word `Exec` list, by reading the hook file read-only in the GUI. L1 escalation (OQ-A6): at least 10 inspected processes and at least 90 % affected, integer arithmetic. | Targets identify what a hook acts on without a name list. The `Exec` words are the irreducible remainder and are documented like the other two lists. |
| D-12 | The baseline holds failed units, the user's process set with deleted maps, and the old file lists of the changed packages. The old lists are read at Apply. | P4 needs the old lists after the database changed. The SPEC's baseline definition does not mention them (section 15, item 4). |
| D-13 | Apply waits for the baseline (typically tens of milliseconds, deadline 500 ms), never for the pre-report. The baseline runs asynchronously; the request goes out from its completion. | REQ-NF-002 accepts at most 200 ms of added Apply time; a synchronous capture would block the event loop for that long. The deadline keeps the advisor from delaying a transaction indefinitely. |
| D-14 | `.service` units only (OQ-A9). A template unit `x@.service` is queried as `x@*.service`. | The rule is simple, the cost is one call per scope, and sockets, timers and mounts can be added to `shippedUnits()` in one place later. |
| D-15 | DKMS module names (OQ-A8) from `BUILT_MODULE_NAME[n]`, replaced by `DEST_MODULE_NAME[n]` of the same index when present, with `$PACKAGE_NAME`, `${PACKAGE_NAME}`, `$PACKAGE_VERSION` and `${PACKAGE_VERSION}` expanded; none found: the `PACKAGE_NAME` of the file; still unmatched against `/proc/modules`: no G1 finding for that package. `dkms.conf` is read from the new fourth root `srcRoot`. | The installed module name is `DEST_MODULE_NAME` when set; reading the file needs a root the tests can fake. |
| D-16 | A post-report is produced for every outcome where libalpm's commit began: `Succeeded`, and `Failed` or `Cancelled` with `ExecutionFacts::commit_started` (user decision of 2026-12-01; this includes `UpgradePartiallyApplied`). Refusals and failures before the commit get none. The helper sets `commit_started` immediately before `alpm_trans_commit` and sends it in the signal (section 6); the GUI decides from the outcome and that flag only. The card sits below the failure text on the result page. | A failed commit can leave `.pacnew` files, failed hooks, a missing module directory or failed units, and the user needs the same advice there. A boolean is exact where the failure code is not: `TransactionFailed` covers errors before and after the first change. |
| D-17 | `Change` has a `replaced_by` field; for a Replace, `name` is the installed package. | The installed package is the one in the local database. |
| D-18 | `AdvisorController` owns three `AdvisorReportView` instances (pre, post, last); the card is a pure view of one. Status kinds map to `HnStatusIndicator.Neutral/Info/Warning/Error`; muted text is `HoloniightPalette.textMuted`. | One QML component for three pages and the dialog; the same view serves the result page and the reopened report. |
| D-19 | Rules are plain functions in a `constexpr` table (`kRules`) with a phase mask, and `advise()` takes extra `std::function` rules after them. | One function per rule, a stable order, no registry state, and a seam for Phase 5b (REQ-F-008). |
| D-20 | Processes are interned: `ProcessTable::paths` holds each path once, processes hold sorted `uint32_t` ids. `ChangeIndex` marks path ids once per report. | R-2 and REQ-NF-003. Hundreds of processes with thousands of maps would otherwise cost hundreds of megabytes and quadratic work. |
| D-21 | Baseline and post-scan process snapshots are deleted-only (lines ending in `(deleted)`). | Only P4 uses them; the scan is cheaper and the table is small. |
| D-22 | P3 lists pre-existing failed units as evidence when a unit is newly failed. Unknown prior state is reported separately as information. | REQ-F-024's two tests. |
| D-23 | No persistence: reports, baseline and facts live in objects of the application. The last report is a member of `AdvisorController`. | REQ-C-003, REQ-F-048. |

### 13.2 Alternatives considered

| Alternative | Why not |
|---|---|
| A new out argument of `Execute` for the facts. | F-8: an older GUI would show success as "unknown"; the strict decoder and the one-hour call make that window costly. The signal also keeps the XML diff to added lines. |
| A new method `GetExecutionFacts(plan_id)`. | A second privileged-state read after the plan is consumed; it needs retention in the helper. Also contradicts the REQ-F-072 method set in `check-helper-artifacts.py`. |
| Run the engine in the helper. | REQ-F-028 forbids it, and the helper would need the user's processes and session bus. |
| Match the text "command failed to execute correctly" (the existing `HookFailed` approach). | REQ-F-030, and it cannot name the hook or the package. |
| Classify hooks in the helper. | REQ-F-028: facts only. |
| Name-based initramfs and bootloader hook list. | The SPEC asks for a method without a name list; targets cover mkinitcpio and dracut hooks without one. |
| Collectors in `src/application`, or the QtDBus systemd adapter in `src/platform`. | REQ-C-001 puts the collectors in `src/platform`; a QtDBus adapter there would break the "no D-Bus in collectors" reading of REQ-C-002 and give `src/platform` a Qt link. |
| A backend scan of the whole installed set for module files. | About 1000 `files` reads per report for a rare case. The candidates (changed packages and their pinners) are enough. |
| Capture the baseline synchronously on the GUI thread. | Blocks the event loop for up to 200 ms at the click. |
| Make the baseline fully optional and skip waiting for it. | The post-report would then lack its P3 and P4 reference in most cases, because a transaction normally starts within milliseconds of the click. |
| Put the report types in `src/domain`. | Only the advisor and its feeders use them (OQ-A7). |
| Hash the file paths instead of storing them. | A collision would produce a false "restart" finding; the strings are small once interned. |

### 13.3 Risks

| # | Risk | Mitigation |
|---|------|------------|
| R-1 | libalpm emits the hook or scriptlet error outside the brackets (SPEC R-1). | S-1 first; the three fallbacks of 11.1; no later task starts before S-1 is recorded. |
| R-2 | An `ERROR` log inside a package operation is not a scriptlet failure (an extraction or backup error), so a "failed scriptlet" can be a different error. | The wording is generic (8.1). The finding is Manual intervention required either way: the operation reported an error. S-1 records which errors occur in normal runs. |
| R-3 | Signal and reply reach the GUI thread in a different order than they were sent. | The bounded 50 ms join and the `reported` flag (section 6); a real-bus test. A lost fact yields a coverage note, never a wrong finding. |
| R-4 | The pre-report takes longer than 1 s on a full `-Syu` (the local database read and the `maps` scan dominate). | S-2 measures first; section 11.2 lists the order of the fallbacks; the abandonment path keeps the UI responsive anyway. |
| R-5 | The baseline wait of up to 500 ms makes Apply feel slower, and a hung D-Bus call hits the deadline. | Calls have a 1.5 s timeout on the worker and the controller's deadline proceeds at 500 ms; the post-report notes the missing baseline. Typical cost is expected in tens of milliseconds and is measured (REQ-NF-002). |
| R-6 | Memory: the old file lists of about 300 packages (roughly 100 000 strings) are held from Apply to the post-report. | They are a `shared_ptr<const vector>`, freed after the post-report; the pre-report's copy is shared, not copied. |
| R-7 | `QDBusConnection::connectToBus` on a worker thread. | Connections are created and disconnected on that thread under unique names, and `QDBus::Block` calls only; the same pattern as the existing `QtConcurrent::run` connection in `DBusTransactionService`. A unit test with a private test bus covers it. |
| R-8 | pid reuse between baseline and post scan. | Process identity is `(pid, start_ticks)`. |
| R-9 | `ListUnitsByPatterns` is absent on an old systemd. | The `Failed` error becomes a coverage note; Arch ships a current systemd. |
| R-10 | The fixed lists (`dbus`, firmware, microcode, `Exec` words) are incomplete or over-broad. | Accepted and documented (SPEC R-4, REQ-C-006); policy A-106 keeps one definition each. |
| R-11 | A hook file removed by the transaction itself cannot be classified. | A coverage note names the hook; the finding keeps Manual intervention required without the "do not reboot" sentence (REQ-F-023). |
| R-12 | A signal-only protocol addition gives a new helper to an old GUI with no way to say so. | None needed: an old GUI ignores the signal. A new GUI with an old helper reads `reported == false`. |
| R-13 | Pin resolution through `provides` can match too much. | Only `=` pins count and only names of changed packages or their `provides`. A test covers a virtual pin. |

## 14. Layering policy and artifact changes

`scripts/check-layering.py` gains these rules, each with a fixture case in `tests/policy/test_layering_policy.py`:

| Rule | Scope | Pattern or check |
|---|---|---|
| A-101 | `src/advisor` (sources, headers) | `#\s*include\s*[<"](?:Q\|alpm\|filesystem\|fstream\|thread\|cstdio\|sys/\|unistd)`, and `::now\s*\(` |
| A-102 | `src/advisor`, `src/platform` | `#\s*include\s*[<"]Q`, `QDBus`, `DBusTransactionService`, `HelperWire`, `TransactionService`, `TransactionEngine`, `PlanService`, `org\.holonight\.PackageHelper1`, `\b(?:QProcess\|fork\|popen)\b` |
| A-103 | `apps/helper`, `src/transaction`, `src/helper_protocol` | `holonight_packages_advisor\|holonight_packages_platform` |
| A-104 | `apps/helper`, `src/transaction` | the literal `command failed` (the bracketing replaces text matching for hooks and scriptlets) |
| A-105 | non-test sources of `src/advisor`, `src/platform` | `(?i)nvidia\|nouveau\|radeon\|amdgpu\|\bi915\b` (GPU vendors; section 15, item 3) |
| A-106 | `src/advisor`, `src/platform` | each of `kMicrocodePackages`, `kMessageBusPackages`, and the hook `Exec` list is defined once, and the line before it contains `deterministic-advisor` and `KNOWN FRAGILITY` |
| A-107 | `apps/helper/dbus` against `--base` | the XML diff has only added lines; replaces the `apps/helper/dbus` clause of Y-004 (which keeps `apps/packaged`) |
| A-108 | `qml/advisor` | no colour literal (`#[0-9a-fA-F]{3,8}\b`, `Qt\.rgba`, `Qt\.color`) |
| A-109 | `tests/advisor`, `tests/platform` (not the bench) | `"/(?:proc\|sys)(?:/\|")`, `"/usr/lib/modules`; and no default member initialiser on the `FactRoots` fields |

`scripts/check-helper-artifacts.py` A-001 additionally requires the signal set `{Progress, ExecutionFacts}` and fails a signal argument named like a path, repository, server or config (the same word list as for methods; the signal's arguments are named `pacnew`, `pacsave`, `failed_hooks`, `failed_scriptlets`). The existing `U-001` and `T-001` rules need no change (F-13) and get one fixture each for `DBusSystemdPort`.

CMake: `holonight_packages_advisor` is `STATIC` with no link target; `holonight_packages_platform` is `STATIC` and links `holonight_packages_advisor` and `holonight_packages_domain`; `holonight_packages_application` links both (PRIVATE for the platform collector, PUBLIC for the advisor types that appear in `AdvisorPort`); `holonight-packages` (the GUI) already links `holonight_packages_advisor` and `holonight_packages_platform` and now links `holonight_packages_helper_protocol` for the codec as before. The advisor and platform libraries are added to the tidy and format globs automatically.

## 15. Problems found in the SPEC

Applied to SPEC on 2026-12-01 (items 1 to 14 below; item 5 follows the decision D-16). SPEC.md is the authority from here; this section stays as the record.

1. **REQ-F-030, last criterion.** "A grep of the helper sources for string matching on libalpm log messages returns no match" cannot hold as written: `logMentions` is used for `required key missing` and `.sig'` in `failure_reporter.cpp`, `sync_refresher.cpp` and `upgrade_driver.cpp` (key-import failures of the system upgrade, closed on 2026-12-01). The design removes the hook-failure match and scopes the check to it (rule A-104). The SPEC's grep should read "for hook and scriptlet failure detection".
2. **REQ-C-002 versus the systemd port.** "The advisor and the collectors shall send no D-Bus request" and REQ-F-019's "systemd port is queried for the system and the user manager" conflict if the port is part of the collectors. The design reads the first as "no request to the helper, no privileged or mutating call, and no D-Bus code in `src/advisor` or `src/platform`": the port is an interface in `src/platform` and its read-only `ListUnitsByPatterns` caller is `DBusSystemdPort` in the application layer.
3. **REQ-F-013, last criterion.** "A grep ... for vendor names returns no match" also matches `intel-ucode` and `amd-ucode`, which REQ-F-015 requires in the source. A-105 scopes the grep to GPU vendor names.
4. **Baseline content.** The glossary defines the baseline as failed units and the user's process set and maps. P4 (REQ-F-025) needs the old file lists, which are gone from the local database after the transaction. The design adds them to the baseline (D-12).
5. **REQ-F-047** says the result page "shall always show the advisor card". By decision D-16 the card is shown for every outcome where the commit began (also when the post-report is empty) and hidden for refusals and failures before the commit.
6. **REQ-F-021**, helper criterion: "(REQ-F-027)" should read REQ-F-031 (the wire result).
7. **Y-004 of `check-layering.py`** (from transaction-history) fails any change under `apps/helper/dbus` when `--base` is given. REQ-F-031 allows an additive change. The design replaces that clause (A-107).
8. **REQ-C-004** and the glossary name three roots. The DKMS rule must read `dkms.conf` from `/usr/src`, which is under none of them. The design adds `srcRoot` as a fourth injectable root with no default (D-15).
9. **REQ-F-044 and REQ-F-042 together.** Apply must not wait for the pre-report but must capture the baseline before the request. The design makes the baseline an asynchronous step that gates the request for at most its deadline (D-13).
10. **README contract.** The helper README says a reply never contains free text and carries only codes, names, versions and enumerated warnings. The new signal carries file paths and hook names. These are file system names, not libalpm output; the README item for the signal says so (T-004).
11. **REQ-F-030** says the scriptlet bracket is "the start and the done of a package operation's scriptlet". libalpm has no scriptlet start or done event (F-5); the bracket is the package operation. The wording of the P2 finding reflects it.
12. **REQ-F-007** does not say what the headline is for a report with only info findings. The design uses the level name or the "No action" form of the overall level (8.4).
13. **REQ-F-029/REQ-F-030 tests** need chroot for hooks and scriptlets: they run in the userns executable and are skipped where user namespaces are unavailable, as the existing hook tests are. `task check:integration` (REQ-C-010) must run with the userns policy `require`.
14. **REQ-F-007 and REQ-F-045** say "zero findings". An info finding is a finding for REQ-F-045 (the card is shown) and not a finding at a level for the headline.

## 16. Resolution of the open questions

| OQ | Decision |
|----|----------|
| OQ-A1 | A new targeted signal `ExecutionFacts(plan_id s, version u, commit_started b, pacnew as, pacsave as, failed_hooks a(ss), failed_scriptlets a(ss))`, sent by `HelperService::execute` before the reply, for every `Succeeded` result and for any other result whose commit began or that recorded a fact. `Execute`, `PrepareUpgrade` and `PreparePlan` are unchanged. Single-package and system-upgrade execution share it. `kProtocolVersion` is 3. Schema version 1; a later schema adds another signal, because a D-Bus struct is not extensible. Section 6, D-4. |
| OQ-A2 | Confirmed: the engine runs in the GUI process on a worker thread; `AdvisorService` in `src/application` assembles the inputs. D-1. |
| OQ-A3 | A new read-only domain port `LocalPackageFactsSource` implemented in `src/backends` over libalpm's local database (no second libalpm user, no sync `.files`). D-8. |
| OQ-A4 | As recommended: a kernel package has `usr/lib/modules/<rel>/pkgbase` or `vmlinuz` in its file list; the running kernel's package is the one with `usr/lib/modules/<uname -r>/pkgbase`, with the `pkgbase` contents as a name fallback; `uname -r` is injected. Refinement: the file match comes first. D-10. |
| OQ-A5 | As recommended: `Target` strings first (`usr/lib/modules/*/vmlinuz`, `boot/`, `usr/lib/initcpio/`, `usr/lib/dracut/`), then the five `Exec` words; the helper sends the hook file path, the GUI reads the file read-only. D-11. |
| OQ-A6 | At least 90 % of inspected processes and at least 10 inspected processes; `kLogOutMinimumProcesses = 10`, `kLogOutShareNumerator = 9`, `kLogOutShareDenominator = 10`. 8.2. |
| OQ-A7 | `HostFacts` and the report types live in `src/advisor`, which links no target. The domain keeps only the wire-level `ExecutionFacts` and the port types, and an application-layer converter bridges them (not an include). D-2. |
| OQ-A8 | `BUILT_MODULE_NAME[n]` (replaced by `DEST_MODULE_NAME[n]` when present), then `PACKAGE_NAME`; no match against `/proc/modules` means no G1 finding. The file is read from `srcRoot`. D-15. |
| OQ-A9 | `.service` units only in 5a, in the system and the user unit directories; template units match as `x@*.service`. D-14. |

Deviations from the recommendations given with the task: none in outcome. Refinements: OQ-A4 matches by the `pkgbase` file first; OQ-A7 keeps two small mirrored types (domain and advisor) instead of an advisor include of a domain header, for the reason in F-1.

## 17. Implementation order

Dependency order, for task breakdown. Tasks in the same row of the "can run with" column have no dependency on each other.

| Task | Content | Depends on | Can run with |
|------|---------|-----------|--------------|
| T-001 | **Spike S-1 (R-1)**: instrument the userns fixtures, record the event and log stream for hooks, scriptlets, pacnew and pacsave; write `SPIKES.md`; add `PackageSpec` install-script support and `AlpmSession::setLogHandler`. Decide the REQ-F-030 form (or the fallback). | none | T-002 |
| T-002 | **Spike S-2**: measure the local database reads and the `maps` scan on the developer host; record in `SPIKES.md`. | none | T-001 |
| T-003 | Domain `ExecutionFacts` and `ExecutionResult::facts` (with `commit_started`, set in both drivers just before `alpm_trans_commit`); `ExecutionFactsRecorder` and its event adapter with GTests; feed it from `ExecutionDriver` and `UpgradeDriver`; replace the two `logMentions` hook matches; fixture tests for pacnew, pacsave, hooks, scriptlets, and no-disk. | T-001 | T-005, T-006 |
| T-004 | Wire: `HelperProtocol` structs and codecs, XML signal and comment, `HelperService::sendExecutionFacts`, `toWire`, `kProtocolVersion = 3`, README, `check-helper-artifacts.py`, round-trip and ordering tests; then `DBusTransactionService` subscription, `decodeExecutionFacts`, attach and the bounded wait; `TransactionFlow::facts()`; real-bus contract test. `task check:integration`. | T-003 | T-005..T-008 |
| T-005 | Advisor library: types, `advise()`, `ChangeIndex`, aggregation, wording, extra-rule seam, `kRules` table with rule stubs; tests F-001 to F-008; CMake (no link target) and the `ldd` check. | none | T-003, T-006 |
| T-006 | Pre rules K1, K2, G1, B1, NoSafeRestart, L1, U1 with their GTests; `shippedUnits()`. | T-005 | T-003, T-007 |
| T-007 | Post rules P1 to P5 and U1 post with their GTests. | T-005 | T-006 |
| T-008 | Domain port `LocalPackageFactsSource` and `AlpmLocalPackageFactsSource`; backends tests (local versus `.files`). | none | T-005..T-007 |
| T-009 | Platform: `FactRoots`, `FactCollector`, `HostFactsCollector`, the six collectors, `dkms_conf`, `SystemdPort`, `hook_classifier`; fixture-tree tests. | T-005, T-008 | T-006, T-007 |
| T-010 | Application: `advisor_inputs`, `AdvisorPort`, `AdvisorService` (generation counters, baseline, post flow), `WorkRunner` tests with `ManualWorkRunner`; thread-recording test. | T-005, T-009, T-003 (for the domain facts type) | T-011 |
| T-011 | Policy rules A-101 to A-109 and the Y-004 change, with fixtures; Taskfile `bench:advisor` skeleton. | T-005, T-009 | T-010 |
| T-012 | GUI: `DBusSystemdPort`, `QtConcurrentWorkRunner`, `AdvisorReportView`, models, `AdvisorController`, `TransactionController` hookup (`planPreviewed`, `apply`, `transactionCommitted`, `transactionEnded`), `PackagesApplication` wiring and CMake. | T-004, T-010 | none |
| T-013 | QML: `AdvisorCard` and parts, placement on the three pages, "Last update report"; QML tests and dual-style runtime acceptance; `task qml-lint`. | T-012 | T-014 |
| T-014 | Benchmarks and the live read-only host check (REQ-NF-001, NF-002, NF-004, REQ-F-013); tune per S-2 if over budget. | T-012 | T-013 |
| T-015 | Documentation: helper README client contract, user documentation of the card, SPEC cross-reference fixes (section 15), the VM release gate record (REQ-C-011). | T-013, T-014 | none |

The first task is T-001 because REQ-F-030 and the wire content depend on its result. T-005 and T-008 do not depend on it and may start at once, but T-003 and T-004 must wait for it.

## 18. Traceability (REQ to component)

| Requirement | Component(s) |
|---|---|
| REQ-F-001 | `advise()` in `src/advisor/src/advise.cpp`; A-101; the advisor links no target (D-2, D-3) |
| REQ-F-002 | `Change`, `ChangeKind` (`change.h`); `changesFromPlan`, `changesFromResult` (`advisor_inputs`) |
| REQ-F-003, REQ-F-004, REQ-F-005 | `Level`, `Finding`, `Task`, `report_builder.cpp` aggregation |
| REQ-F-006, REQ-F-007 | `CoverageNote`, `report_builder.cpp` headline and prefix |
| REQ-F-008 | `ExtraRule`, `advise()` |
| REQ-F-009, REQ-F-010 | `rule_k1.cpp`, `rule_k2.cpp`; `KernelCollector` |
| REQ-F-011, REQ-F-012 | `rule_g1.cpp`; `ModulesCollector`, `DkmsCollector`, `dkms_conf.cpp`, `LocalPackagesCollector` |
| REQ-F-013, REQ-F-014 | `rule_g1.cpp` (lock group, in-tree exclusion); `LocalPackageFactsSource` `pinners`; A-105 |
| REQ-F-015, REQ-F-016 | `rule_b1.cpp`, `rule_no_safe_restart.cpp`; A-106 |
| REQ-F-017, REQ-F-018 | `rule_l1.cpp`, `ChangeIndex`; `ProcessCollector` |
| REQ-F-019 | `rule_u1.cpp`, `shippedUnits()`; `SystemdCollector`, `SystemdPort` |
| REQ-F-020, REQ-F-056 | `LocalPackageFactsSource` (local database and read-only preflight); rules match on `host.packages` |
| REQ-F-021 | `rule_p1.cpp`; `ExecutionFactsRecorder` (pacnew, pacsave) |
| REQ-F-022, REQ-F-023 | `rule_p2.cpp`; `hook_classifier`; `ExecutionFactsRecorder` |
| REQ-F-024 | `rule_p3.cpp`; `Baseline::failed_units` |
| REQ-F-025 | `rule_p4.cpp`; `ProcessCollector` deleted-only; `Baseline::old_packages` |
| REQ-F-026 | `rule_p5.cpp`; `KernelCollector` |
| REQ-F-027 | `rule_u1.cpp` (Post); `SystemdCollector` (PostReport) |
| REQ-F-028 | `ExecutionResult::facts` (domain), `ExecutionFactsRecorder`, A-103 |
| REQ-F-029 | `execution_facts_recorder.cpp` (event adapter), `ExecutionDriver`, `UpgradeDriver` |
| REQ-F-030 | `ExecutionFactsRecorder`, `AlpmSession::setLogHandler`, S-1, A-104 |
| REQ-F-031, REQ-F-032 | `ExecutionFacts` signal, `ExecutionFactsWire`, `decodeExecutionFacts`, A-107 |
| REQ-F-033 | recorder and `HelperService` keep facts in memory; the journal gets counts only |
| REQ-F-034 | `src/platform` collectors, `FactRoots`, A-102, A-109 |
| REQ-F-035 | `AdvisorService` with `WorkRunner` (`QtConcurrentWorkRunner`) |
| REQ-F-036 | `HostFactsCollector` (failure to coverage note), `advise()` exception guard |
| REQ-F-037 | `ProcessCollector` |
| REQ-F-038, REQ-F-039 | `ModulesCollector`, `rule_g1.cpp` (omits the row) |
| REQ-F-040, REQ-F-041 | `SystemdCollector`, `SystemdPort`, `DBusSystemdPort` |
| REQ-F-042 | `AdvisorService::captureBaseline`, `Baseline`, `AdvisorController::apply` |
| REQ-F-043, REQ-F-044 | `AdvisorController::planPreviewed`, `AdvisorService` generation counters, `apply` |
| REQ-F-045 | `AdvisorReportView::cardVisible` |
| REQ-F-046, REQ-F-047 | `AdvisorController::transactionCommitted`, `TransactionResultPage.qml` |
| REQ-F-048 | `AdvisorController::last`, `lastAvailable`, `UpdatesView.qml`, `AdvisorReportDialog.qml` |
| REQ-F-049 | `AdvisorCard.qml` and the three pages |
| REQ-F-050, REQ-F-051 | `AdvisorCard.qml`, `AdvisorTaskRow.qml`, `AdvisorReportView::detailRows`, `copyText` |
| REQ-F-052 | `AdvisorReportView::statusKind`, `HnStatusIndicator` binding, A-108 |
| REQ-F-053, REQ-F-054 | card control set (toggle and copy only), `HoloniightPalette.textMuted` notes |
| REQ-F-055 | `qml/advisor/*.qml` conventions, `task qml-lint` |
| REQ-NF-001, REQ-NF-003 | `ChangeIndex`, interned `ProcessTable`, S-2, `test_holonight_advisor_bench` |
| REQ-NF-002 | deleted-only baseline, 500 ms deadline, bench |
| REQ-NF-004 | worker threads, abandonment tokens, bench latency probe |
| REQ-C-001, REQ-C-002 | CMake (advisor links no target; platform has no Qt), A-101, A-102, section 3.1 |
| REQ-C-003 | D-23; `advisor_no_persistence_test` |
| REQ-C-004 | `FactRoots` without defaults, A-109, fixture tree support |
| REQ-C-005 | fixture-root helper tests; existing C-010 |
| REQ-C-006 | the two list definitions and the `Exec` list, A-106 |
| REQ-C-007 | no change under `apps/packaged` |
| REQ-C-008, REQ-C-009 | QML and C++ conventions, runtime acceptance in both styles |
| REQ-C-010 | helper change in T-003, T-004; `task check:integration` |
| REQ-C-011 | T-015, VM gate record in `apps/helper/README.md` |
| REQ-C-012 | section 12.3 |
