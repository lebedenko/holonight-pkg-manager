# AUR build workflow (Phase 4b) — DESIGN (HoloNight Packages)

Status: Draft, 2026-12-06. This design implements `docs/sdd/aur-build-workflow/SPEC.md` (68 REQ-F, 7 REQ-NF, 13 REQ-C) and settles its open questions OQ-B4 to OQ-B8 (section 12). It follows the structure of `docs/sdd/external-sources-aur/DESIGN.md` (Phase 4a) and reuses its parts: `AurService` and its worker thread, the `Sources` interface and `AurSource` (trust notice data), `RequestLimiter`, `holonight_packages_http_fetch`, `holonight_packages_sources_protocol`, `ExploreSourcesController` and `AurStatusReader`. It adds one D-Bus interface on `holonight-packaged` (`org.holonight.Packages1.Builds`), one method, one option, three refusal codes, one polkit action and one protocol version on the helper, and four kinds of files (approval records, build records, logs, artifacts). It changes no requirement of Phase 4a.

## 1. Intent in one paragraph

`holonight-packaged` gains a `BuildHost` that owns a worker thread named `build`. On that thread a `BuildEngine` runs one build at a time: it clones the AUR repository with the host `git`, pins one commit, parses `.SRCINFO`, classifies every dependency against the local and sync databases, and waits for the user's review and approval. After approval it runs `makepkg` inside a transient `systemd-run --user` unit with a hardened property set, reads the output through a pipe, keeps the built files in a private artifact store, and checks each `.PKGINFO` against the reviewed `.SRCINFO`. The GUI reaches all of this only through the new interface `Builds` (delayed replies for slow steps, targeted log signals, no path, command or URL argument). The GUI drives the helper through the existing plan model: plan (a) installs missing official dependencies with a new `install_reason` option, a toolchain plan installs `git` and the `base-devel` members, and plan (b) calls the new helper method `PrepareLocalPlan`, which receives the built files as Unix file descriptors, copies them into a root-owned staging area, reads their `.PKGINFO` through libalpm, binds the plan to their SHA-256 hashes and installs them after a polkit prompt that is never cached. The cleanup of build-only dependencies is an ordinary helper remove plan. The GUI never runs `git`, `makepkg` or `systemd-run`, and `holonight-packaged` never installs or removes a package.

## 2. Findings that shape the design

Each finding comes from reading the tree and changes something the SPEC does not state.

| # | Finding | Consequence |
|---|---------|-------------|
| F-1 | `PlanService::prepare` takes `(unique_name, action, names, optionKeys)`. `validateRequest` accepts an empty option list only, and `PlanRequest` holds an action and names. The plan store keeps the `PlanRequest` and a `ResolvedPlan`. | The reason option and the local request need new fields in `PlanRequest` and a second entry point `prepareLocal` (D-9). The option VALUES never reached validation; the key `install_reason` needs its value checked, so validation takes `(key, string value)` pairs. |
| F-2 | `HelperAdaptor`, `HelperService` and `PlanService` read arguments as `QStringList`/`QVariantMap`. The adaptor slots take a `QDBusMessage` and reply later. | File descriptors are read from the message (`QDBusUnixFileDescriptor` inside a registered struct, `helper_wire::LocalFileWire`). The copy runs on the `WorkRunner`, not on the service thread. |
| F-3 | `AlpmSession::open` registers sync databases for installs only and refuses a weak `SigLevel` when it does. A remove opens no sync database. | Plan (b) opens its session like a remove: no sync databases, so no repository `SigLevel` takes part and REQ-F-056 holds by construction (D-12). |
| F-4 | `upgrade_driver.cpp` already calls `alpm_pkg_load(handle, file, 1, level, &pkg)` and `alpm_pkg_free`. libalpm links libarchive. | The helper reads `.PKGINFO` through `alpm_pkg_load` and links no archive library (D-13). `holonight-packaged` uses the same call in a backends class (D-14). |
| F-5 | The layering script has rules that this feature touches: H-006 and S-008 forbid the word `aur` in `apps/helper`, `src/transaction`, `src/helper_protocol`; U-001 lets the GUI call only four helper methods; T-001 limits the helper's bus names to `DBusTransactionService` and `HelperWire`; S-006 bans install actions in `qml/explore/ExploreRemote*`; C-001 keeps `alpm_*` in `src/backends` and the composition roots. H-003 bans a child process in the helper. | The helper code says "local package", never "AUR". U-001, T-001 and S-006 are amended in the same task as the code (section 10.3). The `git` and `systemd-run` processes live in a new target outside the helper. All libalpm calls of `holonight-packaged` live in `src/backends`. |
| F-6 | No production code spawns a process today. `QProcess` appears in tests only. | One new rule (B-002) allows `QProcess` only in `src/build_runner`. |
| F-7 | `systemd-run --user --pipe --wait` returns the exit status of the unit (probed on this host with systemd 262: `exit 7` gave 7). An unknown property gives `Unknown assignment: <Name>=...` and exit 1. A user unit with `ProtectHome=tmpfs`, `BindPaths=<dir>`, `ProtectSystem=strict`, `ReadWritePaths=<dir>`, `PrivateTmp`, `NoNewPrivileges`, `MemoryMax`, `TasksMax` and `CPUQuota` starts without root, hides `$HOME` (a canary file was not readable), and shows the limits in `/sys/fs/cgroup/<own cgroup>/{memory.max,pids.max,cpu.max}` inside the unit. | The probe verifies the limits by reading those files, not by trusting that the manager accepted the property (section 5.4). `ProtectHome=tmpfs` also hides `/run/user/<uid>`, so the unit cannot reach the session bus or the agent sockets. |
| F-8 | The user manager exports `org.freedesktop.systemd1` on the session bus (`GetUnit` answered "Unit ... not loaded" for a missing unit). | The service stops and probes units over D-Bus (`StopUnit`, `GetUnit`) and spawns no `systemctl`. REQ-F-001 then holds: the only programs are `git`, `makepkg` (inside the unit) and `systemd-run`. |
| F-9 | The default `/etc/makepkg.conf` has `OPTIONS=(... debug lto)`, so `makepkg` also builds `<pkgbase>-debug`. | REQ-F-039 would fail every default build. The design allows exactly one extra output named `<pkgbase>-debug` (section 4.4, G-B6). |
| F-10 | `base-devel` is a meta-package on current Arch (`pacman -Si base-devel`: Groups None, 27 dependencies); `pacman -Sg base-devel` finds no group. | The toolchain planner handles both forms: the members of a group, or the dependency names of a package called `base-devel` (G-B5). |
| F-11 | The helper already has a `BuildId` property and `BuildIdentity.h` (the helper binary's own build identity). | The SPEC's "build ID" is unrelated. The new argument is named `build_id` in the method and `build_ref` in prose where both appear, to avoid mix-ups. The code type is `BuildRef`. |
| F-12 | `AurSource::descriptor` holds `trust_notice`, `updates_note` and `install_note` and `can_install = false`. The Sources XML says `can_install` is false for every source. | REQ-F-022 needs a longer notice. The texts and `can_install` are data in `aur_source.cpp`; the wire shape is unchanged (D-21). |
| F-13 | `PlanStore::setDiscardObserver` runs for every plan that leaves the store (consumed, expired, swept, disconnect). The upgrade plan's scratch root is removed there. | Staging roots of plan (b) are removed in the same observer, and `removeAll()` runs at helper start and exit (section 5.6). |
| F-14 | `DBusTransactionService` has one bus connection per process and Progress is sent only to the plan owner. `TransactionFlow` holds one `PlanRequest` and re-prepares the same request on "try again". | A local request keeps its descriptors alive (shared handle) so a retry after `PlanExpired` can stage again. A D-Bus file descriptor shares the file offset, so the helper must use `pread` (section 5.6). |
| F-15 | `UpdateStatusService` owns the D-Bus connection and the object `/org/holonight/Packages1`; `SourcesAdaptor` is its child. `main.cpp` has a cognitive-complexity limit of 25 and already holds the news and AUR blocks. | The new wiring is one function in `apps/packaged/BuildWiring.cpp`, called once from `main.cpp` (section 5.5). |
| F-16 | The `ExploreRemote*` QML and `ExternalUpdateGroups.qml` have no action by design (S-006, REQ-F-012 of 4a). | Phase 4b adds actions through one new object `BuildsController`; the repository `TransactionController` stays out of the remote files (section 5.8). |

## 3. Components and module placement

### 3.1 Diagram and dependency direction

```
 holonight-packages (GUI, no git/makepkg/network)                  holonight-packaged (session service)
+-----------------------------------------------------+          +-------------------------------------------------------------+
| qml/builds: BuildDialog, Review*, BuildLog*, ...    |          | BuildWiring.cpp  -> BuildHost (QThread "build")             |
| qml/explore, qml/updates, qml/packages: actions     |          |  BuildsAdaptor (delayed replies, targeted LogLine)          |
| BuildsController (QML)                              |          |  BuildsService (plain C++: validation, refusals, sinks)     |
|   BuildFlow (src/application, Qt-free state machine)|  session |  BuildEngine (worker thread, one build at a time)           |
|   BuildPipelinePort <- DBusBuildsClient ------------+--bus-----+    GitRunner  --QProcess--> git (hooks off, https only)     |
|   TransactionController (existing dialog)           |          |    SandboxRunner --QProcess--> systemd-run --user --pipe    |
|     TransactionFlow -> TransactionService port      |          |    UserUnitManager (D-Bus: StopUnit/GetUnit, systemd1)      |
|       DBusTransactionService (+PrepareLocalPlan)    |          |    JsonBuildStore (state dir) + ArtifactStore (cache dir)   |
+--------------------+--------------------------------+          |    AlpmDependencyOracle, AlpmBuiltPackageReader (backends)  |
                     | system bus (fd passing, polkit)           |    AurService::lookupInfo (aur thread, 4a limiter)          |
                     v                                           +-------------------------+-----------------------------------+
 holonight-package-helper (root)                                                           | systemd-run --user (transient unit)
+---------------------------------------------+                                            v
| HelperAdaptor/HelperService  PrepareLocalPlan|        holonight-build-<id>.service: env -i ... makepkg --config <box>/makepkg.conf
|  FdStager -> StagingRoots (local-XXXXXX 0700)|        ProtectHome=tmpfs  BindPaths=<box>  ProtectSystem=strict  PrivateTmp
|  PlanService.prepareLocal / execute          |        NoNewPrivileges  MemoryMax  CPUQuota  TasksMax  RuntimeMaxSec
|  AlpmTransactionEngine: local_package.cpp,   |        (network allowed; no access to $HOME, the repo clone or the bus)
|    local install driver (alpm_pkg_load, ...) |
|  PolkitAuthorizer: org.holonight.packages.install-local (auth_admin)                 |
+---------------------------------------------+
```

Dependency direction (unchanged): `qml` -> `apps/packages/app` -> `src/application` -> (`src/platform` -> `src/advisor`) and `src/domain` <- `src/backends`, `src/persistence`. New edges, all pointing the same way:

- `holonight_packages_build` (new, `src/build`, STATIC; Qt-free, libalpm-free) -> `holonight_packages_domain` only. It holds the pure logic: `.SRCINFO` parser, dependency parsing and classification over the `DependencyOracle` port, toolchain planning, review file ordering, git and sandbox argument builders, the state machine, the bounded log buffer, the reason table, limits.
- `holonight_packages_build_runner` (new, `src/build_runner`, STATIC; Qt Core) -> `holonight_packages_build`, `holonight_packages_domain`, `holonight_packages_build_store`. It holds `QtProcessRunner` (the only `QProcess` in production), `GitRunner`, `SandboxRunner`, `SandboxProbe` and `BuildEngine`. It is linked only by `holonight-packaged` and tests, never by the GUI (ctest `build_runner_not_in_gui`).
- `holonight_packages_build_store` (new, `src/persistence`, STATIC; libalpm-free; Qt Core for `QCryptographicHash`) -> `holonight_packages_domain`, `holonight_packages_atomic_file`. It holds `JsonBuildStore`, `ArtifactStore`, the retention logic and `state_locations.h`.
- `holonight_packages_backends` (changed) gets three libalpm classes: `AlpmDependencyOracle`, `AlpmBuiltPackageReader`, `AlpmInstallStateSource`. They implement domain ports, so `build` never links libalpm.
- `holonight_packages_builds_protocol` (new, `src/builds_protocol`, STATIC) -> `holonight_packages_domain`, Qt Core, Qt DBus. Wire structs, converters, error names. Linked by `holonight-packaged` and the GUI.
- `holonight_packages_application` (changed) gets `BuildFlow` (Qt-free) and the helper-side port `LocalPackageStager`; it links no new library.
- `holonight_helper_protocol` (`src/helper_protocol`, changed) gets `LocalFileWire` and its operators.
- `holonight-packaged` -> `holonight_packages_build_runner`, `holonight_packages_build_store`, `holonight_packages_builds_protocol`, `holonight_packages_backends`.
- `holonight-packages` (GUI) -> `holonight_packages_builds_protocol`, `holonight_packages_application`, `holonight_packages_domain`. It never links `holonight_packages_build`, `build_runner`, `build_store` or `http_fetch`.
- `apps/helper` and `src/transaction` link no new library. They get new files and small edits (REQ-C-002).

### 3.2 New and changed files

All names are new unless the column says "changed". Namespaces follow the target (`holonight_packages_<target>`).

| Path | Target | Status | Content |
|---|---|---|---|
| `src/domain/include/holonight_packages_domain/build_types.h`, `src/build_types.cpp` | `holonight_packages_domain` | new | `BuildRef`, `BuildKind`, `BuildState`, `ReviewKind`, `BuildReason` (enum, names), `DependencyKind`, `DependencyClass`, `DependencyEntry`, `OutputKind`, `BuildRecord`, `ApprovalRecord`, `ArtifactRecord`, `ArtifactFile`, `buildStateName()`, `parseBuildState()` |
| `.../build_ports.h` | same | new | ports `DependencyOracle`, `BuiltPackageReader`, `InstallStateSource`, `BuildStore`, `AurInfoPort`, `UserUnitManager`, `BuildJournal` |
| `.../transaction_request.h`, `transaction_error.h`, `transaction_plan.h` | same | changed | `InstallReason`, `LocalPackage`, `LocalInstall`, `PlanAction::InstallLocal`, three codes (section 5.2), `validateLocalRequest()` |
| `.../transaction_service.h` | same | changed | no new method: `preparePlan` takes the extended `PlanRequest` (the adapter chooses the helper method) |
| `.../build_pipeline.h` | same | new | `BuildPipelinePort` (the GUI port of `Builds`) with the typed results of section 5.1 |
| `src/build/include/holonight_packages_build/srcinfo.h`, `src/srcinfo.cpp` | `holonight_packages_build` | new | `parseSrcinfo()`, `Srcinfo`, `SrcinfoPackage`, `hostDependencies()` |
| `.../dependency_planning.h`, `src/dependency_planning.cpp` | same | new | `parseDependency()`, `planDependencies()`, `BuildDependencyPlan`, `buildOnlyNames()` |
| `.../toolchain.h`, `src/toolchain.cpp` | same | new | `planToolchain()` over `DependencyOracle` |
| `.../review_listing.h`, `src/review_listing.cpp` | same | new | `ReviewEntry`, `orderReviewEntries()`, `classifyBlob()`, `parseLsTree()`, `parseRawDiff()` |
| `.../git_commands.h`, `src/git_commands.cpp` | same | new | `GitCommand` (argv, env), `cloneCommand()`, `pinCommand()`, `exportCommand()`, `lsTreeCommand()`, `blobCommand()`, `diffCommand()`, `statusCommand()` |
| `.../sandbox_command.h`, `src/sandbox_command.cpp` | same | new | `SandboxSettings`, `sandboxProperties()`, `buildUnitCommand()`, `probeUnitCommand()`, `makepkgConfText()`, `parseSystemdRunFailure()` |
| `.../build_state_machine.h`, `src/build_state_machine.cpp` | same | new | `allowedTransition()`, `transition()` |
| `.../log_buffer.h`, `src/log_buffer.cpp` | same | new | `LogBuffer` (5 000 lines, 1 MiB, 4 KiB cut), `sanitizeLogLine()`, `LineSplitter` |
| `.../build_reasons.h`, `src/build_reasons.cpp` | same | new | the single table `BuildReason` -> code name and text (section 8) |
| `.../build_limits.h` | same | new | all numbers of sections 5.5 and 4.6 as constants and the injectable `BuildLimits` |
| `.../process_runner.h` | same | new | `ProcessRunner` port: `start(ProcessSpec, ProcessEvents)`, `kill()` |
| `src/build_runner/include/holonight_packages_build_runner/qt_process_runner.h`, `src/qt_process_runner.cpp` | `holonight_packages_build_runner` | new | `QtProcessRunner` (clears the environment, sets the spec's one, merges channels, line splitting, kill with SIGTERM then SIGKILL) |
| `.../git_runner.h`, `.../sandbox_runner.h`, `.../sandbox_probe.h`, `.../build_engine.h` and `.cpp` files | same | new | section 5.5 |
| `src/persistence/include/holonight_packages_persistence/state_locations.h`, `src/state_locations.cpp` | `holonight_packages_build_store` | new | `appStateDir(env)` (`$XDG_STATE_HOME/holonight-packages`, else `$HOME/.local/state/holonight-packages`), `buildStateDir()`, `buildCacheDir()`, `artifactDir()` |
| `.../json_build_store.h`, `src/json_build_store.cpp` | same | new | `JsonBuildStore : BuildStore`: build records, approval records, retention |
| `.../artifact_store.h`, `src/artifact_store.cpp` | same | new | `ArtifactStore`: move-in, hash, size accounting, expiry, `open fd` |
| `src/backends/include/holonight_packages_backends/alpm_dependency_oracle.h`, `src/alpm_dependency_oracle.cpp` | `holonight_packages_backends` | new | `AlpmDependencyOracle : DependencyOracle` over configured, read-only libalpm repositories |
| `.../alpm_built_package_reader.h`, `src/alpm_built_package_reader.cpp` | same | new | `AlpmBuiltPackageReader : BuiltPackageReader` (`alpm_pkg_load`, no signature check) |
| `.../alpm_install_state_source.h`, `src/alpm_install_state_source.cpp` | same | new | `AlpmInstallStateSource : InstallStateSource` (reason, required-by, installed siblings of a pkgbase) |
| `src/backends/src/aur_source.cpp`, `.../aur_source.h` | `holonight_packages_aur` | changed | descriptor texts and `can_install` (D-21); `AurService::lookupInfo` (section 5.5) |
| `src/builds_protocol/CMakeLists.txt`, `BuildsProtocol.{h,cpp}` | `holonight_packages_builds_protocol` | new | wire structs, registration, converters, error mapping |
| `apps/packaged/dbus/org.holonight.Packages1.Builds.xml` | install data | new | the interface of section 5.1 |
| `apps/packaged/dbus/org.holonight.Packages1.Sources.xml` | install data | changed | comment only: `can_install` is true for the AUR; `Sources` itself never installs |
| `apps/packaged/BuildsAdaptor.{h,cpp}`, `BuildsService.{h,cpp}`, `BuildHost.{h,cpp}`, `BuildWiring.{h,cpp}`, `DBusUserUnitManager.{h,cpp}`, `BuildsIntrospection.h.in`, `data/` (none) | `holonight_packaged_service` | new | section 5.5 |
| `apps/packaged/CMakeLists.txt`, `main.cpp`, `PackagedConfig.{h,cpp}` | `holonight-packaged` | changed | links, install line for the XML, one call `wireBuilds(...)`; no new config key |
| `src/application/include/holonight_packages_application/build_flow.h`, `src/build_flow.cpp` | `holonight_packages_application` | new | `BuildFlow` (GUI state machine, section 5.7) |
| `.../local_package_stager.h`, `plan_service.h`, `plan_store.h`, `authorizer.h` | same | changed / new | `LocalPackageStager` port, `PlanService::prepareLocal`, `StoredPlan::local`, action id `install_local` |
| `src/helper_protocol/HelperProtocol.{h,cpp}` | `holonight_helper_protocol` | changed | `LocalFileWire` (`(sssssh)`) and operators |
| `apps/helper/dbus/org.holonight.PackageHelper1.xml` | install data | changed | `PrepareLocalPlan`, version 4 comment, option comment (section 5.2) |
| `apps/helper/data/org.holonight.packages.policy` | install data | changed | action `org.holonight.packages.install-local` |
| `apps/helper/HelperIdentity.h`, `HelperAdaptor.{h,cpp}`, `HelperService.{h,cpp}`, `main.cpp`, `CMakeLists.txt` | `holonight-package-helper` | changed | action id, version 4, method, wiring |
| `apps/helper/StagingRoots.{h,cpp}`, `FdStager.{h,cpp}` | same | new | section 5.6 |
| `src/transaction/src/local_package.{h,cpp}`, `local_install_driver.cpp` | `holonight_packages_transaction` | new | staged-file check, resolve and commit of a local plan |
| `src/transaction/src/alpm_transaction_engine.cpp`, `execution_driver.cpp`, `error_mapping.cpp`, `history_tag.cpp`, `plan_resolver.cpp`, `src/domain/src/transaction_error.cpp` | same | changed | dispatch of `InstallLocal`, `ALPM_TRANS_FLAG_ALLDEPS` for the reason option, new codes, tag verb |
| `apps/packages/app/DBusBuildsClient.{h,cpp}`, `BuildsController.{h,cpp}`, `ReviewFileModel.{h,cpp}`, `BuildLogModel.{h,cpp}`, `BuildOutputModel.{h,cpp}` | `holonight-packages` | new | section 5.7 |
| `apps/packages/app/DBusTransactionService.{h,cpp}`, `HelperWire.{h,cpp}`, `TransactionController.{h,cpp}`, `PackagesApplication.{h,cpp}`, `ExternalUpdatesModel.{h,cpp}`, `CMakeLists.txt` | same | changed | `PrepareLocalPlan` call, reason option, `requestPlan()`, wiring |
| `qml/builds/*.qml` | QML module | new | section 5.8 |
| `qml/explore/ExploreRemoteDetails.qml`, `qml/updates/ExternalUpdateGroups.qml`, `qml/packages/ForeignStatusSection.qml`, `qml/workspace/WorkspaceWindow.qml` | QML module | changed | optional `buildsController`, one action button each |
| `scripts/check-layering.py`, `scripts/check-helper-artifacts.py`, `tests/policy/*.py`, `AGENTS.md`, `apps/*/README.md`, `README.md` | policy, docs | changed | section 10.3, REQ-C-012 |
| `tests/...`, `tests/CMakeLists.txt` | tests | new / changed | section 10 |

## 4. Data model

### 4.1 Domain types (`src/domain`, Qt-free; members in `snake_case`)

```cpp
// build_types.h
using BuildRef = std::string;            // 32 lowercase hex characters, random (128 bit). The SPEC's "Build ID".
enum class BuildKind : std::uint8_t { Install, Update, Rebuild };                    // wire: "install" "update" "rebuild"
enum class BuildState : std::uint8_t { Planning, Reviewing, Building, Ready, Installing, Installed, Failed, Cancelled };
                                         // wire: "planning" "reviewing" "building" "ready" "installing" "installed" "failed" "cancelled"
enum class ReviewKind : std::uint8_t { Full, Diff, FullBaselineMissing };            // wire: "full" "diff" "full_baseline_missing"
enum class DependencyKind : std::uint8_t { Depends, Makedepends, Checkdepends };     // wire: "depends" "makedepends" "checkdepends"
enum class DependencyClass : std::uint8_t { Installed, Sync, AurOnly, NotFound, Self };
                                         // wire: "installed" "sync" "aur_only" "not_found" "self" (Self: built by this recipe, G-B12)
enum class OutputKind : std::uint8_t { Regular, Debug };                              // wire: "regular" "debug"

struct DependencyEntry {
  std::string text;            // as written in .SRCINFO, e.g. "cmake>=3.20"
  std::string name;            // "cmake"
  DependencyKind kind;
  DependencyClass klass;
  std::string repository;      // sync repository of the chosen package; empty otherwise
  std::string target;          // package name that plan (a) installs for a Sync entry; empty otherwise
};
```

`BuildReason` is one enum whose names are the refusal and failure codes of section 8 (`aur_disabled`, `invalid_name`, ...). `buildReasonName()` gives the wire code; `buildReasonText(reason, args)` (in `holonight_packages_build`, not in domain) gives the display text. The GUI shows the text it receives.

```cpp
struct BuildRecord {                // one file per build, section 4.5
  BuildRef id;  std::string pkgbase, pkgname;  BuildKind kind;  BuildState state;
  BuildReason reason;               // None unless failed, cancelled or refused after the record exists
  std::string commit, baseline;     // pinned commit; previous approved commit for a diff, else empty
  bool approved = false;
  std::int64_t started_at = 0, ended_at = 0, last_activity_at = 0;   // Unix seconds
  std::string unit;                 // "holonight-build-<id>" once a unit was started, else empty
  std::uint32_t log_lines = 0;      // lines written to the kept log
  std::vector<DependencyEntry> dependencies;
  std::vector<std::string> build_only;   // makedepends/checkdepends targets that were missing at plan time (REQ-F-012)
  std::vector<std::string> outputs;      // pkgnames from .SRCINFO (+ "<pkgbase>-debug" after a build)
};
struct ApprovalRecord { std::string pkgbase, commit; std::int64_t approved_at; BuildRef build; ReviewKind review; };
struct ArtifactFile { std::string file_name, pkgname, pkgbase, version, arch, sha256; OutputKind kind; std::uint64_t size; };
struct ArtifactRecord { BuildRef build; std::string pkgbase, commit; std::int64_t created_at; std::vector<ArtifactFile> files; };
```

`PlanRequest` (changed, `transaction_request.h`):

```cpp
enum class PlanAction : std::uint8_t { Install, Remove, Upgrade, InstallLocal };    // InstallLocal is appended
enum class InstallReason : std::uint8_t { Explicit, Dependency };                    // wire value "dependency"; Explicit sends no option
class FileDescriptor;                       // RAII int; the GUI-side holder, shared so a retry can send it again
struct LocalPackage {                       // expected identity, REQ-F-050
  std::string name, base, version /* epoch:pkgver-pkgrel */, arch, sha256;
  std::shared_ptr<const FileDescriptor> descriptor;        // GUI side
  std::filesystem::path staged;                            // helper side, set by the stager, never by a caller
};
struct LocalInstall { BuildRef build; std::vector<LocalPackage> packages; };
struct PlanRequest {
  PlanAction action = PlanAction::Install;  std::vector<std::string> names;
  InstallReason reason = InstallReason::Explicit;
  std::optional<LocalInstall> local;        // set exactly when action == InstallLocal; names then equal the pkgnames
};
```

Ports (`build_ports.h`, all pure virtual, special members as `UpdateSnapshotStore`):

```cpp
struct SatisfierInfo { std::string package, repository; };            // repository empty for a local package
class DependencyOracle {
 public:
  virtual ~DependencyOracle();
  [[nodiscard]] virtual std::optional<SatisfierInfo> installedSatisfier(std::string_view dependency) const = 0;     // local db, provides, version rule
  [[nodiscard]] virtual std::optional<SatisfierInfo> syncSatisfier(std::string_view dependency) const = 0;          // exact name first, else first provider in database order
  [[nodiscard]] virtual std::optional<std::string> syncRepositoryOf(std::string_view package) const = 0;            // REQ-F-014: a sync db holds it
  [[nodiscard]] virtual std::vector<std::string> groupOrMetaMembers(std::string_view name) const = 0;               // base-devel (F-10)
  [[nodiscard]] virtual bool isInstalled(std::string_view package) const = 0;
  [[nodiscard]] virtual std::string hostArchitecture() const = 0;
};
class InstallStateSource {                                           // local database facts for cleanup and siblings
 public:
  virtual ~InstallStateSource();
  struct Facts { std::string version; bool dependency_reason = false; std::vector<std::string> required_by; std::string base; };
  [[nodiscard]] virtual std::optional<Facts> factsOf(std::string_view package) const = 0;
  [[nodiscard]] virtual std::vector<std::string> installedOfBase(std::string_view pkgbase) const = 0;
};
struct BuiltPackageInfo { std::string name, base, version, arch; };   // .PKGINFO, read with no signature check
class BuiltPackageReader {
 public:
  virtual ~BuiltPackageReader();
  [[nodiscard]] virtual std::expected<BuiltPackageInfo, std::string> read(const std::filesystem::path& file) const = 0;
};
class AurInfoPort {                                                  // implemented by AurService (aur thread, 4a limiter)
 public:
  virtual ~AurInfoPort();
  struct Record { std::string name, package_base, version; };
  using Done = std::function<void(std::expected<std::vector<Record>, std::string>)>;     // error: the 4a failure text
  virtual void lookup(std::vector<std::string> names, Done done) = 0;                    // done runs on the caller's loop, never inline
};
```

### 4.2 State machine (REQ-F-063)

`allowedTransition(from, to)` is a table, tested row by row. A change is written to the build record BEFORE the step it announces starts.

| From | To | Step |
|---|---|---|
| (none) | planning | `Plan` accepted past validation (record written before the clone, OQ-B5) |
| planning | reviewing | clone, pin, `.SRCINFO`, dependency plan, listing succeeded |
| planning | failed | a refusal after the record exists (clone failed, unsatisfied dependencies, bad `.SRCINFO`, ...) with the reason code |
| planning, reviewing | cancelled | user `Cancel`; review idle timeout (D-17); service restart (D-16) |
| reviewing | building | `Start` after approval, work tree check, unit started |
| building | ready | makepkg exit 0 and every check of REQ-F-039 passed |
| building | failed | makepkg failure, timeout, log too large, source download failure, check failure, restart (REQ-F-046) |
| building | cancelled | user `Cancel` |
| ready | installing | `BeginInstall` |
| ready | cancelled | `Discard` (reason `discarded`) or expiry after 7 days (reason `expired`) |
| installing | installed | `EndInstall("installed")` |
| installing | ready | `EndInstall` with any other outcome, install caller disconnect, or service restart |

`failed`, `cancelled` and `installed` are final. Every other pair is refused with `wrong_state` and changes nothing. "Active" for REQ-F-033 means planning, reviewing, building or installing.

### 4.3 Dependency planning (pure, `holonight_packages_build`)

- `parseSrcinfo(text)` reads the `.SRCINFO` format: a `pkgbase` section, then one `pkgname` section per output. Lines are `key = value` after a tab. A key without a value, a line without `=`, a second `pkgbase`, no `pkgname`, or more than 64 `pkgname` sections gives the error `bad_srcinfo`. Architecture-specific keys (`depends_x86_64`) are kept per architecture. `hostDependencies(srcinfo, arch)` returns, for the host architecture, the common keys plus the keys of that architecture (REQ-F-007).
- The dependency set of a build is the union of: `makedepends` and `checkdepends` of the `pkgbase` section, and `depends` of the `pkgbase` section and of every `pkgname` section. The union is conservative for split packages (G-B13). The same name in two kinds yields two entries.
- `parseDependency(text)` splits `name`, operator (`<`, `<=`, `=`, `>=`, `>`) and version. Anything else after the name is part of the version and goes to libalpm unchanged.
- `planDependencies(entries, oracle, aurNames)` classifies each entry in this order: `Self` (the name or a `provides` of a `pkgname` of this recipe), `Installed` (`installedSatisfier`), `Sync` (`syncSatisfier`; `target` is the satisfier's package name, `repository` its repository), then `AurOnly` or `NotFound` from the exact-name AUR info result `aurNames`. The AUR is asked once, in one batch, only for the entries that the databases did not satisfy. No AUR record is ever followed to a second lookup (REQ-F-010).
- The oracle considers configured repositories in pacman.conf order. It chooses an exact name first, or the first provider if there is no exact name. For either candidate name it checks the first configured package of that name, which is the package the helper will select. A version or provides mismatch refuses the plan with the dependency and repository. The helper receives concrete bare names.
- `buildOnlyNames()` returns the `target` of every `Sync` entry whose kind is `Makedepends` or `Checkdepends` and whose name is not also a `Depends` entry of any output. Only these are build-only (glossary, REQ-F-012). Runtime dependencies are installed by plan (a) but never offered for cleanup.
- `planToolchain(oracle)` returns the missing names: `git` if not installed, plus every member of `groupOrMetaMembers("base-devel")` that is not installed. With a group the members are the group packages. With a package called `base-devel` the members are its dependency names (F-10). The result is a list of package names for the helper (REQ-F-024).

### 4.4 Output checks (REQ-F-039, REQ-F-040)

For each file of the package directory the engine calls `BuiltPackageReader::read` and requires: `base == pkgbase`; `name` is a `pkgname` of `.SRCINFO` or exactly `<pkgbase>-debug` (kind `Debug`); `arch` equals the `.SRCINFO` architecture for that name (`any` only when `.SRCINFO` lists `any`; otherwise the host architecture); the full version equals the `.SRCINFO` version, except for a rebuild of a development package, where only `pkgver` may differ (same `epoch` and `pkgrel`, D-15). At least one regular output must exist. Every mismatch fails the build with `package_invalid` and keeps no artifact. Debug outputs are listed but never preselected.

### 4.5 Storage layout and schemas (OQ-B5)

State directory `S = $XDG_STATE_HOME/holonight-packages` (default `~/.local/state/holonight-packages`), cache directory `C = $XDG_CACHE_HOME/holonight-packages` (the existing `appCacheDir`). All directories are created 0700 (checked after creation) and all files 0600 (`mkstemp` default; the artifact files are created 0600). Every JSON file is written with `writeFileAtomically(file, ".<name>-XXXXXX", bytes, hook)`, so a failed write leaves the previous file byte-identical (REQ-F-017, REQ-NF-006).

```
S/builds/<id>.json                 build record (one per build, rewritten at every state change)
S/logs/<id>.log                    kept log, text, one line per "\n", at most 50 MiB
S/approvals/<pkgbase>/<commit>.json   approval record, written only by Approve (REQ-F-021)
C/builds/<id>/                     work directory, removed when the build ends
    repo/                          the clone (git dir inside); never visible to the sandbox
    box/                           the only directory bound into the unit
        src/ build/ srcdest/ pkgdest/ srcpkgdest/ logdest/ gnupg/ home/ makepkg.conf
C/artifacts/<id>/<file>.pkg.tar.*  ready-to-install files
C/artifacts/<id>/artifact.json     artifact record
```

Names that reach a path are validated first: `<id>` matches `[0-9a-f]{32}`, `<pkgbase>` matches the package-name pattern of REQ-F-004 and cannot be `.` or `..` (it starts with a letter or digit), `<commit>` matches `[0-9a-f]{40}|[0-9a-f]{64}`.

Build record (`schemaVersion` 1; unknown keys are ignored on read; a file over 256 KiB, with a wrong type or a bad id is `Invalid` and is skipped with a journal line):

```json
{ "schemaVersion": 1, "id": "3f2a...", "pkgbase": "tool", "pkgname": "tool", "kind": "update",
  "state": "building", "reason": "", "commit": "9c1e...", "baseline": "a7d0...", "approved": true,
  "startedAt": 1764400000, "endedAt": 0, "lastActivityAt": 1764400100, "unit": "holonight-build-3f2a...",
  "logLines": 412,
  "dependencies": [ { "text": "cmake>=3.20", "name": "cmake", "kind": "makedepends", "class": "sync", "repo": "extra", "target": "cmake" } ],
  "buildOnly": ["cmake"], "outputs": ["tool", "tool-libs"] }
```

Approval record (`schemaVersion` 1): `{ "schemaVersion": 1, "pkgbase": "tool", "commit": "9c1e...", "approvedAt": 1764400050, "build": "3f2a...", "review": "diff" }`. The newest approval of a pkgbase (largest `approvedAt`) is the baseline of the next review. At most 5 approvals per pkgbase are kept; `Approve` deletes the oldest beyond 5.

Artifact record (`schemaVersion` 1): `{ "schemaVersion": 1, "build": "3f2a...", "pkgbase": "tool", "commit": "9c1e...", "createdAt": 1764401000, "files": [ { "file": "tool-1.1-1-x86_64.pkg.tar.zst", "pkgname": "tool", "pkgbase": "tool", "version": "1.1-1", "arch": "x86_64", "sha256": "ab12...", "kind": "regular", "size": 123456 } ] }`. The reader rejects a file name with a separator, a duplicate, more than 16 files, or a `size` that differs from the file on disk.

### 4.6 Retention and limits (REQ-F-036, REQ-F-043, REQ-NF-003, REQ-NF-004)

All numbers are fields of `BuildLimits` with the production value as default; tests inject smaller ones and a `Clock`.

| Limit | Value | Where enforced |
|---|---|---|
| Clone and read timeout | 300 s; abort below 1 kB per 60 s | `GitRunner` timer and git `-c` options (section 5.3) |
| Build timeout | 2 h (injectable) | `BuildEngine` timer; `RuntimeMaxSec` is 2 h + 60 s |
| Minimum free space | 2 GiB (injectable `free_space`) | `Start` |
| Log per build | 50 MiB on disk | `BuildEngine` counts written bytes |
| Logs kept | the 10 newest ended builds, and also at most 50 MiB in total (G-B2) | after every build end, oldest first, never the running build |
| Memory buffer | 5 000 lines and 1 MiB; one line at most 4 KiB, longer lines cut and marked | `LogBuffer` |
| Artifact store | 5 GiB in total, 16 files per build | `Start` check and at keep time |
| Artifact lifetime | 7 days after `ended_at`, swept at start, before each `Plan` and each `Start`, and every 6 h | `ArtifactStore::sweep(Clock)` |
| Review listing | at most 1 000 files; review text read at most 256 KiB; a binary or larger blob is listed with size and SHA-256 only | `GitRunner` |
| Clone size | at most 256 MiB on disk after the clone, else `review_too_large` | `GitRunner` |
| Review idle timeout | 1 h without a call on that build, then `cancelled` (D-17) | `BuildEngine` timer |
| Build records kept | the 10 newest ended builds, plus every `ready` and `installing` build | with the log pruning |

### 4.7 Log buffer and signals

`LineSplitter` cuts the stream at `\n` and `\r` (progress bars use `\r`), drops empty lines, and cuts a line at 4 096 bytes (the rest up to the next separator is discarded and the shown line ends with ` [line cut at 4 KiB]`). `sanitizeLogLine` repairs invalid UTF-8 with U+FFFD, replaces every control character except tab with a space, and removes escape sequences, so a line is plain text and valid for D-Bus (REQ-F-061). Each accepted line gets a sequence number (`uint64`, from 1) and goes to the log file, to `LogBuffer` and to the signal path. When the buffer is full, the oldest line is dropped and `dropped` grows.

## 5. Interfaces

### 5.1 D-Bus: `org.holonight.Packages1.Builds` (new, OQ-B6)

Object `/org/holonight/Packages1` on the session bus, owned by `holonight-packaged`. File `apps/packaged/dbus/org.holonight.Packages1.Builds.xml`, the complete new file (the record for REQ-F-065 and REQ-C-003). Domain refusals are normal replies with a reason code; D-Bus errors (`org.holonight.Packages1.Error.InvalidArgument`) are used only for a malformed argument (an id or commit that does not match its pattern, a view that is not `file` or `diff`). No method has an argument that names a path, a command, a URL or a host.

```xml
<!DOCTYPE node PUBLIC "-//freedesktop//DTD D-BUS Object Introspection 1.0//EN"
 "http://www.freedesktop.org/standards/dbus/1.0/introspect.dtd">
<node>
  <interface name="org.holonight.Packages1.Builds">
    <!-- 1: this interface. A client that reads another value treats the interface as absent. -->
    <property name="ProtocolVersion" type="u" access="read"/>

    <!-- Common types.
         result: (code, text). code is empty for success, else a reason code. text is the display text produced by
         the service; the client shows it and never builds its own.
         summary: (id, pkgbase, pkgname, kind, state, reason, reason_text, commit, approved, started_at, ended_at).
         kind: "install", "update" or "rebuild". state: "planning", "reviewing", "building", "ready", "installing",
         "installed", "failed" or "cancelled". Times are Unix seconds, 0 when unset.
         dependency: (text, kind, class, repository, target). kind: "depends", "makedepends" or "checkdepends".
         class: "installed", "sync", "aur_only", "not_found" or "self".
         output: (pkgname, version, arch, kind, preselected, installed, size). kind: "regular" or "debug". size is 0
         before the build and the file size after it. -->

    <!-- The names that git or the base-devel members need and that are not installed. Read-only check of the local
         database. Call this before Plan: Plan needs git. -->
    <method name="CheckToolchain">
      <arg direction="out" name="missing" type="as"/>
    </method>

    <!-- Starts a build of the AUR package that has this package name. intent: "install", "update" or "rebuild".
         The reply is delayed (probe, AUR lookup, clone, planning); use a call timeout of at least 120 seconds. On
         success result.code is empty and the build is in state "reviewing". On a refusal result.code is the reason;
         summary.id is empty when no record was created, and dependencies lists the unsatisfied entries.
         review_kind: "full", "diff" or "full_baseline_missing". baseline: the approved commit that the diff
         starts from, empty for "full". missing_official: the package names that plan (a) installs, in order. -->
    <method name="Plan">
      <arg direction="in" name="pkgname" type="s"/>
      <arg direction="in" name="intent" type="s"/>
      <arg direction="out" name="result" type="(ss)"/>
      <arg direction="out" name="summary" type="(ssssssssbxx)"/>
      <arg direction="out" name="review_kind" type="s"/>
      <arg direction="out" name="baseline" type="s"/>
      <arg direction="out" name="dependencies" type="a(sssss)"/>
      <arg direction="out" name="outputs" type="a(ssssbbt)"/>
      <arg direction="out" name="missing_official" type="as"/>
    </method>

    <!-- Read-only snapshot of the pinned review plan. -->
    <method name="GetReviewPlan">
      <arg direction="in" name="build_id" type="s"/>
      <arg direction="out" name="result" type="(ss)"/>
      <arg direction="out" name="summary" type="(ssssssssbxx)"/>
      <arg direction="out" name="review_kind" type="s"/>
      <arg direction="out" name="baseline" type="s"/>
      <arg direction="out" name="dependencies" type="a(sssss)"/>
      <arg direction="out" name="outputs" type="a(ssssbbt)"/>
      <arg direction="out" name="missing_official" type="as"/>
    </method>

    <!-- The files of the pinned commit, with the install files first, then PKGBUILD, .SRCINFO, then the rest in path
         order. file: (path, kind, change, size, sha256, detail). kind: "text", "binary", "symlink", "submodule" or
         "other". change: "added", "modified", "deleted" or "unchanged" (always "unchanged" for review_kind "full").
         sha256 is set for "binary" and "other". detail is the link target of a "symlink". The position in the array
         is the file index used by GetReviewText. Delayed reply. -->
    <method name="GetReviewFiles">
      <arg direction="in" name="build_id" type="s"/>
      <arg direction="out" name="result" type="(ss)"/>
      <arg direction="out" name="files" type="a(ssstss)"/>
    </method>

    <!-- The text of one file by index. view: "file" is the file at the pinned commit; "diff" is the diff against the
         baseline. At most 256 KiB are returned; truncated is true when there is more and total is the full size.
         A binary file answers result.code "not_text". Delayed reply. -->
    <method name="GetReviewText">
      <arg direction="in" name="build_id" type="s"/>
      <arg direction="in" name="file_index" type="u"/>
      <arg direction="in" name="view" type="s"/>
      <arg direction="out" name="result" type="(ss)"/>
      <arg direction="out" name="text" type="s"/>
      <arg direction="out" name="truncated" type="b"/>
      <arg direction="out" name="total" type="t"/>
    </method>

    <!-- Writes the approval record. commit must equal the pinned commit of the build. -->
    <method name="Approve">
      <arg direction="in" name="build_id" type="s"/>
      <arg direction="in" name="commit" type="s"/>
      <arg direction="out" name="result" type="(ss)"/>
    </method>

    <!-- Starts the build of an approved commit. The reply ends when the sandbox unit has started or the start was
         refused; the build itself reports through StateChanged and LogLine. Delayed reply, at least 120 seconds. -->
    <method name="Start">
      <arg direction="in" name="build_id" type="s"/>
      <arg direction="out" name="result" type="(ss)"/>
    </method>

    <!-- Stops the unit if one runs, removes the work directory, sets "cancelled". Valid in planning, reviewing and
         building. Use a call timeout of at least 60 seconds. -->
    <method name="Cancel">
      <arg direction="in" name="build_id" type="s"/>
      <arg direction="out" name="result" type="(ss)"/>
    </method>

    <!-- Registers the caller for targeted LogLine signals of this build and returns the buffered lines, in order.
         after_seq 0 returns everything still kept; a larger value returns only lines with a greater sequence number
         (gap refill). For a build that has ended, the lines are the tail of the kept log file. dropped: lines that are
         no longer available. next_seq: the sequence number of the last line returned (or after_seq when none).
         live: true while the build runs. -->
    <method name="Attach">
      <arg direction="in" name="build_id" type="s"/>
      <arg direction="in" name="after_seq" type="t"/>
      <arg direction="out" name="result" type="(ss)"/>
      <arg direction="out" name="next_seq" type="t"/>
      <arg direction="out" name="dropped" type="u"/>
      <arg direction="out" name="lines" type="a(ts)"/>
      <arg direction="out" name="live" type="b"/>
    </method>

    <method name="Detach">
      <arg direction="in" name="build_id" type="s"/>
    </method>

    <!-- Every kept build, newest first: running, ready, and ended within the retention of the logs. -->
    <method name="ListBuilds">
      <arg direction="out" name="builds" type="a(ssssssssbxx)"/>
    </method>

    <!-- The outputs of a ready build. -->
    <method name="GetArtifacts">
      <arg direction="in" name="build_id" type="s"/>
      <arg direction="out" name="result" type="(ss)"/>
      <arg direction="out" name="outputs" type="a(ssssbbt)"/>
    </method>

    <!-- Moves a ready build to "installing" and returns one read-only file descriptor for each selected pkgname,
         with the identity that the helper must check. file: (pkgname, pkgbase, version, arch, sha256, descriptor).
         The client passes the descriptors to the helper and nothing else; no path is ever returned. -->
    <method name="BeginInstall">
      <arg direction="in" name="build_id" type="s"/>
      <arg direction="in" name="selected" type="as"/>
      <arg direction="out" name="result" type="(ss)"/>
      <arg direction="out" name="files" type="a(sssssh)"/>
    </method>

    <!-- outcome: "installed", "not_authorized", "busy", "refused", "failed" or "unknown". "installed" moves the
         build to "installed". Every other value moves it back to "ready", so the artifact stays and the user can
         retry. -->
    <method name="EndInstall">
      <arg direction="in" name="build_id" type="s"/>
      <arg direction="in" name="outcome" type="s"/>
      <arg direction="out" name="result" type="(ss)"/>
    </method>

    <!-- Deletes the artifact files and the artifact record, keeps the log. A ready build becomes "cancelled". -->
    <method name="Discard">
      <arg direction="in" name="build_id" type="s"/>
      <arg direction="out" name="result" type="(ss)"/>
    </method>

    <!-- The recorded build-only dependencies that are still installed with reason "dependency", are not in the
         toolchain, and are required by no installed package. -->
    <method name="GetCleanup">
      <arg direction="in" name="build_id" type="s"/>
      <arg direction="out" name="packages" type="as"/>
    </method>

    <!-- Forgets the recorded build-only dependencies of the build. -->
    <method name="DismissCleanup">
      <arg direction="in" name="build_id" type="s"/>
    </method>

    <!-- Emitted once for every state change, to all clients. -->
    <signal name="StateChanged">
      <arg name="build_id" type="s"/>
      <arg name="state" type="s"/>
      <arg name="reason" type="s"/>
      <arg name="reason_text" type="s"/>
    </signal>

    <!-- Sent only to the unique names that called Attach for this build (a targeted signal). seq starts at 1 for
         each build. A client that sees a gap in seq calls Attach with its last seq. -->
    <signal name="LogLine">
      <arg name="build_id" type="s"/>
      <arg name="seq" type="t"/>
      <arg name="text" type="s"/>
    </signal>
  </interface>
</node>
```

Notes on the interface:

- **Delayed replies.** `Plan`, `GetReviewPlan`, `GetReviewFiles`, `GetReviewText` and `Start` use `setDelayedReply(true)` and answer from the completion callback (REQ-F-062). The other methods read the engine's published snapshot (section 7) and answer at once.
- **Log flow control (G-B10).** The service sends a `LogLine` per line, targeted to attached clients only, with a token bucket of 2 000 lines per second and a burst of 2 000. A line that the bucket does not admit is still stored and numbered. The client detects the gap and calls `Attach(after_seq)`. A closed GUI costs nothing because no client is attached. `QDBusServiceWatcher` removes a client that left.
- **Introspection source.** `BuildsAdaptor` carries `Q_CLASSINFO("D-Bus Introspection", ...)` with the interface element above, generated by CMake from the checked-in file (the pattern of `SourcesIntrospection.h.in`). The D-Bus test compares members and argument types of the live introspection with the file (the stricter helper of 4a).
- **Marshalling.** `holonight_packages_builds_protocol` (`builds_wire`) owns `BuildSummaryWire`, `DependencyWire`, `OutputWire`, `ReviewFileWire`, `ResultWire`, `LogLineWire`, `ArtifactFileWire` (with `QDBusUnixFileDescriptor`), the converters to the domain types, `qDBusRegisterMetaType` for each and its `QList`, and `kProtocolVersion = 1`. A decoder never throws; a wrong signature becomes `BadResponse` in the client.
- **Timeouts (REQ-NF-002).** `DBusBuildsClient::Timeouts{status_ms = 10'000, plan_ms = 120'000, review_ms = 30'000, start_ms = 120'000, cancel_ms = 60'000}`. The install call of plan (b) is the helper's `Execute` with `execute_ms = 3'600'000` (existing). A timeout is "unknown outcome", not failure (`BuildFlow` state `Unknown`).
- **Reason texts** are in `build_reasons.cpp` (section 8). The GUI shows `result.text`. A code that the GUI does not know still arrives with its text.

### 5.2 D-Bus: helper `PrepareLocalPlan`, option, codes, polkit (OQ-B6)

`apps/helper/dbus/org.holonight.PackageHelper1.xml` gets these hunks (A-107: the file only gains lines):

```xml
    <!-- 3: version 2 plus the ExecutionFacts signal. -->
    <!-- 4: version 3 plus PrepareLocalPlan, the option "install_reason" of PreparePlan, and the codes
         PackageFileInvalid, IdentityMismatch and DigestMismatch. -->
```

```xml
    <!-- action: "install" or "remove". names: package names. options: the only key that is recognised is
         "install_reason" (type s), value "dependency", and only for "install". Any other key or value is refused
         with InvalidArgument. ... (the rest of the existing text) -->
```

```xml
    <!-- Installs locally built package files. build_id: 32 lowercase hex characters, used for correlation and the
         journal only; the helper does not treat it as proof of anything. files: one entry for each package file:
         (pkgname, pkgbase, version, arch, sha256, descriptor). version is the full version (epoch:pkgver-pkgrel).
         The descriptor is a read-only regular file that the helper copies at once into its own staging area;
         it never opens a path of the caller. selected: the pkgnames to install; it must equal the set of the
         files' pkgnames. options: must be empty. The reply is delayed (the helper copies the files and reads them);
         clients must use a call timeout of at least 120 seconds. The preview is built from the staged copies.
         The plan is authorised by org.holonight.packages.install-local, which asks for administrator
         authentication every time. Execute and Cancel work as for PreparePlan. -->
    <method name="PrepareLocalPlan">
      <arg direction="in" name="build_id" type="s"/>
      <arg direction="in" name="files" type="a(sssssh)"/>
      <arg direction="in" name="selected" type="as"/>
      <arg direction="in" name="options" type="a{sv}"/>
      <arg direction="out" name="status" type="(sasa(ssas))"/>
      <arg direction="out" name="plan_id" type="s"/>
      <arg direction="out" name="preview" type="(sa(sssss)a(sssss)a(sssss)a(sb)x)"/>
    </method>
```

The check script `scripts/check-helper-artifacts.py` changes: rule A-001 now expects the methods `PreparePlan`, `PrepareUpgrade`, `PrepareLocalPlan`, `Execute`, `Cancel`; the argument-name rule (H-007) holds because the names are `build_id`, `files`, `selected`, `options`. Rule A-005 expects the new action with the defaults below. Rule A-006 expects `AuthorizationActions::install_local`.

**Option.** `PreparePlan(..., options)` accepts `{"install_reason": "dependency"}`. `validateRequest` receives `(key, string value)` pairs (changed signature, F-1). The key is allowed only for `install`; a value other than `dependency`, a non-string variant, or any other key is `InvalidArgument` naming the sanitized key (REQ-C-002, the unknown-key test). The engine maps the reason to `ALPM_TRANS_FLAG_ALLDEPS` in `alpm_trans_init`, which marks every package of the transaction as installed as a dependency. Plan (a) contains only dependencies, so every package of it gets the reason `dependency`. A plan without the option keeps today's behaviour (REQ-F-047).

**Codes.** Three codes are appended (`kTransactionErrorCodeCount` 29 -> 32; the existing ordinals stay):

| Code | When |
|---|---|
| `PackageFileInvalid` | a descriptor is not a regular file, is larger than the cap, is unreadable, or `alpm_pkg_load` cannot read the staged copy; the count, name syntax or build id is wrong in a way that is not an `InvalidArgument` |
| `IdentityMismatch` | the staged `.PKGINFO` differs from the expected `pkgname`, `pkgbase`, version or `arch`, or the staged file's SHA-256 differs from the one in the request |
| `DigestMismatch` | at `Execute` a staged copy is missing or its SHA-256 differs from the one bound at preparation |

Unsatisfied dependencies of a local plan map to the existing `PackageNotFound` naming the dependencies; file conflicts, disk space and signature codes map as for an install. No code carries text.

**Staged preview.** `preview.targets` holds one `(name, "install"|"upgrade", old_version, new_version, "local")` entry for each staged package, with versions from the staged `.PKGINFO`. The repository token `local` is a fixed token; the GUI maps it to its own text. `dependencies` and `orphans` are empty for plan (b) (all dependencies are installed by plan (a); an unsatisfied one is a refusal).

**Polkit.** One new action in `apps/helper/data/org.holonight.packages.policy` (REQ-F-055):

```xml
  <!-- Installing a package file that the user built from a recipe: every call asks again (auth_admin, never cached).
       The file is not signed by a repository, so a cached authorization is not offered. -->
  <action id="org.holonight.packages.install-local">
    <description>Install locally built packages</description>
    <message>Authentication is required to install packages that were built on this computer: $(packages)</message>
    <defaults>
      <allow_any>auth_admin</allow_any>
      <allow_inactive>auth_admin</allow_inactive>
      <allow_active>auth_admin</allow_active>
    </defaults>
  </action>
```

**Protocol versions (OQ-B6).** The helper `kProtocolVersion` becomes 4. The `Builds` interface `ProtocolVersion` is 1. The GUI reads the helper version with `queryProtocolVersion(NoAutoStart)` (existing) and treats a value below 4 as "older helper" (section 5.7, D-10).

### 5.3 Git invocation (OQ-B8)

Every git call is built by `git_commands.cpp` and run by `GitRunner` through the `ProcessRunner` port. The environment is cleared and set to exactly:

```
PATH=/usr/bin   HOME=<work>/gitenv (empty directory)   LC_ALL=C   GIT_TERMINAL_PROMPT=0   GIT_OPTIONAL_LOCKS=0
GIT_CONFIG_GLOBAL=/dev/null   GIT_CONFIG_SYSTEM=/dev/null   GIT_CONFIG_NOSYSTEM=1   GIT_ASKPASS=/bin/false
```

The common arguments, before the sub-command, are:

```
git --no-pager --literal-pathspecs --no-replace-objects
    -c core.hooksPath=/dev/null  -c core.fsmonitor=false  -c core.untrackedCache=false
    -c credential.helper=  -c protocol.allow=never  -c protocol.https.allow=always
    -c http.lowSpeedLimit=17  -c http.lowSpeedTime=60
    -c transfer.fsckObjects=true  -c fetch.fsckObjects=true
    -c diff.external=  -c advice.detachedHead=false  -c submodule.recurse=false
```

- `protocol.allow=never` with only `https` allowed means `file`, `ssh`, `git`, `http` and `ext` are refused. For tests the builder adds `-c protocol.file.allow=always` when the base URL is `file://`, and `-c protocol.http.allow=always` for a loopback `http://127.0.0.1` base, and for no other case (the 4a override rule).
- `http.lowSpeedLimit=17` with `http.lowSpeedTime=60` is the SPEC's "less than 1 kB in 60 s" (17 bytes per second for 60 s). `GitRunner` also arms a 300 s timer and kills the process (SIGTERM, SIGKILL after 5 s) when it fires (REQ-NF-007). The options exist since git 2.32 (`GIT_CONFIG_GLOBAL`); the host has 2.56.1.
- **Clone.** `git clone --no-checkout --no-tags --single-branch --no-recurse-submodules --origin origin -- <url> <work>/repo`. `<url>` is `<base>/<pkgbase>.git`, where `<base>` is `https://aur.archlinux.org/` or the validated Phase 4a override passed in from `main.cpp`; `pkgbase` comes from the AUR info record and has passed the name rule. A full history is cloned, not a shallow one (OQ-B8, D-6): the baseline commit of an update must be present, AUR repositories are small, and a fresh clone for each build makes a separate `fetch` step unnecessary (REQ-F-053).
- **Pin.** `git -C <repo> rev-parse --verify --end-of-options HEAD^{commit}`; the answer must match the commit pattern (REQ-F-002).
- **Baseline.** `git -C <repo> cat-file -e <baseline>^{commit}`; on failure the review kind is `full_baseline_missing` (a force-pushed repository, R-B5).
- **Listing.** `git -C <repo> ls-tree -r -z --long <commit>` gives mode, type, object id, size and path. The service reads blobs by object id: `git -C <repo> cat-file blob <oid>` (never by path). Binary: a NUL in the first 8 000 bytes, or invalid UTF-8; its SHA-256 is computed by the service while streaming (cap 64 MiB; above it the entry is `other` with the size and no hash).
- **Diff.** `git -C <repo> diff --raw -z --no-renames --no-ext-diff --no-textconv <baseline> <commit>` lists changed paths; one file: `git -C <repo> diff --no-ext-diff --no-textconv --no-color --no-renames -U3 <baseline> <commit> -- <path>`.
- **Export.** After approval and before the unit: `git --git-dir=<repo>/.git --work-tree=<box>/src checkout --force --quiet <commit> -- .` and then a check: `git --git-dir=<repo>/.git --work-tree=<box>/src status --porcelain=v1 -z --untracked-files=all --ignored=no` must print nothing and `rev-parse HEAD` must equal the approved commit (REQ-F-018). The work tree `box/src` has no `.git`, and the clone lives outside the bound directory, so a PKGBUILD cannot write a hook or a config into a repository that the service later runs `git` on (G-B11).

**Where the clone runs (decision, D-5).** The clone and every read run as a child `git` of `holonight-packaged`, not inside a sandbox unit. Reasons: with hooks off, the global and system configuration off, `GIT_ALLOW_PROTOCOL`-style restriction, no filters or external diff drivers, and no checkout of the clone, git executes no code from the repository. The only exposed surface is git's own object and pack parser (`fsckObjects` is on) and its HTTP client. A sandbox for it would need the user namespace probe before the review and a second unit lifecycle. The probe already runs at `Plan` start (section 5.4), so a host without namespaces is refused before the user reviews anything. Running the clone in a unit stays an open hardening step if the risk assessment changes (alternatives, section 11.2).

### 5.4 Sandbox command line (OQ-B4)

`buildUnitCommand(box, id, pkgbase, limits)` returns this argument list for `systemd-run` (one argument per list entry; values are never joined into a shell string):

```
systemd-run --user --pipe --wait --collect --quiet
  --unit=holonight-build-<id>
  --description=HoloNight AUR build <pkgbase>
  --working-directory=<box>/src
  --property=ProtectHome=tmpfs
  --property=BindPaths=<box>
  --property=ProtectSystem=strict
  --property=ReadWritePaths=<box>
  --property=PrivateTmp=yes
  --property=PrivateDevices=yes
  --property=PrivatePIDs=yes
  --property=NoNewPrivileges=yes
  --property=MemoryMax=8G
  --property=CPUQuota=<max(100, 75 * cpu_count)>%
  --property=TasksMax=4096
  --property=RuntimeMaxSec=7260
  --property=TimeoutStopSec=30
  --property=Nice=10
  -- /usr/bin/env -i
       PATH=/usr/local/sbin:/usr/local/bin:/usr/bin  LANG=C.UTF-8  LC_ALL=C.UTF-8  TMPDIR=/tmp
       HOME=<box>/home  XDG_CACHE_HOME=<box>/home/.cache  XDG_CONFIG_HOME=<box>/home/.config  XDG_DATA_HOME=<box>/home/.local/share
       BUILDDIR=<box>/build  SRCDEST=<box>/srcdest  PKGDEST=<box>/pkgdest  SRCPKGDEST=<box>/srcpkgdest  LOGDEST=<box>/logdest
       GNUPGHOME=<box>/gnupg  FAKEROOTDONTTRYCHOWN=1
       /usr/bin/makepkg --config <box>/makepkg.conf --nocolor --noprogressbar
```

**Default values (OQ-B4).**

| Property | Default | Reason |
|---|---|---|
| `MemoryMax` | 8G | Large C++ builds need several GiB; 8 GiB leaves a desktop usable. Not scaled with RAM, so the value is the same in every test and every report. |
| `CPUQuota` | `max(100, 75 x CPU count)` percent (900% on 12 CPUs) | A build can use most cores and leaves one quarter for the session. |
| `TasksMax` | 4096 | A `make -j64` with compilers and shell wrappers fits; a fork bomb is stopped. |
| `RuntimeMaxSec` | 7260 | The service's own timer fires at 7200 s (2 h) and reports "timed out"; the property is the backstop 60 s later. |
| `TimeoutStopSec` | 30 | After 30 s a stopping unit is killed with SIGKILL. |
| `Nice` | 10 | Lower priority than the session. |
| free space | 2 GiB | REQ-F-032. |

These are the starting values. They change only with a recorded reason after the VM gate (REQ-C-013) has run the canary test and a real build.

`FAKEROOTDONTTRYCHOWN=1` makes fakeroot record archive ownership in its metadata without attempting real ownership
changes inside the unit. Recipes that extract vendor archives during `package()` can preserve their numeric owners
in the output package while the staged files on disk remain owned by the build user.

**What the properties give and do not give.**

- `ProtectHome=tmpfs` plus `BindPaths=<box>` shows the unit an empty tmpfs over `/home`, `/root` and `/run/user`, with only `<box>` visible. The user manager has no root, so it builds a user namespace and a mount namespace for the unit. This works only where unprivileged user namespaces are allowed (kernel setting `user.max_user_namespaces` above zero, no distribution block). The probe checks the result (below). It is not assumed.
- `ProtectSystem=strict` makes the rest of the file system read-only; `ReadWritePaths=<box>` keeps the box writable. `/var/lib/pacman` stays readable, which `makepkg`'s own `pacman -T` and `pacman -Q` queries need (G-B1).
- `PrivateTmp=yes` hides the host `/tmp` and `/var/tmp`. `PrivateDevices=yes` removes real devices. `NoNewPrivileges=yes` blocks setuid escalation, so `sudo` cannot work even if a script calls it.
- Network is not restricted (REQ-F-026). The unit can reach the network and any service that listens on a network address or on an abstract socket; the sandbox does not protect against that. Unix sockets in `/run/user` and the session bus are not visible.
- `PrivatePIDs=yes` gives the unit its own PID namespace and `/proc` (systemd 257 or later). Probed on this host (2026-12-06): without it the unit saw 446 processes of the session and could signal them; with it, 4. `/proc/<pid>/root` of outside processes was already unreadable because of the unit's user namespace, but the PID namespace also removes signals and process listing (R-4).
- `PrivateUsers=yes` is not set: it adds no isolation for a single-user manager (the probe shows `uid_map` of one entry in either case) and it makes file owners appear as `nobody`.
- `env -i` is the environment allow-list. Without it the unit would inherit the user manager's environment (`SSH_AUTH_SOCK`, tokens that an user put into `systemctl --user import-environment`). With it the unit sees only the variables above. `makepkg.conf` of the user and `~/.makepkg.conf` are not visible anyway (`ProtectHome`), and `box/makepkg.conf` is:

```
source /etc/makepkg.conf
BUILDDIR='<box>/build'
SRCDEST='<box>/srcdest'
PKGDEST='<box>/pkgdest'
SRCPKGDEST='<box>/srcpkgdest'
LOGDEST='<box>/logdest'
```

The file is written by the service (0600) before the unit starts. These assignments run after `/etc/makepkg.conf`, so they win over any value there and over the environment (REQ-F-028). `GNUPGHOME` is set in the environment and in the unit only.

**Probe (REQ-F-029).** `SandboxProbe::run()` starts a unit named `holonight-probe-<8 hex>` with the same property function and `BindPaths=<probe box>`, running a fixed script that takes no caller input:

```
/usr/bin/env -i PATH=/usr/bin CANARY=<real home>/.cache/holonight-packages/probe-canary EXPECT_MEM=8589934592 EXPECT_PIDS=4096
  EXPECT_CPU=<quota*1000>\ 100000 BOX=<probe box> /bin/sh -c '<script>'
```

The service creates the canary file before the start. The script returns a distinct exit code for each failed check:

| Code | Check | Refusal code |
|---|---|---|
| 11 | `[ -e "$CANARY" ]` must fail (home hidden) | `sandbox_property_rejected` naming `ProtectHome` |
| 12 | `grep -q '^NoNewPrivs:[[:space:]]*1' /proc/self/status` | naming `NoNewPrivileges` |
| 13 | `: > "$BOX/probe-ok"` must succeed and a write below the real home directory must fail | naming `ProtectSystem` |
| 14 | `/tmp/holonight-probe-marker` is created; after the unit ended the service checks that the host `/tmp` does not hold it | naming `PrivateTmp` |
| 15 | cgroup file `memory.max` of the unit equals `EXPECT_MEM` | naming `MemoryMax` |
| 16 | `pids.max` equals `EXPECT_PIDS` | naming `TasksMax` |
| 17 | `cpu.max` equals `EXPECT_CPU` | naming `CPUQuota` |
| 19 | the process count in `/proc` is at most 16 | naming `PrivatePIDs` |
| 18 | the cgroup files are not readable | `sandbox_limits_unverifiable` |

The cgroup path is `/sys/fs/cgroup` plus the third field of `/proc/self/cgroup`. It is the unit's own cgroup, so reading it needs no right. The probe maps other results this way: `systemd-run` could not be started, or the user manager answered "Failed to connect to bus", gives `sandbox_unavailable`; stderr starting with `Unknown assignment: <Name>=` or a refused property gives `sandbox_property_rejected` naming `<Name>`; exit status 226 (systemd's `NAMESPACE` failure) gives `sandbox_namespaces_unavailable`. A probe that does not end within 20 s is killed and gives `sandbox_unavailable`. The result is cached for 10 minutes (injectable clock) and is re-run by `Plan` after that. It is also the only gate: a build never runs makepkg unless the probe passed and the unit then started (REQ-F-029). If the real start fails with one of the same signals, `Start` returns the refusal and the build stays `reviewing`.

**Stopping the unit.** `UserUnitManager::stop(unit)` calls `org.freedesktop.systemd1.Manager.StopUnit(unit + ".service", "replace")` on the session bus and waits for the job (at most 40 s), then `KillUnit(unit, "all", SIGKILL)` if the unit still exists. `exists(unit)` is `GetUnit`. The production class `DBusUserUnitManager` is in `apps/packaged`; tests use a fake that records each call. After a stop, the `systemd-run` client exits because of `--wait`; the runner kills it if it does not exit within 5 s.

**Output capture (decision, D-4).** The unit's stdout and stderr go through `systemd-run --pipe` to the service, which reads the merged stream from the client process. The journal is not used. Reasons: the service counts bytes and stops the unit at 50 MiB (REQ-F-034), which a journal reader cannot enforce, because journald applies its own rate limit and size limit and would drop lines silently; no `journalctl` process is needed; the stream ends when the unit ends. The cost is that a restart of the service loses the stream, which REQ-F-046 already treats as failure.

**Unit naming.** `holonight-build-<32 hex id>` for builds and `holonight-probe-<8 hex>` for probes. The name is derived only from a validated id. The build record stores it, so a restarted service can stop the right unit.

### 5.5 Service wiring in `holonight-packaged`

`BuildHost` (QObject on the main thread, the pattern of `AurService`) owns a `QThread` named `build` and a `BuildEngine` moved to it. `BuildsService` is the plain C++ request handler (the pattern of `SourcesService`): it validates arguments, answers refusals that need no engine work, and calls the engine through queued invocations. Its sinks are `std::function<void(...)>` so tests drive it without D-Bus. `BuildsAdaptor(QObject* parent, BuildsService*, ConnectionGetter)` maps the XML to it and sends the delayed replies, the `StateChanged` signal and the targeted `LogLine` signals.

```cpp
struct BuildEngineOptions {
  std::shared_ptr<ProcessRunner> processes;            // QtProcessRunner in production; the fake in tests
  std::shared_ptr<UserUnitManager> units;
  std::shared_ptr<BuildStore> store;                   // JsonBuildStore
  std::shared_ptr<ArtifactStore> artifacts;
  std::shared_ptr<DependencyOracle> oracle;            // AlpmDependencyOracle
  std::shared_ptr<InstallStateSource> installed;       // AlpmInstallStateSource
  std::shared_ptr<BuiltPackageReader> reader;          // AlpmBuiltPackageReader
  AurInfoPort* aur;                                    // AurService
  std::function<bool()> aur_enabled;                   // SourceSettings::aurEnabledProbe()
  std::string git_base;                                // "https://aur.archlinux.org/" or the Phase 4a override
  BuildLimits limits;                                  // injectable
  std::shared_ptr<holonight_packages_application::Clock> clock;
  std::shared_ptr<BuildJournal> journal;
  std::function<std::string()> new_id;                 // 32 hex from a CSPRNG; fixed in tests
  std::string host_arch;
};
```

`BuildEngine` (on the `build` thread) has these steps:

1. `plan(pkgname, intent)`: validate the name (REQ-F-004, no record yet); `aur_enabled()` false gives `aur_disabled` and no request (REQ-F-005); one active build gives `busy`; run the probe (cached); check the toolchain (`planToolchain` non-empty gives `toolchain_missing`); check the artifact store size; ask `AurInfoPort` for the name (no record: `not_found`); compare the intent with the installed state (`install` of an installed foreign package gives `already_installed`; a name that a sync database holds gives `in_repository` naming the repository, REQ-F-014; `update` and `rebuild` need an installed foreign package, and `rebuild` a development name); refuse when a ready artifact of the same pkgbase waits; write the record in state `planning`; clone (a failed clone with "not found" text gives `not_found` and removes the directory, REQ-F-016); pin; export nothing yet; read `.SRCINFO` with `git cat-file blob <oid>` (missing or bad: `bad_srcinfo`); check `arch` (`arch_unsupported`); plan dependencies (one AUR batch for unsatisfied names; unsatisfied: `unsatisfied_dependencies` and the list, REQ-F-009); build the review listing and kind; check the clone size; write state `reviewing`.
2. `approve(id, commit)`: state must be `reviewing`, the commit must equal the pinned one; write the approval record (REQ-F-021); a second call is idempotent.
3. `start(id)`: state `reviewing`, approval record present (else `no_approval`, REQ-F-023); disk space (`disk_space`); artifact store (`artifact_store_full`); verify the missing official dependencies are installed now (plan (a) ran), else `dependencies_missing`; record the build-only set that became installed; export and verify the work tree (`worktree_mismatch`); write `makepkg.conf`; write state `building`; start the unit; arm the timer. A refusal before the unit starts leaves the state `reviewing`.
4. While the unit runs: `LineSplitter` -> file, buffer, signal; the byte counter stops the unit at 50 MiB (`log_too_large`); the timer stops it at the timeout (`timed_out`); exit non-zero is `build_failed`, except that a log line matching the no-space error of `makepkg` or the exit text of a failed source download maps to `disk_space` and `source_download_failed` (the mapping is a short list of fixed substrings in `build_reasons.cpp`, tested).
5. On exit 0: confirm the unit is gone (`UserUnitManager::exists`), move each regular file of `box/pkgdest` into `C/artifacts/<id>/` (rename on the same file system; refuse symlinks and special files; at most 16 files), hash, read `.PKGINFO` through `AlpmBuiltPackageReader`, run the output checks (section 4.4), write `artifact.json`, write state `ready`, remove the work directory.
6. `cancel(id)`: stop the unit if one exists, remove the work directory, write `cancelled`, then the GUI offers the cleanup.
7. `beginInstall`, `endInstall`, `discard`, `cleanup`: small store and artifact operations; `beginInstall` opens each selected file read-only with `O_RDONLY|O_CLOEXEC|O_NOFOLLOW`, checks `fstat` regular and size and SHA-256 against the record, and returns the descriptors.
8. Register the exported object and acquire the service name before calling `BuildHost::recover()`. Recovery uses the connected session bus and finishes before the event loop serves requests. A process that loses the name race exits without touching build records. For a `building` record, confirm that the recorded unit is inactive before persisting `failed` with `service_restarted` and removing the work directory. A failed lookup or stop preserves the record and work directory. For `planning` or `reviewing`, persist `cancelled` before removing work. Recover `installing` to `ready` with `install_outcome_unknown` and retain its artifact.

`wireBuilds(UpdateStatusService&, AurService*, const SourceSettings&, paths...)` in `BuildWiring.cpp` constructs the stores, the oracle (a read-only handle for the configured root, dbpath and pacman.conf), the reader, the engine options, the host, the service and the adaptor, and returns a handle that `main.cpp` keeps alive. Without a cache directory or without a state directory it registers the interface with every method answering `build_unavailable` (the AUR entry of `Sources` is already unavailable then). `AurService::lookupInfo(names, done)` is a thin new method that queues a `multiinfo` request on the `aur` thread through the existing `AurClient` and `RequestLimiter` (the 1 000 requests per 24 h budget is shared) and answers on the caller's loop.

`BuildJournal` writes one line per build request, refusal, state change and install with `qInfo().noquote()`, which the user service sends to the journal: `holonight-packaged: build <id> pkgbase=<p> state=<s> outcome=<ok|refused|failed> reason=<code>`. It takes no PKGBUILD text (a grep rule, REQ-F-064).

### 5.6 Helper internals

**Staging.** `StagingRoots` (new, `apps/helper`, a `ScratchRoots` implementation like `StateDirScratchRoots`) creates `/var/lib/holonight-package-helper/local-XXXXXX` with `mkdtemp`, owned by root, mode 0700 (the parent has mode 0711, so the libalpm download user cannot list or read it). It removes only entries named `local-*` directly in the state directory and never follows a symlink. It removes everything at helper start (`removeAll`) and at exit, and one root when its plan leaves the plan store (F-13).

**Stager.** `FdStager` implements `LocalPackageStager::stage(build, files)` on the `WorkRunner` thread. For each descriptor: `fstat` must show a regular file; the size must be at most 2 GiB; the total at most 4 GiB; at most 16 files; free space on the state directory must exceed the total plus 256 MiB (else `DiskSpace`). It copies with `pread` at explicit offsets into a new file `<root>/<n>.pkg` (mode 0600, `O_CREAT|O_EXCL|O_NOFOLLOW`), never using the shared file offset (F-14), computes SHA-256 while copying, and checks the copy size equals the `fstat` size read before and after (a growing source is `PackageFileInvalid`). The file name inside the staging root is a counter chosen by the helper; no caller string becomes part of a path. Descriptors are closed as soon as the copy ends. At most two local plans may be pending at once (`Busy` beyond that).

**Identity and digest.** After staging, `local_package.cpp` calls `alpm_pkg_load(handle, staged, 1, 0, &pkg)` with the signature level 0 (a constant of this file only; it never reads `.sig` files and ignores `LocalFileSigLevel`; REQ-F-056). It compares `alpm_pkg_get_name`, `alpm_pkg_get_base`, `alpm_pkg_get_version` and `alpm_pkg_get_arch` with the request, and the SHA-256 with the request. Any difference is `IdentityMismatch`; an unreadable archive is `PackageFileInvalid`. `selected` must equal the set of `pkgname`s of the files, else `InvalidArgument`. A swapped file (another valid package) fails the same check.

**Plan and execution.** `PlanService::prepareLocal` validates, takes the slot, runs `stager.stage` then `engine.resolve(request)` on the runner, and stores the plan with `StoredPlan::local` (staging root, per-file staged path, digest, size, identity, build id). `resolve` opens an `AlpmSession` with `PlanAction::InstallLocal` (no sync databases), loads the staged packages, opens a transaction, adds them with `alpm_add_pkg`, prepares (without commit) and builds the preview. `execute` re-checks the staged files (missing or a different SHA-256 gives `DigestMismatch` and installs nothing), loads them again, re-resolves, compares with `samePlan`, then runs the same commit path as an install (hooks, progress, execution facts, history tag). The tag verb stays `install`, so the History parser needs no change. Execute asks polkit for `org.holonight.packages.install-local`, with the package names in the details. The build id is written to the journal only: `local plan <plan-id> build=<id> packages=<name>@<version>,... outcome=<code>`; no file content and no path (REQ-NF-005).

**Not changed.** Remote install and remove paths, the system upgrade, `Progress` phases (the local plan uses `Verifying`, `Hooks`, `Installing`, `Done`), `ExecutionFacts`, the 5-minute lifetime, one plan per owner connection, `Busy` semantics, the `DownloadUser` handling, the unit file (`StateDirectory` already exists), the bus policy and the activation file. `scripts/check-helper-artifacts.py` is extended, not relaxed.

### 5.7 GUI components (`apps/packages/app`)

| Class | Responsibility |
|---|---|
| `BuildPipelinePort` (domain, `build_pipeline.h`) | `checkToolchain`, `plan`, `reviewFiles`, `reviewText`, `approve`, `start`, `cancel`, `attach`, `detach`, `list`, `artifacts`, `beginInstall`, `endInstall`, `discard`, `cleanup`, `dismissCleanup`; each call takes a callback that runs once, on the caller's thread, never inside the call. Signals `stateChanged`, `logLine`, `availabilityChanged`. |
| `DBusBuildsClient : BuildPipelinePort` | The only code in the GUI that calls `org.holonight.Packages1.Builds`. Asynchronous calls only (REQ-NF-001) with the timeouts of section 5.1, a `DBusOwnerTracker`, a `QDBusServiceWatcher`, `autoStart` false except for the first `CheckToolchain` of a user action (the service is D-Bus activated). It reads `ProtocolVersion` with `GetAll`; any other value or a missing interface means "builds unavailable" (no error text). On an owner change it clears its state, calls `list`, and attaches again. |
| `BuildFlow` (application, Qt-free) | The state machine of one build from the GUI side (below). Every method and callback runs on the GUI thread. |
| `BuildsController` (QML) | Texts, properties and invokables over `BuildFlow`; owns `ReviewFileModel`, `BuildLogModel`, `BuildOutputModel`. Also holds `localInstallAvailable` (helper protocol >= 4). |
| `ReviewFileModel` | List model of review entries (path, kind, change, size, hash, detail). The text of the selected entry is a property loaded on demand; it is shown as plain text (REQ-F-061). |
| `BuildLogModel` | A bounded list model of at most 5 000 lines and 1 MiB that mirrors the service buffer; it applies `LogLine` by sequence number and refills a gap by `Attach(after_seq)`; it shows "N earlier lines are not shown" from `dropped`. |
| `BuildOutputModel` | Rows of the outputs with a selection flag, version, size and `installed`; the preselection is set by the service. |
| `DBusTransactionService` (changed) | `preparePlan` sends `PrepareLocalPlan` when `request.action == InstallLocal` and `PreparePlan` otherwise; for `reason == Dependency` it adds `{"install_reason": "dependency"}`; timeouts `prepare_local_ms = 120'000`. |
| `TransactionController` (changed) | New `requestPlan(const PlanRequest&, const PlanPresentation&)` (C++ only) for plan (a), the toolchain plan, plan (b) and the cleanup: it feeds `TransactionFlow::request` and reports the end through `planFinished(purpose, FlowState, failure)`; `PlanPresentation` holds title, the notice text (the trust notice for plan (b)) and the purpose tag. The existing dialogs and texts are reused. |

`BuildFlow` states: `Idle`, `CheckingToolchain`, `ToolchainOffer`, `Notice` (trust notice, before review), `Planning`, `Refused`, `Reviewing`, `Approved`, `InstallingDependencies` (plan (a) in the dialog), `Building`, `Ready`, `ConfirmingInstall` (the selection page), `Staging` (`PrepareLocalPlan` and the helper confirmation), `Installing`, `Installed`, `Failed`, `Cancelled`, `Cleanup`, `Unknown`. Transitions:

1. `begin(pkgname, intent)`: `CheckToolchain`; non-empty gives `ToolchainOffer` with the names (REQ-F-024); the user confirms the toolchain plan (explicit reason, names from the service, never through plan (a)); on success the flow checks again; the user may dismiss, which ends the flow.
2. `Notice`: the trust notice from the `AurSource` descriptor (`ListSources`), then "Continue" calls `Plan` (REQ-F-022). The text is never in QML.
3. `Reviewing`: on reattach, fetch `GetReviewPlan` before `GetReviewFiles`. Request text on demand, apply only the current selection’s reply, and disable approval during a read or after an error until the user retries or selects another entry; "Approve this commit" calls `Approve(id, commit)`; closing the review calls `Cancel` and writes no approval (REQ-F-021).
4. `Approved`: `missing_official` non-empty: plan (a) through `requestPlan(Install, names, reason Dependency)` (helper protocol below 4: the same plan without the option, with a notice, D-10); it runs only after `Approve` returned (REQ-F-011). Then `Start`.
5. `Building`: attach, log view, Cancel. State `ready` arrives by `StateChanged`.
6. `Ready` and `ConfirmingInstall`: `GetArtifacts`, the selection (preselected by the service; installed siblings pre-checked for an update, REQ-F-042), the trust notice, "Install…" and "Discard". "Install…" is disabled with the text "Update the package helper to install built packages" when the helper version is below 4 (REQ-F-067). Cancelling here makes no helper call (REQ-F-054).
7. `Staging`: `BeginInstall(selected)` binds the handoff to its D-Bus caller and gives that caller the descriptors and identities; `requestPlan(InstallLocal, ...)` sends `PrepareLocalPlan`; the helper's confirmation page shows the staged versions and the notice; "Confirm" runs `Execute` (polkit); `EndInstall(outcome)`.
8. After `Installed`, `Failed` or `Cancelled`: `GetCleanup`; a non-empty answer offers a remove plan through `requestPlan(Remove, names)` (its own confirmation and polkit prompt, REQ-F-044); `DismissCleanup` ends the offer.
9. Outcomes of plan (b): `NotAuthorized` shows "not authorized", `EndInstall("not_authorized")`, state `Ready` (REQ-F-057). `Busy` shows the existing helper text, `EndInstall("busy")`, no automatic retry (REQ-F-058). A helper timeout, lost handoff caller, or daemon restart during the handoff retains the artifact with an unknown outcome. The GUI shows that result and enables an explicit retry after the helper reports idle or the bus confirms that it has no owner (REQ-NF-002).
10. Reattach: at startup and after an owner change `list` runs; a build that is `planning`, `reviewing`, `building`, `ready` or `installing` is shown by the indicator; `Attach(0)` fills the log (REQ-F-038).

### 5.8 QML (`qml/builds`, `import QtQuick.Controls as Controls`, qualified)

New files: `BuildDialog.qml` (the container, one dialog like `TransactionDialog.qml`), `BuildToolchainPage.qml`, `BuildNoticePage.qml`, `BuildPlanningPage.qml` (busy state and the refusal with its text and the dependency list), `BuildReviewPage.qml` with `ReviewFileList.qml` and `ReviewTextView.qml`, `BuildProgressPage.qml` with `BuildLogView.qml`, `BuildReadyPage.qml` with `BuildOutputRow.qml`, `BuildCleanupPage.qml`, `BuildResultPage.qml`, and `BuildIndicator.qml` (a small button in `WorkspaceWindow.qml`, shown while a build is active or waiting, `Loader`-guarded like the 4a parts).

- Every string that comes from AUR data (names, file text, diff, log lines, reasons) renders through `HnLabel { rawText: ... }` or a read-only text with `textFormat: Text.PlainText`; no `Text.RichText`, `Text.StyledText` or `TextEdit.RichText` appears (S-007 is extended to `qml/builds`; REQ-F-061). Links inside text are never activated.
- The review view lists files in the service order; a binary entry shows its size and SHA-256 and no content; a diff review marks changed files and shows the diff first; "Show full file" loads the full text.
- The log view is a bounded `ListView` that keeps the scroll position unless the user is at the end; the dialog scrolls vertically and independently of the page (the AGENTS scroll rules).
- Buttons: Install (Explore AUR details, `ExploreRemoteDetails.qml`, when the descriptor's `canInstall` is true and builds are available); Update (Installed page `ForeignStatusSection.qml` for an `AurUpdate` package, and each item of `ExternalUpdateGroups.qml`; one package at a time, the others disabled while a build is active); Rebuild (`ForeignStatusSection.qml` for a `Development` package only). Each calls `buildsController.begin(name, intent)`. The remote and updates QML never reference `transactionController` (S-006 stays for that word).
- State texts live in `BuildsController` (C++), like `TransactionMessages`, except the texts that the service produces (reasons, notices).
- Old helper: the Install control of the ready page is disabled and the text of REQ-F-067 is shown.

## 6. Data flow

### 6.1 New install (plan, review, approve, plan (a), build, artifact, plan (b), cleanup)

```
 GUI (BuildFlow)                holonight-packaged (BuildEngine)               git / systemd-run / unit        helper (root)
 begin(tool, install)
   CheckToolchain ------------> localdb: git + base-devel members
   <-- missing [] (else toolchain plan via TransactionController -> helper, explicit reason)
   show trust notice (from ListSources) -> Continue
   Plan(tool, install) -------> validate, AUR enabled?, one build?, probe -------> systemd-run probe unit (exit 0)
                                 AurInfoPort.lookup(tool) -> pkgbase
                                 record: planning (written)
                                 clone ---------------------------------------> git clone (hooks off, https)
                                 pin HEAD ------------------------------------> rev-parse
                                 .SRCINFO via cat-file; classify deps (oracle); AUR batch for unsatisfied
                                 listing via ls-tree; record: reviewing (written)
   <-- ok, summary, deps, outputs, missing_official, review_kind full
   GetReviewFiles / GetReviewText ---------------------------------------------> ls-tree, cat-file (by oid)
   Approve(id, commit) -------> approvals/tool/<commit>.json written
   plan (a): requestPlan(Install, missing_official, reason dependency)
        -----------------------------------------------------------------------------------> PreparePlan(options install_reason)
        <---------------------------------------------------------------------------------- preview; user confirms; Execute; polkit; done
   Start(id) -----------------> deps installed? build_only recorded; export + verify work tree
                                 free space, artifact store; record: building (written)
                                 write box/makepkg.conf; start unit ----------> systemd-run --user --pipe ... makepkg
   <-- ok (unit started)         read pipe: lines -> log file, buffer, LogLine (targeted)
   Attach(id, 0) -------------> snapshot + registration
                                 unit exits 0; unit gone; move files to artifacts/<id>/; hash;
                                 .PKGINFO checks; artifact.json; record: ready (written); work dir removed
   StateChanged(ready) <------
   GetArtifacts; user selects; notice; "Install..."
   BeginInstall(id, [tool]) --> record: installing; open fds (O_RDONLY|O_NOFOLLOW), verify hash
   plan (b): PrepareLocalPlan(build_id, files(h), selected, {}) ------------------------> copy via pread to local-XXXXXX, hash, alpm_pkg_load,
                                                                                          identity check; plan bound to digests; preview from staged copy
   user confirms; Execute(plan_id) --------------------------------------------------> polkit install-local (auth_admin); re-hash; commit
   <-- Succeeded
   EndInstall(id, installed) -> record: installed
   GetCleanup(id) -> [cmake]; remove plan via requestPlan(Remove, [cmake]) -> its own confirmation and polkit; DismissCleanup
```

### 6.2 Update and VCS rebuild

Same as 6.1 with these differences. `intent` is `update` or `rebuild`. The service finds the newest approval of the pkgbase and sets `baseline`. If `cat-file -e <baseline>` succeeds, `review_kind` is `diff` and `GetReviewFiles` marks changed files; otherwise `full_baseline_missing` (a force-pushed repository) and the GUI says that the old commit is not available. A rebuild always starts a fresh clone, so the latest commit is the pinned one (REQ-F-053), and the output check accepts a different `pkgver` (REQ-F-040). `selected` for an update holds the installed siblings of the pkgbase (`InstallStateSource::installedOfBase`) in addition to the requested name. Plan (b) installs them in one transaction over the installed versions. The Update action is offered for one pkgbase at a time.

### 6.3 Cancel

```
 GUI Cancel(id) -> engine: confirm unit inactive [StopUnit, bounded wait, KillUnit if needed]
                   persist cancelled, terminate the systemd-run client and remove C/builds/<id>/
 StateChanged(cancelled) -> GUI: GetCleanup -> remove offer
```

A cancel in `planning` kills the git child and removes the work directory. A cancel in `reviewing` removes the clone; the approval record is not touched.

### 6.4 Service restart during a build

```
 holonight-packaged killed while "building"            restart: BuildHost::recover()
   unit keeps running or ends; pipe closed              record says building -> confirm inactive or stop
   (makepkg gets SIGPIPE on its next write)             write failed(service_restarted); remove work dir; journal
 GUI: owner changed -> list() -> shows failed + reason; GetCleanup -> offer
```

A `planning` or `reviewing` record is `cancelled` with the same reason; an `installing` record goes back to `ready`.

### 6.5 GUI reattach

```
 GUI starts                                  Builds owner appears (or service activated by the first call)
   list() ----------------------------->    summaries (running, ready, ended within retention)
   build state building: Attach(id, 0) ->   buffered lines (memory buffer) + registration for LogLine
   build ended: Attach(id, 0) ------------> tail of the kept log file (same 5 000 / 1 MiB bounds)
   LogLine(seq) ... apply by seq; gap -> Attach(id, last_seq)
```

### 6.6 Toolchain offer

```
 begin() -> CheckToolchain -> ["git", "gcc", ...]
   offer page: names (data from the service), explanation; Confirm
   requestPlan(Install, names, reason Explicit) -> helper PreparePlan -> confirmation -> Execute -> polkit install
   Succeeded -> CheckToolchain again -> [] -> continue with the notice
   Dismissed or failed -> flow ends; nothing else was started
```

## 7. Threading

| Thread | Work |
|---|---|
| `holonight-packaged` main | `BuildsAdaptor`, `BuildsService` (argument checks), the D-Bus replies, `StateChanged`, targeted `LogLine` sending (token bucket), `QDBusServiceWatcher`, `DBusUserUnitManager` calls. Never blocked by git, hashing or parsing (REQ-F-062). |
| `build` (`QThread`, owned by `BuildHost`) | `BuildEngine`: `QProcess` children (`git`, `systemd-run`), `LineSplitter`, file writes, store and artifact operations, the timers. Hashing and moving large files run in 4 MiB steps posted back to the loop, so a 5 GiB artifact never blocks a cancel. |
| `aur` | unchanged; `AurService::lookupInfo` runs here. |
| GUI main | `BuildFlow`, `BuildsController`, the models, `DBusBuildsClient` (asynchronous calls). |
| helper | `PlanService` on the service thread; `FdStager` and the engine's resolve and execute on the `WorkRunner` thread, as today. |

The engine publishes immutable snapshots (summaries, the log buffer copy, the outputs) under a mutex that the main thread locks only to copy, so `ListBuilds`, `Attach` and `GetArtifacts` answer at once even while the engine is busy. Shutdown: `~BuildHost` asks the engine to stop the running unit (a unit survives only if the stop fails; recovery handles it at the next start), deletes the engine on its thread, quits and joins.

## 8. Texts and failure vocabulary

The reason codes are the wire values of `result.code` and `summary.reason`. The texts are produced in `build_reasons.cpp` only and sent with the code. `%n` is a package or property name filled by the service.

| Code | Text (service) |
|---|---|
| `aur_disabled` | AUR is disabled |
| `build_unavailable` | Building is not available: the build service needs a cache and a state directory |
| `invalid_name` | "%n" is not a valid package name |
| `not_found` | Not found in the AUR, or removed |
| `in_repository` | "%n" is in an official repository (%r), so it is not an AUR package |
| `already_installed` | "%n" is already installed. Use Update. |
| `not_foreign` | "%n" is not an installed AUR package |
| `toolchain_missing` | Building AUR packages needs: %list |
| `bad_srcinfo` | Missing or invalid .SRCINFO |
| `arch_unsupported` | Architecture not supported by this package |
| `unsatisfied_dependencies` | These dependencies are not in the official repositories and are not installed: %list |
| `review_too_large` | The recipe is too large to review (more than 1 000 files or 256 MiB) |
| `busy` | Another build is running |
| `artifact_waiting` | A built package is waiting to be installed or discarded |
| `artifact_store_full` | Artifact store is full |
| `disk_space` | Not enough disk space for the build |
| `sandbox_unavailable` | The build sandbox is not available: %detail |
| `sandbox_property_rejected` | The build sandbox cannot be applied: %n was rejected |
| `sandbox_namespaces_unavailable` | The build sandbox cannot be applied: user namespaces are not available |
| `sandbox_limits_unverifiable` | The build sandbox cannot be applied: the resource limits cannot be verified |
| `no_approval` | The commit has not been approved |
| `commit_mismatch` | The commit differs from the one that was reviewed |
| `worktree_mismatch` | The work tree does not match the approved commit |
| `dependencies_missing` | Dependencies are still missing: %list |
| `clone_failed` | Cloning the repository failed |
| `source_download_failed` | The source download failed |
| `build_failed` | The build failed |
| `timed_out` | Timed out |
| `log_too_large` | Build log too large |
| `package_invalid` | The built package does not match the reviewed recipe |
| `service_restarted` | Service restarted during the build |
| `discarded`, `expired` | The built package was discarded / expired after 7 days |
| `wrong_state`, `unknown_build`, `not_text` | Not allowed in this state / Unknown build / This file is not text |

GUI-owned texts (not reasons): "not authorized", "Update the package helper to install built packages" (REQ-F-067), the helper's existing `Busy` text, the state names of the build states, "N earlier lines are not shown", and the button labels.

**Descriptor texts (changed in `aur_source.cpp`, D-21).** `trust_notice`: "AUR packages are user-written build recipes. They are not reviewed by Arch Linux. Install scripts (.install files) and package files run or install as root when the package is installed. The build sandbox does not protect the install step. Read the recipe before you approve it." `updates_note`: "Not part of Update system…. Update one package at a time from this list." `install_note`: "Building from the AUR is not available right now." `can_install`: true while AUR support is enabled. The Phase 4a tests that compare the old texts are updated in the same task.

## 9. Security and robustness

- **No AUR helper, no escalation.** The only programs that `holonight-packaged` spawns are `git` and `systemd-run`; `makepkg` runs inside the unit. Rule B-003 greps for `yay`, `paru`, `sudo`, `pkexec` as program names.
- **Names to paths.** Only validated ids, pkgbases and commits form paths. File names inside the artifact store come from the service. The helper builds staging names from a counter.
- **Review gate.** `start` needs an approval record for the pinned commit. No setting, variable or option skips it (rule B-008). The export writes exactly that commit, and the work tree check runs before the unit.
- **Untrusted text.** Review text, diffs, file names, log lines and reasons are sanitized (valid UTF-8, no control characters except tab and newline in review text) and shown as plain text.
- **Untrusted output.** Files from `box/pkgdest` are taken only after the unit is gone, as regular files, by `rename` into a directory that the sandbox never saw, then hashed and read by libalpm. A `.sig` or any other file is ignored.
- **Helper trust boundary.** The helper does not trust the build id or the client's digest alone: it copies the bytes, hashes the copy, reads the copy's metadata, binds the plan to the copy, and re-hashes before commit. Its authority is the user's confirmation and polkit `auth_admin` for each call. The unsigned file is installed with libalpm's checks for file conflicts, dependencies, hooks and scriptlets as for any package; the scriptlets run as root (R-B1).
- **fd attacks.** The helper uses `fstat` on the descriptor it received, not a path; refuses non-regular files; copies with `pread`; caps size, count and free space; a descriptor to a pipe, socket, device or directory is `PackageFileInvalid`.
- **Network.** `holonight-packaged` uses git over https and the AUR RPC through the 4a client. The helper has no network code (rule S-008 plus B-006). The sandbox unit may use the network.
- **Plan lifetime.** The staged copies live until the plan is consumed, expires (5 minutes), the owner disconnects, or the helper exits. A retry stages again from the descriptors that the GUI still holds.
- **Known limits (R-1 to R-6 below).** The sandbox does not isolate the network, and the user manager's own environment is replaced by an allow-list, not by namespaces.

## 10. Test plan

### 10.1 Support code and executables

New support: `tests/support/fake_process_runner.h` (scripted `git`, `systemd-run` and `makepkg` behaviour: argv recording, scripted output lines, exit codes, stall, 51 MiB output, a per-program log of started processes), `tests/support/fake_user_unit_manager.h` (records `stop` and `exists`), `tests/support/git_fixture.h` (builds `file://` fixture AUR repositories with the real `git`, one or two commits, binary files, `.SRCINFO` variants), `tests/support/fake_dependency_oracle.h`, `tests/support/fake_install_state.h`, `tests/support/fake_built_package_reader.h`, `tests/support/fake_aur_info.h`, `tests/support/fake_builds_client.h` (a `BuildPipelinePort` with scripted results, used by the GUI and the runtime tests), `tests/support/fake_local_stager.h`, `tests/support/pkg_fixture.h` (builds a minimal `.pkg.tar.zst` with a `.PKGINFO` by using the fixture-root tools of `repo_builder`), and the existing `FakeClock` (`tests/application/fake_clock.h`), `FakeAuthorizer`, `FakeTransactionEngine`, `FixtureRoot`, `private_bus.h`, `packaged_sources_rig.h`. A `tests/fixtures/builds/` directory holds `.SRCINFO` samples. No test reaches `aur.archlinux.org` or any other host (REQ-C-007).

| Executable | Change | Contents |
|---|---|---|
| `test_holonight_packages_checks` | changed | `tests/build/srcinfo_test.cpp`, `dependency_planning_test.cpp`, `toolchain_test.cpp`, `review_listing_test.cpp`, `git_commands_test.cpp`, `sandbox_command_test.cpp`, `build_state_machine_test.cpp`, `log_buffer_test.cpp`, `build_reasons_test.cpp`, `tests/persistence/json_build_store_test.cpp`, `artifact_store_test.cpp`, `tests/application/build_flow_test.cpp`. Stays libalpm-free and QtDBus-free. |
| `test_holonight_packages_builds` | new (`tests/builds/`) | `build_engine_plan_test.cpp`, `build_engine_build_test.cpp`, `build_engine_lifecycle_test.cpp` (timeout, disk, log size, cancel, restart recovery), `git_runner_test.cpp` (real `git` on `file://` fixtures), `sandbox_probe_test.cpp`, `qt_process_runner_test.cpp`, `real_unit_test.cpp` (real `systemd-run`, skipped when the user manager or namespaces are missing; `HOLONIGHT_REQUIRE_USERNS=1` fails instead). Links `build_runner`, `build_store`, `backends`, GTest, `Qt6::Test`. |
| `test_holonight_packages` | changed | `tests/backends/alpm_dependency_oracle_test.cpp`, `alpm_built_package_reader_test.cpp`, `alpm_install_state_source_test.cpp`; `tests/packaged/packaged_builds_dbus_test.cpp` (private bus), `builds_service_test.cpp`, `builds_wire_test.cpp`; `tests/apps/dbus_builds_client_test.cpp`, `builds_controller_test.cpp`, `review_file_model_test.cpp`, `build_log_model_test.cpp`, `build_output_model_test.cpp`; additions to `external_updates_model_test.cpp`, `explore_sources_controller_test.cpp`, `aur_source_test.cpp`. |
| `test_runtime_controls` | changed | `tests/runtime/test_builds_review.cpp` (`RuntimeBuildsReview`), `test_builds_flow.cpp` (`RuntimeBuildsFlow`), `test_builds_actions.cpp` (`RuntimeBuildsActions`); fixtures in `tests/runtime/runtime_builds.h` with `FakeBuildsClient` and `MockPackageSource` with the real presentation and filter models. Run in `runtime_controls_Holonight` and `runtime_controls_Fusion`. No pointer or focus automation. |
| `test_holonight_package_helper` | changed | `tests/helper/helper_local_dbus_test.cpp` (private system bus, fake engine), `fd_stager_test.cpp`, `staging_roots_test.cpp`, `local_plan_service_test.cpp`; additions to `wire_types_test.cpp` and `helper_dbus_test.cpp` (introspection equals the XML; version 4). |
| `test_holonight_transaction` | changed | `tests/transaction/local_install_test.cpp` (fixture root, real libalpm: install, update over an installed version, swapped file, identity mismatch, digest mismatch, unsigned local package accepted, unsigned repository package under `SigLevel = Required` still `InsecureSigLevel`, reason `dependency` read from the local database, dependency option), `local_package_test.cpp`. |
| ctest `build_runner_not_in_gui` | new | the GUI binary contains none of `QtProcessRunner`, `GitRunner`, `SandboxRunner`, `systemd-run`, `makepkg`; the service binary contains them. |

### 10.2 Mapping of the acceptance set

| # | Acceptance point | Where |
|---|---|---|
| 1 | Pipeline and planning (F-001..F-018) | `BuildEngineTest.*`, `GitRunnerTest.*`, `SrcinfoTest.*`, `DependencyPlanningTest.*`, `PackagedBuildsDbusTest.*` |
| 2 | Review and approval (F-019..F-025) | `ReviewListingTest.*`, `BuildEngineTest.Approve*`, `RuntimeBuildsReview.*` (both styles), `ToolchainTest.*` |
| 3 | Sandbox and lifecycle (F-026..F-046) | `SandboxCommandTest.*`, `SandboxProbeTest.*`, `BuildEngineLifecycleTest.*`, `RealUnitTest.*` |
| 4 | Artifacts and cleanup (F-039..F-045) | `BuildEngineBuildTest.*`, `ArtifactStoreTest.*`, `BuildsServiceTest.Cleanup*` |
| 5 | Helper method (F-047..F-051, F-055, F-056, F-066) | `LocalInstallTest.*`, `HelperLocalDbusTest.*`, `FdStagerTest.*`, `LocalPlanServiceTest.*`, `check-helper-artifacts.py` |
| 6 | D-Bus contract (F-062, F-063, F-065, C-003, C-004) | `PackagedBuildsDbusTest.*`, `BuildsWireTest.*`, `BuildStateMachineTest.*` |
| 7 | Presentation (F-054, F-057, F-058, F-067) | `RuntimeBuildsFlow.*`, `RuntimeBuildsActions.*`, `BuildsControllerTest.*`, `BuildFlowTest.*` |
| 8 | Integration and VM gate (C-013) | `task check`, `task check:integration`, the manual gate (10.5) |

### 10.3 Policy rules (`scripts/check-layering.py`, new and amended, fixtures in `tests/policy/test_layering_policy.py`)

| Rule | Check |
|---|---|
| B-001 | `QProcess`, `makepkg`, `systemd-run`, `\bgit\b` as a program, `QNetwork` do not appear in `apps/packages`, `src/application`, `src/advisor`, `src/platform`, `qml` (REQ-F-006, REQ-F-068). Words that arrive as data are not in the sources. |
| B-002 | `QProcess` and the other `PROCESS_SPAWN` calls appear in production only in `src/build_runner/src/qt_process_runner.cpp` (F-6). |
| B-003 | `yay`, `paru`, `sudo`, `pkexec` as process names do not appear in `apps/packaged`, `src/build`, `src/build_runner`, `src/backends` (REQ-F-001). |
| B-004 | `holonight_packages_build\b`, `holonight_packages_build_runner`, `holonight_packages_build_store` are not linked by `apps/packages` or `src/application`; a ctest checks the GUI link line. |
| B-005 | `PrepareLocalPlan` appears only in `apps/helper`, `src/helper_protocol`, `src/transaction`, `apps/packages/app/DBusTransactionService.*`, `HelperWire.*` and tests. |
| B-006 | `alpm_pkg_load` appears only in `src/transaction/src/local_package.cpp`, `src/transaction/src/upgrade_driver.cpp` and `src/backends/src/alpm_built_package_reader.cpp`; the literal local signature level `0` is set only in `local_package.cpp`. |
| B-007 | `Text.RichText`, `Text.StyledText`, `TextEdit.RichText` do not appear in `qml/builds` (S-007 gets the path too). |
| B-008 | `skipReview`, `bypassReview`, `noReview`, `--skip-review` and any `HOLONIGHT_*REVIEW*` variable do not appear in `apps`, `src`, `qml` (REQ-F-023). |
| B-009 | The service build code writes no journal line from a PKGBUILD variable name (`pkgver`, `source=`, `md5sums`, `sha256sums`) (REQ-F-064). |
| U-001 (amended) | The GUI calls only `PreparePlan`, `PrepareUpgrade`, `PrepareLocalPlan`, `Execute` and `Cancel` of the helper. |
| T-001 (amended) | The helper bus names appear only in `DBusTransactionService.*` and `HelperWire.*` (unchanged paths); `DBusBuildsClient` uses `org.holonight.Packages1.Builds` only. |
| S-006 (amended) | `ExploreRemote*.qml` may reference `buildsController`; it still may not reference `transactionController` or `requestInstall`, nor use `actionKind: "install"`. |
| H-006, S-008 | Unchanged. New helper code and comments say "local package". A new helper test greps the added lines for the word `aur`. |
| C-001, C-005 | Unchanged. `alpm_*` stays in `src/backends`, `alpm_trans_*` in `src/transaction`. |

### 10.4 Traceability: REQ -> component -> test

Suites in `test_holonight_packages_checks` (checks), `test_holonight_packages_builds` (builds), `test_holonight_packages` (app), `test_runtime_controls` (runtime), `test_holonight_package_helper` (helper), `test_holonight_transaction` (txn).

| REQ | Component | Test (proposed name) |
|---|---|---|
| F-001 | `GitRunner`, `SandboxRunner`, rule B-003 | `BuildEngineBuildTest.AFullBuildSpawnsOnlyGitMakepkgAndSystemdRun` (builds), policy B-003 |
| F-002 | `git_commands`, `BuildEngine::plan` | `BuildEnginePlanTest.ClonePinsTheHeadOfAFileFixture`, `.TheFirstPinSurvivesAMovingHead` |
| F-003 | `BuildEngine::plan`, git base | `PackagedBuildsDbusTest.AUrlInsteadOfANameIsRefusedWithZeroClones`, `GitCommandsTest.ProductionBaseAndNameGiveTheAurUrl` |
| F-004 | `isValidPackageName` | `BuildEnginePlanTest.InvalidNamesAreRefusedBeforeAnyClone` (table), `.ToolGitIsAccepted` |
| F-005 | `BuildEngine::plan`, `aur_enabled` | `BuildEnginePlanTest.DisabledRefusesWithTheTextAndNoRequest`, `.DisabledLeavesAurStatusByteIdentical` |
| F-006 | policy B-001, ctest `build_runner_not_in_gui` | `BuildPolicyTest.TheGuiHasNoProcessOrGitCode` |
| F-007 | `parseSrcinfo`, `hostDependencies` | `SrcinfoTest.OnlyHostAndCommonArchEntriesAreReturned`, `.TheSameNameInTwoKindsGivesBothKinds` |
| F-008 | `planDependencies`, `AlpmDependencyOracle` | `DependencyPlanningTest.FourClassesAndAProvidesOnlyEntryIsSatisfied`, `AlpmDependencyOracleTest.*` (app) |
| F-009 | `BuildEngine::plan` | `BuildEnginePlanTest.AurOnlyDependencyIsRefusedWithZeroHelperCallsAndUnitStarts`, `.TwoUnsatisfiedNamesAreBothReturned` |
| F-010 | `planDependencies`, `AurInfoPort` | `DependencyPlanningTest.NoSecondAurLookupIsMade`, `BuildPolicyTest.NoRecursiveAurCallInThePlanner` |
| F-011 | `BuildFlow`, `TransactionController::requestPlan` | `BuildFlowTest.PlanAIsOfferedOnlyAfterApproval`, `.AFailedPlanADoesNotStartTheUnit`, `.NoPlanAWhenEverythingIsInstalled` |
| F-012 | `buildOnlyNames`, `BuildEngine::start` | `DependencyPlanningTest.OnlyMakeAndCheckDependenciesAreBuildOnly`, `BuildEngineBuildTest.TwoInstalledBuildOnlyPackagesAreRecorded` |
| F-013 | `BuildEngine::plan` | `BuildEnginePlanTest.AarchOnlyOnX86IsRefused`, `.AnyAndHostArchAreAccepted` |
| F-014 | `DependencyOracle::syncRepositoryOf`, `BuildEngine::plan` | `BuildEnginePlanTest.ASyncPackageIsRefusedNamingTheRepository`, `.AForeignInstalledPackageOffersUpdate` |
| F-015 | `parseSrcinfo` | `BuildEnginePlanTest.MissingSrcinfoIsRefusedWithZeroHelperCalls`, `SrcinfoTest.AKeyWithoutAValueIsInvalid` |
| F-016 | `BuildEngine::plan`, `GitRunner` | `BuildEnginePlanTest.AMissingRepositoryLeavesNoWorkDirectory`, `.AnEmptyInfoAnswerIsRefused` |
| F-017 | `BuildEngine` failure paths | `BuildEngineLifecycleTest.AFailedCloneNamesTheCloneAndLeavesNoDirectory`, `.ADownloadErrorKeepsTheApprovalFileByteIdentical` |
| F-018 | `BuildEngine::start`, `statusCommand` | `BuildEngineBuildTest.AnEditedPkgbuildIsRefusedWithZeroUnitStarts`, `.AMovedHeadIsRefused`, `.AnUntouchedTreeStarts` |
| F-019 | `orderReviewEntries`, `BuildReviewPage` | `ReviewListingTest.InstallPkgbuildSrcinfoThenPathOrder`, `RuntimeBuildsReview.TheFirstEntriesAndTheBinaryLineShowInBothStyles` |
| F-020 | `diffCommand`, `GetReviewText` | `GitRunnerTest.TheDiffHoldsTheChangedPkgbuildLines`, `PackagedBuildsDbusTest.TheFullTextOfOneFileIsReturned` |
| F-021 | `BuildEngine::approve` | `BuildEnginePlanTest.ClosingTheReviewWritesNoApproval`, `.ApproveWritesOneRecord` |
| F-022 | `AurSource` descriptor, `BuildFlow` | `AurSourceTest.TheNoticeStatesTheFourFacts`, `RuntimeBuildsFlow.TheNoticeShowsBeforeTheReviewAndInTheConfirmation`, `BuildPolicyTest.NoNoticeTextInQml` |
| F-023 | `BuildEngine::start`, rule B-008 | `BuildEngineBuildTest.StartWithoutAnApprovalIsRefused`, policy B-008 |
| F-024 | `planToolchain`, `BuildFlow` | `ToolchainTest.ExactlyTheMissingMemberIsOffered`, `.AToolchainInstalledMakesNoOffer`, `RuntimeBuildsFlow.TheToolchainOfferNamesGitInBothStyles` |
| F-025 | `GetCleanup` | `BuildsServiceTest.ExplicitPackagesAndTheToolchainAreNeverInTheCleanupSet` |
| F-026 | `buildUnitCommand`, `SandboxRunner` | `SandboxCommandTest.EveryNamedPropertyHasAValue`, `RealUnitTest.ShowReportsTheSameValues` |
| F-027 | `buildUnitCommand` | `SandboxCommandTest.MakepkgHasNoSyncdepsOrInstallOptions`, `BuildPolicyTest.NoSudoPkexecInTheBuildCode` |
| F-028 | `makepkgConfText`, env allow-list | `SandboxCommandTest.UserConfAndEnvironmentCannotMoveTheOutputs`, `.GnupghomeIsBelowTheBox` |
| F-029 | `SandboxProbe` | `SandboxProbeTest.ARejectedProtectHomeRefusesAndNamesIt`, `.NoNamespacesRefusesWithZeroStarts` |
| F-030 | canary in the probe, real unit | `RealUnitTest.ThePkgbuildCannotReadTheHomeCanary`, VM gate |
| F-031 | `BuildEngine` timer | `BuildEngineLifecycleTest.ATimeoutOf200MsFailsWithTimedOutAndStopsTheUnit`, `.TheProductionTimeoutIsTwoHours` |
| F-032 | `BuildEngine::start` | `BuildEngineLifecycleTest.OneGibFreeRefusesTheStart`, `.ANoSpaceLineFailsWithDiskSpace` |
| F-033 | `BuildEngine`, `BuildsService` | `PackagedBuildsDbusTest.ASecondBuildIsRefusedAndTheFirstIsUnchanged`, `.AWaitingArtifactBlocksOnlyItsOwnPkgbase` |
| F-034 | `BuildEngine` byte counter | `BuildEngineLifecycleTest.FiftyOneMibOfLogFailsWithLogTooLarge` |
| F-035 | `LogBuffer`, `BuildsAdaptor` | `LogBufferTest.AHundredThousandLinesKeepTheBoundAndCountTheDrops`, `PackagedBuildsDbusTest.OneSignalPerDeliveredLine` |
| F-036 | `JsonBuildStore::prune` | `JsonBuildStoreTest.TwelveBuildsLeaveTenLogsAndTheOldestAreGone`, `.EveryLogNameHoldsTheBuildId` |
| F-037 | `BuildEngine`, `BuildsAdaptor` | `PackagedBuildsDbusTest.ADisconnectKeepsTheBuildAndStoresTheArtifact` |
| F-038 | `Attach`, `BuildLogModel` | `PackagedBuildsDbusTest.AttachAfterFiftyLinesGetsThemInOrder`, `RuntimeBuildsFlow.TheEarlierLinesShowAboveTheLiveLines` |
| F-039 | `AlpmBuiltPackageReader`, output checks | `BuildEngineBuildTest.AnArchMismatchFailsWithNoArtifact`, `.AMatchingPackageIsReadyWithTheHash`, `.TheDebugPackageIsAllowedAndNotPreselected` |
| F-040 | output checks | `BuildEngineBuildTest.AGitPackageWithANewPkgverIsAccepted`, `.ANonVcsVersionMismatchFails` |
| F-041 | `BuildOutputModel`, `BuildFlow` | `RuntimeBuildsFlow.ASplitPackageListsBothWithTheRequestedOnePreselected`, `BuildFlowTest.PlanBHoldsOnlyTheSelectedFiles` |
| F-042 | `InstallStateSource::installedOfBase` | `BuildsControllerTest.InstalledSiblingsArePreCheckedAndSentInOnePlan` |
| F-043 | `ArtifactStore` | `ArtifactStoreTest.AnArtifactSurvivesARestart`, `.SevenDaysAndOneSecondRemovesFileAndRecord` |
| F-044 | `GetCleanup`, `BuildFlow` | `BuildsServiceTest.OnlyTheUnrequiredBuildOnlyPackageIsOffered`, `BuildFlowTest.NoRemoveCallBeforeTheConfirmation` |
| F-045 | `BuildEngine::cancel` | `BuildEngineLifecycleTest.CancelStopsTheUnitOnceAndRemovesTheWorkDirectory`, `RuntimeBuildsFlow.TheCleanupOfferShowsAfterACancel` |
| F-046 | `BuildHost::recover` | `BuildEngineLifecycleTest.ARestartFailsABuildingRecordStopsTheUnitAndOffersCleanup`, `RuntimeBuildsFlow.TheFailedStateAndTheOfferShowAfterARestart` |
| F-047 | `validateRequest` option, `ALLDEPS` | `LocalInstallTest.TheDependencyOptionRecordsReasonDependency`, `DBusTransactionServiceTest.PlanASendsTheOption`, VM gate |
| F-048 | `DBusTransactionService`, helper handler | `HelperLocalDbusTest.PlanBCarriesDescriptorsAndNoPath`, `.AStringPathIsRefusedAndNotRead` |
| F-049 | `FdStager` | `FdStagerTest.TheCopyIsRootOwnedAndTheInstallEqualsTheCopy`, `.ASourceChangedAfterTheCopyDoesNotChangeTheInstall` |
| F-050 | `local_package.cpp` | `LocalInstallTest.ADifferentPkgverIsRefused`, `.ASwappedValidPackageIsRefused`, `.AMatchingPkginfoPreviewsTheStagedVersion` |
| F-051 | `PlanService::prepareLocal`, `StoredPlan::local` | `LocalPlanServiceTest.AlteringTheStagedFileGivesDigestMismatch`, `.ASecondExecuteIsPlanNotFoundAndTheJournalHoldsTheBuildId` |
| F-052 | `BuildFlow`, `BuildEngine::plan` | `PackagedBuildsDbusTest.AnUpdateInstallsOverTheOldVersion`, `RuntimeBuildsActions.UpdateShowsForAurUpdateOnlyInBothStyles` |
| F-053 | fresh clone, `ReviewKind::Diff` | `BuildEnginePlanTest.ARebuildShowsTheNewCommitDiffAndStartsOnlyAfterApproval`, `RuntimeBuildsActions.RebuildShowsForDevelopmentOnly` |
| F-054 | `BuildReadyPage`, `BuildFlow` | `RuntimeBuildsFlow.TheConfirmationShowsFilesVersionAndNotice`, `BuildFlowTest.CancellingTheSelectionMakesZeroHelperCalls` |
| F-055 | polkit policy, `AuthorizationActions` | `HelperArtifactsTest.TheLocalActionIsAuthAdminNotKeep`, `LocalPlanServiceTest.ADeniedAuthorizationInstallsNothing` |
| F-056 | `local_package.cpp`, `signature_policy` | `LocalInstallTest.AnUnsignedLocalPackageInstalls`, `.AnUnsignedRepositoryPackageIsStillInsecureSigLevel` |
| F-057 | `BuildFlow` | `RuntimeBuildsFlow.NotAuthorizedKeepsTheArtifactAndOffersRetry` |
| F-058 | `BuildFlow` | `BuildFlowTest.BusyKeepsTheArtifactAndSendsNoSecondExecute`, `HelperLocalDbusTest.ALockedDatabaseAnswersBusy` |
| F-059 | `BuildEngine::discard` | `PackagedBuildsDbusTest.DiscardDeletesFileAndRecordAndKeepsTheLog` |
| F-060 | `Count`, upgrade request | `PackagedBuildsDbusTest.CountAndTheUpgradeIgnoreAReadyArtifactAndAnAurUpdate` |
| F-061 | QML, `sanitizeLogLine` | `BuildPolicyTest.NoRichTextInBuildQml`, `RuntimeBuildsReview.MarkupIsShownLiterally` |
| F-062 | `BuildsAdaptor` | `PackagedBuildsDbusTest.ListAnswersWithinASecondDuringAStalledClone`, `BuildsServiceTest.PlanRepliesFromTheCompletion` |
| F-063 | `build_state_machine` | `BuildStateMachineTest.EveryAllowedAndEveryRefusedPair`, `PackagedBuildsDbusTest.EachStateNameIsReadFromAFixtureBuild` |
| F-064 | `BuildJournal` | `BuildEngineLifecycleTest.OneJournalLinePerStateChangeWithIdAndReason`, policy B-009 |
| F-065 | `Builds.xml`, `BuildsAdaptor` | `PackagedBuildsDbusTest.TheIntrospectionEqualsTheRecordedFile`, `.NoArgumentIsNamedPathCommandOrUrl` |
| F-066 | helper XML, `HelperAdaptor` | `HelperDbusTest.TheIntrospectionListsTheLocalMethodAndVersion4`, `LocalInstallTest.PrepareThenExecuteReusesThePlanId` |
| F-067 | `BuildsController` | `RuntimeBuildsFlow.AnOlderHelperDisablesInstallWithTheText`, `BuildFlowTest.AnOlderHelperRecordsZeroPlanBCalls` |
| F-068 | layering | `task layering-check` (rules B-001..B-009) |
| NF-001 | `DBusBuildsClient` | `BuildPolicyTest.NoBlockingBuildsCallInTheGui`, `DBusBuildsClientTest.ASilentServiceKeepsTheLoopWithin100Ms` |
| NF-002 | `Timeouts` | `DBusBuildsClientTest.TheThreeTimeoutClassesHaveTheirValues`, `.ASlowInstallReplyIsNotATimeout` |
| NF-003 | `LogBuffer` | `LogBufferTest.TenMibOfOutputKeepsFiveThousandLinesAndOneMiBAndCuts64KiBTo4KiB` |
| NF-004 | `ArtifactStore`, `JsonBuildStore` | `ArtifactStoreTest.TheTotalOver5GibIsRefused`, `JsonBuildStoreTest.LogsTotalAtMost50MiBAfterTwelveBuilds`, `BuildEngineBuildTest.NoWorkDirectoryRemainsAfterABuild` |
| NF-005 | helper journal | `LocalPlanServiceTest.OneJournalLinePerRequestAndOutcome`, policy fixture for file content variables |
| NF-006 | stores | `JsonBuildStoreTest.DirectoriesAre0700AndFilesAre0600` |
| NF-007 | `GitRunner`, `git_commands` | `GitRunnerTest.AStalledCloneAbortsAfterTheInjectedTimeout`, `GitCommandsTest.TheLowSpeedOptionsAreInTheCloneCommand` |
| C-001 | CMake | `BuildPolicyTest.NoNewFindPackageComponentAndNoLibgit2` |
| C-002 | helper diff | `HelperDbusTest.AnUnknownOptionKeyIsStillRefused`, policy S-008/B-006, a grep test for `QNetwork` in the helper |
| C-003 | `Builds.xml`, helper XML | `PackagedBuildsDbusTest.NoMemberOutsideTheRecordExists`, `HelperDbusTest.TheXmlEqualsTheRecord` |
| C-004 | `scripts/check-helper-artifacts.py` | `HelperArtifactsTest.TheNewActionAndMethodAreInAgreement` |
| C-005 | `BuildFlow` | `BuildFlowTest.AnOlderHelperKeepsPlanAAndRepositoryInstallsWorking` |
| C-006 | stores | `BuildEngineBuildTest.AFullRunInATempHomeCreatesOnlyTheFourKindsOfEntries`, a diff check of the 4a documents |
| C-007 | tests | policy S-005 and a new rule for `tests/builds`; `task check` with `--network=none` |
| C-008 | helper tests | policy H-012 and C-006 for new tests; the existing C-010 and U-003 for `tests/runtime` |
| C-009 | `task format-check`, `task tidy`, `task layering-check` | the tasks |
| C-010 | QML and runtime | `task qml-lint`, policy fixtures, the `Runtime*` suites in both styles |
| C-011 | this table | `BuildPolicyTest.EveryRequirementHasATestInTheDesign` (parses this table against the SPEC ids) |
| C-012 | documentation | `tests/policy/test_build_docs.py` (greps the READMEs, user doc and AGENTS.md) |
| C-013 | gates | section 10.5 |

### 10.5 Manual release gate (REQ-C-013)

Run after `task check` and `task check:integration` are green on the change commit, in the Arch VM `hn-transactions-sdd`, with the installed hardened helper unit and a real polkit agent: (1) install a small real AUR package (review, approve, plan (a), build, plan (b), cleanup); (2) update it; (3) rebuild a `-git` package; (4) install one output of a split package; (5) cancel a build; (6) confirm the cleanup of build-only dependencies; (7) the canary: a PKGBUILD whose `prepare()` reads a file in `$HOME` fails, and the result is recorded; (8) record the final values of OQ-B4 and the probe result. Each step gets a date and a result in `apps/packages/README.md` and `apps/helper/README.md`.

## 11. Key decisions, alternatives, risks

### 11.1 Decisions

| # | Decision | Rationale |
|---|----------|-----------|
| D-1 | The build pipeline is a new worker thread `build` in `holonight-packaged` (`BuildHost`, `BuildEngine`), separate from the `aur` thread. The engine is the only owner of build state; the main thread reads snapshots. | REQ-F-062, REQ-NF-001; `QProcess` needs an event loop; a blocked build cannot delay D-Bus or AUR lookups. |
| D-2 | Pure logic is in `holonight_packages_build` (Qt-free, libalpm-free). Process, timer and file work is in `holonight_packages_build_runner`. Persistence is in `holonight_packages_build_store`. libalpm facts come through domain ports implemented in `src/backends`. | REQ-C-001 (libalpm only in the layer that links it), rule C-001, the 4a split (`aur`, `aur_status_store`). |
| D-3 | A `ProcessRunner` port and a `UserUnitManager` port. Production uses `QtProcessRunner` and a D-Bus `StopUnit`/`GetUnit` class. The service spawns only `git` and `systemd-run`. | REQ-F-001 and the fake `systemd-run` and fake `git` of the SPEC; no `systemctl` process. |
| D-4 | Output capture is `systemd-run --pipe --wait`, merged, read by the service. | The service must count bytes and enforce 50 MiB (REQ-F-034); journald rate-limits and drops lines; no extra program; a service restart ends the stream, which REQ-F-046 accepts. |
| D-5 | The clone and every git read run in `holonight-packaged` as plain child processes with the options of section 5.3, outside a sandbox. The sandbox probe still runs before the clone. | Hooks, global config, filters, external diff and non-https protocols are off and nothing is checked out in the clone, so git runs no repository code. The sandbox probe at `Plan` stops a host that cannot build before the user reads anything. A sandboxed clone is the stated hardening alternative. |
| D-6 | A full single-branch clone for every build, no `--depth`, no `fetch`. | The baseline of an update must be present; AUR repositories are small; a fresh clone also gives REQ-F-053 "fetch the latest commit" without another command; one code path. |
| D-7 | Layout: `repo/` (outside the bind) and `box/` (the only bound directory). The sandbox sees an exported tree without `.git`. | A PKGBUILD that can write `.git/hooks` or `.git/config` would run code outside the sandbox the next time the service runs git (G-B11). Outputs also stay away from the work tree check of REQ-F-018. |
| D-8 | The input of `Plan` is the requested pkgname. The service resolves the pkgbase from the AUR info record. | The GUI holds only names (4a rule S-004 forbids logic on extras). It also gives REQ-F-016's info check without a second request. |
| D-9 | `PlanRequest` gets `reason` and `local`; `PlanAction::InstallLocal` is appended; `validateRequest` receives option values; `PlanService::prepareLocal` is a second entry point; a stager port and `FdStager` copy the descriptors on the `WorkRunner`. | F-1, F-2, F-14. The plan model, `Execute`, `Cancel`, the lifetime and `Busy` stay as they are. |
| D-10 | Older helper (protocol below 4): plan (a) is sent without the option, with a visible notice that the packages are marked as explicitly installed; plan (b) is disabled with the text of REQ-F-067. The flow still records `build_only` names, so the cleanup works. | REQ-C-005 says plan (a) and the repository install keep working; a version 3 helper refuses the new option (REQ-C-002 test). |
| D-11 | A dependency with several sync providers resolves to the package with the dependency's name, else the first provider in database order; the choice shows in the plan (a) preview. | It is the default of `pacman -S`; it keeps `NeedsDecision` out of plan (a); the user still confirms the list. |
| D-12 | Plan (b) opens the session without sync databases (as a remove does) and loads the staged files with signature level 0. | F-3: no repository `SigLevel` takes part, so the repository checks stay unchanged (REQ-F-056); the file's integrity comes from the digest, identity and the confirmation, not from a signature it cannot have. |
| D-13 | The helper reads `.PKGINFO` with `alpm_pkg_load` and adds no archive library. | F-4, REQ-C-001. |
| D-14 | The service reads built packages with the same call in `AlpmBuiltPackageReader`, in `src/backends`. | Rule C-001; one parser for both sides. |
| D-15 | A development rebuild may change `pkgver` only; `epoch` and `pkgrel` must equal `.SRCINFO`. | REQ-F-040 says "version may differ because `pkgver()` changes it"; this is the narrowest rule that allows it. |
| D-16 | A restart turns `planning` and `reviewing` records into `cancelled` (`service_restarted`) and removes their work directories; `installing` goes back to `ready`. | SPEC REQ-F-046 names only `building`. Without this rule a crash would leave directories and a record that blocks every new build (REQ-F-033). |
| D-17 | A `reviewing` build with no call for 1 hour becomes `cancelled`. | Without it, an abandoned review blocks every other build for ever (G-B8). The approval is not affected. |
| D-18 | The build record is written before the clone, and before every step it announces (OQ-B5). | REQ-F-063; a crash always leaves a record and a work directory that recovery can match. |
| D-19 | A running build is read from the memory buffer; an ended build is read from the tail of the kept log (OQ-B7). The record stores `log_lines` so `dropped` is exact. | The buffer is bounded and disappears with the build; the file is the only complete source. |
| D-20 | `LogLine` is a targeted signal with a token bucket and `Attach(after_seq)` for gaps. | REQ-F-035 asks for one signal per delivered line; a broadcast of 100 000 lines would flood the session bus (G-B10). |
| D-21 | The AUR descriptor texts and `can_install` change; the `Sources` wire stays. | REQ-F-022 and REQ-C-003; F-12. |
| D-22 | The GUI reports the plan (b) outcome with `EndInstall`; the service never talks to the helper. | AGENTS.md: `holonight-packaged` never changes packages. The state is informational and the GUI is the same user. |
| D-23 | Helper local plans use the tag verb `install`, the polkit action `org.holonight.packages.install-local`, three new codes and protocol version 4. | The History parser and its tests stay untouched; the SPEC fixes the action and the version bump. |
| D-24 | The sandbox environment is an allow-list through `env -i`. | The unit would otherwise inherit the user manager's environment. |
| D-25 | The plan (b) selection page comes before `PrepareLocalPlan`; the helper's own confirmation (preview from the staged copy) comes after it. | G-B3: REQ-F-054 asks for zero helper calls on cancel, REQ-F-050 asks for the preview from the staged copy. |
| D-27 | `PrivatePIDs=yes` is part of the sandbox and of the probe. | Orchestrator review: removes process listing and signals to the session (R-4) at no cost on systemd 257+. |
| D-26 | Debug outputs (`<pkgbase>-debug`) are allowed and never preselected. | F-9. |

### 11.2 Alternatives considered

| Alternative | Why not |
|---|---|
| Drive `yay` or `paru`. | Forbidden (REQ-F-001); no control over review, sandbox or the helper path. |
| `bubblewrap` instead of `systemd-run`. | A new hard dependency; `systemd-run --user` is in the base system and the SPEC fixes it; it also gives cgroup limits and a clean stop. |
| Plain `makepkg` as the user, no sandbox. | The PKGBUILD could read `$HOME` and every secret in it; the user decision is to refuse rather than run unsandboxed (REQ-F-029). |
| `libgit2` instead of the `git` executable. | Forbidden (REQ-C-001, no new library); `git` also matches what the user knows. |
| Build in the helper as root or as a dedicated user. | Root code from user recipes is worse; the helper must stay small (REQ-C-002). |
| Pass the built file path to the helper. | A caller-chosen path in a root process (REQ-F-048); a descriptor cannot be redirected and the helper copies the bytes first. |
| Journal capture with `journalctl -f`. | Rate limits drop lines, the cap cannot be enforced, another program (D-4). |
| `systemctl --user stop` to stop the unit. | Another program outside the allowed list; the D-Bus call is exact and testable. |
| Sandboxed clone in a unit. | Doubles the unit handling for little gain (D-5); kept as the hardening option. |
| A shallow clone plus `git fetch` by commit. | The AUR server may not allow fetching an arbitrary commit; a full clone needs no assumption (D-6). |
| Persist the approval in one JSON file. | A write error could damage every approval; one file per commit keeps the REQ-F-017 test simple. |
| Let the helper read the approval record. | A root process would parse user files; the SPEC makes the user's confirmation and polkit the authority (REQ-F-051). |
| Make the GUI call `systemd1` directly. | Violates REQ-F-006 and widens the GUI. |
| One `Builds` method with an `a{sv}` payload. | Untyped shapes are hard to check against the XML (4a decision) and invite logic on keys. |
| Reuse `StateDirScratchRoots` with a prefix argument. | It would touch tested upgrade code for no gain; a small new class keeps the upgrade path unchanged. |

### 11.3 Risks

| # | Risk | Mitigation |
|---|------|------------|
| R-1 | Root scriptlets (SPEC R-B1): `.install` files and package files run as root at plan (b). | The mandatory review, the notice in both places (REQ-F-022), `auth_admin` on every call, no cache. A user who approves accepts it. |
| R-2 | The sandbox needs user namespaces and cgroup delegation. Hosts without them get a refusal naming the property. | The probe verifies the effect (section 5.4); never an unsandboxed build. |
| R-3 | Network is allowed in the unit: a PKGBUILD can send data out or reach local network services. | Stated in the README and the trust notice context; `$HOME`, the session bus and secrets in `/run/user` are not visible; the environment is an allow-list. |
| R-4 | The unit shares the user's uid and could signal or list the user's processes. | `PrivatePIDs=yes` (own PID namespace, checked by probe code 19); the unit's user namespace already blocks `/proc/<pid>/root` of outside processes. Hosts with systemd older than 257 are refused through the probe. |
| R-5 | git parser or HTTP client bugs run outside a sandbox (D-5). | Untrusted options off, `fsckObjects`, a current host `git`, no checkout in the clone; documented. |
| R-6 | A `PKGBUILD` that needs `.git` of the recipe repository (rare) fails in the exported tree. | The failure is a normal build failure; documented in the user document. |
| R-7 | A union of dependencies refuses a split package whose unselected sibling needs an AUR-only package. | Refusal names the entry; the user can build with another tool. Narrowing is possible later (G-B13). |
| R-8 | Source signatures verified against the user's keyring fail because `GNUPGHOME` is in the box (SPEC R-B4). | Reported as `source_download_failed` or `build_failed` with the log. |
| R-9 | A force-pushed repository changes the commit under a pkgbase (SPEC R-B5). | Pin plus approval record; `full_baseline_missing` tells the user the baseline is gone. |
| R-10 | The 8 GiB memory cap kills a large build. | The log shows the OOM; the value changes only with a recorded reason after the VM gate. |
| R-11 | `makepkg` runs `pacman -T` and `-Q` itself, so a `pacman` process runs in the unit (G-B1). | They are read-only; `ProtectSystem=strict` and `NoNewPrivileges` apply; the test asserts that the service never spawns `pacman`. |
| R-12 | A service killed between `rename` into the artifact store and the record write leaves an unrecorded directory. | Recovery deletes artifact directories that have no record, and records whose files are missing. |
| R-13 | A user who dismisses the cleanup leaves build-only packages installed with reason `dependency`; `pacman -Qdt` lists them. | Stated in the offer text; it is the user's choice (REQ-F-044). |
| R-14 | The staged copy of a 2 GiB file doubles the disk use for a moment on `/var`. | Cap, free-space check, `DiskSpace` code; the copy is removed with the plan. |
| R-15 | Tests that run a real `git`, a real user manager or real libalpm are slower and host dependent. | The real-unit tests skip with a reason unless `HOLONIGHT_REQUIRE_USERNS=1`; the helper tests use only fixture roots (REQ-C-008). |

## 12. Resolution of the open questions

| OQ | Decision |
|---|---|
| OQ-B4 | Section 5.4: `MemoryMax=8G`, `CPUQuota=max(100, 75 x CPU count)%`, `TasksMax=4096`, `RuntimeMaxSec=7260` (service timeout 7200), `TimeoutStopSec=30`, `Nice=10`, 2 GiB free space. The probe verifies the three cgroup limits by reading `memory.max`, `pids.max` and `cpu.max` inside the unit. The values stay provisional until the VM gate records the canary result. D-4, D-7. |
| OQ-B5 | Section 4.5. The state directory holds `builds/<id>.json`, `logs/<id>.log` and `approvals/<pkgbase>/<commit>.json`; the cache directory holds the work directory and `artifacts/<id>/` with `artifact.json`. A record is written in state `planning` before the clone and before every later step. Writes are atomic; modes 0700 and 0600. D-18. |
| OQ-B6 | The helper `ProtocolVersion` becomes 4. The `Builds` interface `ProtocolVersion` is 1. The new polkit action is `org.holonight.packages.install-local` (`auth_admin`). Section 5.2. |
| OQ-B7 | A running build is served from the memory buffer. An ended build is served from the tail of the kept log file, with the same bounds, and `dropped` comes from the recorded line count. D-19. |
| OQ-B8 | Section 5.3: the cleared environment, the common `-c` options (`protocol.allow=never`, `protocol.https.allow=always`, `http.lowSpeedLimit=17`, `http.lowSpeedTime=60`, hooks and config off, `fsckObjects`), the 300 s timer in `GitRunner`, a full single-branch `--no-checkout` clone, and the file protocol only for a `file://` test base. D-5, D-6. |

## 13. Problems found in the SPEC (gaps and conflicts)

| # | Finding | Handling |
|---|---------|----------|
| G-B1 | REQ-F-027 says no process of the sandbox unit shall run `pacman`. `makepkg` itself runs `pacman -T` and `pacman -Q` read-only. | The design asserts what it can: the service never spawns `pacman`, the command has no `-s` or `-i`, `NoNewPrivileges` and `ProtectSystem=strict` apply, and no `sudo` or `pkexec` can work. Proposed wording: "no process that holonight-packaged starts runs `pacman`". |
| G-B2 | REQ-F-034 allows a 50 MiB log per build, REQ-F-036 keeps 10 logs, and REQ-NF-004 says the kept logs total at most 50 MiB. Ten logs of 50 MiB are 500 MiB. | Both limits hold: a log is capped at 50 MiB, and after each build the oldest ended logs go until the total is at most 50 MiB, even when fewer than 10 remain. "Last 10" is an upper bound. |
| G-B3 | REQ-F-054 says no helper call when the user cancels the confirmation; REQ-F-050 says the preview comes from the staged copies, which exist only after `PrepareLocalPlan`. | Two steps (D-25): the selection page (zero helper calls on cancel), then the helper's confirmation with the staged preview (a cancel there sends `Cancel`). |
| G-B4 | REQ-C-005 says plan (a) works with an older helper; a version 3 helper refuses the new option, and REQ-F-047 needs the option. | D-10: plan (a) without the option on an older helper. |
| G-B5 | REQ-F-024 says `base-devel` is a group in the sync databases. It is a meta-package now. | The planner handles both forms (section 4.3). |
| G-B6 | REQ-F-039 requires every built file's `pkgname` to match `.SRCINFO`. The default `makepkg.conf` builds `<pkgbase>-debug` too. | D-26: one extra `-debug` output is allowed. |
| G-B7 | REQ-F-002 and REQ-F-004 speak of a pkgbase request; the GUI knows only package names. | D-8: `Plan` takes the pkgname and the service finds the pkgbase. |
| G-B8 | REQ-F-063 lists states but not the steps for discard, expiry, restart in `planning`, `reviewing` or `installing`, or an idle review. | Section 4.2 and D-16, D-17 add them: `ready` to `cancelled` (reasons `discarded`, `expired`), restart rules, the review idle timeout. |
| G-B9 | REQ-F-062 says a call "that builds" replies when the step ends; a build takes up to 2 hours. | `Start` replies when the unit has started; the build reports through signals. |
| G-B10 | REQ-F-035 asks for one signal per delivered line; 100 000 lines would flood a session bus. | D-20: targeted signals, a token bucket, a gap refill by `Attach`. |
| G-B11 | REQ-F-018 checks the "work tree HEAD". A work tree with `.git` inside the sandbox lets a PKGBUILD plant a hook that the service later runs. | D-7: the clone is outside the bound directory; the sandbox sees an exported tree. The check runs on the exported tree and the clone's HEAD. |
| G-B12 | REQ-F-008 names four classes. A split recipe's package can depend on a sibling built by the same recipe. | An internal fifth class `self` (not an error). |
| G-B13 | REQ-F-007 does not say which `depends` count for a split package. | The union of the `pkgbase` section and every `pkgname` section (conservative; `makepkg` may check them). |
| G-B14 | REQ-F-066 sends both the files and a list of selected pkgnames; each file already has a pkgname. | Both are kept as the SPEC says; the helper refuses a request where the two sets differ. |
| G-B15 | REQ-F-010's test mentions "an entry provided by two AUR records". The planner never searches AUR providers. | The test uses an entry that no sync package satisfies and that the AUR lookup does not find by exact name; the planner makes no second lookup. |
| G-B16 | The glossary says the build log holds the text of helper steps. The service never sees them. | The log holds the service's own step lines and `makepkg` output. The helper's progress stays in the existing transaction dialog. |
| G-B17 | REQ-F-012 records the build-only packages that plan (a) installs, but plan (a) also installs their dependencies. | Only the named targets are recorded; their orphaned dependencies appear in the preview of the remove plan as `Orphan` entries, which the user confirms. |
| G-B18 | The name "build ID" clashes with the helper's `BuildId` property (the helper binary's build identity). | They are unrelated; code uses `BuildRef` and the wire argument `build_id`; the helper XML comment says so. |
| G-B19 | The layering policy (H-006, S-008, U-001, T-001, S-006) blocks parts of this feature as written. | Section 10.3 lists the amendments, made in the same task as the code. |
| G-B20 | REQ-F-001's second test lists only `git`, `makepkg` and `systemd-run` as spawned programs; the command inside the unit also runs `env`. | `env -i` is an argument of `systemd-run`, not a process the service spawns; the test records the service's spawns. |

## 14. Implementation order

Providers before consumers. The helper protocol (group A) is published before any GUI consumer commit. Groups B and C can run in parallel with A. The task groups are the pause points for review.

| Group | Content | Depends on | Independently testable by |
|---|---|---|---|
| A. Helper provider | A1: domain types (`PlanRequest` fields, `InstallLocal`, three codes), option validation, `AuthorizationActions::install_local`, polkit policy, helper XML, version 4, `HelperIdentity`, `check-helper-artifacts.py`, policy rule edits (U-001, T-001), `LocalFileWire`. A2: `StagingRoots`, `FdStager`, `LocalPackageStager`, `PlanService::prepareLocal`, `StoredPlan::local`, discard observer. A3: `local_package.cpp`, the local resolve and execute in `src/transaction`, the `ALLDEPS` reason, history tag, journal lines. A4: `HelperService`, `HelperAdaptor`, wiring, `apps/helper/README.md`. | none | `LocalInstallTest`, `FdStagerTest`, `LocalPlanServiceTest`, `HelperLocalDbusTest`, `HelperArtifactsTest` on fixture roots |
| B. Pure build library | B1: domain build types and ports, `holonight_packages_build` (`srcinfo`, `dependency_planning`, `toolchain`, `review_listing`, `git_commands`, `sandbox_command`, `build_state_machine`, `log_buffer`, `build_reasons`, `build_limits`). B2: `AlpmDependencyOracle`, `AlpmInstallStateSource`, `AlpmBuiltPackageReader`. | none | the new checks suites and the three backends tests |
| C. Stores | `state_locations`, `JsonBuildStore`, `ArtifactStore`, retention, clocks. | B1 types | `JsonBuildStoreTest`, `ArtifactStoreTest` |
| D. Runner and engine | `ProcessRunner`, `QtProcessRunner`, `GitRunner`, `SandboxRunner`, `SandboxProbe`, `BuildEngine` (plan, approve, start, cancel, artifact, recovery), `AurService::lookupInfo`, the fakes. | B, C | `test_holonight_packages_builds` with the fake runner; `RealUnitTest` where the host allows |
| E. Service and protocol | `holonight_packages_builds_protocol`, `Builds.xml`, `BuildsAdaptor`, `BuildsService`, `BuildHost`, `DBusUserUnitManager`, `BuildWiring`, `AurSource` text changes, `Sources.xml` comment, CMake and install lines. | D | `PackagedBuildsDbusTest`, `BuildsWireTest`, `BuildsServiceTest` on a private bus |
| F. GUI data layer | `BuildPipelinePort`, `BuildFlow`, `DBusBuildsClient`, `BuildsController`, the three models, `DBusTransactionService` (`PrepareLocalPlan`, option), `TransactionController::requestPlan`, `ExternalUpdatesModel` action role, `PackagesApplication` wiring, `FakeBuildsClient`. | A1 (helper wire), E | `BuildFlowTest`, `BuildsControllerTest`, `DBusBuildsClientTest`, model tests |
| G. QML | `qml/builds/*`, the actions in Explore, Installed and Updates pages, `BuildIndicator`, `WorkspaceWindow`; runtime acceptance in both styles; `task qml-lint`, policy fixtures. | F | `RuntimeBuilds*` in `runtime_controls_Holonight` and `runtime_controls_Fusion` |
| H. Policy, documentation, release | rules B-001 to B-009 with fixtures, ctest `build_runner_not_in_gui`, README sections (`apps/packages`, `apps/helper`, user documentation), `AGENTS.md` process-boundary paragraph, `tests/policy/test_build_docs.py`, `task check`, `task check:integration`, the VM gate and its record. | A to G | `task layering-check`, `task check`, `task check:integration`, the manual gate |

Rationale: group A is the only change to a privileged process, so it comes first, is tested on fixture roots alone, and is published before any consumer references it. B and C are pure and need no process. D is the first code that spawns anything and is tested through the fake runner before E exposes it on the bus. F needs the helper wire (A1) and the service (E) only through ports and fakes. G consumes the controller. H is last because the gates need everything.

## 15. Verification notes (proportional)

- After each group run `task format-check`, `task tidy`, `task layering-check` and `task test` (group G also `task qml-lint`). Run `task check` and `task check:integration` once on the final commit (REQ-C-013).
- Group A touches the helper: run `scripts/check-helper-artifacts.py` and `python3 -m unittest tests/policy/test_helper_artifacts.py` after each of its tasks.
- The real user manager and real `git` run in `test_holonight_packages_builds`; they skip with a printed reason on a host without a user manager or namespaces, and the container acceptance runs them with `HOLONIGHT_REQUIRE_USERNS=1` only where the image allows it (otherwise the VM gate covers them, and the README records which).
- No test reaches a remote host; `file://` fixtures, loopback, fakes and fixture roots only (REQ-C-007, REQ-C-008).
- A change to this design that moves a component between targets, adds a D-Bus member, adds a helper code, or changes a field of a JSON schema needs this document updated in the same commit. Phase 4a documents are not edited (REQ-C-006).

### Review follow-up acceptance

The build slot covers the asynchronous AUR lookup, review, build, and install handoff. A ready artifact blocks another build of its pkgbase. State notifications and external side effects follow successful persistence. Official dependency targets use pacman.conf order and the exact package the helper would select for each bare name. An incompatible package reports its dependency and repository.

On reconnect, the GUI restores an active build before a ready artifact. When neither exists, the indicator offers the newest completed build with a retained log. Ready and result pages load logs through `Attach`.
