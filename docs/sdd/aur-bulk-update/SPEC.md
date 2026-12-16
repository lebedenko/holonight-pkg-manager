# AUR bulk update (Phase 4c) — SPEC (HoloNight Packages)

Status: Draft, 2026-12-16. Requirements are written in EARS. This SPEC states what the bulk update of AUR packages must do and how each requirement is verified. It builds on the single-package build workflow (`docs/sdd/aur-build-workflow/SPEC.md`, Phase 4b) and on the read-only Phase 4a (`docs/sdd/external-sources-aur/SPEC.md`). It does not restate the per-build rules of Phase 4b. It refers to them by number. Where this cycle changes a Phase 4b requirement, the text says so and cites it as "aur-build-workflow REQ-F-NNN". It does not fix class names, file layouts, the exact D-Bus signatures or the introspection text. Those are settled by Design and recorded under "Open questions for design". No open question changes a requirement.

Template labels: **[U]** Ubiquitous, **[E]** Event-driven, **[S]** State-driven, **[O]** Optional feature, **[X]** Unwanted behaviour (the "If…, then…" template). Requirement IDs: `REQ-F` functional, `REQ-NF` non-functional, `REQ-C` constraints.

## Overview

Phase 4b lets the user update one AUR package at a time. A user with many outdated AUR packages must start each update by hand, review each one, and install each one. This cycle adds one batch. The user selects several installed AUR packages that Phase 4a reports as `AurUpdate`. The application checks them, asks for review of each one, builds them in turn without the user present, and installs the results in one helper transaction.

The batch reuses the Phase 4b pipeline for every package. It adds these steps:

1. The user opens the checklist and selects the packages to update.
2. `holonight-packaged` clones and pins each selected package and runs the Phase 4b pre-build checks. It drops the packages that fail, and it drops the packages whose dependency on another batch member is not met by the installed version.
3. The toolchain offer of Phase 4b is shown once, if needed.
4. The user reviews each remaining package in turn, and approves or drops it.
5. The user confirms plan (a) once for the missing official dependencies of all approved packages.
6. `holonight-packaged` builds the approved packages one after another, with no user input.
7. The user confirms one local-package install of all built files.
8. The app offers one cleanup of the build-only dependencies that plan (a) installed.

A batch never orders the builds, never installs a package in the middle of the batch, and never builds an AUR dependency. Each package is updated from the installed version to the version the AUR offers now.

Phase 4c does not add a new kind of package. It updates only packages that are already installed.

Flatpak and AppImage are not part of this feature.

## Scope

In scope:

- The "Update all AUR packages" action and its checklist of installed `AurUpdate` packages.
- Pre-checks of each selected package, and the batch-member dependency rule.
- The single toolchain plan for the batch.
- The sequential review, the approval and drop actions, the summary page and the review idle timeout.
- The single plan (a) for all approved packages.
- The sequential, unattended builds in one fixed order, with the rule that one build or one batch runs at a time.
- The batch progress, the reattach, the end-of-build-phase signal, skip, cancel and the restart rule.
- The single local-package install of all built files, the preview rejection and the uncheck and re-prepare step.
- The single cleanup of build-only dependencies at the end of the batch.
- The D-Bus contract, the GUI presentation, the acceptance gates and the user documentation.

## Non-goals

- Parallel builds. Builds run one at a time.
- AUR dependency chains and builds of AUR dependencies. A package that needs an AUR-only dependency is refused, as in Phase 4b.
- Scheduled or automatic batches. Every batch starts from a user action.
- Development (`-git`) rebuilds inside a batch. A manual `-git` rebuild stays a single-package action of Phase 4b.
- Resume of a batch after a restart of `holonight-packaged`.
- Adopting a ready-to-install artifact that the batch did not build.
- New installs. A batch updates only packages that are installed and reported as `AurUpdate`. A new AUR package is installed only through the Phase 4b single flow.
- Mid-batch installs, and any install of a package before the batch's local-package install step.
- Installing the toolchain or removing it. The toolchain is installed explicitly and never removed (REQ-F-044).
- Everything in the Phase 4b non-goals that is not changed here.

## Glossary

- **Batch**: one run of the bulk update. It has one batch ID, a list of members and one state.
- **Batch ID**: an identifier that `holonight-packaged` issues for one batch. The build IDs of its members carry it for correlation.
- **Batch member**: one pkgbase selected in the checklist and still in the batch.
- **Checklist**: the list of installed `AurUpdate` pkgbases that the user selects for the batch. Each row is one pkgbase.
- **Dropped**: the state of a batch member that is removed from the batch by the user, by a refusal, by a failed build or by a skip. A dropped member has a reason.
- **Refused**: the state of a batch member that fails a pre-build check (REQ-F-008) or the batch-member dependency rule (REQ-F-010). A refused member is dropped with its reason.
- **Approved member**: a batch member whose pinned commit the user approved in the batch review. Its approval record is written at approval (REQ-F-017).
- **Skip**: the user action that stops the current build and drops that member (REQ-F-035).
- **Cancel batch**: the user action that stops the current build, starts no more builds and moves to the install step with the packages already built (REQ-F-036).
- **Local-package install**: the helper install of several built package files in one transaction, through `PrepareLocalPlan`. It is plan (b) of Phase 4b, with several files.
- **Plan (a)**, **plan (b)**, **toolchain plan**, **pkgbase**, **pkgname**, **pinned commit**, **approved commit**, **approval record**, **build-only dependencies**, **ready-to-install artifact**, **sandbox unit**, **work directory**: as in `docs/sdd/aur-build-workflow/SPEC.md`.
- **Estimate**: the download size shown in the checklist, or a count of sources when no size is known (REQ-F-004).
- **Batch record**: the record in the user state directory that holds the batch ID, the members, their states and their reasons, and the batch state.

## Requirements

### 1. Entry and checklist

### REQ-F-001: The bulk update action is offered for outdated AUR packages [E]
**Statement:** When the external updates group lists one or more packages in the state `AurUpdate`, the GUI shall show an "Update all AUR packages" action in that group. When no package is in that state, the GUI shall not show the action.
**Acceptance criteria:**
- A runtime acceptance run with a `MockPackageSource` fixture of two `AurUpdate` packages shows the action in both styles. A fixture of zero `AurUpdate` packages shows no action in both styles.
- A GTest of the presentation model with the same fixtures returns the action for two and none for zero.

### REQ-F-002: The checklist has one row per pkgbase [E]
**Statement:** When the user opens the checklist, the GUI shall show one row for each installed pkgbase in the state `AurUpdate`. A split pkgbase shall appear once, and its row shall list the installed pkgnames that the update will rebuild.
**Acceptance criteria:**
- A GTest with installed `foo` and `foo-libs` from one pkgbase `foo`, and an installed `bar` in `AurUpdate`, yields two rows, and the row of `foo` lists both pkgnames.
- A runtime acceptance run shows the split row with its two names in both styles.

### REQ-F-003: All rows are checked by default and the user can uncheck them [U]
**Statement:** The checklist shall show every row checked by default, except a row that REQ-F-006 disables. The GUI shall show the number of checked rows and shall update that number at each change.
**Acceptance criteria:**
- A runtime acceptance run with three rows shows three checked rows and the count "3", and after one uncheck shows "2", in both styles.
- A GTest of the checklist model with one unchecked row returns two selected pkgbases.

### REQ-F-004: The checklist shows no download size [U]
**Statement:** The checklist shall show the count of checked pkgbases and the count of package files they will rebuild, and shall show no download size. The AUR RPC data reports no source sizes, and the sources are known only after the clone.
**Acceptance criteria:**
- A GTest of the checklist model with two pkgbases, one of them split with two installed outputs, reports 2 pkgbases and 3 package files.
- A grep of the batch QML and the checklist model for a size or byte estimate returns no match.

### REQ-F-005: Development packages never join a batch [U]
**Statement:** A development package (Phase 4a `Development`, which Phase 4a never compares by version and so never reports as `AurUpdate`) shall not appear in the checklist and shall not be a batch member. Its rebuild stays the single-package Rebuild action of aur-build-workflow REQ-F-053.
**Acceptance criteria:**
- A GTest with an installed `tool-git` classified `Development`, whatever its AUR version, yields no checklist row for it.
- A D-Bus test that sends a batch start naming `tool-git` is refused with the reason that the package is not a candidate, and no clone starts.

### REQ-F-006: A waiting artifact disables its row [X]
**Statement:** If a pkgbase has a ready-to-install artifact from an earlier single build, then the checklist shall show its row disabled with the reason "a built package is waiting to be installed or discarded". The batch shall not build that pkgbase, and it shall not adopt the artifact.
**Acceptance criteria:**
- A D-Bus test with a waiting artifact of `foo` shows the disabled row with that reason in the list reply, and a batch that starts with `foo` checked leaves `foo` out of the builds.
- A test asserts that the artifact file and its record of `foo` are byte-identical after the batch.

### REQ-F-007: The batch updates only installed AurUpdate packages [U]
**Statement:** The batch shall include only pkgbases that are installed and reported as `AurUpdate`, and the planning of the batch shall not add a package that is not installed.
**Acceptance criteria:**
- A D-Bus test with an AUR package that is not installed and is not in the list reply shows that the batch request does not accept it.
- A GTest of the planning code finds no path that adds a package that is not installed.

### 2. Pre-checks and the batch-member dependency rule

### REQ-F-008: Each selected pkgbase runs the Phase 4b checks before any review [E]
**Statement:** When the batch starts, `holonight-packaged` shall clone and pin each selected pkgbase at its current HEAD, and shall run every pre-build check of aur-build-workflow REQ-F-002, REQ-F-007 to REQ-F-010 and REQ-F-013 to REQ-F-016, before the first review. A check that fails shall refuse that member with the reason of that check.
**Acceptance criteria:**
- A GTest with a fixture batch of four members, each one failing a different check (missing `.SRCINFO`, architecture not supported, a sync-repository duplicate, a pkgbase that the AUR no longer holds), yields four refusals, each with its own reason, and zero review requests.
- A GTest with a fixture batch in which every member passes yields no refusal.

### REQ-F-009: A refused member is dropped and the others continue [X]
**Statement:** If a batch member is refused by REQ-F-008 or REQ-F-010, then `holonight-packaged` shall drop that member, shall keep its reason in the batch record, and shall continue with the other members.
**Acceptance criteria:**
- A GTest with three members, one refused, yields two members that reach the review, and the refused member carries its reason.
- A D-Bus test lists the refused member with its reason in the status of the batch.

### REQ-F-010: A dependency on a batch member is met only by the installed version [X]
**Statement:** If a dependency of a batch member is the pkgbase or a pkgname of another batch member, and the installed version of that package does not satisfy the version of the dependency, then `holonight-packaged` shall drop the member before the review. The reason shall name the other package and the required version, and shall use this form: "needs bar >= 2, which this batch is updating; update bar first, then foo". The other member shall continue.
**Acceptance criteria:**
- A GTest with `foo` that depends on `bar>=2`, an installed `bar` 1.x and `bar` in the batch yields the drop of `foo` with the reason that names `bar` and `>= 2`, and `bar` reaches the review.
- A GTest with `foo` that depends on `bar>=1` and an installed `bar` 1.x yields no drop.

### REQ-F-011: The batch has no ordering, no mid-batch install and no chained build [U]
**Statement:** The batch shall not order its members by dependency, shall not install any package between two builds, and shall not build a package that a batch member needs but that is not installed. A batch member that needs a package that the batch alone would bring shall be dropped under REQ-F-010.
**Acceptance criteria:**
- A fake helper test records zero helper calls between the first and the last build start.
- A GTest with a fixture where `foo` needs a version of `bar` that only the batch brings shows `foo` dropped, and records zero build starts for `foo`.

### REQ-F-012: The batch ends when no member remains [X]
**Statement:** If no batch member remains after the pre-checks, then `holonight-packaged` shall end the batch with the state `ended` and the list of refused members with their reasons. It shall start no build and no helper call.
**Acceptance criteria:**
- A D-Bus test with two members, both refused, ends the batch with two reasons and records zero helper calls and zero unit starts.

### 3. Toolchain

### REQ-F-013: One toolchain offer before the review [E]
**Statement:** When the batch starts and the toolchain of aur-build-workflow REQ-F-024 is missing, the GUI shall show the toolchain offer once, before the first review, and shall offer at most one toolchain plan for the batch.
**Acceptance criteria:**
- A runtime acceptance run with a fixture local database without `git` shows one toolchain offer before the first review, in both styles.
- A fake helper test with two members and a missing `git` records one toolchain plan call.

### REQ-F-014: A declined or failed toolchain plan ends the batch [X]
**Statement:** If the user declines the toolchain plan, or the helper fails it, or polkit denies it, then `holonight-packaged` shall end the batch before the first review, shall start no build, and shall keep the toolchain packages that the plan installed before the failure.
**Acceptance criteria:**
- A fake helper test that denies the toolchain plan records zero review requests and zero unit starts, and the batch state is `ended`.
- A fake helper test that fails the toolchain plan after one package is installed keeps that package installed and records zero unit starts.

### 4. Review, approval and summary

### REQ-F-015: The review runs one package at a time with a counter [E]
**Statement:** When the batch review starts, the GUI shall show the members one at a time, in the order of the checklist, with a counter in the form "N of M" that shows the position and the count of the members that remain.
**Acceptance criteria:**
- A runtime acceptance run with three members shows "1 of 3", then "2 of 3", then "3 of 3", in both styles.
- A GTest of the review model with one drop shows "1 of 2" for the next member.

### REQ-F-016: The batch review uses the Phase 4b commit-pinned review [E]
**Statement:** When the user reviews a batch member, the GUI shall show the update review of aur-build-workflow REQ-F-020, or the full file list of REQ-F-019 when no approval record exists for that pkgbase, with the `.install` file and the `PKGBUILD` first. The review shall have no skip control and no setting that skips it (aur-build-workflow REQ-F-023).
**Acceptance criteria:**
- A GTest with a fixture member that has an approval record lists the `.install` file and the `PKGBUILD` first, and the diff against the approved commit.
- A GTest with a fixture member without an approval record lists every file of the pinned commit.
- A grep of `apps/packages/qml` and `src/application` for skip options of the review returns no match in the batch code.

### REQ-F-017: Approve writes the approval record at once [E]
**Statement:** When the user approves a batch member, the service shall write the approval record of that pkgbase and its pinned commit immediately, before the review of the next member starts.
**Acceptance criteria:**
- A D-Bus test that approves the first of two members finds one approval file on disk before the second review is shown.
- A test that approves a member writes one record holding the pkgbase and the full commit hash (aur-build-workflow REQ-F-021).

### REQ-F-018: Drop removes the member from the batch [E]
**Statement:** When the user drops a batch member in the review, the service shall remove the member from the batch and shall write no approval record for it.
**Acceptance criteria:**
- A D-Bus test that drops the first of two members finds no approval file for it and one member left in the batch.

### REQ-F-019: The user can go back to an earlier member [E]
**Statement:** When the user goes back to an earlier batch member before the summary, the GUI shall show that member again with its current state. A change of decision on the way back shall not delete an approval record that was already written.
**Acceptance criteria:**
- A runtime acceptance run goes back from the second to the first member and shows the first member as approved, in both styles.
- A D-Bus test that approves a member, goes back and drops it leaves its approval file in place.

### REQ-F-020: The summary lists the approved, dropped and refused members [E]
**Statement:** When the user has decided every batch member, the GUI shall show a summary with three lists: the approved members, the dropped members and the refused members, each dropped or refused member with its reason. The summary shall offer Continue and Back, and Continue shall start the next step.
**Acceptance criteria:**
- A runtime acceptance run with one approved, one dropped and one refused member shows the three lists with the reasons, in both styles.
- A D-Bus test that calls Continue starts plan (a) for the approved members only.

### REQ-F-021: No approved member ends the batch [X]
**Statement:** If the user approves no member, then `holonight-packaged` shall end the batch with the state `ended`, and it shall start no plan (a) and no build.
**Acceptance criteria:**
- A D-Bus test that drops every member ends the batch and records zero helper calls and zero unit starts.

### REQ-F-022: The review idle timeout ends the batch and keeps the approvals [S]
**Statement:** While the batch review is open, the service shall restart a review idle timer on each review action (approve, drop, back, continue). When the timer expires, the service shall end the whole batch with the reason "review timed out", shall keep every approval record already written, and shall start no plan (a) and no build.
**Acceptance criteria:**
- A GTest with an injected timeout of 200 ms and one approval, and no further action, ends the batch with the reason, and the approval file still exists.
- A GTest with an action every 100 ms and a timeout of 200 ms does not end the batch.

### REQ-F-023: The trust notice is shown before the batch review [U]
**Statement:** The GUI shall show the trust notice of aur-build-workflow REQ-F-022 before the first review of the batch, and the text shall come from the AUR source entry of `ListSources`.
**Acceptance criteria:**
- A runtime acceptance run shows the notice before the first review, in both styles.
- A grep of `apps/packages/qml` for the words "not reviewed by Arch" returns no match outside fixtures.

### 5. Plan (a) for the batch

### REQ-F-024: One plan (a) covers all approved members [E]
**Statement:** When the batch reaches the install step for plan (a), the GUI shall show one plan (a) that holds the union of the missing official dependencies of all approved members, each name once, with the install reason `dependency` (aur-build-workflow REQ-F-047). Plan (a) shall run only after the review of the last member.
**Acceptance criteria:**
- A fixture batch of two approved members that both need `libfoo` yields one name `libfoo` in the plan (a) request.
- A fake helper test records zero plan (a) calls before the last approval.

### REQ-F-025: The plan (a) confirmation lists each dependency with its members [E]
**Statement:** When the plan (a) of a batch is previewed, the GUI shall show each missing dependency with the approved members that need it.
**Acceptance criteria:**
- A runtime acceptance run with the fixture of REQ-F-024 shows `libfoo` with both members, in both styles.

### REQ-F-026: A declined, denied or failed plan (a) ends the batch [X]
**Statement:** If the user declines plan (a), or polkit denies it, or the helper fails it, then `holonight-packaged` shall end the batch with the state `ended`, shall keep every approval record, and shall start no build.
**Acceptance criteria:**
- A fake helper test that denies plan (a) records zero unit starts, keeps the approval files, and ends the batch.
- A fake helper test that fails plan (a) with a transaction error ends the batch with the same result.

### REQ-F-027: No plan (a) when nothing is missing [E]
**Statement:** When every official dependency of the approved members is installed, the batch shall skip plan (a) and shall start the builds after the last approval.
**Acceptance criteria:**
- A fixture batch with all dependencies installed records zero helper calls for plan (a) and starts the first build.

### REQ-F-028: Build-only dependencies are recorded per batch [E]
**Statement:** When plan (a) of a batch installs a package, `holonight-packaged` shall record the package name, the batch ID and the reason that it is a makedepends or checkdepends entry (aur-build-workflow REQ-F-012).
**Acceptance criteria:**
- A fake helper test that installs two build-only packages in a batch records both under the batch ID.
- A test with a package that the user had installed before the batch records none.

### 6. Builds

### REQ-F-029: Builds run in a fixed order, one after another, without input [E]
**Statement:** When the builds of a batch start, `holonight-packaged` shall build the approved members one after another, in the order of the checklist, without any user input. It shall start the next build only after the previous build has ended.
**Acceptance criteria:**
- A GTest with three approved members and a fake `systemd-run` records three unit starts in checklist order, and no second start before the first end.
- A GTest with a fake build that runs 200 ms shows that no two units overlap.

### REQ-F-030: Each build keeps the Phase 4b rules [U]
**Statement:** Each build of a batch shall keep every per-build rule of Phase 4b: the sandbox unit and its hardening (aur-build-workflow REQ-F-026 to REQ-F-030), the 2 hour timeout (REQ-F-031), the 50 MiB log limit (REQ-F-034), the pinned-commit check at build start (REQ-F-018), and the output checks (REQ-F-039, REQ-F-040). The 2 GiB free-space check of REQ-F-032 shall run before each build of the batch, not only before the first.
**Acceptance criteria:**
- A GTest with a fake free-space value that falls to 1 GiB before the second build yields a refusal for the second member and no unit start for it.
- A GTest with a fake `systemd-run` checks the unit properties of each of three builds, and each build has the same properties.

### REQ-F-031: One build or one batch at a time [X]
**Statement:** This cycle changes aur-build-workflow REQ-F-033. If a batch is running, then the service shall refuse a single build request with the reason "a batch update is running" and shall not change the batch. If a single build is in the state `planning`, `reviewing`, `building` or `installing`, then the service shall refuse a batch start with the reason "another build is running". The waiting-artifact rule of aur-build-workflow REQ-F-033 stays in force for both requests.
**Acceptance criteria:**
- A D-Bus test that starts a batch and sends a single build request receives the refusal with the reason "a batch update is running", and the batch state is unchanged.
- A D-Bus test that starts a single build and sends a batch start receives the refusal with the reason "another build is running".

### REQ-F-032: A failed build drops only its member [X]
**Statement:** If a build of a batch member fails, times out, is refused, or hits the log limit, then `holonight-packaged` shall drop that member, shall record the reason, shall keep its log file (aur-build-workflow REQ-F-036), and shall start the next build.
**Acceptance criteria:**
- A GTest with three members in which the middle build fails yields one dropped member with the reason of the failed step, one kept log for it, and two artifacts from the other members.
- A GTest with a build refused for the disk space check drops that member and starts the next one.

### 7. Progress, skip, cancel and restart

### REQ-F-033: The batch lives in holonight-packaged and survives the GUI [E]
**Statement:** The batch shall run in `holonight-packaged`. When the GUI closes or disconnects during the batch, the batch shall continue. When the GUI reattaches, it shall show the batch progress, the state of each member and the log of the current build, from the earliest kept line (aur-build-workflow REQ-F-038).
**Acceptance criteria:**
- A D-Bus test that disconnects the client during the second of three builds records zero unit stops and completes the batch without a client.
- A D-Bus test that reattaches during a build receives the batch status with three member states and the buffered log lines.
- A runtime acceptance run with the reattached fixture shows the progress and the current log, in both styles.

### REQ-F-034: One BatchChanged signal marks the end of the build phase [E]
**Statement:** When the last build of a batch ends, the service shall publish exactly one `BatchChanged` signal whose batch state leaves `building` and whose member states give the count of ready-to-install packages and of dropped packages. The service shall send no desktop notification itself: rule C-007 keeps `org.freedesktop.Notifications` out of `src`, `apps` and `qml`, and a desktop notification for this signal is left to holonight-shell (amended 2026-12-16, group E).
**Acceptance criteria:**
- A test of a batch of three with one failure records exactly one published change that leaves `building`, with 2 members built and 1 dropped.
- A cancel during the second of three builds also records exactly one such change, with 1 built and 2 dropped.
- `task layering-check` passes with rule C-007 unchanged.

### REQ-F-035: Skip stops the current build and drops its member [E]
**Statement:** When the user chooses "Skip this package" during a build, `holonight-packaged` shall stop the sandbox unit, shall remove the work directory of that build, shall drop that member with the reason "skipped by the user", and shall start the next build.
**Acceptance criteria:**
- A GTest with a fake unit that never ends and a skip request records one stop, leaves no work directory for that build, and starts the next build.
- A D-Bus test shows the member with the reason "skipped by the user" in the batch status.

### REQ-F-036: Cancel batch stops the current build and goes to the install step [E]
**Statement:** When the user chooses "Cancel batch" during a build, `holonight-packaged` shall stop the sandbox unit, remove its work directory, start no more builds, and move to the local-package install of REQ-F-038 with the members already built. Members not yet built shall be marked with the reason "batch cancelled".
**Acceptance criteria:**
- A GTest with three members, cancelled during the second build, records one stop, starts no third build, and offers the install of the first member only.
- A runtime acceptance run shows the cancel control, the install step with the built member, and the "batch cancelled" reason for the others, in both styles.

### REQ-F-037: A restart of holonight-packaged ends the batch [X]
**Statement:** If `holonight-packaged` starts and finds a batch record in a running state, then the service shall fail the build in the state `building` with the reason "service restarted during the build" (aur-build-workflow REQ-F-046), shall end the batch with the state `ended`, shall start no build, and shall not resume any member. The ready-to-install artifacts of the batch shall remain and shall expire after 7 days (aur-build-workflow REQ-F-043).
**Acceptance criteria:**
- A test that kills the service during the second of three fake builds and restarts it finds the batch `ended`, the second member failed with the reason, and zero unit starts after the restart.
- A test after the restart finds the artifacts of the first member with the same hash and the batch-level cleanup offer.

### 8. Local-package install of the batch

### REQ-F-038: One local-package install covers every built file [E]
**Statement:** When the user confirms the install of a batch, the GUI shall send every built package file of the batch to the helper in one `PrepareLocalPlan` request, with one file descriptor for each file, and the helper shall install all of them in one libalpm transaction. The GUI shall send one `Execute` for that plan.
**Acceptance criteria:**
- A D-Bus test with the fake helper of three members records one `PrepareLocalPlan` call with three descriptors, and one `Execute` call.
- A helper fixture test installs three staged files in one transaction, and the local database holds all three new versions after one `Execute`.

### REQ-F-039: Split packages install only installed outputs; install reasons stay [E]
**Statement:** For a split pkgbase in the batch, the local-package install shall include only the pkgnames that are already installed. Each package shall keep its current install reason.
**Acceptance criteria:**
- A fixture split pkgbase with installed `foo` and not installed `foo-libs` yields one file in the request.
- A helper fixture test reads the install reason of each updated package before and after the install, and finds it unchanged.

### REQ-F-040: The confirmation lists each package with old and new versions [E]
**Statement:** When the install of a batch is previewed, the GUI shall show each pkgbase with its installed version, the new version and the selected pkgnames, and shall show the trust notice of aur-build-workflow REQ-F-022.
**Acceptance criteria:**
- A runtime acceptance run with three members shows three rows with "old → new" versions and the notice, in both styles.

### REQ-F-041: A rejected preview names the packages and nothing changes [X]
**Statement:** If the helper rejects the preview of the local-package install because of a conflict or an unmet dependency, then the helper shall refuse the request and install nothing, and the error shall identify each package that causes the rejection. The GUI shall show those packages, shall let the user uncheck them, and shall let the user prepare the install again with the rest. The unchecked packages shall stay ready-to-install.
**Acceptance criteria:**
- A helper fixture test with two files, one that conflicts with an installed package, is refused, the error names that file's package, and the local database is unchanged.
- A runtime acceptance run shows the offending package named, then unchecked, then the prepare step again with the other packages, in both styles, and the unchecked artifact still exists after the install.

### REQ-F-042: A declined, denied or failed install keeps the artifacts [X]
**Statement:** If the user declines the local-package install, or polkit denies it, or the transaction fails, then `holonight-packaged` shall keep every built package as a ready-to-install artifact for 7 days, and each shall be installable through the single action of Phase 4b or through a new batch.
**Acceptance criteria:**
- A fake polkit denial of the install keeps all artifact files and records, and the state of each member is `ready`.
- A fixture transaction failure keeps the artifacts, and the cleanup of REQ-F-043 is still offered.

### 9. Cleanup

### REQ-F-043: One cleanup offer at the end of every batch [E]
**Statement:** When a batch ends by success, by failure, by a cancel or by a restart, the GUI shall offer one remove plan with the union of the build-only dependencies that the batch's plan (a) installed and that no installed package requires (aur-build-workflow REQ-F-044). The removal shall go through a normal helper remove plan with its own confirmation and polkit prompt.
**Acceptance criteria:**
- A fixture batch with two build-only packages, one required by another installed package, offers a remove plan with only the other package.
- A fake helper test shows that no remove call is made before the confirmation.

### REQ-F-045: A batch holds at most 16 package files [X]
**Statement:** If the checked rows of the checklist would rebuild more than 16 package files, or more than 16 pkgbases, then the GUI shall keep the rows checked, shall show that a batch holds at most 16 package files, and shall disable Start; and if a batch start or a batch install request holds more than 16 package files, then `holonight-packaged` shall refuse it with the reason "batch_too_large". The limit is the local-package request limit of the helper and the per-message descriptor limit of the system bus.
**Acceptance criteria:**
- A GTest of the checklist model with 17 package files in the checked rows reports Start disabled and the limit text; unchecking one row enables Start.
- A D-Bus test that starts a batch with 17 package files receives `batch_too_large`, and no batch record is written.

### REQ-F-044: The cleanup never removes the toolchain or a preinstalled package [U]
**Statement:** The cleanup of REQ-F-043 shall never offer a toolchain package, a package installed explicitly before the batch, or a package that the batch did not install through plan (a) (aur-build-workflow REQ-F-025).
**Acceptance criteria:**
- A GTest with `git` installed by the toolchain plan of the batch and one build-only package installed before the batch yields a cleanup set without either name.
- A GTest with a build-only package installed by plan (a) of the batch yields a cleanup set with that name.

## Non-functional requirements

### REQ-NF-001: The GUI never blocks on the batch [U]
**Statement:** The GUI shall not call a D-Bus method of the batch synchronously on its main thread, and the GUI shall keep handling input while the batch runs.
**Acceptance criteria:**
- A grep of the batch GUI code for blocking D-Bus calls returns no match.
- A GTest with a batch service that never replies keeps the GUI event loop responsive: a timer fires within 100 ms of its due time.

### REQ-NF-002: Batch state is persisted before each step [U]
**Statement:** `holonight-packaged` shall write the batch record before each step of the batch starts, so that a restart finds the last announced state (aur-build-workflow REQ-F-063).
**Acceptance criteria:**
- A test that kills the service after each step of a fake batch and restarts it finds the state written before that step.

### REQ-NF-003: Batch events are journaled without PKGBUILD text [U]
**Statement:** The service shall write one journal line for each batch event, namely the batch start, each member state change, each refusal and the batch end. Each line shall hold the batch ID, the pkgbase, the outcome and the reason code, and no PKGBUILD text.
**Acceptance criteria:**
- A test with a journal capture records one line per member state change, and the line holds the batch ID and the reason code.
- A grep of the logging code for the PKGBUILD variable names returns no match in the batch code.

### REQ-NF-004: The artifact store limit applies to each build of the batch [U]
**Statement:** The 5 GiB artifact store limit of aur-build-workflow REQ-NF-004 shall apply to each build of the batch, counting the artifacts that earlier members of the same batch produced. When an artifact would exceed the limit, the service shall drop that member with the reason "artifact store is full" (REQ-F-032) and continue with the next member.
**Acceptance criteria:**
- A GTest with an injected store limit that the second member's artifact exceeds drops the second member with the reason, keeps the first member's artifact and builds the third member.
- The same GTest finds no file of the second member in the artifact store.

### REQ-NF-005: Batch status reaches the GUI promptly [U]
**Statement:** The service shall emit a batch status signal within 1 s of each change of a member state or of the batch state.
**Acceptance criteria:**
- A D-Bus test with an attached client measures the delay between a fake state change and the signal, and finds at most 1 s.

## Constraints

### REQ-C-001: Dependencies and layering [U]
**Statement:** The batch shall use the libraries and the `holonight-packaged` code that `AGENTS.md` assigns to the build pipeline, with the dependency direction preserved. It shall add no library, no Qt component and no `find_package` component.
**Acceptance criteria:**
- `task layering-check` passes with the feature included.
- The CMake diff adds no `find_package` component.

### REQ-C-002: Only the helper changes packages [U]
**Statement:** The GUI and `holonight-packaged` shall not change any package. The helper shall perform every change, after polkit authorization, through the plans of REQ-F-024, REQ-F-038 and REQ-F-043 and the toolchain plan of REQ-F-013.
**Acceptance criteria:**
- A grep of `apps/packaged`, `src/application` and `apps/packages` for `pacman`, `libalpm` transaction calls and `sudo` returns no match in batch code.
- A fake helper test records one call for each plan and no change outside the helper calls.

### REQ-C-003: Helper scope for the local-package install of several files [U]
**Statement:** The helper change of this cycle shall be limited to the `PrepareLocalPlan` request that accepts several files in one call, its protocol version, and its error text for a rejected preview. The helper shall keep no network access. In the helper and the transaction code, the new text shall describe the install as "local-package install of several files", and it shall not use the word "aur".
**Acceptance criteria:**
- A diff of `apps/helper` and `src/transaction` against the base commit touches only the files of that request, its version and its error text.
- A grep of the new helper and transaction text for the word "aur" returns no match.
- A grep of `apps/helper` and `src/transaction` for `QNetwork` and `aur.archlinux.org` returns no match.

### REQ-C-004: D-Bus contract changes only as decided [U]
**Statement:** The D-Bus API shall change only by the batch methods, the batch status signal and the protocol version of the helper and of the Builds interface, as recorded in the design. Every added name shall appear in the design with its introspection text.
**Acceptance criteria:**
- The diff of the introspection XML of `holonight-packaged` and of the helper matches the design record.
- A D-Bus test asserts that no method, property or signal exists outside the design record.

### REQ-C-005: Tests use fixture repositories, fake helpers and fixture roots [U]
**Statement:** The tests of this feature shall use only `file://` fixture repositories, fake helpers, fake `systemd-run` and a fixture root under a temporary directory. A D-Bus test shall not send an auto-start call, and no test shall reach `aur.archlinux.org` or any other host.
**Acceptance criteria:**
- A grep of the new test sources for `aur.archlinux.org` returns matches only in fixture data and in the URL test of aur-external-sources REQ-F-003.
- A grep of the new D-Bus tests for auto-start method names returns no match.
- A grep of the new helper tests for root paths outside the temporary directory returns no match.

### REQ-C-006: No pointer or focus automation [U]
**Statement:** No test of this feature shall automate pointer or focus input.
**Acceptance criteria:**
- A grep of `tests/runtime` for `QTest::mouseClick`, `QTest::keyClick` and `forceActiveFocus` in the new tests returns no match.

### REQ-C-007: Formatting and static analysis [U]
**Statement:** The C++ changes of this feature shall pass the pinned formatter check, clang-tidy with warnings as errors, and the layering check.
**Acceptance criteria:**
- `task format-check`, `task tidy` and `task layering-check` pass with no diagnostics.

### REQ-C-008: UI changes pass the QML and runtime checks [U]
**Statement:** Every UI change of this feature shall pass the QML lint, the policy fixtures, the existing QML tests, and the dual-style runtime acceptance in the Holonight style and in Fusion, with `MockPackageSource` and the real presentation and filter models.
**Acceptance criteria:**
- `task qml-lint` and the QML policy fixtures pass.
- The runtime acceptance of REQ-F-001, REQ-F-003, REQ-F-006, REQ-F-015, REQ-F-020, REQ-F-033, REQ-F-036, REQ-F-040 and REQ-F-041 passes in both styles.

### REQ-C-009: Persistent storage of this feature [U]
**Statement:** This feature shall persist only the batch record, the approval records (aur-build-workflow REQ-C-006), the kept logs and the ready-to-install artifacts, all in the user state or cache directory.
**Acceptance criteria:**
- A test that runs a full batch in a temporary home lists only these four kinds of entries as new.

### REQ-C-010: Focused tests and documentation [U]
**Statement:** Each requirement of this SPEC shall have a focused test in the change, and the change shall update `apps/packages/README.md`, `apps/helper/README.md` and the user documentation for the batch, the checklist, the review, the skip and cancel controls, and the refusal reasons.
**Acceptance criteria:**
- The Design document's traceability table names a test for each requirement.
- A grep of `apps/packages/README.md` for "Update all AUR packages" returns a match.

### REQ-C-011: VM gate after the Phase 4b VM gate [E]
**Statement:** When the feature is prepared for release, the VM gate of this cycle shall run after the Phase 4b VM gate (task T-059 of aur-build-workflow) is recorded as passed. It shall update the batch of three packages, and its results shall be recorded in `apps/packages/README.md` and `apps/helper/README.md`.
**Acceptance criteria:**
- The VM gate notes in the two READMEs carry a date and a result line for each step in the Acceptance summary.
- The VM gate is started from the umbrella checkout, not from this repository's session.

## Acceptance summary

The acceptance set uses fixture AUR repositories over `file://`, a fake `systemd-run`, fake helpers and a fixture root. The real sandbox and the real helper install run only in the VM gate.

1. **Engine and D-Bus (REQ-F-006 to REQ-F-031, REQ-F-033, REQ-F-035 to REQ-F-037).** GTest and D-Bus tests with `file://` fixture AUR repositories and a fake `systemd-run` cover: a batch-member drop (REQ-F-010), the pre-check refusals (REQ-F-008, REQ-F-009), the review approve and drop (REQ-F-017, REQ-F-018), the review idle timeout (REQ-F-022), the plan (a) union and its failure ending the batch (REQ-F-024, REQ-F-026), one failing build while the others build (REQ-F-032), skip (REQ-F-035), cancel (REQ-F-036), the restart ending the batch (REQ-F-037), and a single build refused during a batch (REQ-F-031).
2. **Helper fixture root (REQ-F-038, REQ-F-039, REQ-F-041, REQ-F-042, REQ-F-043).** A fixture-root test installs several local package files in one transaction, rejects a preview that names the offending packages, then accepts the install after the user unchecks them and prepares again. A fake helper test covers the cleanup set and the remove confirmation.
3. **Runtime QML acceptance (REQ-C-008).** Dual-style runtime acceptance in Holonight and Fusion covers the checklist (REQ-F-001 to REQ-F-006), the review counter (REQ-F-015), the summary (REQ-F-020), the progress and reattach (REQ-F-033), the cancel control (REQ-F-036) and the install confirmation (REQ-F-040, REQ-F-041). No test automates pointer or focus input.
4. **Integration.** `task check` and `task check:integration` pass on the final commit, and their logs are in the ignored build directory (REQ-C-007, REQ-C-010).
5. **VM gate (REQ-C-011).** From the umbrella, after Phase 4b task T-059 is recorded as passed. A batch of three real AUR packages runs once with a plain update, a split package and one package forced to fail. Two packages install in one transaction, the failed one is reported with its reason, and the cleanup removes only build-only dependencies. A second run cancels the batch in the middle. Both runs are recorded in the two READMEs.

## Open questions for design

These do not change any requirement. Design must settle them and record the answer in its own document.

- **OQ-C1 D-Bus shape.** Whether the batch uses a new interface (for example `org.holonight.Packages1.Batches`) or extends the Builds interface, and whether the helper protocol version moves from the value of aur-build-workflow REQ-F-066 to a new value for `PrepareLocalPlan` with several files (REQ-C-004, REQ-F-038).
- **OQ-C2 Batch persistence.** The layout of the batch record and whether it is written before the pre-checks start. REQ-F-037 ends a batch on restart, so the record is needed only for the restart check and the cleanup offer (REQ-NF-002).
- **OQ-C3 GUI BuildFlow extension.** How the existing single-build flow of Phase 4b (the review dialog, the build log and the install confirmation) is reused for a batch member, and whether the batch has its own pages.
- **OQ-C5 Helper naming of offending packages.** How the helper names the packages of a rejected multi-file preview (REQ-F-041). The error may need a new field in the protocol, or the names may come from a per-file check before the preview. The helper text must not use the word "aur" (REQ-C-003).
- **OQ-C6 Review idle timeout value.** The production value of the review idle timeout of REQ-F-022 is not fixed. Design sets it and makes it injectable for tests.
- **OQ-C7 Toolchain decline inside a batch.** REQ-F-014 ends the batch when the toolchain plan is declined or fails. This follows the decisions of the grilling by inference and is not stated there. Design confirms it, or sets another rule.
- **OQ-C8 Skip and cancel reasons.** The exact text of the reasons "skipped by the user" and "batch cancelled" and where they appear in the summary (REQ-F-032, REQ-F-035, REQ-F-036).
- **OQ-C9 VM gate ordering.** The VM gate of this cycle runs after Phase 4b task T-059 (REQ-C-011). Design or the umbrella plan confirms the ordering and the three packages used for the batch.
