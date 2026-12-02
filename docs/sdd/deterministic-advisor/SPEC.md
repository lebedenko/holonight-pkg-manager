# Deterministic update advisor (Phase 5a) — SPEC (HoloNight Packages)

Status: Draft, 2026-12-01. Requirements are written in EARS. This SPEC states what the advisor must report and how each requirement is verified. It does not fix classes, file layouts, wire field names or the internal structure of the rule engine; those belong to Design. Open items that Design must settle are listed under "Open questions" and do not change any requirement.

Template labels: **[U]** Ubiquitous, **[E]** Event-driven, **[S]** State-driven, **[O]** Optional feature, **[X]** Unwanted behaviour (the "If…, then…" template). Requirement IDs: `REQ-F` functional, `REQ-NF` non-functional, `REQ-C` constraints.

## Overview

HoloNight Packages changes packages through the privileged helper `holonight-package-helper`. Today the app does not tell the user what a change means for the running system. After an update, the user cannot tell whether a restart, a logout, a reboot or a manual step is needed, and a `.pacnew` file or a failed hook is visible only in the pacman log.

This feature is Phase 5a of the roadmap in `docs/ideas/01-high-level-project-idea.md`: a deterministic advisor. It turns evidence into a report with a level, findings and tasks. It has two reports for each transaction:

- A **pre-report**, shown before the user confirms a change, that states what the change is expected to require.
- A **post-report**, shown on the result page after the change, that states what was observed.

The advisor is advisory only. It never blocks, delays or changes a transaction. It does not use a language model. Arch News matching is Phase 5b and will later add rule inputs to the model defined here.

The feature has four parts:

- The pure advisor library `src/advisor`: rules, the report model and the aggregation of levels. It performs no I/O.
- Fact collectors in `src/platform`: they read the running system (processes, loaded modules, systemd units, the local package database, the running kernel) unprivileged, in the GUI process, behind injectable roots.
- Execution facts from the helper: `.pacnew` and `.pacsave` paths and hook or scriptlet failures, which exist only while the transaction runs. They are carried in an additive, versioned field of the helper's D-Bus result.
- The `AdvisorCard` composite on the Updates preview, the package confirm page and the transaction result page.

## Scope

In scope:

- The advisor library `src/advisor` as a static library, its normalized change list, its HostFacts input, its report model and its aggregation of levels.
- The rule catalogue K1, K2, G1, B1, NoSafeRestart, L1, U1 (pre-transaction) and P1 to P5 and U1 (post-transaction), as defined in this SPEC.
- The fact collectors in `src/platform`: the process and map scan, the loaded-module and version reads, the systemd port, the local file lists and dependency pins, the running kernel identity, and the coverage notes.
- The helper's execution facts and the additive wire field that carries them.
- The baseline taken at Apply and compared after the transaction.
- The `AdvisorCard` composite in `qml/advisor/`, its placement on three pages, and the "Last update report" entry of the Updates page.
- Timing limits for the pre-report, the baseline and the collectors.

## Non-goals

- Arch News fetching or matching. This is Phase 5b. Phase 5a only keeps the model open for it (REQ-F-008).
- AI summaries, evidence-linked prose and any language model. This is Phase 6.
- AUR packages and foreign packages.
- Action buttons on the advisor card: reboot, log out through logind, restart a service, merge a `.pacnew` file. The card only reports.
- A privileged process scan. Collectors read only what an unprivileged user can read.
- Persisting reports, or a "reboot pending" state that survives an app restart.
- Shell notifications and any change to `holonight-packaged`.
- Use of the `.files` sync database. Pre-report matching uses the local database only.
- Blocking, delaying or gating a transaction on an advisor result.
- Rules for ecosystems other than the official Arch repositories.

## Glossary

- **Change**: one normalized entry of the transaction being reviewed. It has a package name, an old version, a new version (either may be empty when it does not apply) and a kind: `install`, `upgrade`, `remove` or `replace`. For `replace`, the name is the installed package, and the package that takes over is recorded with the change.
- **HostFacts**: the read-only snapshot of the system that the collectors produce for one report. It holds the running kernel identity, the loaded modules, the local file lists and dependency pins of the packages in the change set, the user's process maps, the systemd unit states and the coverage notes.
- **Execution facts**: the facts that only the helper can observe while a transaction runs: `.pacnew` and `.pacsave` paths, hook or scriptlet failures, and whether libalpm's commit began. They are not computed by the advisor.
- **Commit began**: the helper called `alpm_trans_commit`, so the system may have changed. It is a boolean of the execution facts. It is true for `Succeeded`, for `Failed` after that call (including `UpgradePartiallyApplied`) and for a `Cancelled` that ended a commit already begun. It is false for refusals and failures before the commit (`NotAuthorized`, `PlanExpired`, `PlanChanged`, `Busy`, prepare, download and verification failures).
- **Baseline**: the failed systemd units, the user's process set and maps, and the old local file lists of the changed packages, captured at Apply, before the transaction starts (REQ-F-042).
- **Pre-report**: the report produced from the changes and HostFacts before the transaction. Its finding titles begin with `Expected:`.
- **Post-report**: the report produced after the transaction from the changes, HostFacts, the baseline and the execution facts. Its finding titles begin with `Detected:`.
- **Level**: one of the seven action levels, in order: None, Restart application, Restart affected services, Log out and back in, Reboot recommended, Reboot strongly recommended, Manual intervention required.
- **Finding**: one reported statement with a level, a title, an explanation and structured evidence (rows of label and value). A finding is either at one of the seven levels or of severity info.
- **Info finding**: a finding of severity info. It is shown but does not raise the overall level.
- **Overall level**: the highest level of the findings of a report, or None when it has no finding at one of the levels.
- **Task**: an item the user may need to do, for example a copyable `.pacnew` path. A task does not raise the overall level.
- **Coverage note**: a statement of what the advisor could not inspect, with its reason, for example "no system bus" or "N processes not inspected".
- **Coverage**: full when no coverage note exists for the report, partial otherwise.
- **Running kernel**: the kernel the system booted, identified by the module directory `/usr/lib/modules/$(uname -r)` and its `pkgbase` file.
- **Kernel package**: a package that the rules treat as a kernel package. The identification method is an open question (OQ-A4).
- **Loaded-module package**: a changed package whose local file list contains a kernel module (`.ko`, `.ko.*`) under `/usr/lib/modules/`, or a DKMS tree `/usr/src/<name>-<ver>/dkms.conf`, where the module is currently loaded (REQ-F-011, REQ-F-012).
- **Lock group**: a loaded-module package together with the packages it depends on through an exact `=` version pin (REQ-F-013).
- **Exact pin**: a dependency written with `=` and a version, for example `nvidia-utils=620.73.04`.
- **Local file list**: the list of files of a package in the local pacman database. The sync database `.files` files are never used for this purpose.
- **Hook bracket**: the sequence of libalpm events in which a hook's start event is followed by an error log event and then its done event (REQ-F-030). libalpm has no scriptlet start or done event, so the bracket of a scriptlet is the package operation (`PACKAGE_OPERATION_START` to `PACKAGE_OPERATION_DONE`) inside which libalpm runs the package's scriptlets.
- **Irreducible list**: a fixed, documented list of package names whose change always raises a level. It is accepted as known fragility (REQ-C-006).
- **Injectable root**: a directory path given to a collector in place of the host's `/proc`, `/sys`, `/usr/lib/modules` or `/usr/src`, so that tests use a fixture tree. The four roots are `procRoot`, `sysRoot`, `modulesRoot` and `srcRoot` (the last holds the `dkms.conf` files).
- **Systemd port**: the interface through which the collectors ask the system manager and the user manager for unit states. It is defined in `src/platform`; its D-Bus implementation is a read-only adapter in the application layer. Tests use a fake port.
- **Developer host**: the developer's Arch Linux machine on which the timing limits and the live read-only check are measured.
- **VM hn-transactions-sdd**: the virtual machine used for the manual release gate, restored from the snapshot `upgrade-gates-ready-2026-11-27`.

## Requirements

### 1. Advisor engine and report model

### REQ-F-001: Pure advisor function [U]
**Statement:** The advisor library shall provide one function that takes the normalized changes, the HostFacts, an optional baseline and optional execution facts, and returns one AdvisorReport. The library shall perform no file, process, D-Bus, clock or network access.
**Acceptance criteria:**
- The GTests of the engine run the function with fixture inputs only and pass with the collectors and the systemd port absent from the test binary.
- A policy fixture for `task layering-check` fails when a source file under `src/advisor` includes a Qt, libalpm or file-system header (`<filesystem>`, `<fstream>`, `<QFile>`, `<alpm.h>`).

### REQ-F-002: Normalized changes [U]
**Statement:** The advisor shall accept changes with a package name, an old version, a new version and a kind of `install`, `upgrade`, `remove` or `replace`, and shall apply the rules of this SPEC to each kind as the rule states.
**Acceptance criteria:**
- A GTest passes one change of each of the four kinds with fixture versions and asserts that each change is represented in the report with its name and kind in its evidence where a rule cites it.
- A GTest with a change of kind `install` whose package is not in the local database yields no finding that depends on the local file list (REQ-F-020).

### REQ-F-003: Seven levels and overall level [U]
**Statement:** The advisor shall define the seven action levels in the order None, Restart application, Restart affected services, Log out and back in, Reboot recommended, Reboot strongly recommended, Manual intervention required. The overall level of a report shall be the highest level of its findings, and None when it has no finding at one of the levels.
**Acceptance criteria:**
- A GTest asserts the order of the seven levels as listed.
- A GTest with findings at Restart application and Reboot recommended yields the overall level Reboot recommended. A GTest with no findings yields None.

### REQ-F-004: Findings with evidence and info severity [U]
**Statement:** Each finding shall carry a level or the severity info, a title, an explanation and evidence rows of a label and a value. An info finding shall be shown but shall not raise the overall level.
**Acceptance criteria:**
- A GTest with one info finding and one Restart application finding yields the overall level Restart application, and the info finding is present in the report with its evidence rows.
- A GTest with one info finding and no other finding yields the overall level None.

### REQ-F-005: Tasks do not raise the level [U]
**Statement:** A task of a report shall be listed with its text and shall not change the overall level.
**Acceptance criteria:**
- A GTest with two `.pacnew` task entries and no finding yields two tasks and the overall level None.

### REQ-F-006: Coverage notes propagate to the report [U]
**Statement:** Each coverage note produced by a collector or by the systemd port shall be carried into the report's coverage notes, and the report's coverage shall be partial whenever at least one coverage note exists.
**Acceptance criteria:**
- A GTest with a HostFacts that records the coverage note "no system bus" yields a report whose coverage notes contain that text and whose coverage is partial.
- A GTest with a HostFacts that has no coverage note yields full coverage.

### REQ-F-007: Headline wording [U]
**Statement:** When the overall level is not None, the report headline shall read the name of the overall level. When the overall level is None, the headline shall read "No action needed" with full coverage, and "No action detected" with partial coverage, whether or not the report has info findings; info findings are still listed on the card. Finding titles shall begin with "Expected:" in a pre-report and with "Detected:" in a post-report.
**Acceptance criteria:**
- GTests cover the four combinations of zero findings with full or partial coverage, and of pre-report and post-report titles, and assert the exact headline strings and title prefixes.
- GTest: a report with only an info finding and full coverage has the headline "No action needed" and still holds the info finding.

### REQ-F-008: Report model accepts a later rule input [U]
**Statement:** The report model shall accept a rule input whose finding is at level Manual intervention required, with no change to the report structure, so that the Arch News rule of Phase 5b can add findings as another input.
**Acceptance criteria:**
- A GTest adds one synthetic finding at Manual intervention required through the rule-input seam, without changing the report type, and asserts that the overall level becomes Manual intervention required and that the finding's evidence rows are kept.

### 2. Pre-transaction rules

### REQ-F-009: Kernel rule K1 [E]
**Statement:** When a change upgrades or removes the package that owns the running kernel, the advisor shall report a finding at level Reboot recommended. The running kernel is identified by the `pkgbase` file of the module directory `/usr/lib/modules/$(uname -r)`. The finding's evidence shall state the running version and the new version, and shall state that the module directory of the running kernel will disappear, so that module loading and hot-plug stop working until reboot.
**Acceptance criteria:**
- GTest positive: a fixture HostFacts whose running kernel `pkgbase` is `linux`, with a change that upgrades `linux`, yields a Reboot recommended finding whose evidence contains the running and the new version.
- GTest positive: the same HostFacts with a change that removes `linux` yields the same level.
- GTest negative: a change that upgrades only `vim` yields no K1 finding.
- Collector fixture-tree test: a `modulesRoot` fixture containing one release directory with `pkgbase` `linux` resolves the running kernel's package to `linux`.

### REQ-F-010: Other kernel packages are information only [E]
**Statement:** When a change affects a kernel package other than the package owning the running kernel, the advisor shall report an info finding and shall not raise the overall level.
**Acceptance criteria:**
- GTest: a fixture with the running kernel `linux` and a change that upgrades `linux-lts` yields one info finding, and the overall level is None.

### REQ-F-011: Loaded-module packages [E]
**Statement:** When a changed package is a loaded-module package, the advisor shall recognize it. A module counts as loaded when it appears in `/proc/modules`. A module file is a file in the package's local file list under `/usr/lib/modules/` whose name is `.ko` or `.ko.*`. A DKMS tree is a file of the local file list at `/usr/src/<name>-<ver>/dkms.conf`.
**Acceptance criteria:**
- GTest positive: a change of package `nvidia-open` whose local file list contains `usr/lib/modules/<rel>/extra/nvidia.ko.zst`, with `nvidia` in the fixture `/proc/modules`, is recognized as a loaded-module package.
- GTest negative: the same package with the module not in `/proc/modules` is not recognized, and no G1 finding is produced for it.
- Collector fixture-tree test: a `procRoot` fixture with a `modules` file reads the loaded module names.

### REQ-F-012: DKMS tree detection [E]
**Statement:** When a changed package's local file list contains `/usr/src/<name>-<ver>/dkms.conf` and the module built from that tree is loaded, the advisor shall recognize the package as a loaded-module package in the same way as REQ-F-011.
**Acceptance criteria:**
- GTest positive: a fixture change whose local file list contains `usr/src/example-1.0/dkms.conf`, with the module of that tree loaded in the fixture `/proc/modules`, yields a loaded-module package.
- GTest negative: the same change with the module not loaded yields no loaded-module package.
- Collector fixture-tree test: a `sysRoot` fixture with the module's `version` file under `module/<name>/version` gives the version for the evidence row of the finding.
- Collector fixture-tree test: a `srcRoot` fixture with `<name>-<ver>/dkms.conf` gives the module names of the tree (`BUILT_MODULE_NAME[n]`, replaced by `DEST_MODULE_NAME[n]` when present, else `PACKAGE_NAME`).

### REQ-F-013: Lock group of a loaded-module package [E]
**Statement:** When a loaded-module package depends on another package through an exact `=` pin, that other package shall join its lock group. When any package of a lock group changes, the advisor shall report a finding at level Reboot strongly recommended. The finding's evidence shall state the loaded module, the value of `/sys/module/<m>/version` when that file is present, and the new version.
**Acceptance criteria:**
- GTest positive: a fixture where `nvidia-open` depends on `nvidia-utils=620.73.04`, with `nvidia-utils` in the change set, yields a Reboot strongly recommended finding that names `nvidia-utils` and `nvidia-open`.
- GTest negative: a loaded-module package whose dependency is not an exact `=` pin (for example `nvidia-utils>=620`) does not pull that dependency into the lock group.
- Live read-only host check: a synthetic plan "upgrade nvidia-open", computed against the real `/proc` and `/sys` of the developer host and not executed, yields a Reboot strongly recommended finding whose evidence cites `/sys/module/nvidia/version` with the value that file holds at the time of the check (`620.73.04` when this SPEC was written).
- No GPU vendor name appears in the rule code: a grep of the non-test sources of `src/advisor` and `src/platform` for GPU vendor and driver names (`nvidia`, `nouveau`, `radeon`, `amdgpu`, `i915`) returns no match. (CPU microcode names such as `intel-ucode` belong to REQ-F-015 and are not GPU vendor names.)

### REQ-F-014: In-tree modules are not loaded-module packages [U]
**Statement:** The advisor shall not treat a kernel package as a loaded-module package because it ships in-tree modules. In-tree modules shall be covered by the rules K1 and P5 only.
**Acceptance criteria:**
- GTest: a fixture with the running kernel `linux`, a change that upgrades `linux`, and `amdgpu` loaded from the `linux` package's file list yields exactly one finding, the K1 finding, and no G1 finding.

### REQ-F-015: Firmware and microcode rule B1 [E]
**Statement:** When a change includes `intel-ucode`, `amd-ucode`, or a package whose name starts with `linux-firmware`, the advisor shall report a finding at level Reboot recommended. The list of names shall be one documented constant in the source, and the package names shall match exactly, apart from the `linux-firmware` prefix.
**Acceptance criteria:**
- GTests: a change of `intel-ucode`, a change of `amd-ucode`, and a change of `linux-firmware-amdgpu` each yield a Reboot recommended finding.
- GTest negative: a change of `vim` and a change of `intel-ucode-extra` each yield no B1 finding.
- A grep of the source returns exactly one definition of the list, and the definition carries a comment that names this SPEC and calls the list a known fragility.

### REQ-F-016: Message bus rule NoSafeRestart [E]
**Statement:** When a change includes `dbus` or `dbus-broker`, the advisor shall report a finding at level Reboot recommended. The list of names shall be one documented constant in the source, and the names shall match exactly.
**Acceptance criteria:**
- GTests: a change of `dbus-broker` alone and a change of `dbus` alone each yield a Reboot recommended finding.
- GTest negative: a change of `dbus-broker-units` yields no NoSafeRestart finding.
- A grep of the source returns exactly one definition of the list, with a comment that names this SPEC and calls the list a known fragility.

### REQ-F-017: Running processes that map a changed package, rule L1 [E]
**Statement:** When the user's own processes map a file of a changed package, according to the local file lists and their `/proc/<pid>/maps` files, the advisor shall report a finding at level Restart application that names each such process. Only processes of the current user shall be inspected.
**Acceptance criteria:**
- GTest positive: a `procRoot` fixture with a process of the current user that maps `usr/lib/libfoo.so.1` of a changed package yields a Restart application finding that names the process ID and name.
- GTest negative: a fixture process that maps no file of a changed package yields no L1 finding.
- Collector fixture-tree test: a `procRoot` fixture with a process owned by another uid is not inspected and is not named.

### REQ-F-018: Escalation to log out and back in, rule L1 [S]
**Statement:** While essentially every inspected process of the current user maps a file of a changed package, the advisor shall report Log out and back in instead of Restart application. The threshold is recorded by Design (OQ-A6).
**Acceptance criteria:**
- GTest: a fixture in which every inspected process maps the package yields Log out and back in.
- GTest: a fixture in which one process among fifty maps the package yields Restart application.
- The threshold is a named constant whose value Design records in its document, and the GTests above use the boundary values of that constant.

### REQ-F-019: Service restart rule U1 before the transaction [E]
**Statement:** When a changed package ships a systemd unit file in a system or user unit directory, and that unit is active in the system manager or the user manager, the advisor shall report a finding at level Restart affected services that names each active unit.
**Acceptance criteria:**
- GTest positive: a fake systemd port that reports `example.service` as active, with a changed package whose local file list contains `usr/lib/systemd/system/example.service`, yields a Restart affected services finding naming `example.service`.
- GTest negative: the same unit reported inactive yields no U1 finding.
- Collector fixture-tree test: the systemd port is queried for both the system and the user manager and the user manager answer is taken unprivileged.

### REQ-F-020: Pre-transaction intersections use the local database only [U]
**Statement:** The advisor's pre-transaction intersections of changed packages with files, modules and units shall use the local file lists of the local database only. A package that is being installed and is not yet in the local database shall not match any intersection.
**Acceptance criteria:**
- GTest: a change of kind `install` of a new package whose local file list would contain a loaded module, with no local database entry, yields no G1 and no L1 finding.
- GTest: a change of kind `upgrade` of an installed package uses the installed package's local file list for the same intersections.
- Collector fixture-tree test: a fixture local database and a fixture `.files` sync database with different file lists produce the findings of the local database only.

### REQ-F-056: Local package database coverage [X]
**Statement:** If the local database directory, its version marker, or required package data cannot be read, then the advisor shall record a coverage note while leaving the database untouched.
**Acceptance criteria:**
- Fixture tests leave a writable database tree untouched when `local/` or `ALPM_DB_VERSION` is absent.
- A fixture with an unreadable package file list produces a package data error.

### 3. Post-transaction rules

### REQ-F-021: Created configuration files, rule P1 [E]
**Statement:** When the helper reports a `.pacnew` or `.pacsave` path as created, the advisor shall list that path as a task. The task shall be copyable. It shall not raise the overall level.
**Acceptance criteria:**
- GTest: execution facts with two `.pacnew` paths yield two tasks and no finding at a level.
- Helper fixture-root transaction test: a fixture whose backup file is modified before an upgrade yields one `.pacnew` path in the execution facts of the wire result (REQ-F-031).

### REQ-F-022: Failed hook or scriptlet, rule P2 [E]
**Statement:** When the execution facts record a failed hook or a failed scriptlet, the advisor shall report a finding at level Manual intervention required that names the hook or the package.
**Acceptance criteria:**
- GTest: execution facts with one failed hook yield a Manual intervention required finding that names that hook.
- GTest: execution facts with one failed scriptlet of package `example` yield a Manual intervention required finding that names `example`.
- GTest: execution facts with no failure yield no P2 finding.

### REQ-F-023: Wording for initramfs and bootloader hooks [E]
**Statement:** When a failed hook is classified as an initramfs or bootloader hook, the finding of REQ-F-022 shall state in its explanation "do not reboot until fixed". A failed hook that is not so classified shall not carry that sentence. The method of classification is an open question (OQ-A5).
**Acceptance criteria:**
- GTest: a failed hook whose fixture classification is initramfs yields an explanation that contains "do not reboot until fixed".
- GTest: a failed hook whose fixture classification is generic yields an explanation that does not contain that sentence.

### REQ-F-024: Failed units, newly failed and pre-existing, rule P3 [E]
**Statement:** When a unit appears in the post-transaction failed set and was absent from a successful baseline query of the same manager, the advisor shall name it in a Restart affected services finding. If the baseline query for a manager was unavailable, then the advisor shall show its failed units as informational with unknown prior state. A failed unit present in the baseline can appear as pre-existing evidence in a restart finding.
**Acceptance criteria:**
- GTest: a baseline with `a.service` failed and a post state with `a.service` and `b.service` failed yields a Restart affected services finding that names `b.service` as newly failed and lists `a.service` as pre-existing.
- GTest: a baseline and a post state with the same failed units yield no P3 finding.
- GTest: an empty successful user baseline and an unavailable system baseline yield a restart finding for a newly failed user unit and an informational finding for a failed system unit.

### REQ-F-025: Mappings of replaced files, rule P4 [E]
**Statement:** When a process of the current user gains a `(deleted)` map of a path in the pre-transaction file list of a package in the helper's actual changed list, the advisor shall name the process in a Restart application finding. If a required old list is unavailable, then the advisor shall record a coverage note for that package.
**Acceptance criteria:**
- Collector fixture-tree test: a `procRoot` fixture with a `(deleted)` map of a replaced file of a changed package yields a Restart application finding naming the process.
- GTest negative: deleted mappings for a newly installed file, an unchanged package in a partial upgrade, or a path already deleted in the baseline yield no P4 finding.

### REQ-F-026: Kernel module directory gone, rule P5 [E]
**Statement:** When the advisor confirms that the running kernel’s module directory is missing after the transaction, it shall report a Reboot recommended finding. If a filesystem error prevents that determination, then the advisor shall record a coverage note. If the directory is present but its `pkgbase` cannot be read, then the advisor shall record a kernel ownership coverage note.
**Acceptance criteria:**
- Collector fixture-tree test: a `modulesRoot` fixture in which the running kernel's directory has been removed yields a Reboot recommended finding; with the directory present it yields none.
- GTest: a fixture HostFacts whose running kernel's module directory is absent yields the P5 finding with evidence naming the running release and the missing directory.

### REQ-F-027: Service restart rule U1 after the transaction [E]
**Statement:** After the transaction, the advisor shall apply the rule U1 again to the units of the changed packages and to the systemd port state at that time, and shall report active units with the same finding as before the transaction.
**Acceptance criteria:**
- GTest: a fake systemd port that reports `example.service` as active after the transaction yields a Restart affected services finding naming it, with the post-report title prefix of REQ-F-007.
- Manual VM gate (REQ-C-011): the post-report of the VM run names the unit of the active package.

### 4. Helper execution facts and wire

### REQ-F-028: Helper reports execution facts only [U]
**Statement:** The helper shall report only execution facts: the `.pacnew` and `.pacsave` paths that libalpm announces as created, the hook and scriptlet failures detected by REQ-F-030, and whether libalpm's commit began (`commit_started`, set immediately before the helper calls `alpm_trans_commit`). The helper shall not classify facts into levels and shall not compute an AdvisorReport.
**Acceptance criteria:**
- Helper fixture-root transaction test: the wire result of a fixture upgrade contains exactly the execution facts of that transaction and no other advisor field.
- Helper fixture-root transaction test: `commit_started` is true after a committed fixture transaction and after a fixture transaction whose commit fails, and false for a transaction refused or failed before the commit and for a cancel that wins before the commit.
- A grep of `apps/helper` and `src/transaction` for the advisor library's headers returns no match.

### REQ-F-029: Created `.pacnew` and `.pacsave` paths [E]
**Statement:** When libalpm emits `ALPM_EVENT_PACNEW_CREATED` or `ALPM_EVENT_PACSAVE_CREATED` during a committed transaction, the helper shall record the path of the file it names as an execution fact of that transaction.
**Acceptance criteria:**
- Helper fixture-root transaction test: a fixture upgrade of a package whose backup file was modified by the user records one `.pacnew` path, and the path equals the fixture file.
- Helper fixture-root transaction test: a fixture removal of a package with a modified backup file records one `.pacsave` path.

### REQ-F-030: Hook and scriptlet failures by bracketing [E]
**Statement:** When an `ALPM_LOG_ERROR` log event is emitted between the start event of a hook (`HOOK_RUN_START`, with the hook name) and its done event (`HOOK_RUN_DONE`), the helper shall record that hook as failed. An error log event between the start and the done of a package operation (`PACKAGE_OPERATION_START`, `PACKAGE_OPERATION_DONE`; libalpm has no scriptlet events) shall record a failed scriptlet for that package and operation. The helper shall not match the text of any message to detect a hook or scriptlet failure.
**Acceptance criteria:**
- Helper fixture-root transaction test, in the user-namespace executable `test_holonight_transaction_userns` (hooks and scriptlets need `chroot`; skipped where user namespaces are unavailable, required by `task check:integration`): a hook file in the fixture hook directory that exits non-zero is recorded as a failed hook in the wire result.
- Same executable: a post-install scriptlet of a fixture package that fails is recorded as a failed scriptlet of that package in the wire result.
- GTest of the bracketing state machine: an error log event outside every bracket, and a hook that finishes without error log events, record no failure.
- A grep of `apps/helper` and `src/transaction` for the text "command failed" returns no match: hook and scriptlet failure detection does not match log text. (Other uses of log text, such as the missing-key classification of the system upgrade, are not part of this requirement.)

### REQ-F-031: Additive, versioned execution-result field [U]
**Statement:** The execution facts shall be carried in a versioned, additive part of the helper's D-Bus interface. No existing argument of any method or signal shall change its meaning, its position or its D-Bus type signature. (A D-Bus struct is not extensible: appending a member to the existing `Execute` result struct changes its signature, so the facts travel as a new argument, a new signal or a new map entry.) The exact wire shape and the version number are open questions (OQ-A1).
When the active Execute call has both a decoded reply and execution facts from the matching plan and helper sender, the client shall complete the request with both. If a decoded reply arrives first and matching facts do not arrive within 50 ms, then the client shall complete with unreported facts. When a transport error arrives, the client shall complete immediately.

**Acceptance criteria:**
- A diff of the helper's introspection XML against the base commit shows only added lines; no existing `type` attribute changes. (This replaces the earlier rule Y-004 of `check-layering.py`, which forbade any change under `apps/helper/dbus`.)
- A wire round-trip test encodes a result with the new field and decodes it into the same facts.

### REQ-F-032: Absent execution facts decode as empty [U]
**Statement:** When a transaction result carries no execution facts, the GUI decoder shall produce empty execution facts and shall report no error.
**Acceptance criteria:**
- A wire round-trip test decodes a result without execution facts and asserts that the decoded execution facts are empty and that no decode error occurs.

### REQ-F-033: Execution facts are not written to disk [U]
**Statement:** The helper and the GUI shall keep the execution facts in memory for the lifetime of the transaction report, and shall not write them to any file.
**Acceptance criteria:**
- Helper fixture-root transaction test: after the result is received, the helper's scratch and state directories contain no file that holds the recorded `.pacnew` path or hook name. (libalpm's own pacman log line is not a write by the helper or the GUI.)

### 5. Collectors and baseline

### REQ-F-034: Collectors run in the GUI process, unprivileged, with injectable roots [U]
**Statement:** The fact collectors shall live in `src/platform` and shall run unprivileged in the GUI process. Each collector shall take its inputs from the injectable roots `procRoot`, `sysRoot`, `modulesRoot` and `srcRoot`, and from the systemd port. No collector shall call the helper or a privileged operation.
**Acceptance criteria:**
- Collector fixture-tree test: a full HostFacts collection with the four roots set to a fixture tree under a temporary directory produces the expected HostFacts.
- A grep of `src/platform` for helper client calls and privilege escalation returns no match.

### REQ-F-035: Collectors run off the GUI thread [E]
**Statement:** When the GUI starts a collection, the collectors shall run on a worker thread, and not on the main application thread.
**Acceptance criteria:**
- GTest: a counting collector seam records the thread of each collector call, and no recorded thread is the main application thread.

### REQ-F-036: Each collector fails independently into a coverage note [X]
**Statement:** If one collector or the systemd port fails, then the advisor shall record a coverage note for that collector, shall keep the findings of every other rule, and shall not show an error dialog. A rule that cannot be evaluated shall never be dropped silently: its coverage note states what could not be inspected.
**Acceptance criteria:**
- GTest: with the process collector failing, the K1 and B1 findings of the same fixture are still produced, and the report carries a coverage note for the process collector.
- Runtime QML acceptance: the advisor card with a failing collector shows the coverage note and no error dialog is open.

### REQ-F-037: Unreadable or vanishing process [X]
**Statement:** If a process directory disappears or its maps file cannot be read during the scan, then the collector shall skip that process, count it as not inspected, and report the count in a coverage note.
**Acceptance criteria:**
- Collector fixture-tree test: a `procRoot` fixture with one process directory whose `maps` file is missing and one vanishing directory yields a coverage note that reports two processes not inspected, and the other processes are still inspected.

### REQ-F-038: Missing module version file [X]
**Statement:** If `/sys/module/<m>/version` is absent for a loaded module, then the advisor shall still report the finding of REQ-F-013 or REQ-F-012, and shall omit only the version evidence row. It shall not record an error.
**Acceptance criteria:**
- Collector fixture-tree test: a `sysRoot` fixture without the module's `version` file yields the lock-group finding with no version row and no error.

### REQ-F-039: Unreadable module tree [X]
**Statement:** If `/sys/module` under the `sysRoot` cannot be read, then the advisor shall record a coverage note stating that the module versions were not inspected.
**Acceptance criteria:**
- Collector fixture-tree test: a `sysRoot` fixture with an unreadable `module` directory yields a coverage note that names the module versions.

### REQ-F-040: No system bus [X]
**Statement:** If the system manager cannot be reached through the systemd port, then the advisor shall record a coverage note stating that no system bus was available, and shall not report a U1 or P3 finding for the system manager. The user manager checks shall still run.
**Acceptance criteria:**
- GTest with a fake systemd port that has no system bus and an active user unit: the report has the coverage note "no system bus" and a U1 finding for the user unit, and no finding for a system unit.

### REQ-F-041: Container without systemd [X]
**Statement:** If the system has no systemd manager, then the advisor shall perform no unit query, shall record a coverage note stating that systemd is not available, and shall report no U1 or P3 finding.
**Acceptance criteria:**
- GTest with an absent systemd port yields a coverage note about systemd, and no U1 or P3 finding.

### REQ-F-042: Baseline captured at Apply [E]
**Statement:** When the user applies a transaction, the application shall capture the baseline, which is the set of failed systemd units, the set of processes of the current user with their maps, and the old local file lists of the changed packages, before the transaction starts. The baseline shall be taken from the same collectors as the pre-report.
**Acceptance criteria:**
- GTest with a fake systemd port and a `procRoot` fixture: the captured baseline equals the fixture's failed units and process set, and holds the old file lists of the changed packages from the fixture local database.
- Runtime QML acceptance: the Apply action records the baseline capture before the fake helper client receives the request.

### 6. Pre-report and post-report flow

### REQ-F-043: Pre-report starts asynchronously when the page opens [E]
**Statement:** When the confirm page or the upgrade preview page opens, the application shall start the pre-report asynchronously, and the advisor card shall show "Analysing…" until the report is ready.
**Acceptance criteria:**
- Runtime QML acceptance with a fake advisor that is blocked: the card shows "Analysing…" and no finding, and when the fake advisor is released the card shows the report.

### REQ-F-044: Apply never waits for the advisor [U]
**Statement:** The Apply action shall never wait for the pre-report. If the user applies before the pre-report is ready, then the application shall abandon the analysis and discard its result.
**Acceptance criteria:**
- Runtime QML acceptance with a blocked fake advisor: the Apply action sends the transaction request to the fake helper client at once.
- GTest: a late pre-report result that arrives after the transaction has been requested is discarded and does not change the card.

### REQ-F-045: Pre-card is hidden when there is nothing to show [S]
**Statement:** While the pre-report is ready and has zero findings and full coverage, the advisor card on the confirm page and on the upgrade preview page shall be hidden. In every other state the card shall be shown.
**Acceptance criteria:**
- Runtime QML acceptance with a fake pre-report of zero findings and full coverage: the card is not visible.
- Runtime QML acceptance with a fake pre-report of zero findings and one coverage note: the card is visible with the text "No action detected".

### REQ-F-046: Post-report after helper completion [E]
**Statement:** When the helper completes a transaction whose commit began (outcome `Succeeded`, or `Failed` or `Cancelled` with `commit_started`, including `UpgradePartiallyApplied`), the result page shall show the outcome at once, and the post-report shall fill in the advisor card asynchronously after the result is received. A refusal or failure before the commit starts no post-report.
**Acceptance criteria:**
- Runtime QML acceptance with a blocked post-report: the result page shows the outcome text and the card shows "Analysing…".
- Runtime QML acceptance after the post-report is released: the card shows the report.

### REQ-F-047: Result page shows the advisor card when the commit began [U]
**Statement:** The transaction result page shall always show the advisor card when the commit began, including when the post-report has zero findings and full coverage, in which case the headline is "No action needed". On a failed or cancelled result the card shall sit below the existing failure text. When no commit began, the result page shall not show the card.
**Acceptance criteria:**
- Runtime QML acceptance with a post-report of zero findings and full coverage: the result page shows the card with the text "No action needed".
- Runtime QML acceptance with a failed result whose facts say the commit began: the card is shown below the failure text. With a refusal (`NotAuthorized`, `PlanExpired`) or a result without `commit_started`: no card is shown.

### REQ-F-048: Post-report is kept in memory and reopenable [S]
**Statement:** While the application runs, the most recent post-report shall be kept in memory and shall be reopenable from the Updates page through the action "Last update report". After the application restarts, no post-report shall be available.
When the reopened report opens, the popup shall take keyboard focus and keep Close within the overlay. While visible toolbar controls fit at their preferred widths, the Updates page shall keep Last update report on the first row. When their widths exceed the toolbar width, the Updates page shall move Last update report to the right edge of a second row.

**Acceptance criteria:**
- Runtime QML acceptance with a fake post-report: the Updates page offers "Last update report", and activating it opens the report with its findings.
- GTest: a new instance of the report model after a simulated restart holds no report, and the report model writes no file (REQ-C-003).

### 7. Presentation

### REQ-F-049: AdvisorCard composite at the top of three pages [U]
**Statement:** The application shall provide an `AdvisorCard` composite in `qml/advisor/`, and shall place it at the top of the upgrade preview page, the transaction confirm page and the transaction result page.
**Acceptance criteria:**
- A QML test loads each of the three pages and finds one `AdvisorCard` instance above the page's first action.

### REQ-F-050: Collapsed card content [U]
**Statement:** The collapsed card shall show the level icon, the headline, one reason line and, when the report has more findings than the reason line shows, the text "+N more", where N is the number of further findings.
**Acceptance criteria:**
- Runtime QML acceptance with a fixture report of three findings: the collapsed card shows the headline, one reason line and the text "+2 more".

### REQ-F-051: Expanded card content and order [U]
**Statement:** The expanded card shall show the findings grouped by level, highest level first, each with its title, explanation and evidence rows. It shall then show the tasks, each with a copy action for its path. It shall then show the coverage notes in muted text. While the card is expanded, the details shall share one bounded, vertically scrollable list, with the summary and page actions outside it.
**Acceptance criteria:**
- Runtime QML acceptance with a fixture report of findings at three levels, two tasks and two coverage notes: the expanded card lists the groups in descending level order, then the tasks, then the coverage notes, and the text of each is present.
- A QML test activates the copy action of a task through its handler and asserts that the clipboard contains the task's path.

### REQ-F-052: Semantic painting by level [U]
**Statement:** The card shall paint None and info neutral, the restart levels with the notice role, the reboot levels with the warning role, and Manual intervention required with the error role. The colours shall come from the design tokens of the unified controls, not from literal values.
**Acceptance criteria:**
- A QML test for each of the seven levels asserts the role token of the level icon.
- A grep of `qml/advisor` for literal colour values returns no match.

### REQ-F-053: Advisory only: no action control [U]
**Statement:** The advisor card shall offer no action that reboots, logs out, restarts a service, merges a configuration file or changes a package. The advisor shall never disable the Apply action or any confirm action.
**Acceptance criteria:**
- A QML test enumerates the controls of the advisor card and asserts that none is bound to a reboot, logout, service, merge or transaction request.
- Runtime QML acceptance with a fake report at Manual intervention required: the Apply action of the confirm page stays enabled.

### REQ-F-054: Coverage notes are muted and not errors [U]
**Statement:** Coverage notes shall be shown in muted text, and shall not be shown as errors, warnings or dialogs.
**Acceptance criteria:**
- Runtime QML acceptance with a fake report that has a coverage note: the note element uses the muted role and no dialog is open.

### REQ-F-055: Card follows the unified controls conventions [U]
**Statement:** The `AdvisorCard` composite shall follow the conventions of `docs/sdd/unified-qtquick-controls/SPEC.md`, including qualified `QtQuick.Controls as Controls` imports and the qualification of instances, enums and attached properties.
**Acceptance criteria:**
- `task qml-lint` and the QML policy fixtures pass with the new files.

## Non-functional requirements

### REQ-NF-001: Pre-report time budget [E]
**Statement:** When the pre-report of a full `-Syu` preview runs on the developer host, including the collectors, the engine and the local database reads, the application shall finish it in at most one second of wall time.
**Acceptance criteria:**
- A timed run on the developer host, with the change set of a real full `-Syu` preview and the real `/proc` and `/sys`, has a median of five runs of at most 1000 ms. The timings are recorded in the change description.

### REQ-NF-002: Baseline time budget [E]
**Statement:** When the user applies a transaction, the baseline capture shall add at most 200 ms to the Apply action.
**Acceptance criteria:**
- A timed run on the developer host of the baseline capture, with real `/proc` and the system manager, has a median of five runs of at most 200 ms.

### REQ-NF-003: Set-based intersection [U]
**Statement:** The intersection of the changed packages' file lists with the process maps shall be computed from a set of the changed file paths, built once per report, so that its cost grows linearly with the number of maps.
**Acceptance criteria:**
- A GTest with a fixture of the developer host's process count and map count, and a change set of the size of a full `-Syu` preview, completes the L1 and P4 intersections within the budget of REQ-NF-001.

### REQ-NF-004: UI stays responsive during collection [U]
**Statement:** While the collectors and the engine run, the application event loop shall keep processing events, with no event waiting more than 50 ms.
**Acceptance criteria:**
- A timed run on the developer host starts a full `-Syu` pre-report while a 10 ms main-thread timer records its largest delivery delay; the largest delay is below 50 ms. The result is recorded in the change description; it is not a CTest gate, to avoid scheduler flakiness.

## Constraints

### REQ-C-001: Layering and ownership [U]
**Statement:** The feature shall keep the ownership and dependency direction of `AGENTS.md`. `src/advisor` shall be a static library, free of Qt and libalpm headers. `src/platform` shall hold the collectors and the systemd port. The application layer shall use the advisor through its public functions only.
**Acceptance criteria:**
- `task layering-check` passes with the policy fixtures of REQ-F-001.
- The CMake link check shows that the advisor library links no Qt or libalpm target.

### REQ-C-002: Advisory only; no package change [U]
**Statement:** The advisor and the collectors shall contain no D-Bus code and shall send no helper request. The only D-Bus use of the feature besides the helper signal is the read-only query of `org.freedesktop.systemd1` made by the systemd port's implementation in the application layer. The GUI and `holonight-packaged` shall not change packages, and the advisor shall not alter the transaction path.
**Acceptance criteria:**
- A policy fixture for `task layering-check` fails when a file under `src/advisor` or `src/platform` includes a Qt or D-Bus header, calls a helper client or a transaction function.
- A grep of the advisor and collector sources for helper client calls returns no match.

### REQ-C-003: No new persistent storage [U]
**Statement:** The feature shall add no persistent storage: no database, cache file, setting or file written by the advisor. The advisor's inputs are the system state read by the collectors and the helper's execution facts.
**Acceptance criteria:**
- A test that builds a pre-report and a post-report in a temporary directory shows the directory listing and file contents unchanged.
- A review of the change finds no new settings key and no new file path.

### REQ-C-004: Tests use fixture trees and never the host roots [U]
**Statement:** Tests of the advisor, the collectors and the UI shall read only fixture trees under a temporary directory through the injectable roots and the fake systemd port. Only the live read-only host check and the timing runs of REQ-NF-001 and REQ-NF-002 may read the host's `/proc` and `/sys`.
**Acceptance criteria:**
- Collectors have no default roots: every constructor takes `procRoot`, `sysRoot`, `modulesRoot` and `srcRoot` explicitly, and a grep of the advisor and collector tests finds no literal `/proc`, `/sys`, `/usr/lib/modules` or `/usr/src` root argument.
- The test run passes on a machine where the host `/sys/module/nvidia` is absent.

### REQ-C-005: Helper tests use a fixture root and no pointer or focus input [U]
**Statement:** The helper tests of the execution facts shall run only against a fixture root under a temporary directory, with `file://` repositories, and no advisor test shall automate pointer or focus input.
**Acceptance criteria:**
- The REQ-F-028 to REQ-F-030 tests assert that their root is under the temporary directory.
- A grep of the advisor, collector and helper test sources for pointer or focus automation (`QTest::mouse`, focus-based `QTest::keyClick`, or external input tools) returns no match.

### REQ-C-006: Irreducible lists are documented where they live [U]
**Statement:** The irreducible lists of REQ-F-015 and REQ-F-016, and the list of hook `Exec` words used to classify initramfs and bootloader hooks (REQ-F-023), shall be documented in the source file that holds them, with a comment that names the list, states that it is a known fragility, and refers to this SPEC.
**Acceptance criteria:**
- A grep of the source for the list constants shows each one with the comment, and the comment names this SPEC.

### REQ-C-007: holonight-packaged is unchanged [U]
**Statement:** The `holonight-packaged` service shall not change, and its D-Bus API shall gain no method or property for the advisor.
**Acceptance criteria:**
- A diff of `apps/packaged` against the base commit is empty, and the existing `holonight-packaged` tests pass unchanged.

### REQ-C-008: UI changes pass policy, runtime and QML checks [U]
**Statement:** Every UI change of this feature shall pass the policy fixtures, the dual-style runtime acceptance in the default Holonight style and in Fusion, and the existing QML tests.
**Acceptance criteria:**
- `task qml-lint` and the QML policy fixtures pass.
- The runtime acceptance of REQ-F-043 to REQ-F-054 passes in both styles, and the existing QML tests pass.

### REQ-C-009: Clean formatting and static analysis [U]
**Statement:** The C++ changes of this feature shall pass the pinned formatter check and clang-tidy with warnings as errors.
**Acceptance criteria:**
- `task format-check` and `task tidy` pass with no diagnostics.

### REQ-C-010: Helper changes pass integration checks [E]
**Statement:** When the helper change of this feature is committed, the repository shall pass `task check:integration`.
**Acceptance criteria:**
- `task check:integration` is green on the commit that contains the REQ-F-028 to REQ-F-032 change, with the user-namespace tests required and not skipped.

### REQ-C-011: Release gate in the VM [E]
**Statement:** When the feature is prepared for release, a manual VM run shall show the pre-report and post-report that the Verification section names, and the run shall be recorded in `apps/helper/README.md`.
**Acceptance criteria:**
- Manual VM gate in VM hn-transactions-sdd from the snapshot `upgrade-gates-ready-2026-11-27`: a real `-Syu` whose plan includes `linux`, an active unit's package, and a modified backup file. The pre-report shows K1 and U1. The post-report shows P5, U1 or P3, and a P1 path. The hook-failure path is covered only by the fixture test of REQ-F-030.
- The entry in `apps/helper/README.md` names the snapshot, the date, the packages and the observed findings.

### REQ-C-012: Focused GTest coverage [U]
**Statement:** Each engine, collector, presentation and helper requirement shall have a focused test that exercises the behaviour it states.
**Acceptance criteria:**
- The traceability table below names at least one test for every requirement of the functional and non-functional groups, and each named test exists in the change.

## Verification

Traceability of requirements to verification. "GTest" is a unit or component test under `tests/`. "Collector fixture-tree test" is a test of `src/platform` through injected roots and the fake systemd port. "Helper fixture-root transaction test" runs the helper against a fixture root under a temporary directory with `file://` repositories. "Wire round-trip test" encodes and decodes the D-Bus result. "Runtime QML acceptance" is the dual-style Holonight and Fusion run with `MockPackageSource` and an injected fake advisor. "Live read-only host check" computes a synthetic plan against the developer host without executing it. "Manual VM gate" is the VM run of REQ-C-011. "Policy fixture" is a fixture checked by `task layering-check` or `task qml-lint`.

| Requirement | Verification |
|---|---|
| REQ-F-001 | Policy fixture (`task layering-check`); GTest |
| REQ-F-002 | GTest (four change kinds) |
| REQ-F-003 | GTest (level order and aggregation) |
| REQ-F-004 | GTest (info severity) |
| REQ-F-005 | GTest (tasks) |
| REQ-F-006 | GTest (coverage propagation) |
| REQ-F-007 | GTest (headline and title prefixes) |
| REQ-F-008 | GTest (rule-input seam) |
| REQ-F-009 | GTest (K1 positive and negative); Collector fixture-tree test (`pkgbase`) |
| REQ-F-010 | GTest (K2 information only) |
| REQ-F-011 | GTest (loaded-module positive and negative); Collector fixture-tree test (`/proc/modules`) |
| REQ-F-012 | GTest (DKMS positive and negative); Collector fixture-tree test (`sysRoot` version, `srcRoot` `dkms.conf`) |
| REQ-F-013 | GTest (exact pin, non-exact pin); Live read-only host check (`nvidia-open`, `620.73.04`); grep check |
| REQ-F-014 | GTest (in-tree `amdgpu`) |
| REQ-F-015 | GTest (positive and negative); grep check (single definition) |
| REQ-F-016 | GTest (positive and negative); grep check (single definition) |
| REQ-F-017 | GTest (positive and negative); Collector fixture-tree test (other uid) |
| REQ-F-018 | GTest (escalation boundary values) |
| REQ-F-019 | GTest (fake port); Collector fixture-tree test (system and user manager) |
| REQ-F-020 | GTest (install of a new package); Collector fixture-tree test (local versus sync database) |
| REQ-F-056 | Local database fixture tests (absent database, absent version marker, missing or unreadable files) |
| REQ-F-021 | GTest (tasks); Helper fixture-root transaction test (`.pacnew`) |
| REQ-F-022 | GTest (failed hook, failed scriptlet, no failure) |
| REQ-F-023 | GTest (initramfs and generic classification) |
| REQ-F-024 | GTest (baseline versus post state) |
| REQ-F-025 | Collector fixture-tree test (`(deleted)` map); GTest (negative) |
| REQ-F-026 | Collector fixture-tree test (`modulesRoot`); GTest (evidence) |
| REQ-F-027 | GTest (fake port after transaction); Manual VM gate |
| REQ-F-028 | Helper fixture-root transaction test (exact facts, `commit_started`); grep check |
| REQ-F-029 | Helper fixture-root transaction test (`.pacnew` and `.pacsave`) |
| REQ-F-030 | Helper fixture-root transaction test in the userns executable (hook and scriptlet); GTest (bracketing state machine); grep check |
| REQ-F-031 | Wire round-trip test; diff of introspection XML |
| REQ-F-032 | Wire round-trip test (base-commit result) |
| REQ-F-033 | Helper fixture-root transaction test (directory snapshot) |
| REQ-F-034 | Collector fixture-tree test (full collection); grep check |
| REQ-F-035 | GTest (thread recording) |
| REQ-F-036 | GTest (failing collector); Runtime QML acceptance (coverage note, no dialog) |
| REQ-F-037 | Collector fixture-tree test (vanishing and unreadable process) |
| REQ-F-038 | Collector fixture-tree test (missing `version`) |
| REQ-F-039 | Collector fixture-tree test (unreadable module tree) |
| REQ-F-040 | GTest (fake port without system bus) |
| REQ-F-041 | GTest (absent systemd port) |
| REQ-F-042 | GTest (baseline contents incl. old file lists); Runtime QML acceptance (capture before request) |
| REQ-F-043 | Runtime QML acceptance (blocked fake advisor) |
| REQ-F-044 | Runtime QML acceptance (Apply not blocked); GTest (late result discarded) |
| REQ-F-045 | Runtime QML acceptance (hidden and visible states) |
| REQ-F-046 | Runtime QML acceptance (blocked post-report) |
| REQ-F-047 | Runtime QML acceptance ("No action needed", failed commit, no commit) |
| REQ-F-048 | Runtime QML acceptance ("Last update report"); GTest (restart holds no report) |
| REQ-F-049 | QML test (three pages) |
| REQ-F-050 | Runtime QML acceptance (collapsed content) |
| REQ-F-051 | Runtime QML acceptance (expanded order); QML test (copy action) |
| REQ-F-052 | QML test (seven role tokens); grep check |
| REQ-F-053 | QML test (control enumeration); Runtime QML acceptance (Apply enabled) |
| REQ-F-054 | Runtime QML acceptance (muted coverage note) |
| REQ-F-055 | `task qml-lint`; QML policy fixtures |
| REQ-NF-001 | Timed run on the developer host (real `/proc` and `/sys`) |
| REQ-NF-002 | Timed run on the developer host |
| REQ-NF-003 | GTest (developer host sizes, budget of REQ-NF-001) |
| REQ-NF-004 | Timed run on the developer host (event-latency probe) |
| REQ-C-001 | Policy fixture (`task layering-check`); CMake link check |
| REQ-C-002 | Policy fixture; grep check |
| REQ-C-003 | Test (directory and file snapshot); review |
| REQ-C-004 | Explicit-roots grep; run without host `/sys/module/nvidia` |
| REQ-C-005 | Helper fixture-root transaction test (root check); grep check |
| REQ-C-006 | grep check (comment and SPEC reference) |
| REQ-C-007 | Diff of `apps/packaged`; existing `holonight-packaged` tests |
| REQ-C-008 | `task qml-lint`; Runtime QML acceptance (both styles); existing QML tests |
| REQ-C-009 | `task format-check`; `task tidy` |
| REQ-C-010 | `task check:integration` |
| REQ-C-011 | Manual VM gate; entry in `apps/helper/README.md` |
| REQ-C-012 | Review of the traceability table against the test list |

## Risks

- **R-1 Hook and scriptlet failures depend on libalpm events.** REQ-F-030 assumes that libalpm emits the error log event between the hook or scriptlet start and done events. This must be verified early with the fixture transaction test. The fallback is the scriptlet output events plus the commit warning list. A fallback changes REQ-F-030 and needs a new decision, not a silent change.
- **R-2 L1 intersection cost.** A naive intersection of maps with file lists can exceed the budget of REQ-NF-001. REQ-NF-003 requires a set-based design.
- **R-3 No NVIDIA in the VM.** The VM gate of REQ-C-011 has no NVIDIA hardware. G1 real-hardware evidence comes only from the live read-only host check of REQ-F-013.
- **R-4 Accepted fragility of fixed lists.** The `dbus` and `dbus-broker` list and the microcode and firmware list are known to be incomplete or over-broad. They are accepted and documented (REQ-C-006). Their contents are not revised in Phase 5a.
- **R-5 Status of the running kernel.** The running kernel is read from the module directory of the running release. A system that has booted a kernel whose module directory is already removed can produce no K1 finding. The coverage note of REQ-F-036 covers the collector failure, but the gap itself is accepted.
- **R-6 Local database only.** REQ-F-020 means that a freshly installed package cannot be matched against running processes or units before the transaction. This is a known limit of the pre-report, not a defect.

## Open questions

These do not change any requirement. Design must settle them and record the answer in its own document.

- **OQ-A1 Wire shape and version bump.** The exact shape of the execution-facts field, its version number, and whether the single-package Execute and the PrepareUpgrade and system-upgrade results share the same field (REQ-F-031).
- **OQ-A2 Engine process.** The SPEC assumes that the pure engine runs in the GUI process, since the helper reports facts only (REQ-F-028). Design confirms this and records where the engine's inputs are assembled.
- **OQ-A3 Local file lists and dependency pins.** How the GUI obtains the local file lists and the exact pins: through the existing read-only ALPM backend, or through a new port method.
- **OQ-A4 Kernel package identity.** How a kernel package other than the running one is recognized for REQ-F-010 (for example through `pkgbase` files of other module directories, or through the package's `vmlinuz` file), and how the module directory of the running kernel is matched to a package.
- **OQ-A5 Initramfs and bootloader hook classification.** How a hook is classified as an initramfs or bootloader hook without a name list: its `Exec` target or its `Target` paths (for example `usr/lib/modules/*/vmlinuz` or `boot/*`) (REQ-F-023).
- **OQ-A6 L1 escalation threshold.** The share of inspected processes and the minimum count that trigger Log out and back in (REQ-F-018). The example of the synthesis is at least 90 % of inspected processes with a minimum count.
- **OQ-A7 HostFacts type ownership.** Whether the HostFacts type belongs to `src/domain` or to `src/advisor`.
- **OQ-A8 DKMS module name.** How the module name of a DKMS tree is derived for REQ-F-012 from the tree's `dkms.conf`, and what happens when the name does not match a loaded module.
- **OQ-A9 Unit types.** Which unit types beyond `.service` count as affecting units for REQ-F-019 (for example sockets, timers and mounts).

## Revision history

- 2026-12-01: DESIGN review: scoped the REQ-F-030 and REQ-F-013 greps; separated the systemd port interface from its D-Bus caller (REQ-C-002); added the old file lists to the baseline (glossary, REQ-F-042); added `srcRoot` as a fourth root (glossary, REQ-F-012, REQ-F-034, REQ-C-004); the scriptlet bracket is the package operation; info-only headline (REQ-F-007); `commit_started` execution fact and post-reports for every outcome where the commit began (REQ-F-028, REQ-F-046, REQ-F-047); userns executable for hook and scriptlet tests; third irreducible list (REQ-C-006); REQ-F-021 cross-reference fixed; `replace` change records the new package.

- 2026-12-01: orchestrator review: fixed cross-references, made the wire requirement signature-safe, unpinned the live NVIDIA version, dropped the pre-to-post K1 link from P5, replaced the host-root guard with explicit roots, moved the latency probe out of CTest.
- 2026-12-01: first draft. Decisions of the Stage 0 synthesis encoded as given: the 5a and 5b split, the pure engine and the collectors, the helper execution facts, the seven levels, the rule catalogue, the baseline and the timing limits, the UI placement and the acceptance set. Unresolved items are listed as OQ-A1 to OQ-A9.
