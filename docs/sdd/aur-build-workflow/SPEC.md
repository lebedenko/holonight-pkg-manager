# AUR build workflow (Phase 4b) — SPEC (HoloNight Packages)

Status: Draft, 2026-12-06. Requirements are written in EARS. This SPEC states what the AUR build workflow must do and how each requirement is verified. It builds on the read-only Phase 4a (`docs/sdd/external-sources-aur/SPEC.md`) and does not change its requirements. It does not fix class names, file layouts, the exact D-Bus signatures or the introspection text. Those are settled by Design and recorded under "Open questions". No open question changes a requirement.

Template labels: **[U]** Ubiquitous, **[E]** Event-driven, **[S]** State-driven, **[O]** Optional feature, **[X]** Unwanted behaviour (the "If…, then…" template). Requirement IDs: `REQ-F` functional, `REQ-NF` non-functional, `REQ-C` constraints.

## Overview

Phase 4a shows what the Arch User Repository (AUR) holds and whether an installed foreign package has a newer AUR version. It never installs, builds or fetches a build recipe. The user must use an AUR helper for that.

Phase 4b lets the user install, update and rebuild single AUR packages inside HoloNight Packages. The application does its own pipeline. It does not call `yay`, `paru` or any other AUR helper.

The flow of one build is:

1. `holonight-packaged` (the unprivileged user session service) clones the AUR git repository of the package base and pins one exact commit.
2. It reads `.SRCINFO` at that commit and checks that every dependency is satisfied by an installed package or by the official sync repositories. It refuses the build when one is not.
3. The user reviews the pinned commit. The review is mandatory.
4. The helper `holonight-package-helper` installs missing official dependencies after polkit authorization. This is one helper plan.
5. `holonight-packaged` runs `makepkg` as the user inside a hardened transient systemd user unit. It never runs `makepkg -s` or `makepkg -i`.
6. The user confirms the installation of the built package file. The helper installs the file after polkit authorization. This is a second helper plan.
7. The app offers to remove the build-only dependencies that the flow installed.

The feature has these parts:

- The build pipeline in `holonight-packaged`: the clone, the pin, the planning, the sandboxed `makepkg`, the log stream, the work directories and the ready-to-install store.
- The review and approval record in the user state directory.
- A new helper method that installs one local built package file, received as a Unix file descriptor, with its own polkit action.
- The D-Bus interface of the builds, used by the GUI.
- The presentation: the Update and Rebuild actions, the review dialog, the build log, the install confirmation, the dependency cleanup, and the toolchain offer.

Flatpak and AppImage are not part of this feature.

## Scope

In scope:

- Install one new AUR package, one package base at a time.
- Update one installed AUR package that Phase 4a reports as outdated (`AurUpdate`), one at a time.
- Rebuild one installed development package (Phase 4a `Development`) from its latest commit, through review.
- Split packages: the user chooses which built package to install. Installed siblings are offered for update together.
- Dependency planning from `.SRCINFO` for the current architecture, and refusal for unsatisfied dependencies.
- The helper plan for missing official dependencies, the helper method for the built file, and the cleanup of build-only dependencies through a normal helper remove plan.
- The review gate, the approval record, the work-tree check, and the trust notices.
- The build sandbox, the timeout, the cancel, the reattach, the restart handling, and the ready-to-install store with its 7-day expiry.
- The missing-toolchain offer for `base-devel` and `git`.
- The helper method's checks, its polkit action and its signature rule.
- The D-Bus contract, the GUI presentation, the acceptance gates and the user documentation.

## Non-goals

- Bulk or queued AUR updates. They are moved to a later cycle. This cycle allows one package at a time, and the Update action is offered for one package only.
- AUR dependency resolution, building AUR dependencies, and provider selection among AUR packages.
- Calling `yay`, `paru` or any AUR helper from the application.
- `sudo` or `pkexec` from the GUI or from `holonight-packaged`.
- Editing PKGBUILDs in the application, and applying patches.
- AUR account actions (comments, votes, flagging).
- Including AUR packages in the system upgrade, or in the repository update count `Count`.
- Signing built packages, and adding a local repository.
- Flatpak and AppImage, plugin loading, and any stub for them.
- Network access by `holonight-package-helper`, and any download by the helper.
- Removal of the base development toolchain (`base-devel`, `git`) by the flow.
- Automatic removal of any package that the user installed explicitly.

## Glossary

- **pkgbase**: the name of an AUR package base. It names the git repository `https://aur.archlinux.org/<pkgbase>.git`.
- **pkgname**: the name of one package that a PKGBUILD builds. A pkgbase builds one or more pkgnames.
- **Split package**: a pkgbase that builds two or more pkgnames.
- **Build ID**: an identifier that `holonight-packaged` issues for one build. It is unique per build and it is bound to the approved commit and to the digest of each built file.
- **Approved commit**: the commit hash of a pkgbase that the user approved in the review. It is stored with the pkgbase in the approval record.
- **Approval record**: the local record of one approval, keyed by pkgbase and commit hash, in the user state directory.
- **Work directory**: the directory under the user cache directory where one build clones, checks out, builds and keeps its outputs. It belongs to one build only.
- **Ready-to-install artifact**: a built package file that passed the checks of REQ-F-039 and waits for the user to install or discard it. It is kept for 7 days.
- **Build-only dependency**: a `makedepends` or `checkdepends` entry that the flow installed as a dependency, that is not a `depends` entry of the built package, and that nothing else installed now requires.
- **Toolchain**: the packages `base-devel` (its members) and `git`, which building AUR packages needs.
- **Sandbox unit**: the transient systemd user unit in which `makepkg` runs (REQ-F-025).
- **Plan (a)**: the helper plan that installs the missing official-repository dependencies before a build.
- **Plan (b)**: the helper plan that installs the built package file after a build.
- **Plan ID**: the identifier that the helper returns from `PreparePlan`. `Execute` takes only the plan ID (`apps/helper/README.md`).
- **Confirmation**: the step in which the user confirms a helper plan from its preview, before polkit is asked.
- **Development package**: a package whose name ends with a development suffix, as in the Phase 4a glossary. Phase 4a classifies it as `Development`.
- **Trust notice**: the text of REQ-F-022 that says AUR packages are user-written and not reviewed by Arch Linux.
- **Build log**: the text that `makepkg` and the helper steps write during one build.
- **Live log**: the stream of build log lines that the GUI receives while it is attached.

## Requirements

### 1. Pipeline and process boundaries

### REQ-F-001: No AUR helper and no privilege escalation in the service [U]
**Statement:** `holonight-packaged` shall not run `yay`, `paru` or any other AUR helper, and it shall not run `sudo` or `pkexec`.
**Acceptance criteria:**
- A grep of `apps/packaged` and `src` for the program names `yay`, `paru`, `sudo` and `pkexec` in process invocations returns no match.
- A GTest with the fake process runner records the program of every spawned process in a full build and finds only `git`, `makepkg` and `systemd-run`.

### REQ-F-002: Clone and pin the AUR repository [E]
**Statement:** When a build of a pkgbase is requested, `holonight-packaged` shall clone the git repository of the pkgbase as the user and shall pin the commit at its checked-out HEAD. The pinned commit shall be the only input of the build.
**Acceptance criteria:**
- A GTest with a `file://` fixture repository records the clone source and stores the pinned hash, which equals the HEAD hash of the fixture.
- A test with a fixture repository whose HEAD moves after the pin shows that the build record keeps the first hash.

### REQ-F-003: Fixed AUR repository location [U]
**Statement:** The service shall build the repository URL only from the production base `https://aur.archlinux.org/` or from the test override of Phase 4a, and only from a validated pkgbase. A caller shall not supply a URL, a path or a host.
**Acceptance criteria:**
- A D-Bus test that passes a URL, a path or a host instead of a pkgbase receives a refusal and records zero clone calls.
- A GTest with the production base and the pkgbase `tool` records the clone URL `https://aur.archlinux.org/tool.git`.

### REQ-F-004: Validate names before any clone [X]
**Statement:** If a pkgbase or a requested pkgname does not match the Arch package-name pattern (lowercase letters, digits and the characters `@._+-`, starting with a letter or digit), then the service shall refuse the request with a reason and shall start no clone.
**Acceptance criteria:**
- A table-driven GTest with the names `../x`, `a;b`, `-x`, a name with a space and an empty name yields a refusal and zero clone calls.
- A GTest with the name `tool-git` yields no refusal.

### REQ-F-005: AUR disabled means no build [S]
**Statement:** While AUR support is disabled (Phase 4a REQ-F-029 and REQ-F-030), `holonight-packaged` shall refuse every build request with the reason "AUR is disabled" and shall make no request to `aur.archlinux.org`.
**Acceptance criteria:**
- A test with `enabled = false` in a temporary configuration records zero clone calls and returns the reason "AUR is disabled" for a build request.
- A test with `enabled = false` leaves `aur-status.json` byte-identical before and after the refused request.

### REQ-F-006: The GUI runs no git, makepkg or network code [U]
**Statement:** The GUI (`holonight-packages`) shall not run `git`, `makepkg` or `systemd-run`, and it shall make no network access. It shall reach the build pipeline only through the D-Bus interface of REQ-F-065 and the helper through its D-Bus interface.
**Acceptance criteria:**
- A grep of `apps/packages` and `src/application` for `QProcess`, `QNetworkAccessManager`, `makepkg`, `systemd-run` and `git` returns no match in build-related code.
- A link check of the GUI target shows no link to a network or git library, and no link to a library of `src/transaction` other than what Phase 4a already links.

### 2. Dependencies and planning

### REQ-F-007: Read the dependencies of the pinned commit [E]
**Statement:** When a build is planned, `holonight-packaged` shall read `.SRCINFO` at the pinned commit and shall take the `depends`, `makedepends` and `checkdepends` entries of the package, including the entries that are specific to the current architecture (for example `depends_x86_64`).
**Acceptance criteria:**
- A GTest with a fixture `.SRCINFO` that holds an architecture-specific `depends_x86_64` entry and an entry for another architecture returns only the entries for the host architecture and the common ones.
- A GTest with a fixture that lists the same name in two dependency kinds returns both kinds.

### REQ-F-008: Classify each dependency against the local and sync databases [E]
**Statement:** When the dependencies of a build are known, `holonight-packaged` shall classify each entry as installed, available from an official sync repository, AUR-only, or not found. A provides entry in an installed package or in a sync database shall count as satisfying the entry.
**Acceptance criteria:**
- A table-driven GTest over a fixture local database and a fixture sync database yields the four classes, and a provides-only entry is classed as satisfied.
- A GTest that uses a fixture AUR record for an entry absent from the sync databases classifies that entry as AUR-only.

### REQ-F-009: Refuse builds with unsatisfied dependencies before any privileged step [X]
**Statement:** If a dependency is AUR-only or not found, then the service shall refuse the build, shall return the name of each unsatisfied dependency with its class, and shall make no helper call and no `systemd-run` call.
**Acceptance criteria:**
- A D-Bus test with a fixture pkgbase that depends on an AUR-only package lists that package in the refusal and records zero helper calls and zero unit starts.
- A GTest with two unsatisfied names returns both names in the refusal.

### REQ-F-010: No AUR dependency resolution [U]
**Statement:** The service shall not add any AUR package to a plan and shall not build any AUR dependency. It shall not choose among AUR providers.
**Acceptance criteria:**
- A GTest with a fixture where an entry is provided by two AUR records returns a refusal, and the planning code calls no AUR record for a second package.
- A grep of the planning code for a recursive call into the AUR lookup returns no match.

### REQ-F-011: Plan (a) installs the missing official dependencies [E]
**Statement:** When the user has approved the pinned commit (REQ-F-021) and some official dependencies are not installed, the GUI shall show the confirmation of plan (a) with every missing dependency and its repository, and shall start the build only after the helper has installed them. Plan (a) shall never be offered before the approval.
**Acceptance criteria:**
- A fixture run with a fake helper that fails the plan (a) shows that no `systemd-run` call was made.
- A fixture run in which all dependencies are installed shows no plan (a), and after approval starts the build without a helper call.
- A fixture run with a missing official dependency records zero helper calls before the approval record exists.

### REQ-F-012: Build-only dependencies are recorded [E]
**Statement:** When plan (a) installs a package, `holonight-packaged` shall record the package name, the build ID and the reason that it is a makedepends or checkdepends entry, so that the cleanup of REQ-F-044 can find it.
**Acceptance criteria:**
- A test with a fake helper that installs two build-only packages records both in the record of the build ID, and a test with a package the user had already installed records none.

### REQ-F-013: Architecture support check [X]
**Statement:** If the `arch` array of the pinned commit contains neither the host architecture nor `any`, then the service shall refuse the build with the reason "architecture not supported by this package".
**Acceptance criteria:**
- A GTest with `arch = (aarch64)` on an `x86_64` host yields the refusal and zero helper calls.
- A GTest with `arch = (any)` and with `arch = (x86_64)` on an `x86_64` host yields no refusal.

### REQ-F-014: Refuse a package that the sync repositories already hold [X]
**Statement:** If a pkgname of the build is held by a sync database, then the service shall refuse the new install and name the repository that holds it, because the package is not foreign.
**Acceptance criteria:**
- A fixture sync database that holds `tool` yields a refusal naming the repository, and a GTest asserts that the package is not offered for install from the AUR.
- A fixture where `tool` is installed as a foreign package passes this check and offers the update path of REQ-F-052.

### REQ-F-015: Refuse a missing or invalid .SRCINFO [X]
**Statement:** If `.SRCINFO` is missing at the pinned commit or cannot be parsed, then the service shall refuse the build with the reason "missing or invalid .SRCINFO" and shall make no helper call.
**Acceptance criteria:**
- A GTest with a fixture repository that has no `.SRCINFO` yields the refusal and zero helper calls.
- A GTest with a `.SRCINFO` that has a key without a value yields the refusal.

### REQ-F-016: Refuse a package that the AUR no longer holds [X]
**Statement:** If the clone of a pkgbase fails because the repository does not exist, or the AUR info lookup of the pkgbase returns no record, then the service shall refuse the build with the reason "not found in the AUR, or removed" and shall not keep a work directory.
**Acceptance criteria:**
- A GTest with a `file://` fixture path that does not exist yields the refusal and no work directory under the cache directory.
- A GTest with an info response that holds no record for the pkgbase yields the same refusal.

### REQ-F-017: Network failure during clone or source download [X]
**Statement:** If the clone fails for a network reason, or the source download of `makepkg` fails, then the service shall set the build state to `failed` with a reason that names the step, shall keep the previous approval record unchanged, and shall remove the work directory of the failed build.
**Acceptance criteria:**
- A GTest with an injected clone failure yields the state `failed` with a reason naming the clone and no work directory left.
- A fake `makepkg` that exits with a download error yields the state `failed` with a reason naming the source download, and the approval record file is byte-identical before and after.

### REQ-F-018: The pinned commit and the approved commit match at build start [X]
**Statement:** If the work tree at build start does not equal the approved commit (its HEAD differs, or it holds modified or untracked files other than the build outputs), then the service shall refuse to start `makepkg` and shall report the mismatch.
**Acceptance criteria:**
- A GTest that edits a `PKGBUILD` in the work tree after approval yields the refusal and a fake unit start count of zero.
- A GTest that moves the work tree to another commit yields the refusal, and a GTest with an untouched work tree yields no refusal.

### 3. Review gate and approval

### REQ-F-019: Review of a first install lists every file of the pinned commit [E]
**Statement:** When the user starts the first install of a pkgbase, the GUI shall show every file of the repository at the pinned commit, with the `.install` file or files and the `PKGBUILD` first, then `.SRCINFO`, then the other files in path order. A binary file shall be listed with its size and its SHA-256 hash and shall not be rendered.
**Acceptance criteria:**
- A GTest with a fixture repository holding `PKGBUILD`, `foo.install`, `.SRCINFO`, `z.patch` and a binary file yields the order `foo.install`, `PKGBUILD`, `.SRCINFO`, `z.patch`, binary, with the size and hash of the binary.
- A runtime acceptance run with that fixture shows the first entries and the binary line in both styles, and no rendered binary content.

### REQ-F-020: Review of an update or rebuild shows the diff [E]
**Statement:** When the user updates or rebuilds a pkgbase that has an approval record, the GUI shall show the diff between the approved commit and the new pinned commit, and shall show the full text of any file on demand.
**Acceptance criteria:**
- A GTest with a fixture repository of two commits yields a diff that holds the changed `PKGBUILD` lines of the second commit.
- A test that requests the full text of one file receives that file at the new pinned commit.

### REQ-F-021: Approval record is written only after explicit approval [U]
**Statement:** The service shall write the approval record for a pkgbase and a commit hash only after the user explicitly approves that commit in the review. A review that the user cancels or closes shall write nothing.
**Acceptance criteria:**
- A test that opens the review and closes it without approval leaves the state directory without a new approval file.
- A test that approves a commit writes one record holding the pkgbase and the full commit hash.

### REQ-F-022: Trust notice before review and in the install confirmation [U]
**Statement:** The GUI shall show the trust notice before the review and in the confirmation of plan (b). The notice shall state that AUR packages are user-written build recipes, that they are not reviewed by Arch Linux, and that `.install` scriptlets and package files run or install as root at install time, and that the build sandbox does not protect the install step. The text shall come from the AUR source entry of `ListSources` and shall not be written in the QML.
**Acceptance criteria:**
- A runtime acceptance run with the AUR fixture shows the notice before the review and in the confirmation, in both styles.
- A grep of `apps/packages/qml` for the words "not reviewed by Arch" returns no match outside fixtures, and a test with a fake descriptor text shows the fake text instead.

### REQ-F-023: No review skip [U]
**Statement:** The review gate shall have no setting, environment variable or command option that skips it. A build shall start only for a commit that has an approval record.
**Acceptance criteria:**
- A grep of `apps/packaged`, `src/application` and `apps/packages` for skip or bypass options of the review returns no match.
- A GTest that requests a build of a pkgbase with no approval record for the pinned commit yields a refusal and zero unit starts.

### REQ-F-024: Toolchain offer before review [E]
**Statement:** When `git` or a member of the `base-devel` group is not installed, the GUI shall show before the review that building AUR packages needs them and shall offer one toolchain plan, separate from plan (a), that installs the missing packages with the install reason explicit. The service shall detect the toolchain with a read-only check of the local database, and shall expand `base-devel` into package names from the sync databases (the members of a group, or the dependencies of a meta-package of that name), because the helper takes package names.
**Acceptance criteria:**
- A fixture local database without `git` shows the offer in a runtime acceptance run in both styles, and the offered plan names `git` with the install reason explicit.
- A GTest with a fixture sync database whose `base-devel` group (and, separately, whose `base-devel` meta-package) has three members, one of them not installed, offers exactly that one name.
- A GTest with a fixture local database that holds the toolchain makes no offer and records zero helper calls.

### REQ-F-025: Toolchain packages are never removed by the flow [U]
**Statement:** The cleanup of REQ-F-044 shall never offer a package of the toolchain or any package that was installed explicitly before the flow.
**Acceptance criteria:**
- A GTest with a fixture where `git` and one makedepends entry were installed explicitly before the build yields a cleanup set without either name.
- A GTest with a toolchain package installed by the offer of REQ-F-024 yields a cleanup set without it.

### 4. Build sandbox

### REQ-F-026: makepkg runs in a transient user unit [E]
**Statement:** When a build starts, `holonight-packaged` shall run `makepkg` in a transient systemd user unit started with `systemd-run --user`, and the unit shall have these properties: the home directory is hidden except the work directory (for example `ProtectHome=tmpfs` with the work directory bound in), a private `/tmp` (`PrivateTmp`), a private PID namespace (`PrivatePIDs`), `NoNewPrivileges`, a memory limit, a CPU quota, a task limit, and a wall-clock timeout (`RuntimeMaxSec`). Network access shall be allowed.
**Acceptance criteria:**
- A GTest with the fake `systemd-run` records the argument list of the start and finds each named property with a value.
- A test with the real user manager (where it is available) lists the properties of the started unit with `systemctl --user show` and finds the same values.

### REQ-F-027: makepkg runs without installing or elevating [U]
**Statement:** `makepkg` shall run without `-s`, `-i`, `--syncdeps` and `--install`, and no process that `holonight-packaged` starts shall be `sudo`, `pkexec` or `pacman`. `makepkg`'s own read-only `pacman -T` and `pacman -Q` queries inside the unit are allowed; `NoNewPrivileges` makes any escalation in the unit fail.
**Acceptance criteria:**
- A GTest with the fake `systemd-run` records the `makepkg` argument list and finds none of the four options.
- A grep of the build code for the option names and for `pacman` as a process name returns no match in an invocation.

### REQ-F-028: makepkg outputs land in the work directory [U]
**Statement:** The service shall set the build directory, source destination, package destination and source package destination of `makepkg` to directories inside the work directory, and shall set `GNUPGHOME` to a directory inside the work directory. These settings shall override the user's `makepkg.conf` and the environment of the service.
**Acceptance criteria:**
- A fixture user `makepkg.conf` with `PKGDEST=$HOME/out` and an environment with `PKGDEST` set still produces the package file in the work directory (fake `makepkg` that writes its settings to the log).
- A GTest asserts that the `GNUPGHOME` value of the unit lies below the work directory.

### REQ-F-029: Sandbox refusal, never an unsandboxed build [X]
**Statement:** If the user manager rejects a sandbox property, or user namespaces are unavailable to the unit, then the service shall refuse the build with a clear reason that names the rejected property or the missing namespace, and shall not run `makepkg` outside a sandbox unit.
**Acceptance criteria:**
- A GTest with a fake `systemd-run` that rejects `ProtectHome` yields the refusal, names the property, and records zero `makepkg` starts.
- A GTest with a fake probe that reports user namespaces as unavailable yields the refusal and no unit start.

### REQ-F-030: A PKGBUILD cannot read the home directory [E]
**Statement:** When a `PKGBUILD` reads a canary file placed in `$HOME` during the build, the read shall fail inside the sandbox unit, and the build shall fail with the reason of the failed step.
**Acceptance criteria:**
- A test with the real user manager runs a fixture `PKGBUILD` whose `prepare()` reads a canary file under the test home and expects the read to fail, and it records the read result in the log.
- The VM gate of REQ-C-013 repeats the canary check on an installed hardened unit, and the result is recorded in `apps/packages/README.md`.

### REQ-F-031: Build wall-clock timeout [E]
**Statement:** When a build runs longer than its timeout (default 2 hours, injectable for tests), the service shall stop the sandbox unit, set the build state to `failed` with the reason "timed out", and remove the work directory.
**Acceptance criteria:**
- A GTest with a fake unit that never ends and a timeout of 200 ms yields the state `failed` with the reason "timed out" and a recorded stop of the unit.
- A GTest asserts that the production timeout is 2 hours.

### REQ-F-032: Disk space check [X]
**Statement:** If the free space of the file system of the work directory is below the minimum of 2 GiB (default, injectable), then the service shall refuse to start the build with the reason "not enough disk space for the build", and when `makepkg` fails with a no-space error the build state shall be `failed` with the same reason.
**Acceptance criteria:**
- A GTest with an injected free-space value of 1 GiB yields the refusal and zero unit starts.
- A GTest with a fake `makepkg` that writes the no-space error yields the state `failed` with the reason of this requirement.

### REQ-F-033: One build at a time [X]
**Statement:** If a build is in the state `planning`, `reviewing`, `building` or `installing`, then the service shall refuse a second build request with the reason "another build is running" and shall not change the running build. If a ready-to-install artifact waits for the same pkgbase, then the service shall refuse a new build of that pkgbase with the reason "a built package is waiting to be installed or discarded". A waiting artifact of another pkgbase shall not block a build.
**Acceptance criteria:**
- A D-Bus test that starts a build and sends a second build request receives the refusal, and the first build's state and log are unchanged.
- A D-Bus test with a waiting artifact of `foo` refuses a build of `foo` with the waiting-artifact reason and accepts a build of `bar`.

### REQ-F-034: Refuse when the sandbox output limit is exceeded [X]
**Statement:** If the build log of one build exceeds 50 MiB on disk, then the service shall stop the sandbox unit, set the state to `failed` with the reason "build log too large", and remove the work directory.
**Acceptance criteria:**
- A GTest with a fake `makepkg` that writes 51 MiB of log text yields the state `failed` with the reason and a recorded unit stop.

### 5. Build lifecycle, log and reattach

### REQ-F-035: Log lines stream to the GUI with bounded buffering [E]
**Statement:** While a build runs, `holonight-packaged` shall send each log line to the attached GUI as a D-Bus signal and shall keep the recent lines in a bounded in-memory buffer. When the buffer is full, the oldest lines shall be dropped and a marker with the count of dropped lines shall be kept.
**Acceptance criteria:**
- A GTest with a fake `makepkg` that writes 100 000 lines shows that the buffer holds no more than the limit of NF-003 and that the marker counts the dropped lines.
- A D-Bus test with an attached client counts the signals and finds one per delivered line.

### REQ-F-036: Full build logs are kept for the last builds [E]
**Statement:** When a build ends, `holonight-packaged` shall keep its full log in the state directory. It shall keep the logs of at most the last 10 builds, and it shall delete older logs, oldest first, until at most 10 remain and their total is at most 50 MiB (REQ-NF-004).
**Acceptance criteria:**
- A test that runs 12 fake builds in a temporary state directory leaves 10 log files, and the two oldest are deleted.
- A test asserts that each kept log has the build ID in its file name.

### REQ-F-037: Closing the GUI does not stop a build [E]
**Statement:** When the GUI disconnects while a build runs, `holonight-packaged` shall keep the build running, and the build state shall stay `building`.
**Acceptance criteria:**
- A D-Bus test that disconnects the client during a fake build records zero unit stops and keeps the state `building`.
- A D-Bus test that completes the fake build after the disconnect stores the ready-to-install artifact without any client attached.

### REQ-F-038: Reopening the GUI reattaches to the live log [E]
**Statement:** When the GUI opens and a build runs or has ended within the retention of REQ-F-036, the GUI shall attach to that build and shall show the buffered lines, from the earliest line still kept, followed by the live lines.
**Acceptance criteria:**
- A D-Bus test that attaches after 50 lines are written receives the 50 lines in order and then the following lines.
- A runtime acceptance run with the fixture of an attached build shows the earlier lines above the live lines, in both styles.

### REQ-F-039: Ready-to-install artifact after a successful build [E]
**Statement:** When a build succeeds, `holonight-packaged` shall check that every built package file, except one debug output named `<pkgbase>-debug` (never preselected), has a `.PKGINFO` whose `pkgname` and `arch` match the reviewed `.SRCINFO`, and whose `pkgbase` matches the pkgbase, and that the version matches except for a development rebuild (REQ-F-040). When the checks pass, it shall keep the files as a ready-to-install artifact under the user cache directory with the build ID, the approved commit and the SHA-256 hash of each file, and it shall mark the build `ready`.
**Acceptance criteria:**
- A GTest with a fixture package whose `.PKGINFO` has an `arch` that differs from `.SRCINFO` yields the state `failed` and no artifact.
- A GTest with a matching fixture package yields the state `ready` and an artifact record with the hash of the file.

### REQ-F-040: Version check for VCS rebuilds [O]
**Statement:** Where the build is a rebuild of a development package, the built version may differ from the version of `.SRCINFO` because `pkgver()` changes it. Where the build is not a development rebuild, the built version shall equal the version of `.SRCINFO`.
**Acceptance criteria:**
- A GTest with a fixture `-git` package whose `pkgver()` yields a new version accepts the build.
- A GTest with a non-development fixture whose built version differs from `.SRCINFO` yields the state `failed`.

### REQ-F-041: Split packages: the user chooses the outputs [E]
**Statement:** When a build produces several pkgnames, the GUI shall list them and shall preselect the requested pkgname. The install step shall install only the pkgnames that the user selects, and the selection shall be part of the confirmation of plan (b).
**Acceptance criteria:**
- A fixture split pkgbase that produces `foo` and `foo-libs` shows both in the list with `foo` preselected, in a runtime acceptance run in both styles.
- A GTest asserts that the plan (b) request holds only the selected files.

### REQ-F-042: Installed siblings of a split package are offered together [E]
**Statement:** When the user updates a split package and other installed pkgnames of the same pkgbase exist, the GUI shall offer them in the same update, and the sibling pkgnames shall be installed in the same plan (b).
**Acceptance criteria:**
- A fixture with installed `foo` and `foo-libs` from one pkgbase shows both pre-checked in the update dialog, and the plan (b) request holds both files.

### REQ-F-043: Ready-to-install artifacts survive a restart and expire after 7 days [S]
**Statement:** While a ready-to-install artifact is kept, `holonight-packaged` shall keep it across its own restart. When 7 days have passed since the build ended, the service shall delete the artifact and its record.
**Acceptance criteria:**
- A test that writes an artifact, restarts the service and lists the artifact finds it with the same hash.
- A test with an injected clock 7 days and 1 s after the build end finds no file and no record.

### REQ-F-044: Dependency cleanup after install, failure or cancel [E]
**Statement:** When plan (b) ends, when the build fails, or when the user cancels a build, the GUI shall offer to remove the build-only dependencies recorded under REQ-F-012 that no installed package requires. The removal shall go through a normal helper remove plan with its own confirmation and polkit prompt. The GUI shall not remove a package without that plan.
**Acceptance criteria:**
- A fixture with two recorded build-only packages, one of them required by another installed package, offers only the other package in the remove plan.
- A fake helper test shows that no remove call is made before the confirmation of the plan.

### REQ-F-045: Cancel stops the unit and removes the work directory [E]
**Statement:** When the user cancels a running build, `holonight-packaged` shall stop the sandbox unit, remove the work directory and set the state to `cancelled`. It shall then offer the cleanup of REQ-F-044.
**Acceptance criteria:**
- A GTest with a fake unit that is cancelled records one stop, leaves no work directory, and sets the state `cancelled`.
- A runtime acceptance run shows the cleanup offer after a cancel, in both styles.

### REQ-F-046: Service restart during a build fails the build [X]
**Statement:** If `holonight-packaged` starts and finds a build record in the state `building`, then the service shall stop its sandbox unit if the unit still exists, shall set the build to `failed` with the reason "service restarted during the build", shall remove its work directory, and shall offer the cleanup of REQ-F-044.
**Acceptance criteria:**
- A test that kills the service during a fake build and restarts it finds the state `failed` with that reason, a recorded unit stop and no work directory.
- A runtime acceptance run after the restart shows the failed state and the cleanup offer, in both styles.

### 6. Install, update and rebuild through the helper

### REQ-F-047: Plan (a) uses the helper's install path with the dependency reason [E]
**Statement:** When plan (a) is confirmed, the GUI shall send the missing official dependencies to the helper through `PreparePlan` with the action `install`, several names, and a new option that requests the install reason `dependency`, and the helper shall record that reason for each package that plan (a) installs. Without the option the helper's install path shall keep its current behaviour.
**Acceptance criteria:**
- A VM gate run (REQ-C-013) with a missing official dependency shows the reason `dependency` in `pacman -Qi` after the build.
- A fixture-root test of the helper installs a dependency and reads the install reason `dependency` from the local database.

### REQ-F-048: Plan (b) passes the built file as a file descriptor [U]
**Statement:** The GUI shall pass each built package file of plan (b) to the helper as a Unix file descriptor over D-Bus. The helper shall not accept a path to a built file.
**Acceptance criteria:**
- A D-Bus test with the fake helper records a file descriptor argument and no path argument for plan (b).
- A helper test that calls the new method with a string path receives a refusal, and the file is not read.

### REQ-F-049: The helper copies the file into a root-owned staging area [E]
**Statement:** When the helper receives a built file descriptor, it shall copy the file into its own root-owned staging area, shall compute its SHA-256 hash, and shall install only from that copy.
**Acceptance criteria:**
- A helper fixture test with a file descriptor shows the staged copy under the staging root, owned by root, and the installed files equal the staged copy.
- A helper fixture test that changes the source file after the copy shows the installed content equal to the staged content.

### REQ-F-050: The helper checks the .PKGINFO against the requested identity [X]
**Statement:** The request of plan (b) shall carry, for each file, the expected `pkgname`, `pkgbase`, full version (epoch, pkgver and pkgrel) and `arch` that `holonight-packaged` recorded for the approved build. If the `.PKGINFO` of a staged file does not match its expected identity, or a staged file is not a readable package archive, then the helper shall refuse the request and shall install nothing. The preview of plan (b) shall be built from the staged copies, not from the request.
**Acceptance criteria:**
- A helper fixture test with a `.PKGINFO` whose `pkgver` differs from the expected one is refused, and the local database is unchanged.
- A helper fixture test with a swapped file (another valid package) is refused, and a test with a matching `.PKGINFO` is accepted and its preview names the staged version.

### REQ-F-051: The plan binds the staged files and their digests [X]
**Statement:** `PreparePlan` for plan (b) shall bind the plan ID to the staged copies and their SHA-256 hashes. If a staged copy is missing or its hash differs at `Execute`, then the helper shall refuse with a digest mismatch code and shall install nothing. The build ID shall travel in the request for correlation and journal lines only; the helper shall not treat it as proof of approval, because the user's review is enforced by `holonight-packaged` and the GUI, and the helper's authority comes from the confirmation and polkit.
**Acceptance criteria:**
- A helper test that alters the staged file between preparation and execution is refused with the digest mismatch code, and the local database is unchanged.
- A helper test that executes a plan (b) twice is refused the second time (`PlanNotFound`), and the journal line of the first execution holds the build ID.

### REQ-F-052: Update and rebuild use the same approval and install path [E]
**Statement:** When the user updates an installed AUR package that Phase 4a reports as `AurUpdate`, or rebuilds an installed development package, the service and GUI shall run the same planning, review, build, artifact and plan (b) steps as a new install, with the installed version as the baseline. The update shall offer only one package base at a time.
**Acceptance criteria:**
- A D-Bus test with a fixture installed `tool 1.0-1` and an AUR `tool 1.1-1` runs the build, and the install plan (b) installs `tool 1.1-1` over `1.0-1`.
- A runtime acceptance run shows the Update action on the Installed and Updates pages for an `AurUpdate` package, and no Update action for an `UpToDate` package, in both styles.

### REQ-F-053: Rebuild of a development package [O]
**Statement:** Where the user rebuilds an installed development package, the service shall fetch the latest commit of its repository, shall show its diff against the approved commit through the review of REQ-F-020, and shall run the build only after approval.
**Acceptance criteria:**
- A fixture `-git` repository with a second commit shows the diff of that commit, and the build starts only after an approval record for the new commit exists.
- A runtime acceptance run shows the Rebuild action for a `Development` package and no Rebuild action for a regular package, in both styles.

### REQ-F-054: Install confirmation shows the files and the notice [E]
**Statement:** When a build is `ready`, the GUI shall first show a selection page (no helper call; a cancel there makes zero helper calls) and then the helper's confirmation of plan (b), whose preview comes from the staged copies (REQ-F-050). Together they list the package files, their versions, their sizes and the selected pkgnames, show the trust notice of REQ-F-022, and offer Confirm and Cancel.
**Acceptance criteria:**
- A runtime acceptance run with a fixture ready artifact shows the file list, the version and the notice, in both styles.
- A fake helper records zero calls for plan (b) when the user cancels the confirmation.

### REQ-F-055: Helper refuses a local package install without authorization [U]
**Statement:** The new helper method for a local built package shall be authorized through a new polkit action that requires administrator authentication for every call and shall not use a cached authorization.
**Acceptance criteria:**
- A grep of the polkit policy file for the new action returns one entry with `auth_admin` and no `auth_admin_keep`.
- A helper test with an Authorizer that denies the request records one call and installs nothing.

### REQ-F-056: The signature rule applies only to the local method [U]
**Statement:** The helper shall accept an unsigned local package only through the new method. The signature checks for every repository package shall stay as they are in `apps/helper`.
**Acceptance criteria:**
- A helper fixture test with an unsigned local package installs it through the new method.
- A helper fixture test with an unsigned repository package under `SigLevel = Required` is still refused with `InsecureSigLevel`, and the repository signature checks are unchanged in a diff of the helper's transaction code.

### REQ-F-057: Helper denied by polkit [X]
**Statement:** If polkit denies or cancels the authorization of plan (a) or plan (b), then the GUI shall show the state "not authorized", shall keep the ready-to-install artifact, and shall keep the build state so that the user can retry the install.
**Acceptance criteria:**
- A fake polkit denial for plan (b) shows the state "not authorized" in a runtime acceptance run, and the artifact file still exists afterwards.
- A helper test with a denial records zero installed packages.

### REQ-F-058: Busy helper or locked database [X]
**Statement:** If the helper answers `Busy` or the libalpm database is locked, then the GUI shall show the existing helper text for that state, shall keep the artifact, and shall not retry automatically.
**Acceptance criteria:**
- A fixture with a `db.lck` file held by a test process yields the `Busy` state in the GUI test and the artifact still exists.
- A GTest asserts that the GUI sends no second `Execute` without a user action.

### REQ-F-059: The user can discard an artifact [E]
**Statement:** When the user discards a ready-to-install artifact, `holonight-packaged` shall delete the artifact file and its record and shall keep the build's log.
**Acceptance criteria:**
- A D-Bus test discards an artifact and finds no file and no record, and the log file of the build still exists.

### REQ-F-060: The system upgrade and the repository count stay repository-only [U]
**Statement:** A ready-to-install artifact, an AUR update and an AUR build shall not change the `Count` property, the system upgrade plan, or the "Update system…" action.
**Acceptance criteria:**
- A test with one repository update, one AUR update and a ready artifact reports `Count` equal to 1, and the system upgrade request carries only the repository plan.

### REQ-F-061: Build and review text is plain text [U]
**Statement:** Every AUR string in the review, the log, the confirmations and the notices (names, file contents, diffs, `.SRCINFO` fields and `makepkg` messages) shall be displayed as plain text, and no link inside it shall be activated by the GUI.
**Acceptance criteria:**
- A grep of `apps/packages/qml` for `textFormat: Text.RichText` and `TextEdit.RichText` near build or review fields returns no match.
- A runtime acceptance run with a fixture file that holds `<b>bold</b>` shows the literal markup in the review, in both styles.

### 7. Interface and contract

### REQ-F-062: Build requests are answered without blocking the service [E]
**Statement:** When a client calls a build method that clones or reads, `holonight-packaged` shall return its reply when the step ends; a call that starts the build shall reply when the sandbox unit has started, and the build's end shall be reported by signals. In both cases the service event loop shall stay free to answer other calls while the step is pending.
**Acceptance criteria:**
- A D-Bus test with a stalled clone receives the reply of a list call of REQ-F-065 within 1 s during the stall.
- A GTest asserts that the method adaptor returns without a reply and that the reply is sent from the completion callback.

### REQ-F-063: Build states [U]
**Statement:** A build shall be in exactly one of these states: `planning`, `reviewing`, `building`, `ready`, `installing`, `installed`, `failed` or `cancelled`. The state shall change only by the steps of this SPEC. Every state change shall be persisted before the step it announces starts, so that a restart finds the `building` record that REQ-F-046 needs.
**Acceptance criteria:**
- A table-driven GTest drives each allowed transition, and a test refuses each transition that the SPEC does not allow.
- A D-Bus test reads each state name from the status of a fixture build.

### REQ-F-064: Each build records its outcome in the journal of the helper or the service [E]
**Statement:** Each build request, refusal, state change and install shall write one journal line with the build ID, the pkgbase, the outcome and the reason code. The journal line shall hold no PKGBUILD text.
**Acceptance criteria:**
- A test with a journal capture (or the fake logger) records one line per state change, and the line holds the build ID and the reason code.
- A grep of the logging code for the PKGBUILD variable names returns no match.

### REQ-F-065: The D-Bus interface of the builds [E]
**Statement:** When the GUI uses the build pipeline, it shall use one new interface on `holonight-packaged`, `org.holonight.Packages1.Builds`, with the methods to plan, review, approve, start, cancel, attach, discard and list builds, the file-list and diff reads of REQ-F-019 and REQ-F-020, and the signals for state and log lines. The interface shall not expose a path, a shell command or a URL of a caller's choice.
**Acceptance criteria:**
- The introspection text of the new interface matches the design record exactly.
- A D-Bus test lists the methods and the signals and finds none outside the record, and a grep of the interface for `path`, `command` and `url` argument names returns no match.

### REQ-F-066: The helper method for a local package [E]
**Statement:** The helper shall offer one new method for a local built package. The method shall take the build ID, the file descriptor of each package file, and the list of selected pkgnames, and it shall be used only through `PreparePlan` and `Execute` of the existing plan model with the polkit action of REQ-F-055. Its protocol version shall be announced by the helper.
**Acceptance criteria:**
- The helper's introspection text lists the method and the new protocol version, and a diff of the helper's D-Bus XML matches the design record.
- A helper test with the fixture root installs a staged package through `PreparePlan` and `Execute` and finds the plan ID reused.

### REQ-F-067: Helper too old for the local install [X]
**Statement:** If the running helper does not announce the protocol version of REQ-F-066, then the GUI shall disable plan (b), keep the artifact, and show the text "Update the package helper to install built packages".
**Acceptance criteria:**
- A runtime acceptance run with a fake helper of the older version shows the text and disables the install control, in both styles.
- A GTest with the older fake helper records zero plan (b) calls and keeps the artifact.

### 8. Repository boundaries and acceptance

### REQ-F-068: Repository boundaries for the build pipeline [U]
**Statement:** The build pipeline, the review and the approval record shall live in the libraries and in `holonight-packaged` that `AGENTS.md` assigns to them, with the dependency direction preserved. The GUI shall link no network or git code.
**Acceptance criteria:**
- `task layering-check` passes with the feature included.
- A grep of `apps/packages` and `src/advisor` for `git`, `makepkg` and `QNetwork` in build code returns no match.

## Non-functional requirements

### REQ-NF-001: The GUI never blocks on the build pipeline [U]
**Statement:** The GUI shall not call a D-Bus method synchronously on its main thread for a build, review, log or helper step, and the GUI shall keep handling input while any of these steps is pending.
**Acceptance criteria:**
- A grep of `apps/packages` for synchronous D-Bus calls (`call(` with a blocking reply) in build code returns no match.
- A GTest with a service that never replies keeps the GUI event loop responsive: a timer fires within 100 ms of its due time.

### REQ-NF-002: D-Bus call timeouts [U]
**Statement:** The GUI shall set the call timeout of each build method to a value that the method's work needs: 10 s for status and list calls, 120 s for the planning call, and at least one hour for the install call of plan (b), as with `Execute` in `apps/helper/README.md`. A timeout shall be shown as an unknown outcome, not as a failure.
**Acceptance criteria:**
- A grep of the GUI build code finds the three timeout values, and a GTest checks each value.
- A GTest with a service that delays the install reply by 30 s records no timeout error.

### REQ-NF-003: Bounded memory for the log [U]
**Statement:** The in-memory log buffer of one build shall hold at most 5 000 lines and 1 MiB of text, and a single line longer than 4 KiB shall be cut to 4 KiB and marked as cut.
**Acceptance criteria:**
- A GTest with 10 MiB of output shows that the buffer holds at most 5 000 lines and 1 MiB, and that a 64 KiB line is cut to 4 KiB with the cut marker.

### REQ-NF-004: Bounded disk use for work directories, artifacts and logs [U]
**Statement:** The total size of the ready-to-install artifacts shall not exceed 5 GiB, the kept logs of REQ-F-036 shall not exceed 50 MiB in total, and each work directory shall be removed at the end of its build. When an artifact would exceed the total, the service shall refuse the new build with the reason "artifact store is full" until the user discards an artifact.
**Acceptance criteria:**
- A GTest with injected artifact sizes shows the refusal when the total would exceed 5 GiB.
- A test that runs 12 builds shows that the logs total no more than 50 MiB, and a test that ends a build finds no work directory afterwards.

### REQ-NF-005: Journal logging in the helper [U]
**Statement:** The helper shall write one journal line for each plan (b) request, refusal and install, holding the build ID, the package names, the version and the outcome code, and no file content.
**Acceptance criteria:**
- A helper fixture test with a journal capture records one line per request and outcome.
- A grep of the helper's journal calls for file content variables returns no match.

### REQ-NF-006: Private state and work directories [U]
**Statement:** The work directories, the approval records, the logs and the artifacts shall be readable and writable only by the user, with mode 0700 for directories and 0600 for files.
**Acceptance criteria:**
- A test that creates a build in a temporary home finds the directory modes 0700 and the file modes 0600 for each created file.

### REQ-NF-007: Bounded clone and download time [U]
**Statement:** The clone and the planning reads shall have a timeout of 300 s, and a clone that transfers less than 1 kB in 60 s shall be aborted.
**Acceptance criteria:**
- A GTest with an injected clone that stalls aborts after the injected timeout and reports the step as failed.
- A grep of the clone invocation for the timeout arguments of the git client returns a match.

## Constraints

### REQ-C-001: Dependencies [U]
**Statement:** The feature shall use C++23 and Qt 6, and libalpm in the layer that already links it. It shall use the `git` and `makepkg` executables of the host at run time and shall add no library for git access. It shall use the systemd user manager through `systemd-run` and shall add no new Qt component.
**Acceptance criteria:**
- The CMake diff adds no `find_package` component.
- A grep of the new code for `git2` or `libgit2` returns no match.

### REQ-C-002: Helper scope is limited to the new method [U]
**Statement:** The changes to `apps/helper` and `src/transaction` shall be limited to: the new method of REQ-F-066 with its staging, its polkit action and its bus and policy artifacts; the dependency-reason option of `PreparePlan` (REQ-F-047), which is the first allowed non-empty `options` entry; and a protocol version that announces both. The helper shall keep making no network access and no download. This SPEC supersedes the Phase 4a constraint REQ-C-003 for `apps/helper` only for these changes.
**Acceptance criteria:**
- A diff of `apps/helper` and `src/transaction` against the base commit touches only the files of the new method and the option.
- A helper test with an unknown option key in `PreparePlan` is still refused.
- A grep of `apps/helper` and `src/transaction` for `QNetwork` and `aur.archlinux.org` returns no match.

### REQ-C-003: D-Bus contract changes only as decided [U]
**Statement:** The D-Bus API shall change only by the new interface `org.holonight.Packages1.Builds`, by the new helper method and its protocol version, and by the new polkit action. Every added name shall be recorded in the design with its introspection text.
**Acceptance criteria:**
- The diff of the introspection XML of `holonight-packaged` and of the helper matches the design record exactly.
- A D-Bus test asserts that no method, property or signal exists outside the design record.

### REQ-C-004: Helper packaging artifacts stay in agreement [U]
**Statement:** The bus name, interface, action IDs, activation file, bus policy, polkit policy and systemd unit of the helper shall stay in agreement after the change.
**Acceptance criteria:**
- `scripts/check-helper-artifacts.py` passes with the new action and method.

### REQ-C-005: Graceful degradation with an older helper [S]
**Statement:** While the running helper does not announce the protocol version of REQ-F-066, the GUI shall keep all repository actions and the AUR review and build, shall send plan (a) without the dependency-reason option and say that its packages will be marked as explicitly installed, and shall disable only plan (b) as REQ-F-067 states.
**Acceptance criteria:**
- A GTest with the older fake helper shows that plan (a) and the repository install still work and only plan (b) is disabled.

### REQ-C-006: Persistent storage of this feature [U]
**Statement:** This feature shall persist only the approval records, the build records, the kept logs and the ready-to-install artifacts, all in the user state or cache directory. No other file, and no search result of Phase 4a, shall be persisted.
**Acceptance criteria:**
- A test that runs the full feature in a temporary home lists only these four kinds of entries as new.
- A diff of the Phase 4a SPEC and its Design document against the base commit is empty.

### REQ-C-007: No live network in tests [U]
**Statement:** The tests of this feature shall use only `file://` fixture repositories, the loopback override of Phase 4a, and fake helpers and fake `systemd-run`. They shall never reach `aur.archlinux.org` or any other host.
**Acceptance criteria:**
- A grep of the test sources for `aur.archlinux.org` returns matches only in fixture data and in the URL test of REQ-F-003.
- The `task check` run is made without network access and passes.

### REQ-C-008: Transaction tests run only on a fixture root [U]
**Statement:** The helper tests that install or remove a package shall run only against a fixture root under a temporary directory with `file://` fixture repositories, and no test shall automate pointer or focus input.
**Acceptance criteria:**
- A grep of the new helper tests for root paths outside the temporary directory returns no match.
- A grep of `tests/runtime` for `QTest::mouseClick`, `QTest::keyClick` and `forceActiveFocus` in the new tests returns no match.

### REQ-C-009: Formatting and static analysis [U]
**Statement:** The C++ changes of this feature shall pass the pinned formatter check and clang-tidy with warnings as errors, and the layering check.
**Acceptance criteria:**
- `task format-check`, `task tidy` and `task layering-check` pass with no diagnostics.

### REQ-C-010: UI changes pass the QML and runtime checks [U]
**Statement:** Every UI change of this feature shall pass the QML lint, the policy fixtures, the existing QML tests, and the dual-style runtime acceptance in the Holonight style and in Fusion, with `MockPackageSource` and the real presentation and filter models.
**Acceptance criteria:**
- `task qml-lint` and the QML policy fixtures pass, and the runtime acceptance of REQ-F-019, REQ-F-022, REQ-F-024, REQ-F-035, REQ-F-038, REQ-F-044, REQ-F-045, REQ-F-046, REQ-F-052, REQ-F-053, REQ-F-054 and REQ-F-067 passes in both styles.

### REQ-C-011: Focused test coverage [U]
**Statement:** Each requirement of this SPEC shall have a focused test that exercises the behaviour it states.
**Acceptance criteria:**
- Each requirement has a focused test in the change, and the test name is recorded in the Design document's traceability table.

### REQ-C-012: Documentation updates [U]
**Statement:** The change shall update the README sections of `apps/packages/README.md` and `apps/helper/README.md` for the build workflow, the new helper method and the sandbox limits, and the user documentation for the trust notice, the review, the dependency cleanup and the refusal reasons.
**Acceptance criteria:**
- A grep of `apps/helper/README.md` for the new method name, the new polkit action and the statement "no network access" returns a match.
- A grep of the user documentation for the trust notice text and for the words "review" and "cleanup" returns a match.
- The process-boundary paragraph of `AGENTS.md` (the GUI "requests install and remove one package at a time, or a full system upgrade") names the new requests: plan (a) and the cleanup with several names, the toolchain plan, and the local-package install of plan (b).

### REQ-C-013: Integration and VM acceptance [E]
**Statement:** When the feature is prepared for release, `task check` and `task check:integration` shall pass on the change commit, and a VM gate on an installed hardened unit shall install a small real AUR package, update it, rebuild a `-git` package, install one output of a split package, cancel a build, confirm the cleanup of build-only dependencies, and confirm that the sandbox hides `$HOME`. The results shall be recorded in `apps/packages/README.md` and `apps/helper/README.md`.
**Acceptance criteria:**
- `task check` and `task check:integration` are green on the change commit, and their logs are in the ignored build directory.
- Each VM step has a date and a result line in the two README files, and the sandbox step records the canary result of REQ-F-030.

## Acceptance set

The acceptance set uses fixture AUR repositories over `file://`, a fake `systemd-run`, fake helpers and a fixture root. The real sandbox and the real helper install run only in the VM gate, except where a test below says that the real user manager is used.

1. **Pipeline and planning (REQ-F-001 to REQ-F-018).** GTest with `file://` fixture repositories covers clone, pin, the name rules, dependency classes, refusals for AUR-only dependencies, `.SRCINFO` faults, architecture, existing repository packages, the missing repository and the mismatched work tree.
2. **Review and approval (REQ-F-019 to REQ-F-025).** GTest covers the file order, the diff, the approval record and the toolchain check. Runtime acceptance in both styles covers the notices, the review and the toolchain offer.
3. **Sandbox and lifecycle (REQ-F-026 to REQ-F-046).** GTest with the fake `systemd-run` covers the unit properties, the refusal of an unsandboxed build, the timeout, the disk check, the single build, the log bounds, the cancel, the reattach and the restart. The real user manager runs the properties and the canary test where it is available.
4. **Artifacts and cleanup (REQ-F-039 to REQ-F-045).** GTest and D-Bus tests cover the `.PKGINFO` checks, the expiry, the discard and the cleanup set.
5. **Helper method (REQ-F-047 to REQ-F-051, REQ-F-055, REQ-F-056, REQ-F-066).** Helper fixture tests install a local package file into a fixture root, and reject a swapped file, a mismatched `.PKGINFO` and a wrong build ID. The polkit policy is checked by grep and by the artifact check script.
6. **D-Bus contract (REQ-F-062, REQ-F-063, REQ-F-065, REQ-C-003, REQ-C-004).** D-Bus tests check the methods, the signals, the states and the introspection text against the design record.
7. **Presentation (REQ-F-054, REQ-F-057, REQ-F-058, REQ-F-067).** Dual-style runtime acceptance covers the review, the build log, the Update and Rebuild actions, the confirmation and the state texts. No test automates pointer or focus input.
8. **Integration and VM gate (REQ-C-013).** `task check` and `task check:integration` pass. The VM gate runs on an installed hardened unit with a real polkit agent, and its results are recorded in the two READMEs.

## Risks

- **R-B1 Root scriptlets.** `.install` scriptlets and package files run as root at install time. The build sandbox does not protect the install step. The review gate (REQ-F-019), the trust notice (REQ-F-022) and the confirmation (REQ-F-054) state this. A user who approves a commit accepts the risk.
- **R-B2 User namespaces.** The sandbox depends on the user manager and on user namespaces. Where they are missing, the build is refused (REQ-F-029). The feature then offers no build on that host, which is the intended outcome.
- **R-B3 makepkg configuration.** A user `makepkg.conf`, environment variables or `PKGDEST` overrides could move the outputs out of the work directory. REQ-F-028 neutralises them and REQ-F-039 checks the result.
- **R-B4 Source signatures.** With `GNUPGHOME` inside the work directory, a PKGBUILD that verifies source signatures against the user's keys fails. This is a deliberate limit. The build reports the failure as a source error (REQ-F-017).
- **R-B5 AUR repository force-pushes.** A pkgbase can be rewritten. The pin (REQ-F-002) and the approval record (REQ-F-021) bind the build to the reviewed commit. A commit that disappears from the remote does not change an approved build, and a new commit needs a new review.
- **R-B6 Disk usage.** Work directories, artifacts and logs can grow. REQ-F-032, REQ-F-034 and REQ-NF-004 bound them.
- **R-B7 Helper trust boundary.** The helper installs a file that the user built. It reads `.PKGINFO` and checks it (REQ-F-050), but the file is unsigned and the helper trusts the approval only through the build ID and the digest (REQ-F-051). This is the first place where the helper installs content that did not come from a signed repository. It is limited to the new method and its polkit action (REQ-C-002, REQ-F-055, REQ-F-056). The download-sandbox review in `docs/tech-debt.md` is not reopened by this path because the helper downloads nothing and reads no URL, but see the reopen condition in "Decision log".
- **R-B8 Build-only cleanup.** A package that the user installs later can require a build-only package. REQ-F-044 checks the required-by data before it offers a removal.

## Open questions

These do not change any requirement. Design must settle them and record the answer in its own document.

- **OQ-B4 Exact sandbox values.** The default memory limit, the CPU quota and the task limit of REQ-F-026 are not fixed here. Design sets them and records them with the canary test result.
- **OQ-B5 Build-state persistence.** The layout of the build records and of the artifact store, and whether a build record is written before the clone starts.
- **OQ-B6 Protocol version numbers.** The number of the new helper protocol version of REQ-F-066 and the number of the Builds interface version.
- **OQ-B7 Log retention for the reattach.** Whether a reattach after the end of a build reads the kept log file or the memory buffer (REQ-F-038).
- **OQ-B8 Git invocation.** The exact git options of REQ-NF-007 (the low-speed limit and the timeout arguments) for the host `git` version.

## Decision log

- **2026-12-06, user decisions (Phase 4b scope).** The following were approved by the user and are fixed by this SPEC:
  - The pipeline is the application's own. No AUR helper is called. `holonight-packaged` clones and pins, and runs `makepkg` as the user. The helper installs the built file after polkit (REQ-F-001, REQ-F-002, REQ-F-026, REQ-F-048).
  - A package is buildable only when every dependency of the pinned `.SRCINFO` is installed or in the sync repositories. AUR dependencies are refused, not resolved (REQ-F-007 to REQ-F-010).
  - The sandbox is a transient user unit with the hardening of REQ-F-026. When the sandbox cannot be applied, the build is refused, never run unsandboxed (REQ-F-029). A canary test checks the home directory (REQ-F-030).
  - The review is mandatory, commit-pinned and has no skip (REQ-F-019 to REQ-F-023). The approval record is written only after explicit approval (REQ-F-021).
  - Plans (a) and (b) each have their own confirmation and polkit prompt (REQ-F-011, REQ-F-054). The built file is a file descriptor, staged and checked by the helper (REQ-F-048 to REQ-F-051). The new polkit action requires admin authentication each time (REQ-F-055).
  - The scope is one new package, one update of an `AurUpdate` package, split package selection, and a manual rebuild of a development package (REQ-F-040, REQ-F-041, REQ-F-052, REQ-F-053). Bulk updates are a later cycle.
  - The toolchain is offered as an explicit plan and never removed (REQ-F-024, REQ-F-025).
  - Lifecycle: one build at a time, reattach, restart fails the build, 7-day artifact expiry, cancel removes the work directory (REQ-F-033, REQ-F-037, REQ-F-038, REQ-F-043, REQ-F-045, REQ-F-046).
  - The trust notice comes from the source descriptor (REQ-F-022).
  - The helper performs no network access and never downloads AUR content (REQ-C-002).
- **2026-12-06, spec review (orchestrator).** Resolved former open questions: the build ID is correlation only and the plan binds the staged digests, because the helper cannot verify a user-side approval (REQ-F-051); plan (a) uses a new `PreparePlan` option for the `dependency` reason, which widens REQ-C-002 (REQ-F-047); the service expands `base-devel` from the sync databases and the toolchain plan is separate from plan (a) (REQ-F-024). Plan (a) runs only after approval (REQ-F-011). A waiting artifact blocks only a new build of the same pkgbase (REQ-F-033). Every build state is persisted (REQ-F-063).
- **2026-12-06, design review.** Aligned with DESIGN section 13: REQ-F-027 (pacman queries by makepkg allowed), REQ-F-036 (10 logs is an upper bound under the 50 MiB total), REQ-F-024 (`base-devel` is a meta-package today), REQ-F-039 (the debug output), REQ-F-062 (Start replies at unit start), REQ-F-054 (selection page, then the helper's staged confirmation), REQ-C-005 (plan (a) without the option on an older helper). REQ-F-026 adds `PrivatePIDs` after a host probe.
- **Reopen condition for the download-sandbox review.** The closed item of `docs/tech-debt.md` stays closed while the helper downloads nothing, reads no URL, and installs only the file that the user approved. It shall be reopened if the helper starts to download any package or source, or if the local install method of REQ-F-066 is extended to accept a path, a URL or a repository file that the helper must fetch.
