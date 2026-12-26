# AUR bulk update (Phase 4c) — DESIGN (HoloNight Packages)

Status: Draft, 2026-12-16. This design implements `docs/sdd/aur-bulk-update/SPEC.md` (44 REQ-F, 5 REQ-NF, 11 REQ-C) and settles its open questions OQ-C1 to OQ-C9 (section 12). It extends `docs/sdd/aur-build-workflow/DESIGN.md` (Phase 4b, called "4b design" below) and refers to its sections instead of repeating them. It adds one D-Bus interface on `holonight-packaged` (`org.holonight.Packages1.Batches`), one engine class (`BatchEngine`) beside the Phase 4b `BuildEngine`, one record kind (the batch record), one GUI flow (`BatchFlow`) with its own pages, and one small helper change (the names of the packages that cause a rejected multi-file preview, with protocol version 5). It changes no requirement of Phase 4a or 4b except aur-build-workflow REQ-F-033, as REQ-F-031 states.

## 1. Intent in one paragraph

The user opens "Update all AUR packages" in the external updates group, checks the packages in a checklist and starts a batch. `holonight-packaged` creates a batch record, runs the Phase 4b planning of section 5.5 step 1 of the 4b design for each member in turn (clone, pin, `.SRCINFO`, dependency classification, listing), drops the members that fail or that need a version only the batch brings, and keeps every surviving member parked in state `reviewing` with its clone on disk. The GUI shows the toolchain offer and the trust notice once, then each member's review one at a time (counter "N of M", Approve or Drop, Back), then a summary. After Continue, one plan (a) installs the union of the missing official dependencies. `BatchEngine` then builds the approved members one after another, with the unchanged single-build machinery (`BuildEngine::start`, the sandbox unit, the output checks), and a Skip and a Cancel control. When the builds end, one `BatchChanged` signal marks the end of the build phase (a desktop notification on it is holonight-shell's), the GUI shows one install confirmation for all built files, the helper installs them in one transaction through `PrepareLocalPlan` with one descriptor per file, and one cleanup offer removes the build-only dependencies. A batch never orders its members, never installs between builds and never builds an AUR dependency. The GUI and `holonight-packaged` never change packages; every change goes through the helper after polkit.

## 2. Findings that shape the design

Each finding comes from reading the tree at commit `042816e`.

| # | Finding | Consequence |
|---|---------|-------------|
| F-1 | `validateLocalRequest` already accepts 1 to 16 packages (`kMaxLocalPackages`), checks that `selected` equals the set of package names, and `FdStager` already stages several descriptors (cap 16 files, 4 GiB in total, 2 GiB each). `PlanService::prepareLocal`, `StoredPlan::local`, the digest check at Execute and the local resolve in `plan_resolver.cpp` (`installLocal`, one transaction with `alpm_add_pkg` per file) already handle N files. | The helper needs no new method and no new limit. Answer to OQ-C5, first half: `PrepareLocalPlan` accepts several files today. |
| F-2 | The 16-file cap is also the limit of the system bus: `/usr/share/dbus-1/system.conf` documents `max_message_unix_fds` with the hard-coded default 16, and a method call that carries more descriptors is refused by the bus. | A batch install has at most 16 package files. This is a protocol fact, not a tunable. The checklist and the service enforce it (D-C9). |
| F-3 | A refused local preview names the wrong things for a batch. `mapInstallUnsatisfied` returns `PackageNotFound` with the names of the missing dependencies (the `target` of each `alpm_depmissing_t` is dropped), `PartialUpgradeRequired` with the names of installed packages, and `ALPM_ERR_CONFLICTING_DEPS` between two targets returns `NeedsDecision` with no name. A conflict with an installed package is a `NeedsDecision` choice whose subject is a libalpm package pair. File conflicts are found only at commit: `failureNames` already names the conflicting `target` package, and `FileConflicts` is mapped before the commit point, so nothing changes. | OQ-C5 second half: the helper must name the request's packages that cause the rejection. This needs no new wire field (D-C3). |
| F-4 | `BuildEngine` holds one `Active` (clone path, tree, review files, outputs, timers, log). `activeFor(build)` matches only `active_`, `slotBusy()` also counts every store record in `planning`, `reviewing`, `building` or `installing`, and each build owns an idle timer of one hour (`BuildLimits::review_idle_timeout`, D-17 of the 4b design). `startRefusal` already checks disk space, artifact store size and installed official dependencies for each start, and `outputKindOf` allows a different `pkgver` only for `BuildKind::Rebuild` of a development name. | N members cannot all be `active_`. The engine gets a parked set (D-C4). The slot rule needs a batch exception. The batch owns the idle timer. REQ-F-030 holds without new code. Development packages never join a batch (REQ-F-005), so the version rule does not change. |
| F-5 | `BuildStore::prune` keeps the 10 newest ended records and logs and never touches `ready`, `installing` or active ones. | A batch of up to 16 members would lose the logs of its failed members before the user reads them. Retention must keep the records and logs of members of an open batch (D-C8). |
| F-6 | `BuildFlow` is a single-build state machine of 884 lines whose pages, models and `BuildsController` assume one build. `HelperPlans::requestPlan` reports only a `HelperPlanEnd`; `TransactionFlow::failure()` holds the helper's `TransactionFailure`. | A batch gets its own flow and controller and reuses the port, models and review widgets of 4b (D-C5). `HelperPlans` gets one accessor for the failure that ended the last plan. |
| F-7 | `git` is needed by the clone, and `CheckToolchain` runs before `Plan` in 4b. The SPEC overview lists the toolchain offer after the pre-checks, while REQ-F-013 and REQ-F-014 put it before the first review and say that a decline "ends the batch". | The toolchain step runs before the pre-checks (G-C1). The batch record exists before it, so that a decline ends a recorded batch. |
| F-8 | `Builds` has `Approve`, `Start`, `Cancel`, `BeginInstall`, `EndInstall` and `Discard` keyed by build id, and `GetReviewPlan`, `GetReviewFiles`, `GetReviewText`, `Attach` and `Detach` that are read-only per build. `Count`-like readers and the indicator use `ListBuilds`. | The batch reuses the read-only methods per member build id and orchestrates the rest through its own interface. `Builds.xml` does not change (D-C1). |
| F-9 | The build-only set is recorded per build at `Start` from the dependency entries that were `Sync` class at plan time, so a package installed before the build is never in it (`buildOnlyNames`). `BuildEngine::cleanup(build)` filters the recorded names. | The batch records the union per batch and reuses the filter (D-C7). |
| F-10 | Nothing in `holonight-packaged` sends a desktop notification, and rule C-007 forbids `org.freedesktop.Notifications` in `src`, `apps` and `qml`; earlier specs leave notifications to holonight-shell. | No notification port: the end of the build phase is one `BatchChanged` signal; the shell may notify on it (D-C10, amended 2026-12-16). |
| F-11 | The Phase 4a status file `aur-status.json` holds `package_base`, the classification, the installed and the AUR version of each foreign package, and `JsonAurStatusStore` reads it. | The checklist rows are built in the service from that file and the local database, not in the GUI (REQ-F-006 needs the waiting-artifact state, which only the service knows). |

## 3. Components and module placement

### 3.1 Diagram and dependency direction

```
 holonight-packages (GUI)                                     holonight-packaged (session service)
+----------------------------------------------------+      +--------------------------------------------------------------+
| qml/builds: Batch*Page, BatchDialog (new)          |      | BuildWiring.cpp -> BuildHost (QThread "build")               |
| qml/updates/ExternalUpdateGroups: "Update all ..." |      |  BatchesAdaptor, BatchesService (new, plain C++)             |
| BatchController (QML) + BatchChecklistModel,       |      |  BuildsAdaptor, BuildsService (changed: batch gate, filter)  |
|   BatchMemberModel; reuses ReviewFileModel,        |      |  BatchEngine (new, build thread)                             |
|   BuildLogModel                                    |      |    BuildEngine (changed: parked set, batch tag)              |
|   BatchFlow (src/application, Qt-free)             |      |    JsonBatchStore (new), JsonBuildStore, ArtifactStore       |
|   BatchPipelinePort <- DBusBatchesClient ----------+--bus--+    CandidateSource <- AurStatusCandidates (apps/packaged)   |
|   BuildPipelinePort <- DBusBuildsClient (review,   |      |                                                            |
|     log: member build ids, unchanged)              |      +-------------------------+------------------------------------+
|   HelperPlans <- TransactionController (+failure)  |                                | systemd-run --user (one unit at a time)
+--------------------+-------------------------------+                                v
                     | system bus (16 descriptors max)               holonight-build-<member id>.service (unchanged)
                     v
 holonight-package-helper: PrepareLocalPlan with N files (unchanged shape); names of rejection causes (changed, version 5)
```

New edges all point the same way as in section 3.1 of the 4b design. No new target, no new `find_package`, no new library (REQ-C-001).

- `holonight_packages_domain` (changed): batch types and ports (below).
- `holonight_packages_build` (changed, Qt-free, libalpm-free): `batch_rules`, `batch_state_machine`, new reason rows.
- `holonight_packages_build_runner` (changed): `batch_engine`, edits to `build_engine`.
- `holonight_packages_build_store` (changed): `json_batch_store`; `JsonBuildStore::prune` gets a predicate.
- `holonight_packages_builds_protocol` (changed): `BatchesProtocol.{h,cpp}`; the Builds wire files do not change.
- `holonight_packages_application` (changed): `BatchFlow`; `HelperPlans::lastFailure()`.
- `apps/packaged` (changed): the adaptor, the service, one adapter (`AurStatusCandidates`), host and wiring edits. `apps/packages` (changed): client, controller, models. The GUI still links none of `build`, `build_runner`, `build_store` (rule B-004).

### 3.2 New and changed files

| Path | Target | Status | Content |
|---|---|---|---|
| `src/domain/include/holonight_packages_domain/batch_types.h`, `src/batch_types.cpp` | domain | new | `BatchRef`, `BatchState`, `MemberState`, `BatchRecord`, `BatchMember`, `BatchSummary`, names and parsers |
| `.../batch_ports.h` | domain | new | `BatchStore`, `CandidateSource`, `AurStatusPort` |
| `.../batch_pipeline.h` | domain | new | `BatchPipelinePort` (GUI port) with typed results |
| `.../build_types.h` | domain | changed | `BuildRecord::batch`, `BuildSummary::batch`, new `BuildReason` values |
| `.../build_pipeline.h`, `transaction_service.h` | domain | none | unchanged |
| `src/build/.../batch_rules.h`, `src/batch_rules.cpp` | build | new | `buildCandidates()`, `memberDependencyRefusal()`, `selectionLimit()`, `reviewOrder()` |
| `src/build/.../batch_state_machine.h`, `.cpp` | build | new | `allowedBatchTransition()`, `allowedMemberTransition()` |
| `src/build/src/build_reasons.cpp`, `build_limits.h` | build | changed | rows of section 8; `BatchLimits` fields (`members_max`, `files_max`) |
| `src/build_runner/.../batch_engine.h`, `src/batch_engine.cpp` | build_runner | new | section 5.3 |
| `src/build_runner/src/build_engine.cpp`, `build_engine.h` | build_runner | changed | `BatchTag` for `plan`, parked set, `cancel(build, reason)`, `cleanupOf(names)` |
| `src/persistence/.../json_batch_store.h`, `src/json_batch_store.cpp` | build_store | new | `JsonBatchStore : BatchStore` |
| `src/persistence/src/json_build_store.cpp`, `state_locations.*` | build_store | changed | `batchesDir()`, `"batch"` key, prune predicate |
| `src/builds_protocol/BatchesProtocol.{h,cpp}` | builds_protocol | new | wire structs, converters, `kBatchesProtocolVersion = 1` |
| `apps/packaged/dbus/org.holonight.Packages1.Batches.xml`, `BatchesIntrospection.h.in` | install data | new | section 5.1 |
| `apps/packaged/BatchesAdaptor.{h,cpp}`, `BatchesService.{h,cpp}` | packaged | new | adaptor and request handler |
| `apps/packaged/AurStatusCandidates.{h,cpp}` | packaged | new | adapter of `CandidateSource` |
| `apps/packaged/BuildHost.{h,cpp}`, `BuildsService.{h,cpp}`, `BuildWiring.{h,cpp}`, `BuildJournal.{h,cpp}`, `CMakeLists.txt` | packaged | changed | `callBatch`, batch snapshot, batch gate and list filter, wiring, journal field |
| `src/application/.../batch_flow.h`, `src/batch_flow.cpp` | application | new | `BatchFlow` |
| `src/application/.../build_flow.h` (`HelperPlans`), `transaction_flow.*` | application | changed | `HelperPlans::lastFailure()` |
| `apps/packages/app/DBusBatchesClient.{h,cpp}`, `BatchController.{h,cpp}`, `BatchChecklistModel.{h,cpp}`, `BatchMemberModel.{h,cpp}` | GUI | new | section 5.4 |
| `apps/packages/app/TransactionController.{h,cpp}`, `PackagesApplication.{h,cpp}`, `CMakeLists.txt` | GUI | changed | `lastFailure()`, wiring, registration |
| `qml/builds/Batch*.qml`, `qml/updates/ExternalUpdateGroups.qml`, `qml/workspace/WorkspaceWindow.qml` | QML | new / changed | section 5.5 |
| `src/transaction/src/plan_resolver.cpp` | transaction | changed | names of the request's packages for a refused local preview |
| `apps/helper/HelperIdentity.h`, `dbus/org.holonight.PackageHelper1.xml`, `README.md`, `scripts/check-helper-artifacts.py` | helper | changed | version 5 and its comment text |
| `scripts/check-layering.py`, `tests/policy/*`, `README.md` files, `AGENTS.md` | policy, docs | changed | section 10.3 |

## 4. Data model

### 4.1 Domain types (`src/domain`, Qt-free)

```cpp
// batch_types.h
using BatchRef = std::string;   // 32 lowercase hex characters (128 bit), issued by the service. The SPEC's "Batch ID".
enum class BatchState : std::uint8_t { Created, Planning, Reviewing, AwaitingDependencies, Building, Built, Installing, Ended };
   // wire: "created" "planning" "reviewing" "awaiting_dependencies" "building" "built" "installing" "ended"
enum class MemberState : std::uint8_t { Queued, Checking, Refused, Pending, Approved, Dropped, Building, Built, Failed, Skipped,
                                        Cancelled, Installing, Installed };
   // wire: "queued" "checking" "refused" "pending" "approved" "dropped" "building" "built" "failed" "skipped"
   //       "cancelled" "installing" "installed"

struct BatchMember {
  std::string pkgbase;
  std::vector<std::string> pkgnames;        // installed outputs that the update rebuilds (REQ-F-002, REQ-F-039)
  std::string installed_version, new_version;   // new_version: the .SRCINFO version once known
  BuildRef build;                           // the member's build record; empty until the pre-check made one
  MemberState state = MemberState::Queued;
  BuildReason reason = BuildReason::None;   // set for refused, dropped, failed, skipped, cancelled
  std::string reason_arg;                   // the other package of the batch-dependency reason, "" otherwise
};
struct BatchRecord {                        // one file per batch, section 4.3
  BatchRef id;  BatchState state = BatchState::Created;  BuildReason reason = BuildReason::None;
  std::int64_t created_at = 0, ended_at = 0, last_activity_at = 0;
  std::vector<BatchMember> members;         // in checklist order; never reordered (REQ-F-011, REQ-F-029)
  std::vector<std::string> build_only;      // union of the members' build-only packages (REQ-F-028)
  std::vector<std::string> toolchain_installed;   // names the toolchain plan was asked for; never offered for cleanup
  std::string current;                      // pkgbase of the member that builds now, "" otherwise
};
```

Ports (`batch_ports.h`, pure virtual, special members as `BuildStore`):

```cpp
struct Candidate {                           // one checklist row (REQ-F-002..REQ-F-006)
  std::string pkgbase;  std::vector<std::string> pkgnames;           // installed outputs
  std::string installed_version, aur_version;
  bool disabled = false;  BuildReason reason = BuildReason::None;     // ArtifactWaiting when disabled
};
class BatchStore { virtual saveBatch(const BatchRecord&) -> expected<void,string>; loadBatch(id); loadBatches() /*oldest first*/; prune(); };
class AurStatusPort { virtual std::optional<AurStatus> load() const = 0; };     // production: JsonAurStatusStore, in apps/packaged
class CandidateSource { virtual std::vector<Candidate> candidates() const = 0; };
```

Implementation notes (group B): the AUR status is read through the existing `AurStatusStore` port, so no `AurStatusPort` is added; `BatchRecord` carries `cleanup_dismissed` for the retention rule of 4.3; `BuildLimits` gains `batch_members_max`, `batch_files_max` and `batches_kept`; the batch codes of section 8 also add `installed` and `cancelled` as batch end reasons (they were not 4b codes); the `batch_dependency` text takes `%detail` for the needed version and `%list` for the other member.

`BuildRecord` gets `std::string batch` (empty for a single build) and `BuildSummary` gets the same field (not on the `Builds` wire). `BuildReason` gets the values of section 8, appended so that the ordinals stay.

### 4.2 State machines (REQ-NF-002)

`allowedBatchTransition(from, to)` and `allowedMemberTransition(from, to)` are tables tested row by row. A change is written to the batch record BEFORE the step it announces starts.

| Batch from | to | Step |
|---|---|---|
| (none) | created | `Begin` accepted (record written before the toolchain check and before any clone, OQ-C2) |
| created | planning | `Plan`: toolchain present, pre-checks start |
| created, planning, reviewing, awaiting_dependencies | ended | `End` (toolchain or plan (a) declined or failed), `Cancel` before the builds, review idle timeout, no member left, no approved member, restart |
| planning | reviewing | every member checked, at least one member `pending` |
| planning | ended | no member remains (REQ-F-012) |
| reviewing | awaiting_dependencies | `Continue`, missing official dependencies exist |
| reviewing | building | `Continue`, nothing is missing (REQ-F-027) |
| awaiting_dependencies | building | `StartBuilds` after plan (a) |
| building | built | the last build ended, or `Cancel` stopped the current build; at least one member is `built` |
| building | ended | the last build ended and no member is `built` (reason `nothing_built`) |
| built | installing | `BeginInstall` |
| built | ended | `Discard`; expiry of every artifact; restart does not apply (a `built` batch survives it) |
| installing | built | `EndInstall` with `refused`, `busy` or `dismissed`; restart (`install_outcome_unknown` on the members) |
| installing | ended | `EndInstall` with `installed` (reason `installed`), `not_authorized`, `failed` or `unknown` (REQ-F-042) |

`ended` is final. "Running" for REQ-F-031 and for the slot means `planning`, `reviewing`, `awaiting_dependencies`, `building` and `installing`; a `created` batch also holds the slot, because its toolchain offer is open. A `built` batch does not hold the slot (as a `ready` build in 4b), but its members block their pkgbase through `artifact_waiting`.

Members: `queued -> checking -> refused | pending`; `pending <-> approved`, `pending <-> dropped` until `Continue` (a decision may change on the way back); `approved -> building -> built | failed | skipped`; `approved -> dropped` is never a direct row (a decision changes through `pending`); `approved -> failed` for a refused start (disk space, artifact store, dependencies missing); at cancel or an early end, every `queued`, `checking`, `pending`, `approved` or `building` member becomes `cancelled`, and a `built` member whose artifact is discarded or expires becomes `cancelled`; `built -> installing -> installed | built`. A member that is `dropped`, `refused`, `failed`, `skipped` or `cancelled` has a build record in state `cancelled` or `failed` with the same reason code and no artifact.

### 4.3 Storage layout and schema (OQ-C2)

State directory `S` and cache directory `C` as in section 4.5 of the 4b design. One new directory:

```
S/batches/<batch id>.json     batch record (one per batch, rewritten at every state change)
```

All modes, atomic writes and name validation follow the 4b design (`<batch id>` matches `[0-9a-f]{32}`; directory 0700, file 0600, `writeFileAtomically`). Member build records, approvals, logs and artifacts keep their 4b layout. A member's build record gets one additive key `"batch": "<batch id>"`; the schema version stays 1 because unknown keys are ignored on read (a 4b service reading it ignores the key).

```json
{ "schemaVersion": 1, "id": "7be1...", "state": "building", "reason": "", "createdAt": 1764500000, "endedAt": 0,
  "lastActivityAt": 1764500300, "current": "tool-b",
  "members": [ { "pkgbase": "tool-a", "pkgnames": ["tool-a", "tool-a-libs"], "installed": "1.0-1", "new": "1.1-1",
                 "build": "3f2a...", "state": "built", "reason": "", "reasonArg": "" },
               { "pkgbase": "tool-b", "pkgnames": ["tool-b"], "installed": "2.0-1", "new": "2.1-1", "build": "9c1e...",
                 "state": "building", "reason": "", "reasonArg": "" } ],
  "buildOnly": ["cmake"], "toolchain": [] }
```

Implementation note (group C): the build store exempts the record and log of a member whose batch `JsonBuildStore::setRetainedBatch` answers true (wired to open batches and open cleanup offers); the JSON field helpers are shared in a private `json_fields.h`; `BuildLocations::batches()` gives the directory. A file over 64 KiB, with a wrong type, a bad id, more than 16 members or a member state that is not in the table is `Invalid` and skipped with a journal line. Retention: the 10 newest ended batches, plus every batch that is not `ended`, plus every ended batch whose `buildOnly` is not yet dismissed. The record is written at `Begin`, so a restart always finds the last announced state (REQ-NF-002, REQ-F-037).

### 4.4 Limits (`BuildLimits`, injectable)

| Limit | Value | Where |
|---|---|---|
| Members per batch | 16 | `Begin` (`batch_too_large`), checklist |
| Package files per batch install | 16 (the system bus limit, F-2) | `Begin`, `BeginInstall` |
| Review idle timeout | 1 h, reuse of `review_idle_timeout`; injectable (OQ-C6) | `BatchEngine` timer |
| Retained batches | 10 ended, section 4.3 | `JsonBatchStore::prune` |
| Everything else | as 4b: 2 h build timeout, 2 GiB free space before each build, 50 MiB log, 5 GiB artifact store, 7 days | unchanged |

## 5. Interfaces

### 5.1 D-Bus: `org.holonight.Packages1.Batches` (new, OQ-C1)

Object `/org/holonight/Packages1`, session bus, owned by `holonight-packaged`, file `apps/packaged/dbus/org.holonight.Packages1.Batches.xml`. Conventions as in section 5.1 of the 4b design: domain refusals are normal replies `(code, text)`; a malformed argument (id or pkgbase that does not match its pattern, an unknown decision or end reason) is `org.holonight.Packages1.Error.InvalidArgument`; no argument names a path, a command or a URL; the text of a refusal is produced by the service.

```xml
<node>
  <interface name="org.holonight.Packages1.Batches">
    <!-- 1: this interface. A client that reads another value treats the interface as absent. -->
    <property name="ProtocolVersion" type="u" access="read"/>

    <!-- Types. result: (code, text), as in Builds.
         candidate: (pkgbase, pkgnames, installed_version, aur_version, disabled, reason, reason_text). pkgnames are the
         installed outputs that an update rebuilds. disabled is true with reason "artifact_waiting" when a built package of
         that pkgbase waits to be installed or discarded.
         member: (pkgbase, pkgnames, build_id, state, reason, reason_text, installed_version, new_version). state:
         "queued", "checking", "refused", "pending", "approved", "dropped", "building", "built", "failed", "skipped",
         "cancelled", "installing" or "installed". build_id is empty until the pre-check created a build record.
         batch: (id, state, reason, reason_text, current, created_at, ended_at, members, build_only). state: "created",
         "planning", "reviewing", "awaiting_dependencies", "building", "built", "installing" or "ended". current is the
         pkgbase that builds now. build_only: the recorded build-only packages (empty before plan (a)). -->

    <!-- One row per installed pkgbase that the AUR status reports as an update (never a development package,
         REQ-F-005), built from aur-status.json and the local database. Immediate reply. -->
    <method name="ListCandidates">
      <arg direction="out" name="candidates" type="a(sasssbss)"/>
    </method>

    <!-- Creates a batch for these pkgbases, in this order, and writes its record (state "created"). Refusals:
         "aur_disabled", "batch_running", "busy" (a single build is active), "batch_too_large", "not_candidate" (a
         pkgbase that is not in ListCandidates or is disabled), "sandbox_*" (the probe). toolchain_missing: the package
         names that git or base-devel need; when not empty the client offers the toolchain plan, then calls Plan.
         Delayed reply (the sandbox probe); use a call timeout of at least 120 seconds. -->
    <method name="Begin">
      <arg direction="in" name="pkgbases" type="as"/>
      <arg direction="out" name="result" type="(ss)"/>
      <arg direction="out" name="batch_id" type="s"/>
      <arg direction="out" name="toolchain_missing" type="as"/>
    </method>

    <!-- Starts the pre-checks of every member in order ("created" to "planning"). The reply comes when the state was
         written; the progress arrives through BatchChanged. Refusal "toolchain_missing" while the toolchain is not
         complete. -->
    <method name="Plan">
      <arg direction="in" name="batch_id" type="s"/>
      <arg direction="out" name="result" type="(ss)"/>
    </method>

    <!-- Approve or drop one member in state "pending", "approved" or "dropped". decision: "approve" or "drop". commit:
         the commit that the user reviewed, required for "approve" and empty for "drop"; it must equal the pinned commit
         (reason "commit_mismatch"). Approve writes the approval record before the reply. A drop writes none and keeps
         one that exists. Restarts the review idle timer. -->
    <method name="Decide">
      <arg direction="in" name="batch_id" type="s"/>
      <arg direction="in" name="pkgbase" type="s"/>
      <arg direction="in" name="decision" type="s"/>
      <arg direction="in" name="commit" type="s"/>
      <arg direction="out" name="result" type="(ss)"/>
    </method>

    <!-- Closes the review (the summary page's Continue). Every member must be decided ("undecided_members"). With no
         approved member the batch ends (reason "no_approved_members"). missing: for each package name that plan (a)
         must install, the pkgbases that need it. With none missing the builds start at once (state "building");
         otherwise the state is "awaiting_dependencies". -->
    <method name="Continue">
      <arg direction="in" name="batch_id" type="s"/>
      <arg direction="out" name="result" type="(ss)"/>
      <arg direction="out" name="missing" type="a(sas)"/>
    </method>

    <!-- After plan (a): checks that every official dependency of the approved members is installed, records the
         build-only packages under the batch ("dependencies_missing" otherwise), and starts the builds. -->
    <method name="StartBuilds">
      <arg direction="in" name="batch_id" type="s"/>
      <arg direction="out" name="result" type="(ss)"/>
    </method>

    <!-- Ends the batch for a reason that only the client can see. reason: "toolchain_declined", "toolchain_failed",
         "dependencies_declined" or "dependencies_failed". For the last two the service first records the build-only
         packages that plan (a) installed. Valid in the states before "building". -->
    <method name="End">
      <arg direction="in" name="batch_id" type="s"/>
      <arg direction="in" name="reason" type="s"/>
      <arg direction="out" name="result" type="(ss)"/>
    </method>

    <!-- Stops the current build, removes its work directory, drops the member with reason "skipped_by_user" and starts
         the next build. Valid in "building". -->
    <method name="Skip">
      <arg direction="in" name="batch_id" type="s"/>
      <arg direction="out" name="result" type="(ss)"/>
    </method>

    <!-- Before "building": ends the batch (reason "cancelled"), keeps the approvals. In "building": stops the current
         build, starts no more, marks the members that did not build "cancelled" (reason "batch_cancelled") and moves
         to "built" (or "ended" with "nothing_built"). -->
    <method name="Cancel">
      <arg direction="in" name="batch_id" type="s"/>
      <arg direction="out" name="result" type="(ss)"/>
    </method>

    <method name="Get">
      <arg direction="in" name="batch_id" type="s"/>
      <arg direction="out" name="result" type="(ss)"/>
      <arg direction="out" name="batch" type="(sssssxxa(sasssssss)as)"/>
    </method>

    <!-- Every kept batch that is not "ended", and the ended ones whose cleanup is not dismissed, newest first. -->
    <method name="List">
      <arg direction="out" name="batches" type="a(sssssxxa(sasssssss)as)"/>
    </method>

    <!-- Moves the selected members from "built" to "installing" and returns one read-only descriptor for each package of
         them: file: (pkgname, pkgbase, version, arch, sha256, descriptor), as Builds.BeginInstall. selected: pkgbases.
         At most 16 files in total ("batch_too_large"). No path is returned. -->
    <method name="BeginInstall">
      <arg direction="in" name="batch_id" type="s"/>
      <arg direction="in" name="selected" type="as"/>
      <arg direction="out" name="result" type="(ss)"/>
      <arg direction="out" name="files" type="a(sssssh)"/>
    </method>

    <!-- outcome: "installed", "refused", "busy", "dismissed", "not_authorized", "failed" or "unknown". "installed" ends
         the batch and marks the selected members installed. "refused", "busy" and "dismissed" return to "built" (the
         user can prepare again). The others end the batch; every artifact stays and every member is "built" again. -->
    <method name="EndInstall">
      <arg direction="in" name="batch_id" type="s"/>
      <arg direction="in" name="outcome" type="s"/>
      <arg direction="out" name="result" type="(ss)"/>
    </method>

    <!-- Deletes the remaining artifacts of a "built" batch (logs stay) and ends it with reason "discarded". -->
    <method name="Discard">
      <arg direction="in" name="batch_id" type="s"/>
      <arg direction="out" name="result" type="(ss)"/>
    </method>

    <!-- The recorded build-only packages that are still installed with reason "dependency", are not in the toolchain
         and are required by no installed package. -->
    <method name="GetCleanup">
      <arg direction="in" name="batch_id" type="s"/>
      <arg direction="out" name="packages" type="as"/>
    </method>
    <method name="DismissCleanup">
      <arg direction="in" name="batch_id" type="s"/>
    </method>

    <!-- Emitted within one second of every change of the batch state or of a member state, to all clients. It carries
         the whole batch, so a client never needs a second call. -->
    <signal name="BatchChanged">
      <arg name="batch" type="(sssssxxa(sasssssss)as)"/>
    </signal>
  </interface>
</node>
```

Notes.

- **Reuse of `Builds` (F-8).** For a member's `build_id` the client keeps using `Builds.GetReviewPlan`, `GetReviewFiles`, `GetReviewText`, `Attach`, `Detach` and `GetArtifacts` and the `LogLine` signal. `Builds.Approve`, `Start`, `Cancel`, `BeginInstall`, `EndInstall` and `Discard` on a member whose batch is not `ended` answer `batch_member` ("This build belongs to a batch update"). `Builds.ListBuilds` omits the members of a batch that is not `ended`. `Builds.Plan` answers `batch_running` while a batch holds the slot. `Builds.xml` and its `ProtocolVersion` (1) do not change (REQ-C-004).
- **Member status without a second call.** The `member` tuple holds the reason text, so the summary, the progress page and the result page show it as it arrives.
- **Delayed replies.** Only `Begin` (probe). `Plan` and `Continue` answer after the state is written and the real work runs on the build thread.
- **Timeouts.** `DBusBatchesClient::Timeouts{status_ms = 10'000, begin_ms = 120'000, call_ms = 30'000, cancel_ms = 60'000}`. `Skip` and `Cancel` use `cancel_ms` (they stop a unit, up to 40 s).
- **Introspection source and marshalling.** As in the 4b design: `BatchesAdaptor` carries the XML generated by CMake from the checked file; `BatchesProtocol` owns `CandidateWire`, `MemberWire`, `BatchWire`, `MissingWire`, the converters and `qDBusRegisterMetaType`. The D-Bus test compares members and argument types of the live introspection with the file.
- **Auto-start.** The first call of a user action (`ListCandidates`) may start the service as `Builds.CheckToolchain` does; every later call, every test and every reattach uses no auto-start.

### 5.2 Helper (OQ-C5, version 5)

`apps/helper/dbus/org.holonight.PackageHelper1.xml` gains one comment line and no member:

```xml
    <!-- 5: version 4 plus a rule for PrepareLocalPlan and Execute of a local plan: when the preview or the install is
         refused for a conflict, an unmet dependency or a file conflict, the names of the reply are the packages of the
         request that cause the refusal (see below). -->
```

**What the code does today (F-1, F-3).** `PrepareLocalPlan` with several files works: validation, staging, one libalpm transaction, one digest bound per file. The preview reports a rejection as `(code, names, choices)` where `names` may hold dependencies or installed packages.

**The change (D-C3), `src/transaction/src/plan_resolver.cpp` only.** For a plan with action `InstallLocal`:

| libalpm outcome | Code (unchanged) | `names` (new rule) |
|---|---|---|
| `ALPM_ERR_UNSATISFIED_DEPS`, entry without a causing package | `PackageNotFound` | the `target` of each entry: the request package that has the unmet dependency, sorted, unique |
| `ALPM_ERR_UNSATISFIED_DEPS`, entry caused by an installed package (updating would break it) | `PartialUpgradeRequired` | the request package whose update breaks it (the entry's `causingpkg`) |
| `ALPM_ERR_CONFLICTING_DEPS` between two request packages | `NeedsDecision` | the names of both packages of each conflict that are in the request |
| a conflict with an installed package (question `ALPM_QUESTION_CONFLICT_PKG`) | `NeedsDecision` | the candidates of each recorded choice that are in the request (the `choices` stay as today) |
| file conflict at `Execute`, before the commit point | `FileConflicts` | unchanged: `failureNames` already names the conflicting package of each file conflict |

Names that are not in the request are never returned. The dependency that is missing is written to the helper's journal (`local plan ... refused: <package> needs <dependency>`), not sent, because no libalpm text crosses the bus. Every other failure keeps its names. A single-file plan follows the same rule, so the 4b flow sees the package name instead of the dependency name for `PackageNotFound`; its message does not print names of local plans (TransactionMessages keeps its text), and the unit tests of 4b that assert the dependency name change in the same task.

**Version.** `kProtocolVersion` becomes 5. The GUI reads it with `queryProtocolVersion` (existing). A helper below 5 still installs several files, but it names dependencies, so the GUI cannot match the names to members: the batch install is then disabled with the text "Update the package helper to install batches" (D-C11). The single build flow of 4b needs version 4 as before.

**Not changed.** The method list, the polkit action `org.holonight.packages.install-local` (`auth_admin`, never cached; one prompt for the whole transaction), the codes (count stays 32), the staging area, the 16-file and 4 GiB caps, `Execute` and `Cancel`. The new text says "local-package install of several files" and never uses the word "aur" in `apps/helper`, `src/transaction` or `src/helper_protocol` (REQ-C-003, rules H-006 and S-008). `PrepareLocalPlan(build_id, ...)` receives the batch id: it is a correlation value for the journal only.

### 5.3 Service wiring and engines in `holonight-packaged`

**`BuildEngine` changes (D-C4).** All on the `build` thread, all additive:

1. `plan(pkgname, intent, reply, std::optional<BatchTag> batch = {})`. A tag holds the batch id and the set of other member names (pkgbases and installed pkgnames). With a tag the engine writes `record.batch`, skips the `slotBusy()` refusal for records of the same batch and leaves the idle timer unarmed. Every other check of `planRefusal` and `planFound` is unchanged (probe, toolchain, store size, sync-repository, foreign, waiting artifact), which gives REQ-F-008 without a copy of the code.
2. A parked set `std::map<std::string, std::unique_ptr<Active>, std::less<>> parked_`. When a tagged plan reaches `reviewing`, the engine moves the `Active` to `parked_` (its clone stays at `C/builds/<id>/repo`). `activeFor(build)` looks in `active_` and then in `parked_`, so `reviewPlan`, `reviewFiles`, `reviewText` and `approve` work on a parked member with no other change. `adopt(build)` moves a parked member into `active_` when `active_` is empty; `startChecked` calls it first, and the existing code from there on is unchanged. A parked member's timers are never started.
3. `cancel(build, reason = None)`: the reason is stored on the record. It works on `active_` and on `parked_` (removes the work directory, writes `cancelled`). A skip is `cancel(build, SkippedByUser)`; a drop at `Continue` and a cancel of unbuilt members use their reasons.
4. `cleanupOf(const std::vector<std::string>& recorded)`: the filter of `cleanup(build)` (still installed with reason dependency, required by nothing, not toolchain) as a function of a name list.
5. `outputKindOf` does not change: development packages are never candidates (REQ-F-005), so a batch member is always an `Update` and keeps the 4b version rule.
6. `recover()` already fails `building` and cancels `planning` and `reviewing` records with `service_restarted`; the batch's own recovery runs after it.
7. `list()` and the snapshot keep every record; the filter for the interface sits in `BuildsService`.

**`BatchEngine` (new, `build` thread, beside `BuildEngine`).**

```cpp
struct BatchEngineOptions {
  BuildEngine* engine;                                   // not owned; same thread
  std::shared_ptr<BatchStore> store;
  std::shared_ptr<const CandidateSource> candidates;
  std::shared_ptr<const InstallStateSource> installed;   // versions and installed siblings
  std::shared_ptr<const Clock> clock;
  std::shared_ptr<BuildJournal> journal;
  std::function<std::string()> new_id;                   // 32 hex from a CSPRNG; fixed in tests
  BuildLimits limits;                                    // review_idle_timeout (OQ-C6)
  VersionCompare compare;                                // libalpm vercmp in production
};
```

Calls: `candidates()`, `begin(pkgbases, reply)`, `plan(batch)`, `decide(batch, pkgbase, decision, commit)`, `continueReview(batch)`, `startBuilds(batch)`, `end(batch, reason)`, `skip(batch)`, `cancel(batch)`, `beginInstall(batch, selected, caller)`, `endInstall(batch, outcome)`, `discard(batch)`, `cleanup(batch)`, `dismissCleanup(batch)`, `get`, `list`, `recover()`, `sweep()`. Behaviour:

1. **`begin`.** Validates the list (1 to 16 unique pkgbases, each a valid package name, each in `candidates()` and not disabled: `not_candidate`; REQ-F-007 holds because the list is the only source of members), refuses with `aur_disabled`, `batch_running` (another batch holds the slot), `busy` (a single build is in `planning`, `reviewing`, `building` or `installing`, or its AUR lookup is pending) and `batch_too_large` (more than 16 package files in total). It runs the sandbox probe once (the engine's cached `probe`), takes `checkToolchain()`, writes the record in state `created` (members `queued`, in the given order), and replies with the id and the missing names. Nothing is cloned.
2. **`plan`.** Refuses `toolchain_missing` if `checkToolchain()` is not empty. Writes `planning` and then, for each member in order, writes `checking`, calls `engine.plan(primaryPkgname, Update, ..., tag)` and waits for its reply on the loop (the AUR lookup and the clone are asynchronous inside the engine; one member at a time, so the engine's single `Active` and `lookup_pending_` hold). A refused reply makes the member `refused` with the engine's reason. A `unsatisfied_dependencies` reply is turned into the batch-dependency refusal by `memberDependencyRefusal()` (REQ-F-010, below) when every unsatisfied entry names another member. A reply with no pkgname of the pkgbase installed in the recipe's outputs (`.SRCINFO` lists none of the installed names) becomes `refused` with `no_installed_output` (G-C4). A good reply marks the member `pending`, stores `new_version` and the build id, and the engine parks it. When the last member is checked the batch is `reviewing` (or `ended` with reason `nothing_to_do` when no member is `pending`, REQ-F-012). The idle timer starts when the batch becomes `reviewing`.
3. **REQ-F-010 rule (`memberDependencyRefusal`, pure, in `batch_rules`).** Input: the unsatisfied dependency texts of the member, the set of other members (pkgbase, installed pkgnames and the pkgnames in each member's `.SRCINFO` once known), and the installed version of each. For each text `name[op version]`: if `name` is a member name and the installed version of that package fails `op version` (libalpm comparison through `VersionCompare`), the entry is a batch dependency. If every unsatisfied entry is a batch dependency, the member is `refused` with `batch_dependency` and `reason_arg = "<other> <op> <version>"`, text "needs bar >= 2, which this batch is updating; update bar first, then foo". If some entry is not a batch dependency, the ordinary `unsatisfied_dependencies` refusal stands. A dependency that the installed version satisfies never reaches this code (it is class `Installed`). This also covers REQ-F-011: no ordering, no chain, no mid-batch install.
4. **`decide`.** Valid in `reviewing`, for a member in `pending`, `approved` or `dropped`. "approve" calls `engine.approve(build, commit)` (writes the approval before the reply, REQ-F-017) and sets `approved`. "drop" sets `dropped` and writes nothing; an existing approval file stays (REQ-F-018, REQ-F-019). Both restart the idle timer, and so does every `Builds` review read on a member of this batch (the host calls `batch.touch(batch)`), which is how "back" counts as a review action.
5. **`continueReview`.** Requires no member in `pending` (`undecided_members`). Cancels the build record of each `dropped` member (`cancel(build, DroppedByUser)`, removes its clone). With no approved member: `ended`, reason `no_approved_members` (REQ-F-021), zero helper calls and zero unit starts. Otherwise computes `missing` as the union of `engine.reviewPlan(build).missing_official` of the approved members, with the members that need each name. Empty: go to `building` now (REQ-F-027). Not empty: `awaiting_dependencies`.
6. **`startBuilds`.** Requires `awaiting_dependencies`. For each approved member it checks that every `Sync` dependency is installed now (the check of `startRefusal`, done once for the batch before the first start; `dependencies_missing` leaves the state). It records the union of the members' build-only names in `build_only` (REQ-F-028: only names that were `Sync` class at plan time are candidates, so a package that was installed before the batch is never recorded; the batch id is the record's own id and the reason kind stays in the member's dependency entries). It writes `building`.
7. **The build loop (REQ-F-029).** `startNext()` picks the first `approved` member in list order, writes `current`, member `building`, and calls `engine.start(build)`. `start` runs `startRefusal` (disk space for every build, REQ-F-030; artifact store), `prepareBox`, the pinned-commit and work-tree check, and the unit exactly as for a single build. A refusal drops that member (`failed` with the reason; its record is `cancelled` with the same reason) and `startNext()` continues. When the engine publishes the member's record as `ready`, `failed` or `cancelled`, `BatchEngine::onBuildChanged` (called from the host's `state_changed` hook) maps it (`ready` to `built`, `failed` to `failed` with the engine's reason, `cancelled` with reason skipped to `skipped`), keeps the log (the engine already does), and calls `startNext()` through `QTimer::singleShot(0)`, so the next start runs after the previous `endActive`. No second unit exists at any time. The artifact-store rule (REQ-NF-004) is the engine's existing check of the total at keep time: an artifact that would exceed the limit fails that member with `artifact_store_full`. When no member is `approved` any more, the batch writes `built` (or `ended` with `nothing_built`), sends `buildPhaseEnded(built, notBuilt)` once and starts no helper call (REQ-F-011).
8. **`skip`.** Valid in `building` when `current` is set. `engine.cancel(current, SkippedByUser)` stops the unit through `UserUnitManager::stop`, removes the work directory, writes `cancelled`; the member becomes `skipped`; the loop goes on. **`cancel` in `building`**: sets a flag, `engine.cancel(current, BatchCancelled)`, marks every `approved` member `cancelled` with `batch_cancelled`, then `built` (members already built) or `ended`. **`cancel` before `building`**: `end(batch, cancelled)`.
9. **`end`.** Valid in `created`, `planning` (interrupts the engine like a cancel in planning), `reviewing`, `awaiting_dependencies`. For the two dependency reasons it records the build-only packages first (the check of step 6, ignoring `dependencies_missing`). It cancels every member build (parked clones removed) with the reason of the batch, keeps every approval record, writes `ended` (REQ-F-014, REQ-F-026). A toolchain failure keeps the toolchain packages that were installed (the service never removes them).
10. **Idle timer.** One `QTimer` for the batch that is in `created`, `reviewing` or `awaiting_dependencies`, interval `limits.review_idle_timeout`. On expiry: `end` with `review_timed_out`, approvals kept, members cancelled, no plan (a) and no build (REQ-F-022). It is stopped in `planning`, `building`, `built` and `installing`.
11. **Install.** `beginInstall(batch, selectedPkgbases)` requires `built`, at most 16 files; for each selected member it calls `engine.beginInstall(build, outputsInstalledAndRegular, caller)` (the existing opening and hashing, REQ-F-025 of 4b). Outputs are the member's regular outputs whose pkgname is installed (REQ-F-039; debug outputs never; a pkgname that is not installed never). If any member fails, every member that was moved goes back (`endInstall(..., false)`) and the call is refused. `endInstall` maps the outcome of section 5.1 to `engine.endInstall` per member and to the batch state. `installCallerLeft(caller)` (the client left the bus) behaves as `unknown`.
12. **Cleanup.** `cleanup(batch)` is `engine.cleanupOf(record.build_only)`. `dismissCleanup` clears `build_only` of the batch and `engine.dismissCleanup(build)` of each member. The offer is made when a batch ended, including after a restart (REQ-F-043, REQ-F-044).
13. **Recovery** (after `engine.recover()`): a batch in `created`, `planning`, `reviewing`, `awaiting_dependencies` or `building` becomes `ended` with `service_restarted`; its members map from their build records (`building` records were already failed by the engine with `service_restarted`, unbuilt members become `cancelled`); artifacts of built members stay (REQ-F-037). `installing` becomes `built`. No build starts, no member resumes. A batch whose artifacts expired (`sweep`) and that has no `built` member ends with `expired`.

`BatchEngine::list()` and `get()` read a snapshot, as in section 7 of the 4b design.

**`BuildHost` / services.** `BuildHost` owns the `BatchEngine` on the same `build` thread (so the single `Active` and the parked set need no lock), exposes `callBatch<T>(std::function<T(BatchEngine&)>, done)` next to `call`, and publishes a batch snapshot under the same mutex. `BuildEngineEvents::state_changed` is forwarded to `BatchEngine::onBuildChanged` first and then to the Builds signal. `BatchesService` (plain C++, sinks as `BuildsService`) validates arguments and answers `List`, `Get` and the cleanup read from the snapshot. `BatchesAdaptor` maps the XML and emits `BatchChanged` within 1 s (REQ-NF-005: the signal is sent from the same callback that persisted the change). `BuildsService` gets two functions: `batchOf(build)` (from the host snapshot) for the `batch_member` refusals and the list filter, and the `batch_running` refusal of `Plan`.

**`wireBuilds` (D-C12).** One more call in `BuildWiring.cpp` builds `AurStatusCandidates` (reads `JsonAurStatusStore`, asks `InstallStateSource` for pkgbases and installed outputs, reads waiting artifacts from the build store, calls `buildCandidates`), the `JsonBatchStore`, the `BatchEngine`, the service and the adaptor. `main.cpp` does not change. Without a cache or state directory the interface answers `build_unavailable` for every method.

**End of the build phase (amended 2026-12-16).** When the loop of step 7 ends, also after a cancel, the move out of `building` publishes exactly one `BatchChanged`; its member states give the ready (`built`) and dropped (`failed`, `skipped`, `cancelled`) counts. `holonight-packaged` sends no desktop notification: rule C-007 keeps `org.freedesktop.Notifications` out of `src`, `apps` and `qml`, and holonight-shell, which owns desktop notifications, may turn this signal into one.

**Journal (REQ-NF-003).** `BuildJournalEntry` gets a `batch` field. One line per event: `holonight-packaged: batch <id> pkgbase=<p|-> state=<s> outcome=<ok|refused|failed|ended> reason=<code>` for the batch start, each member state change, each refusal and the end. No PKGBUILD text (rule B-009 covers `src/build_runner`, `apps/packaged`).

### 5.4 GUI components (`apps/packages/app`, `src/application`)

| Class | Responsibility |
|---|---|
| `BatchPipelinePort` (domain) | `listCandidates`, `begin`, `plan`, `decide`, `continueReview`, `startBuilds`, `end`, `skip`, `cancel`, `get`, `list`, `beginInstall`, `endInstall`, `discard`, `cleanup`, `dismissCleanup`; each takes a callback that runs once on the caller's thread, never inside the call. Signals `batchChanged(BatchSummary)`, `availabilityChanged`. |
| `DBusBatchesClient : BatchPipelinePort` | The only GUI code that calls `org.holonight.Packages1.Batches`. Asynchronous calls only (REQ-NF-001), the timeouts of 5.1, a `DBusOwnerTracker` and a `QDBusServiceWatcher`; reads `ProtocolVersion` with `GetAll`; on an owner change it calls `list` and shows the active batch again. |
| `BatchFlow` (application, Qt-free) | The state machine below. It also uses `BuildPipelinePort` (member review, log) and `HelperPlans`. |
| `BatchController` (QML) | Texts, properties and invokables over `BatchFlow`; owns `BatchChecklistModel`, `BatchMemberModel`, a `ReviewFileModel` and a `BuildLogModel` (the 4b classes, unchanged). Exposes `available`, `open` and `candidateCount`. |
| `BatchChecklistModel` | One row per candidate: checked flag, enabled flag, reason text, versions, pkgnames. Properties `checkedCount`, `fileCount` (REQ-F-004), `overLimit` (`fileCount > 16`) and the ordered `checkedPkgbases`. No size, no byte count. |
| `BatchMemberModel` | The members of the current batch with state, reason text and versions, for the summary, the progress, the install and the result pages. |
| `HelperPlans::lastFailure()` (changed) | The `TransactionFailure` that ended the last plan, valid inside the `done` callback. `TransactionController` returns `TransactionFlow::failure()`. |

`BatchFlow` states: `Idle`, `LoadingCandidates`, `Checklist`, `Beginning`, `ToolchainOffer`, `Notice`, `Preparing`, `Reviewing`, `Summary`, `InstallingDependencies`, `Building`, `Built`, `Staging`, `Installing`, `Ended`, `Cleanup`, `Unknown`. Transitions:

1. `open()`: `LoadingCandidates` then `Checklist` with the rows. The user checks rows; Start is disabled for zero checked rows and for `overLimit`.
2. `start()`: `Begin(checkedPkgbases)`. A refusal shows its text on the checklist. A non-empty `toolchain_missing`: `ToolchainOffer` (the 4b page, once, REQ-F-013), the user confirms the toolchain plan through `requestPlan(Install, names, Toolchain)`. Declined, denied or failed: `End("toolchain_declined" or "toolchain_failed")` and `Ended` (REQ-F-014). Success: `Notice`.
3. `Notice`: the trust notice from the `AurSource` descriptor (`ListSources`), the same text source as 4b (REQ-F-023). Continue calls `Plan`: `Preparing` with the member list updating from `BatchChanged` (a state per member: checking, refused with reason).
4. `Reviewing`: members in state `pending`, `approved` or `dropped`, in order. The page shows "N of M" (position among the non-refused members and their count, REQ-F-015) and, for the current member, the 4b review widgets over the member's build id: `GetReviewPlan` before `GetReviewFiles`, the text on demand, plain text only (REQ-F-016, REQ-F-061). Controls: Approve (disabled while a text read is pending or failed, as `canApprove()` of 4b), Drop, Back, Next. Approve calls `Decide(..., "approve", commit)`; Drop calls `Decide(..., "drop", "")`; Back shows the previous member with its present state and calls `GetReviewPlan` (a review action for the idle timer). There is no control and no setting that skips the review (rule B-008).
5. `Summary`: three lists from the members: approved, dropped by the user, refused (with reasons). Continue calls `Continue`; Back returns to `Reviewing`. If the reply holds `missing`, the state is `InstallingDependencies`: one `requestPlan(Install, names, Dependencies)` whose confirmation lists each name with the members that need it (`PlanPresentation` carries the member lists, REQ-F-025). Success: `StartBuilds`. Declined, denied or failed: `End("dependencies_declined" or "dependencies_failed")` and `Ended` (REQ-F-026). On a helper below version 4 the dependencies are installed as explicit packages with the 4b notice (D-10 of the 4b design).
6. `Building`: the `BatchMemberModel` with one row per member (state, reason) and the log of the current build (`Builds.Attach` on `current`, unchanged `BuildLogModel`). Skip and Cancel batch buttons (Cancel asks for a one-click confirmation inside the page, no helper call). On reattach the flow calls `list`, takes the open batch and attaches to `current` from sequence 0 (REQ-F-033).
7. `Built`: the install confirmation: one row per member that is `built` with `installed -> new` versions, its pkgnames and a checkbox (checked by default), the trust notice, Install and Discard. Install is disabled below helper version 5 with its text. Install calls `BeginInstall(checkedPkgbases)`, then `requestPlan(InstallLocal, files)` with the descriptors of all files, the batch id as `build_id` and `selected` = the pkgnames (`Staging`, then the helper's own preview page, `Installing`).
8. Outcomes of the install plan, from `HelperPlanEnd` and `lastFailure()`: `Succeeded`: `EndInstall("installed")`. `Dismissed`: `EndInstall("dismissed")` and back to `Built`. `Busy`: `EndInstall("busy")`, no automatic retry. `NotAuthorized`: `EndInstall("not_authorized")`, `Ended`, artifacts kept (REQ-F-042). `Refused` or `Failed` with a failure whose code is `PackageNotFound`, `PartialUpgradeRequired`, `NeedsDecision` or `FileConflicts` and whose names include members' pkgnames: a rejection. The flow calls `EndInstall("refused")`, returns to `Built` and flags those members ("conflict or unmet dependency: <names>"). Install stays disabled while a flagged member is checked; the user unchecks it (a button "Uncheck the named packages" does it in one click) and prepares again, which repeats step 7 with the rest (REQ-F-041). The unchecked members stay `built` and keep their artifacts. Every other failure: `EndInstall("failed")` and `Ended`. `Unknown`: `EndInstall("unknown")` and `Ended` with the unknown-outcome notice.
9. `Ended` shows the result lists (installed, not installed with reasons: refused, dropped, failed, skipped, cancelled). Then `GetCleanup`; a non-empty answer offers one remove plan through `requestPlan(Remove, names, Cleanup)` (own confirmation and polkit; no remove call before it, REQ-F-043); `DismissCleanup` ends the offer.
10. The flow never calls a blocking method, never runs a process and never sends a path.

### 5.5 QML (`qml/builds`, `import QtQuick.Controls as Controls`, qualified usage)

New files: `BatchDialog.qml` (container, one dialog like `BuildDialog.qml`), `BatchChecklistPage.qml`, `BatchPreparingPage.qml`, `BatchReviewPage.qml` (reuses `ReviewFileList.qml`, `ReviewTextView.qml`), `BatchSummaryPage.qml`, `BatchProgressPage.qml` (reuses `BuildLogView.qml`), `BatchInstallPage.qml`, `BatchResultPage.qml`, and `BatchMemberRow.qml`. The toolchain, notice and cleanup pages of 4b (`BuildToolchainPage`, `BuildNoticePage`, `BuildCleanupPage`) are reused with data from `BatchController`.

- `ExternalUpdateGroups.qml`: the AUR group header gets one `Controls.Button` "Update all AUR packages" in a `Loader`, active when `batchController` is set, `available` is true and the group has at least one `AurUpdate` item (REQ-F-001). It is disabled while any build dialog is open. The existing one-package Update buttons stay.
- `WorkspaceWindow.qml`: `BatchDialog` and the `BuildIndicator` also show a running or waiting batch (`BatchController.active`).
- Strings that come from AUR data go through `HnLabel { rawText: ... }` or a plain-text read-only view; rule B-007 covers `qml/builds` already. The checklist and every batch QML show counts only, no size (rule B-012).
- The dialog scrolls vertically and independently of the page, as in 4b; the checklist and the member list are `ListView`s.

Implementation notes (group G, 2026-12-16):

- **Shared 4b components take data, not a controller.** `BuildToolchainPage`, `BuildNoticePage`, `BuildCleanupPage`, `ReviewFileList`, `ReviewTextView` and `BuildIndicator` were typed on `BuildsController`. They now take typed properties and emit signals (`installRequested`, `continueRequested`, `fileRequested(index, diff)`, ...). `BuildDialog` and `BatchDialog` each bind their own controller. The objectNames, texts and 4b runtime tests are unchanged.
- **Plan (a) member lists.** There is no `PlanPresentation` type. `TransactionController::setNextPlanNote(text)` is a one-shot note for the next `requestPlan`; the confirmation shows it as its notice while the preview is open. `BatchController` sets the lines "libfoo: needed by one, two" when the flow enters `InstallingDependencies`, just before the flow requests the plan. The `HelperPlans` port is unchanged. The progress page shows the same lines.
- **The cleanup offer is on the result page.** `BatchResultPage` lists the installed and the other packages with their reasons and embeds `BuildCleanupPage` while the state is `cleanup` (REQ-F-043, T-046).
- **`BatchMemberList.qml`** (added): a heading with a count and the `BatchMemberRow`s of the members in some states. The summary, progress, install and result pages use it.
- **Role names that would shadow `Item` properties** are renamed: the member state role is `memberState`, and the checklist's enabled role is `eligible`. `BatchMemberModel` also has a `stateText` role (GUI-owned texts) and a `stateCounts` property.
- **`BatchController::trustNotice`** reads the descriptor text when it is shown, so a batch that was adopted at start (no notice step) still shows the notice on the install page.

## 6. Data flow

### 6.1 Full batch

```
 GUI (BatchFlow)                         holonight-packaged (BatchEngine, BuildEngine)               helper
 ListCandidates --------------------->   aur-status.json + local db + waiting artifacts
 Begin([a,b,c]) --------------------->   probe, toolchain check, record: created (written)
   <-- ok, batch id, toolchain_missing []   (else toolchain plan: requestPlan -> helper; decline -> End)
 trust notice (ListSources) -> Continue
 Plan(batch) ------------------------->  record: planning; for a, b, c in order:
                                            member checking; BuildEngine.plan(a, Update, tag) -> clone, pin,
                                            .SRCINFO, deps, listing; park; member pending | refused (reason)
                                            batch-dependency rule on unsatisfied entries
   BatchChanged ... <------------------  record: reviewing; idle timer starts
 GetReviewPlan/Files/Text(member) ---->  (Builds, unchanged; each call touches the batch timer)
 Decide(a, approve, commit) ---------->  approvals/a/<commit>.json written, member approved
 Decide(b, drop, "") ----------------->  member dropped (no approval record)
 Summary -> Continue ----------------->  drop clones of dropped members; union of missing official dependencies
   <-- missing [(libfoo,[a,c])]          record: awaiting_dependencies
 plan (a): requestPlan(Install, [libfoo], reason dependency) ------------------------------------> PreparePlan ... Execute
 StartBuilds ------------------------->  deps installed? record build_only (union); record: building
                                         a: BuildEngine.start(a) -> unit -> ... -> ready  | failed
                                         next member only after the previous record ended; no helper call between
   BatchChanged / Attach(current) <---   member states, log of the current build
 [Skip] ------------------------------>  stop unit, remove work dir, member skipped, next build
 [Cancel] ----------------------------->  stop unit, rest cancelled ("batch cancelled"), state built
                                         last build ended: one BatchChanged; record: built
 BeginInstall(batch, [a,c]) ---------->  members installing; descriptors of every installed output
 requestPlan(InstallLocal, N files) ---------------------------------------------------------------> PrepareLocalPlan (N fds)
                                                                                                      preview from staged copies
   user confirms; Execute ------------------------------------------------------------------------> polkit install-local; commit
 EndInstall(installed) --------------->  members installed, record: ended (installed)
 GetCleanup -> [cmake]; requestPlan(Remove, [cmake]) own confirmation -> DismissCleanup
```

### 6.2 Rejected install and re-prepare

```
 PrepareLocalPlan(a, c) --------> helper: conflict of c with an installed package -> NeedsDecision, names [c]
 GUI: EndInstall(refused) -> batch built again; row c flagged; Install disabled
 user unchecks c (or "Uncheck the named packages")
 BeginInstall([a]) -> PrepareLocalPlan(a) -> confirm -> Execute -> EndInstall(installed)
 c stays built: its artifact, record and approval are untouched; the single action or a new batch can install it
```

### 6.3 Restart during a batch

```
 holonight-packaged killed while building member 2 of 3        restart: BuildEngine.recover() then BatchEngine.recover()
   unit stopped or already gone                                 member 2 record: failed (service_restarted); member 3: cancelled
                                                                batch: ended (service_restarted); member 1 artifact stays
 GUI: owner changed -> List -> ended batch with reasons; GetCleanup -> offer
```

### 6.4 Review idle timeout

```
 reviewing, one member approved, no call for the injected interval
   timer expires -> members cancelled (clones removed), batch ended "review timed out"
   approvals/<pkgbase>/<commit>.json of the approved member stay
 GUI: BatchChanged(ended) -> result page with the reason
```

## 7. Threading

| Thread | Work |
|---|---|
| `holonight-packaged` main | `BatchesAdaptor`, `BatchesService`, replies, `BatchChanged`. `BatchesService` answers `List`, `Get`, `ListCandidates` cache and cleanup reads from snapshots. |
| `build` | `BuildEngine` and `BatchEngine` (same thread: no lock between them). Git and the sandbox unit as in 4b. The batch idle timer and the build-loop continuation (`QTimer::singleShot(0)`). |
| `aur` | unchanged; each member plan asks `AurInfoPort::lookup` once. |
| GUI main | `BatchFlow`, `BatchController`, the models, `DBusBatchesClient` (asynchronous calls). |
| helper | unchanged (`FdStager` and the resolve on the `WorkRunner`). |

The batch snapshot is an immutable copy under the existing mutex. A pre-check blocks the build thread for the duration of a clone (up to 300 s), as a single `Plan` does; D-Bus and `List` stay responsive because they read snapshots.

## 8. Texts and failure vocabulary (OQ-C8)

New reason codes (appended to `BuildReason`; texts in `build_reasons.cpp` only, as in section 8 of the 4b design). The texts marked "verbatim" are the SPEC's words and are lower case because the GUI shows them after a label ("Reason: skipped by the user").

| Code | Text | Where it appears |
|---|---|---|
| `batch_running` | a batch update is running (verbatim) | `Builds.Plan` refusal, `Begin` refusal |
| `busy` (existing) | Another build is running | `Begin` refusal |
| `batch_member` | This build belongs to a batch update | `Builds` methods on a member |
| `batch_too_large` | A batch holds at most 16 packages and 16 package files | `Begin`, `BeginInstall`, checklist |
| `not_candidate` | "%n" is not an installed AUR package with an update | `Begin` |
| `batch_dependency` | needs %dep, which this batch is updating; update %other first, then %n (verbatim form: "needs bar >= 2, which this batch is updating; update bar first, then foo") | member `refused` |
| `no_installed_output` | None of the installed packages of "%n" is built by its recipe any more | member `refused` |
| `artifact_waiting` (existing) | A built package is waiting to be installed or discarded | disabled checklist row (REQ-F-006: "a built package is waiting to be installed or discarded") |
| `skipped_by_user` | skipped by the user (verbatim) | member `skipped`, summary and result lists |
| `batch_cancelled` | batch cancelled (verbatim) | members not built after Cancel |
| `dropped_by_user` | dropped by the user | member `dropped` |
| `review_timed_out` | review timed out (verbatim) | batch `ended` |
| `toolchain_declined`, `toolchain_failed` | The toolchain was not installed | batch `ended` |
| `dependencies_declined`, `dependencies_failed` | The build dependencies were not installed | batch `ended` |
| `no_approved_members` | No package was approved | batch `ended` |
| `nothing_to_do` | No package can be updated | batch `ended` (REQ-F-012) |
| `nothing_built` | No package was built | batch `ended` |
| `undecided_members` | Every package needs a decision first | `Continue` refusal |
| `installed`, `discarded`, `cancelled`, `expired`, `service_restarted` (existing text) | as listed | batch `ended` |

Failures of one build keep their 4b codes (`build_failed`, `timed_out`, `log_too_large`, `disk_space`, `artifact_store_full`, `package_invalid`, `source_download_failed`, `dependencies_missing`). The summary page and the result page list members under "Approved", "Dropped" (user drops and skips) and "Refused" (pre-check and dependency refusals, with `failed` builds in their own "Failed" list), each with `reason_text`. GUI-owned texts: "Update all AUR packages", "N of M", "Skip this package", "Cancel batch", "Update the package helper to install batches", "Uncheck the named packages", and the page labels.

## 9. Security and robustness

- **Same boundaries as 4b.** The only programs `holonight-packaged` starts are `git` and `systemd-run`; every build runs in the hardened transient unit of section 5.4 of the 4b design, one at a time. The helper installs after polkit `auth_admin`, once for the whole transaction, never cached. `holonight-packaged` and the GUI change no package (REQ-C-002). Rule B-003 and B-001 still cover the new files.
- **Review gate.** `BatchEngine::startNext` calls only `BuildEngine::start`, which needs the approval record of exactly the pinned commit (`no_approval` otherwise) and exports exactly that commit. `Decide("approve")` needs the commit that the user reviewed. No path starts a member that was not approved by the user (REQ-F-016, rule B-008).
- **Batch-wide approval is not a blanket approval.** Each member has its own approval record and its own review; the summary only collects them. A review that times out ends the whole batch.
- **Members cannot be addressed from outside.** The `Builds` methods that change a member refuse while its batch is open (`batch_member`), so a second client cannot approve, start or discard a member behind the batch.
- **Descriptors and staging.** The batch uses the helper's staging as in 4b (F-1): `fstat` on each descriptor, `pread` copies, digests bound, root-owned directory. The 16-file cap is also a safety bound for the bus (F-2).
- **Untrusted text.** Reasons, member names, review text, diffs and log lines are plain text (B-007). `reason_arg` and the dependency text of `batch_dependency` come from `.SRCINFO` and are sanitized as other reasons.
- **No network in the helper.** Nothing in `apps/helper`, `src/transaction` or `src/helper_protocol` names the AUR or opens a socket (rules H-006, S-008, REQ-C-003).
- **Disk.** Parked members keep their clones until the builds or the end of the batch: at most 16 clones of at most 256 MiB each; the 2 GiB free-space check before every build stays. A batch that ends removes every clone (`removeWork`) and recovery removes work directories without a record, as in 4b.
- **Artifacts of other builds.** A row disabled by a waiting artifact is never built, and the artifact record and file are never opened by the batch (REQ-F-006). The planning code finds only candidates from `ListCandidates` (REQ-F-007).

## 10. Test plan

### 10.1 Support code and executables

Reused unchanged: `FakeProcessRunner`, `FakeUserUnitManager`, `git_fixture.h`, the fake oracle, install state, built-package reader and AUR info, `FakeClock`, `FakeJournal`, `private_bus.h`, `BuildEngineRig`, `PackagedBuildsDbusTest`, `MockPackageSource`, `FakeBuildsClient`. New: `tests/support/fake_batch_ports.h` (`FakeCandidateSource`, `FakeBatchStore`), `tests/support/fake_batches_client.h` (a `BatchPipelinePort` with scripted replies, for the GUI and runtime tests), `tests/builds/batch_engine_rig.h` (a `BuildEngineRig` plus a `BatchEngine`, several fixture repositories with split packages, a fake helper recorder that counts calls and a fake `free_space`), `tests/packaged/packaged_batches_rig.h` (private bus rig around the batch service with a recording fake helper port), `tests/runtime/runtime_batches.h` (`RuntimeBatches : RuntimeExternalSources`). The fake `systemd-run` of 4b gets one more script knob (`unit_delay_ms`) for the "no two units overlap" tests. No test reaches `aur.archlinux.org` or any other host; no D-Bus test sends an auto-start call; helper tests use fixture roots under a temporary directory (REQ-C-005).

| Executable | Change | Contents |
|---|---|---|
| `test_holonight_packages_checks` | changed | `tests/build/batch_rules_test.cpp`, `batch_state_machine_test.cpp`, `build_reasons_test.cpp` (new rows); `tests/persistence/json_batch_store_test.cpp`; `tests/application/batch_flow_test.cpp`. Stays libalpm-free and QtDBus-free. |
| `test_holonight_packages_builds` | changed | `tests/builds/batch_engine_plan_test.cpp`, `batch_engine_review_test.cpp`, `batch_engine_build_test.cpp`, `batch_engine_lifecycle_test.cpp` (skip, cancel, restart, timeout), `batch_engine_install_test.cpp`; additions to `build_engine_plan_test.cpp` (tag, parked set, cancel reason). |
| `test_holonight_packages` | changed | `tests/packaged/packaged_batches_dbus_test.cpp` (private bus), `batches_service_test.cpp`, `batches_wire_test.cpp`; `tests/apps/dbus_batches_client_test.cpp`, `batch_controller_test.cpp`, `batch_checklist_model_test.cpp`, `batch_member_model_test.cpp`; additions to `builds_service_test.cpp` (gate, filter) and `external_updates_model_test.cpp`. |
| `test_runtime_controls` | changed | `tests/runtime/test_batch_checklist.cpp`, `test_batch_review.cpp`, `test_batch_progress.cpp`, `test_batch_install.cpp`. Run in `runtime_controls_Holonight` and `runtime_controls_Fusion`. No pointer or focus automation (REQ-C-006). |
| `test_holonight_package_helper` | changed | `local_plan_service_test.cpp` and `helper_local_dbus_test.cpp` (N files, names of a refusal, journal line), `helper_dbus_test.cpp` (introspection, version 5). |
| `test_holonight_transaction` | changed | `tests/transaction/local_install_test.cpp`: three staged files in one transaction, reason unchanged, a conflicting file named, an unmet dependency named, two conflicting request packages named, unchanged database after a refusal. |

### 10.2 Mapping of the acceptance set

| # | Acceptance point | Where |
|---|---|---|
| 1 | Engine and D-Bus (REQ-F-006 to F-031, F-033, F-035 to F-037) | `BatchEngine*Test.*`, `PackagedBatchesDbusTest.*`, `BatchesServiceTest.*` |
| 2 | Helper fixture root (REQ-F-038, F-039, F-041, F-042, F-043) | `LocalInstallTest.*`, `HelperLocalDbusTest.*`, `BatchFlowTest.*` (cleanup set, remove confirmation) |
| 3 | Runtime QML acceptance (REQ-C-008) | `RuntimeBatchChecklist.*`, `RuntimeBatchReview.*`, `RuntimeBatchProgress.*`, `RuntimeBatchInstall.*` in both styles |
| 4 | Integration | `task check`, `task check:integration` |
| 5 | VM gate (REQ-C-011) | section 10.5 |

### 10.3 Policy rules (`scripts/check-layering.py`, fixtures in `tests/policy/test_layering_policy.py`)

| Rule | Check |
|---|---|
| B-010 (new) | The name `org.holonight.Packages1.Batches` appears only in `DBusBatchesClient.*`, `BatchesAdaptor.*`, the XML and tests (T-001 extended). |
| B-011 (new) | The batch GUI and QML never name `Builds` methods that change a build (`Approve`, `Start`, `BeginInstall`, `EndInstall`, `Discard`) for a member; the batch code calls only `GetReviewPlan`, `GetReviewFiles`, `GetReviewText`, `Attach`, `Detach`. |
| B-012 (new) | `qml/builds/Batch*.qml`, `BatchChecklistModel.*` and `BatchController.*` contain no size or byte estimate (`bytes`, `KiB`, `MiB`, `GiB`, `formatSize`, `downloadSize`) (REQ-F-004). |
| B-013 (new) | `BatchEngine` and `BatchesService` contain no call to `PreparePlan`, `PrepareLocalPlan` or `Execute` and no `pacman` or `alpm_` name (REQ-C-002, rule C-001). |
| B-001, B-002, B-003, B-004, B-005, B-007, B-009 | unchanged; their `include` lists already cover the new paths (`apps/packages`, `src/application`, `qml`, `apps/packaged`, `src/build_runner`). |
| B-008 (extended) | the batch review has no skip, bypass or no-review control (REQ-F-016); the member skip is named `skip` and acts on a build, never on a review. |
| U-001, T-001, S-006 | T-001 gets the new interface name (B-010); U-001 and S-006 unchanged. |
| H-006, S-008 | unchanged. A helper test greps the added lines of `apps/helper`, `src/transaction` and `src/helper_protocol` for the word `aur`. |

### 10.4 Traceability: REQ -> component -> test

Suites: checks (`test_holonight_packages_checks`), builds (`test_holonight_packages_builds`), app (`test_holonight_packages`), runtime (`test_runtime_controls`), helper (`test_holonight_package_helper`), txn (`test_holonight_transaction`).

| REQ | Component | Test |
|---|---|---|
| F-001 | `ExternalUpdatesModel`, `ExternalUpdateGroups.qml` | `ExternalUpdatesModelTest.TheBulkActionShowsForTwoAurUpdatesAndNotForZero` (app), `RuntimeBatchChecklist.TheActionShowsOnlyWithUpdatesInBothStyles` |
| F-002 | `buildCandidates`, `BatchChecklistModel` | `BatchRulesTest.ASplitPkgbaseIsOneRowWithItsInstalledNames` (checks), `RuntimeBatchChecklist.TheSplitRowListsBothNames` |
| F-003 | `BatchChecklistModel` | `BatchChecklistModelTest.AllRowsAreCheckedAndTheCountFollows` (app), `RuntimeBatchChecklist.TheCountChangesWithAnUncheck` |
| F-004 | `BatchChecklistModel`, rule B-012 | `BatchChecklistModelTest.TwoPkgbasesAndThreeFilesAreCounted`, `BatchPolicyTest.NoSizeEstimateInTheBatchGui` |
| F-005 | `buildCandidates`, `BatchEngine::begin` | `BatchRulesTest.ADevelopmentPackageHasNoRow`, `PackagedBatchesDbusTest.ADevelopmentPackageIsNotACandidate` |
| F-045 | `selectionLimit`, `BatchChecklistModel`, `BatchEngine::begin` | `BatchRulesTest.SeventeenFilesExceedTheLimit`, `BatchChecklistModelTest.StartIsDisabledAboveTheLimit`, `PackagedBatchesDbusTest.ABatchOfSeventeenFilesIsTooLarge` |
| F-006 | `buildCandidates`, `BatchEngine::begin` | `PackagedBatchesDbusTest.AWaitingArtifactDisablesItsRowAndIsNotBuilt`, `BatchRulesTest.AWaitingArtifactDisablesItsRowAndAnUninstalledPkgbaseHasNone`, `BatchChecklistModelTest.AllRowsAreCheckedAndTheCountFollows` |
| F-007 | `BatchEngine::begin` | `PackagedBatchesDbusTest.ANonCandidateIsRefused`, `BatchPolicyTest.MembersComeOnlyFromTheCandidateList` |
| F-008 | `BuildEngine::plan` with a tag, `BatchEngine::plan` | `BatchEnginePlanTest.FourMembersFailingFourChecksYieldFourReasonsAndNoReview`, `.APassingBatchHasNoRefusal` |
| F-009 | `BatchEngine::plan` | `BatchEnginePlanTest.OneRefusedMemberLeavesTwoForReview`, `PackagedBatchesDbusTest.TheRefusedMemberAndItsReasonAreInTheStatus` |
| F-010 | `memberDependencyRefusal` | `BatchRulesTest.FooNeedingBarGe2WithInstalledBar1IsDropped`, `.FooNeedingBarGe1IsNotDropped`, `BatchEnginePlanTest.TheReasonNamesTheOtherPackageAndVersion` |
| F-011 | `BatchEngine` build loop | `BatchEngineBuildTest.NoHelperCallBetweenTheFirstAndTheLastBuildStart`, `BatchEnginePlanTest.AMemberNeedingABatchOnlyVersionIsDroppedWithZeroStarts` |
| F-012 | `BatchEngine::plan` | `PackagedBatchesDbusTest.TwoRefusedMembersEndTheBatchWithZeroHelperCallsAndUnitStarts` |
| F-013 | `BatchFlow`, `Begin` | `BatchFlowTest.OneToolchainOfferBeforeTheFirstReview` (checks), `RuntimeBatchChecklist.TheToolchainOfferShowsOnceInBothStyles`, `BatchFlowTest.TwoMembersAndMissingGitRecordOneToolchainPlan` |
| F-014 | `BatchFlow`, `BatchEngine::end` | `BatchFlowTest.ADeniedToolchainPlanEndsTheBatchWithZeroReviews`, `BatchEngineLifecycleTest.AFailedToolchainKeepsItsPackagesAndStartsNoUnit` |
| F-015 | `BatchFlow`, `BatchMemberModel` | `BatchFlowTest.OneDropMakesTheNextCounterOneOfTwo`, `RuntimeBatchReview.TheCounterRunsOneOfThreeToThreeOfThree` |
| F-016 | `BatchReviewPage`, member review via `Builds` | `BuildEnginePlanTest.ARebuildShowsTheNewCommitDiffAndStartsOnlyAfterApproval` (the member review is the 4b review on `Builds`), `RuntimeBuildsReview.ADiffReviewShowsTheChangedFileFirst`, `BatchFlowTest.ApproveSendsTheReviewedCommitAndBackShowsThePresentState`, `BatchPolicyTest.NoSkipControlInTheBatchReview` |
| F-017 | `BatchEngine::decide` | `PackagedBatchesDbusTest.ApproveWritesTheFileBeforeTheSecondReview`, `BatchFlowTest.ApproveSendsTheReviewedCommitAndBackShowsThePresentState` |
| F-018 | `BatchEngine::decide` | `PackagedBatchesDbusTest.DropWritesNoApprovalAndLeavesOneMember` |
| F-019 | `BatchEngine::decide`, `BatchFlow` | `PackagedBatchesDbusTest.DropAfterApproveKeepsTheApprovalFile`, `RuntimeBatchReview.BackShowsTheApprovedFirstMember` |
| F-020 | `BatchSummaryPage`, `Continue` | `RuntimeBatchReview.TheSummaryListsApprovedDroppedAndRefusedWithReasons`, `PackagedBatchesDbusTest.ContinueStartsPlanAForApprovedMembersOnly` |
| F-021 | `BatchEngine::continueReview` | `PackagedBatchesDbusTest.DroppingEveryMemberEndsTheBatchWithZeroHelperCalls` |
| F-022 | `BatchEngine` idle timer | `BatchEngineLifecycleTest.A200MsTimeoutEndsTheBatchAndKeepsTheApproval`, `.AnActionEvery100MsKeepsTheBatch`, `.TheProductionTimeoutIsOneHour` |
| F-023 | `BatchFlow`, `AurSource` descriptor | `RuntimeBatchReview.TheNoticeShowsBeforeTheFirstReview`, `BatchPolicyTest.NoNoticeTextInTheBatchQml` |
| F-024 | `BatchEngine::continueReview`, `BatchFlow` | `BatchEngineReviewTest.TwoMembersNeedingLibfooYieldOneName`, `BatchFlowTest.NoPlanABeforeTheLastApproval` |
| F-025 | `BatchProgressPage` (dependency lines), `TransactionController::setNextPlanNote` (5.5 notes) | `RuntimeBatchInstall.PlanAShowsLibfooWithBothMembers` |
| F-026 | `BatchEngine::end`, `BatchFlow` | `PlanAEndTest.ANotSucceededPlanAEndsTheBatchAndKeepsApprovals` (denied and failed), `BatchFlowTest.ADeclinedPlanAEndsTheBatchAsDeclined`, `BatchEngineLifecycleTest.AFailedPlanARecordsTheBuildOnlyNamesBeforeItEnds` |
| F-027 | `BatchEngine::continueReview` | `BatchEngineBuildTest.NothingMissingStartsTheFirstBuildWithZeroPlanACalls` |
| F-028 | `BatchEngine::startBuilds` | `BatchEngineBuildTest.TwoBuildOnlyPackagesAreRecordedUnderTheBatch`, `.AnEarlierInstalledPackageIsNotRecorded` |
| F-029 | `BatchEngine` build loop | `BatchEngineBuildTest.ThreeUnitsStartInChecklistOrderWithoutOverlap`, `.ABuildOf200MsNeverOverlapsTheNext` |
| F-030 | `BuildEngine::start` per member | `BatchEngineBuildTest.FreeSpaceFallingTo1GiBRefusesTheSecondMember`, `.EveryBuildHasTheSameUnitProperties` |
| F-031 | `BuildsService`, `BatchEngine::begin` | `PackagedBatchesDbusTest.ASingleBuildDuringABatchIsRefused`, `.ABatchDuringASingleBuildIsRefused` |
| F-032 | `BatchEngine::onBuildChanged` | `BatchEngineBuildTest.AFailedMiddleBuildDropsOnlyItsMemberAndKeepsItsLog`, `.ARefusedStartDropsTheMemberAndStartsTheNext` |
| F-033 | `BatchEngine`, `BatchesAdaptor`, `DBusBatchesClient` | `PackagedBatchesDbusTest.ADisconnectKeepsTheBatchRunning`, `.AReattachGetsMemberStatesAndBufferedLines`, `RuntimeBatchProgress.TheReattachedBatchShowsProgressAndLog` |
| F-034 | `BatchEngine::finishBuilds`, `BatchChanged` | `BatchEngineBuildTest.OneBuildPhaseEndWithTheCountsTwoAndOne`, `BatchEngineLifecycleTest.CancelDuringTheSecondOfThreeOffersOnlyTheFirst` |
| F-035 | `BatchEngine::skip`, `BuildEngine::cancel` | `BatchEngineLifecycleTest.SkipStopsOnceRemovesTheWorkDirAndStartsTheNext`, `PackagedBatchesDbusTest.TheSkippedMemberCarriesItsReason` |
| F-036 | `BatchEngine::cancel` | `BatchEngineLifecycleTest.CancelDuringTheSecondOfThreeOffersOnlyTheFirst`, `RuntimeBatchProgress.TheCancelControlAndTheCancelledReasonShow` |
| F-037 | `BatchEngine::recover` | `BatchEngineLifecycleTest.ARestartDuringTheSecondOfThreeEndsTheBatchAndStartsNothing`, `.TheArtifactOfTheFirstMemberKeepsItsHash` |
| F-038 | `BatchEngine::beginInstall`, `DBusTransactionService` | `PackagedBatchesDbusTest.OneBeginInstallReturnsThreeDescriptors`, `BatchFlowTest.OneInstallPlanWithThreeFiles`, `LocalInstallTest.ThreeStagedFilesInstallInOneTransaction` (txn) |
| F-039 | `BatchEngine::beginInstall` | `BatchEngineInstallTest.OnlyInstalledOutputsAreSelected`, `LocalInstallTest.InstallReasonsAreUnchanged` |
| F-040 | `BatchInstallPage` | `RuntimeBatchInstall.ThreeRowsShowOldToNewVersionsAndTheNotice` |
| F-041 | `plan_resolver.cpp`, `BatchFlow` | `LocalInstallTest.AConflictingFileIsRefusedAndNamed` (txn), `HelperLocalDbusTest.TheRefusalNamesTheRequestPackage` (helper), `RuntimeBatchInstall.TheNamedPackageIsUncheckedAndTheInstallProceeds` |
| F-042 | `BatchEngine::endInstall` | `BatchEngineInstallTest.ADeniedInstallKeepsEveryArtifactAndEndsTheBatch`, `.AFailedInstallStillOffersTheCleanup` |
| F-043 | `BatchEngine::cleanup`, `BatchFlow` | `BatchEngineInstallTest.OnlyTheUnrequiredBuildOnlyPackageIsOffered`, `BatchFlowTest.NoRemoveCallBeforeTheConfirmation` |
| F-044 | `BatchEngine::cleanup`, `cleanupOf` | `BatchEngineInstallTest.ToolchainAndPreinstalledPackagesAreNeverOffered`, `.APlanAPackageIsOffered` |
| NF-001 | `DBusBatchesClient` | `BatchPolicyTest.NoBlockingBatchCallInTheGui`, `DBusBatchesClientTest.ASilentServiceKeepsTheLoopWithin100Ms` |
| NF-002 | `BatchEngine`, `JsonBatchStore` | `BatchEngineLifecycleTest.AKillAfterEachStepRestartsWithTheWrittenState` |
| NF-003 | `BuildJournal` | `BatchEngineLifecycleTest.OneJournalLinePerMemberChangeWithBatchIdAndReason`, rule B-009 |
| NF-004 | `ArtifactStore`, `BuildEngine::keepOutputs` | `BatchEngineBuildTest.ASecondMemberOverTheStoreLimitIsDroppedAndTheThirdBuilds` |
| NF-005 | `BatchesAdaptor` | `PackagedBatchesDbusTest.TheSignalArrivesWithinOneSecondOfAStateChange` |
| C-001 | CMake, `task layering-check` | `BuildPolicyTest.NoNewFindPackageComponentAndNoLibgit2` (existing), `task layering-check` |
| C-002 | rules B-001, B-013, `BatchFlow` | `BatchFlowTest.TwoMembersAndMissingGitRecordOneToolchainPlan`, `BatchFlowTest.OneInstallPlanWithThreeFiles`, `BatchFlowTest.NoRemoveCallBeforeTheConfirmation`, the `b013-*` cases of `layering_policy_fixtures` |
| C-003 | helper diff, rules H-006, S-008 | `HelperBusTest.ProtocolVersionIsSix` (renamed from `ProtocolVersionIsFive` by install-provider-choice), `helper_artifacts` and `helper_artifacts_fixtures`, rules H-006 and S-008 (`layering_policy`) |
| C-004 | `Batches.xml`, helper XML | `PackagedBatchesDbusTest.TheIntrospectionEqualsTheRecordedFile`, `.NoMemberOutsideTheRecordExists`, `HelperBusTest.TheIntrospectionAnswersWithTheMembersOfTheInstalledXml` |
| C-005 | tests | policy S-005 and the rule for `tests/builds`, `task check` with `--network=none` |
| C-006 | tests | policy C-010 and U-003 for `tests/runtime` |
| C-007 | tasks | `task format-check`, `task tidy`, `task layering-check` |
| C-008 | QML | `task qml-lint`, policy fixtures, the `RuntimeBatch*` suites in both styles |
| C-009 | stores | `BatchEngineBuildTest.AFullRunInATempHomeCreatesOnlyBatchApprovalLogAndArtifactEntries` |
| C-010 | docs | `BuildPolicyTest.EveryBatchRequirementHasATestInTheDesign` (parses this table against the SPEC ids), `tests/policy/test_batch_docs.py` (READMEs, user doc) |
| C-011 | gates | the manual VM gate `T-053` (section 10.5), recorded in `apps/packages/README.md` and `apps/helper/README.md` |

### 10.5 Manual release gate (REQ-C-011, OQ-C9)

Run from the umbrella checkout (not from this repository's session), only after the Phase 4b VM gate T-059 is recorded as passed, after `task check` and `task check:integration` are green on the change commit, in the Arch VM `hn-transactions-sdd` with the installed hardened helper (version 5) and a real polkit agent. Three real AUR packages that are installed in an older version, chosen by the umbrella plan before the run: (P1) a plain package, (P2) a split package with at least two outputs of which one is installed, (P3) a package that is made to fail by the operator (stop its unit with `systemctl --user stop holonight-build-<id>` during its build; no source edit). Run 1: select P1, P2, P3; review and approve all; plan (a); the builds run unattended; P3 is reported with its reason; one install of two packages in one transaction (one polkit prompt); the cleanup removes only build-only dependencies. Run 2: a new batch that is cancelled in the middle; the install step offers the built member only. Each step gets a date and a result line in `apps/packages/README.md` and `apps/helper/README.md` (REQ-C-011).

## 11. Key decisions, alternatives, risks

### 11.1 Decisions

| # | Decision | Rationale |
|---|----------|-----------|
| D-C1 | A new interface `org.holonight.Packages1.Batches` (version 1) on the same object. `Builds.xml` and its version stay. The batch reuses the read-only `Builds` methods per member build id. | The batch needs orchestration, not new per-build operations. A separate XML keeps the REQ-C-004 diff additive and each interface independently versioned. A 4b service without it simply has no `Batches` interface and the GUI hides the action. |
| D-C2 | The service owns the batch (`BatchEngine` on the `build` thread). The GUI observes `BatchChanged` and calls `Decide`, `Continue`, `StartBuilds`, `End`, `Skip`, `Cancel`. Facts that only the GUI sees (a declined or failed helper plan) are reported by `End`. | REQ-F-033 (the batch survives the GUI) and the rule that `holonight-packaged` never talks to the helper (D-22 of the 4b design). |
| D-C3 | The helper names the request packages that cause a rejected local preview through the existing `names` field, with protocol version 5; no new field, method or code. | OQ-C5. The wire shape stays, the helper diff is one function and a version constant (REQ-C-003). A per-file pre-check would stage and load every file several times. The dependency text stays in the helper journal. |
| D-C4 | `BuildEngine` gets a parked set and a batch tag instead of a second engine or a second `Active`. Each member runs the unchanged `plan`, `approve` and `start`. | One code path for every per-build rule (REQ-F-008, F-030). One `Active` at a time keeps `lookup_pending_` and the timers valid. A parallel engine is a non-goal. |
| D-C5 | The GUI gets `BatchFlow`, `BatchController` and own pages; it reuses `BuildPipelinePort`, `ReviewFileModel`, `BuildLogModel`, `HelperPlans` and the 4b review widgets. | The single flow is tied to one build; extending it would raise a state space of 19 states by the batch states. Reuse stays at the port and widget level. |
| D-C6 | Review decisions are reversible until `Continue`: a drop only marks the member and keeps its clone; clones of dropped members are removed at `Continue`. | REQ-F-019 (Back) with no re-clone. Approvals are never deleted. |
| D-C7 | The batch record keeps the union of the build-only packages; `cleanupOf(names)` is the 4b filter as a function. | One cleanup offer per batch (REQ-F-043) and one filter for single and batch. |
| D-C8 | `JsonBuildStore::prune` keeps the records and logs of members of a batch that is not `ended`, or whose cleanup is not dismissed. | A failed member's log must outlive the 10-record window of a 16-member batch (REQ-F-032). Total log size stays bounded by the 50 MiB rule. |
| D-C9 | A batch has at most 16 members and 16 package files; the checklist shows the count and disables Start above the limit while keeping every row checked by default; the service refuses `batch_too_large`. | The system bus carries at most 16 descriptors in one message (F-2), and REQ-F-038 requires one `PrepareLocalPlan`. |
| D-C10 | No notification port; the end of the build loop is one `BatchChanged` (amended 2026-12-16; the first design had a session-bus `NotificationSink`). | Rule C-007 forbids notification integration in `src`, `apps` and `qml`, and earlier specs leave desktop notifications to holonight-shell. |
| D-C11 | A helper below version 5 disables the batch install with its own text; the single flow keeps needing version 4. | Without the rule of D-C3 the GUI cannot match names to members; a degraded unnamed rejection would break REQ-F-041. |
| D-C12 | `wireBuilds` builds the batch objects in the same function. No change in `main.cpp`. | The cognitive-complexity limit of `main.cpp` (F-15 of the 4b design). |
| D-C13 | The toolchain step precedes the pre-checks, and the batch record precedes the toolchain step. | `git` is needed to clone (F-7); a decline then ends a recorded batch (REQ-F-014). |
| D-C14 | Review idle timeout: 1 hour, the existing `BuildLimits::review_idle_timeout`, injectable; one timer per batch covers `created`, `reviewing` and `awaiting_dependencies`; each review action and each `Builds` review read on a member restarts it. | OQ-C6. Reuse of the Phase 4b value; a longer, per-member sum would make a stalled GUI block the slot for hours. Plan (a) waits are covered too. |
| D-C15 | A refused start of an approved member (disk space, artifact store, dependencies missing) cancels its build record with that reason and drops the member; it is not a retry. | The state machine of 4b has no `reviewing -> failed`; `cancelled` with the reason is the existing way to end a reviewing build. |
| D-C16 | A batch declined, denied or failed at install ends; a rejection, `busy` or a closed confirmation returns to `built`. Unchecked members stay `built` as artifacts. | REQ-F-042 (artifacts kept, single action or new batch) and REQ-F-041 (prepare again with the rest). |
| D-C17 | One member plan for each pkgbase asks the AUR for its first installed pkgname. | Reuse of `plan()` unchanged; at most 16 requests of the 1 000 per 24 h budget. |
| D-C18 | The member dependency rule runs in the pure `batch_rules` after the member's own plan, from the unsatisfied entries. | No new planner path; testable with no process (REQ-F-010). |

### 11.2 Alternatives considered

| Alternative | Why not |
|---|---|
| Extend `Builds` with batch methods and a `ProtocolVersion` 2. | Mixes two lifecycles in one XML, moves the version of an interface that 4b clients accept, and enlarges the diff of an approved contract. |
| Make the batch a client-side loop of 4b single builds. | A closed GUI would stop the batch (REQ-F-033); the one-slot rule and the restart rule would need the GUI's help. |
| A second `BuildEngine` per member, in parallel. | Non-goal; breaks the single `Active` assumptions and the 2 GiB and artifact limits. |
| Pre-check all members first, then re-clone for the review. | Doubles clone cost and the AUR request budget; the parked clone is the same data. |
| A per-file preview in the helper to name the culprit. | N more `alpm_pkg_load` and resolve passes; a conflict between two request packages is invisible per file. |
| A new helper code (`LocalPlanRejected`) with a name field. | A wire and ordinal change (count 33) for information the existing `names` can carry. |
| Install in chunks of 16 for large batches. | REQ-F-038 requires one transaction; chunks break atomicity and the polkit prompt count. |
| Clear the `batch` link when the batch ends so the single action sees members at once. | The link is needed for the cleanup offer after a restart and for the result page; the gate (`batch_member`) already ends with the batch. |
| A synchronous `Skip` that waits for the next build to start. | The reply would wait on a unit start; the new state arrives through `BatchChanged`. |

### 11.3 Risks

| # | Risk | Mitigation |
|---|------|------------|
| R-C1 | The pre-checks of 16 members take up to 16 clones in sequence (minutes) and disk for 16 clones. | A progress page with a state per member; Cancel works in `planning` (interrupts git); clones are bounded at 256 MiB each; the 2 GiB check runs before every build. |
| R-C2 | A parked clone is stale after hours: the AUR may have moved; the build uses the pinned commit, which is what the user reviewed. | By design (REQ-F-016); the idle timeout ends an abandoned review after 1 hour. |
| R-C3 | The helper rule changes the names that a single-file local plan returns (dependency to package). | Version 5 and the same-task update of the 4b tests; the 4b flow does not print those names. |
| R-C4 | A batch install is one polkit prompt for N unsigned packages whose scriptlets run as root. | The mandatory per-member review, the trust notice in the confirmation (REQ-F-040), `auth_admin` never cached; this is the 4b risk R-1 times N, stated in the user documentation. |
| R-C5 | A user may expect a development package in the batch. | REQ-F-005 excludes them by rule; the user documentation points to the single Rebuild action (G-C5). |
| R-C6 | Members share official dependencies; an incompatible union could make plan (a) fail. | A failed plan (a) ends the batch with approvals kept (REQ-F-026); the user can start a smaller batch. |
| R-C7 | `BuildEngine::cancel` and `adopt` on a parked set add paths to a 1 500-line class. | The additions are small functions with their own tests (`build_engine_plan_test.cpp` additions); the batch logic lives in `BatchEngine`. |
| R-C8 | A client that calls `Builds.Approve` on a member would bypass the batch. | The `batch_member` gate, tested. |
| R-C9 | Without holonight-shell support, nothing tells a user away from the window that the build phase ended. | Accepted: the window shows the summary page; the shell may notify on `BatchChanged` later. |

## 12. Resolution of the open questions

| OQ | Decision |
|---|---|
| OQ-C1 | A new interface `org.holonight.Packages1.Batches`, version 1 (section 5.1, D-C1). `Builds` is unchanged and stays at version 1. The helper `ProtocolVersion` moves from 4 to 5 for the rule of section 5.2; `PrepareLocalPlan` itself already accepts several files (F-1), so no method or limit changes. |
| OQ-C2 | `S/batches/<id>.json` (section 4.3), written at `Begin` before the toolchain step and before any clone, and before each later step; members carry `"batch"` in their build records; retention in section 4.3 and D-C8. The record serves the restart rule, the cleanup offer and the reattach. |
| OQ-C3 | A separate `BatchFlow`, `BatchController`, models and pages; the review, log, toolchain, notice and cleanup parts of 4b are reused through the same ports and widgets (section 5.4, D-C5). |
| OQ-C5 | `PrepareLocalPlan` takes several files today and a rejection returns `(code, names, choices)`. The helper now fills `names` with the request packages that cause the refusal (section 5.2, D-C3); version 5. |
| OQ-C6 | 1 hour, the existing `review_idle_timeout`, injectable; one batch timer (D-C14). |
| OQ-C7 | Confirmed (D-C13): a declined, denied or failed toolchain plan ends the batch before the first review (`End("toolchain_declined" or "toolchain_failed")`). The toolchain packages that were installed stay. |
| OQ-C8 | Section 8: `skipped_by_user` "skipped by the user", `batch_cancelled` "batch cancelled". They show in the member rows of the progress page, in the install step for members that did not build, and in the "Dropped" list of the result page. |
| OQ-C9 | Confirmed: the gate runs from the umbrella after T-059 (section 10.5). The three packages are one plain, one split and one forced to fail; the umbrella plan names them. |

## 13. Problems found in the SPEC (gaps and conflicts)

| # | Finding | Handling |
|---|---------|----------|
| G-C1 | The overview puts the toolchain offer after the pre-checks; the clone needs `git`, and REQ-F-013 and REQ-F-014 say "before the first review" and "ends the batch". | The offer comes before the pre-checks, after `Begin` (D-C13). |
| G-C2 | REQ-F-038 requires one `PrepareLocalPlan` for every file; the system bus carries at most 16 descriptors per message. | Limit of 16 package files per batch (D-C9), accepted by the user and added as REQ-F-045. |
| G-C3 | REQ-F-041 says a rejected preview names the packages. The helper named dependencies. File conflicts are found only at `Execute`, before the commit point. | D-C3 covers both stages; the GUI treats a named `FileConflicts` failure of `Execute` as a rejection too. |
| G-C4 | A pkgbase whose recipe no longer builds any installed package would produce an empty selection. | The member is refused with `no_installed_output`. |
| G-C5 | 4a never compares development packages by version (`aur_status.cpp`), so they are never `AurUpdate`. | Resolved in the SPEC: REQ-F-005 now excludes them; `buildCandidates` skips `Development`. |
| G-C6 | REQ-F-028 says plan (a) "installs" the packages recorded; the service never sees plan (a). | The recorded set is the `Sync` class makedepends and checkdepends entries that are installed when `StartBuilds` (or `End` for a failed plan (a)) runs, the rule of 4b `startRefusal`. |
| G-C7 | REQ-F-030 says the free-space check runs before each build. `startRefusal` already does it per start. | Test only. |
| G-C8 | REQ-F-037 lists a `building` member only; members in `reviewing` also hold clones. | The engine's recovery cancels `planning` and `reviewing` records (D-16 of the 4b design); the batch ends. |
| G-C9 | The SPEC has no OQ-C4. | None needed; the numbering gap is kept so that references stay stable. |
| G-C10 | The SPEC quotes some reasons in lower case; the 4b table is sentence case. | Section 8 sets the quoted ones verbatim and the others in sentence case; tests compare codes first and texts exactly. |
| G-C11 | REQ-F-022 lists "back" as a review action; Back is a GUI move. | A back move reads `GetReviewPlan` of the earlier member, which restarts the timer (section 5.3, step 4). |
| G-C12 | REQ-C-003 limits the helper diff to the request, its version and its error text. | The diff is one function, one constant and one XML comment line (section 5.2). |

## 14. Implementation groups

Providers before consumers. Group A (helper) is published before any consumer commit. B and C can run in parallel with A. A group ends with a pause for review (SDD stage 4).

| Group | Components and files | Depends on | Gate (tests) |
|---|---|---|---|
| A. Helper provider | A1: `src/transaction/src/plan_resolver.cpp` (names of a refused local preview), journal line, `HelperIdentity.h` (version 5), helper XML comment, `check-helper-artifacts.py`, `apps/helper/README.md`. A2: update the 4b tests that assert dependency names; new tests for N files. | none | `LocalInstallTest.*` (three files, conflicting file named, unmet dependency named, two conflicting request packages named, database unchanged), `HelperLocalDbusTest.*`, `HelperDbusTest.*` (version 5, XML equals record), `HelperArtifactsTest`, `HelperPolicyTest.NoAurWordInTheAddedHelperLines` |
| B. Pure types and rules | B1: `batch_types.*`, `batch_ports.h`, `BuildRecord::batch`, `BuildSummary::batch`, new `BuildReason` values and rows (`build_reasons.cpp`), `BuildLimits` fields. B2: `batch_rules.*` (`buildCandidates`, `memberDependencyRefusal`, `selectionLimit`), `batch_state_machine.*`. | none | `BatchRulesTest.*`, `BatchStateMachineTest.*`, `BuildReasonsTest.*` |
| C. Stores | `JsonBatchStore`, `batchesDir()`, `"batch"` key in `JsonBuildStore`, prune predicate, retention. | B1 | `JsonBatchStoreTest.*` (modes, atomic write, invalid file, retention), `JsonBuildStoreTest` additions |
| D. Engines | D1: `BuildEngine` changes (tag, parked set, `adopt`, `cancel(build, reason)`, `cleanupOf`) and their tests. D2: `BatchEngine` (begin, plan, decide, continue, start loop, skip, cancel, end, timer, install, cleanup, recover), the fakes and rigs. | B, C | `BatchEngine*Test.*`, `BuildEnginePlanTest` additions, all existing `test_holonight_packages_builds` suites unchanged and green |
| E. Service and protocol | `BatchesProtocol`, `Batches.xml` and introspection template, `BatchesAdaptor`, `BatchesService`, `BuildHost` (`callBatch`, snapshot, event forward), `BuildsService` (gate, filter, `batch_running`), `AurStatusCandidates`, `BuildJournal` field, `BuildWiring`, CMake and install lines. | D | `PackagedBatchesDbusTest.*`, `BatchesServiceTest.*`, `BatchesWireTest.*`, `BuildsServiceTest` additions |
| F. GUI data layer | `BatchPipelinePort`, `HelperPlans::lastFailure()`, `BatchFlow`, `DBusBatchesClient`, `BatchController`, `BatchChecklistModel`, `BatchMemberModel`, `TransactionController` and `PackagesApplication` wiring, `FakeBatchesClient`, `ExternalUpdatesModel` action role. | A (helper version), E (through the port and fakes) | `BatchFlowTest.*`, `BatchControllerTest.*`, `DBusBatchesClientTest.*`, model tests, `ExternalUpdatesModelTest` additions |
| G. QML | `qml/builds/Batch*.qml`, the group button in `ExternalUpdateGroups.qml`, `WorkspaceWindow.qml` and the indicator; runtime acceptance in both styles. | F | `RuntimeBatchChecklist/Review/Progress/Install` in `runtime_controls_Holonight` and `runtime_controls_Fusion`, `task qml-lint`, policy fixtures |
| H. Policy, documentation, release | Rules B-010 to B-013 and the T-001, B-008 extensions with fixtures, `tests/policy/test_batch_docs.py`, `apps/packages/README.md` ("Update all AUR packages"), `apps/helper/README.md`, user documentation, `AGENTS.md` paragraph, `task check`, `task check:integration`, the VM gate and its record (from the umbrella). | A to G, T-059 | `task layering-check`, `task check`, `task check:integration`, the manual gate |

Rationale: group A is the only change to a privileged process, so it is small, tested on fixture roots alone and published first. B and C are pure and need no process. D is the first code that changes the build pipeline; its tests run through the fake runner before E exposes it on the bus. F depends on the helper version (A) and on the service only through the port and its fake. G consumes the controller. H is last because the gates need everything.

## 15. Verification notes (proportional)

- After each group run `task format-check`, `task tidy`, `task layering-check` and `task test` (group G also `task qml-lint`). Run `task check` and `task check:integration` once on the final commit (REQ-C-007).
- Group A touches the helper: run `scripts/check-helper-artifacts.py` and `python3 -m unittest tests/policy/test_helper_artifacts.py` after each of its tasks, and grep the added helper lines for the word `aur`.
- Group D changes `BuildEngine`: the whole 4b `test_holonight_packages_builds` set must stay green before the batch tests are added.
- No test reaches a remote host; `file://` fixtures, fake `systemd-run`, fakes and fixture roots only. D-Bus tests run on a private `dbus-daemon --session` and send no auto-start call (REQ-C-005).
- A change to this design that adds a D-Bus member, adds a helper code, changes a JSON schema field or moves a component between targets needs this document updated in the same commit. Phase 4a and 4b documents are not edited.

### Reattachment and cleanup recovery

A followed batch missing from List is retrieved with Get, including an ended result without cleanup. A missing record clears progress. Reviewing resumes at the first pending decision or at Summary when all decisions are recorded. Fresh attachment prefers an open batch. Otherwise the GUI rechecks distinct ended offers newest first through GetCleanup, skipping empty answers. Each removal still needs confirmation. Newer attachment attempts supersede outstanding recovery reads.

### Storage failure during planning and building

A failed write freezes the batch, stops the review timer and answers a pending Plan once with DiskSpace. Get, List and BatchChanged expose that diagnostic on the last durable phase. The build thread releases parked and active work through BuildEngine, retrying a completed member's final write when necessary. It preserves approvals, checked artifacts, completed outcomes and recorded cleanup names. Unfinished members become cancelled.

The slot stays reserved through cleanup and the atomic terminal write. After an immediate attempt, failures back off from 100 ms to 5 s. Only a durable terminal record publishes Ended. The retry never schedules another member. Invalid transitions never enter storage recovery. A service restart follows the normal restart rule from the last durable state.

### Helper plan ownership

One submission guard covers all four helper plans. Synchronous rejection releases it immediately. Reset invalidates older callbacks. A rejected cleanup retains the offer and shows the busy notice so the user can retry. Each accepted plan still requires its own confirmation.

### Refusal diagnostics

Schema 1 optionally stores the sanitized member refusal as reasonText, limited to 1024 UTF-8 bytes per member within the 64 KiB file limit. Transitions clear stale text. The summary uses this diagnostic when present and otherwise formats the reason code. Batch dependencies still use reasonArg. The wire field and display remain unchanged.
