# holonight-package-helper

The privileged half of HoloNight Packages: a small system D-Bus service that installs and removes packages from the
official Arch repositories through libalpm, upgrades the whole system, and installs package files that the user built
(`PrepareLocalPlan`, polkit action `org.holonight.packages.install-local`). It is started by the bus when a client calls
it, authorizes every change through polkit, and exits when it has nothing to do. The design and the requirements are in
`docs/sdd/package-helper-transactions/`, for the system upgrade `docs/sdd/system-upgrade/` (`SPEC.md`,
`DESIGN.md`, `SPIKES.md`), and for local package files `docs/sdd/aur-build-workflow/`.

## What it does and does not do

- It installs and removes official-repository packages, upgrades the whole system as `pacman -Syu` does, and installs
  package files that the caller built and hands over as open file descriptors (`PrepareLocalPlan`), nothing else: no
  per-package upgrade, no download from the AUR or a URL, no build, no path of the caller, no PackageKit.
- Install and remove never refresh the sync databases. An install that would need a newer version of something already
  installed (a partial upgrade) is refused with `PartialUpgradeRequired`; there is no override, and the GUI offers the
  system upgrade instead.
- The system upgrade is the only action that refreshes the sync databases. It syncs them into a private scratch copy
  under `/var/lib/holonight-package-helper` (the unit's `StateDirectory`, mode 0711), shows a preview from that copy,
  downloads every package into the cache, and only then, under the libalpm lock, replaces the live databases with the
  copy it previewed and installs. Promotion attempts rename first; across mount boundaries (EXDEV), it copies to a
  temporary file beside the live database and renames it atomically, including for separate mounts of the same
  filesystem. libalpm's `DownloadUser` sandbox stays in effect for every download.
- It reads `/etc/pacman.conf` only. A caller sends an action and package names (or, for a local plan, descriptors with
  their expected identity) and nothing else, never a path, a repository, a server or a resolved package list.
- It refuses every install when a repository's `SigLevel` is weaker than `Required` + `TrustedOnly` (or not set at all).
- A local plan has no network access: it reads only the descriptors it was handed, resolves against the installed
  packages with no sync database, and downloads nothing. It never builds anything and never reads a
  path from the caller. Package files carry no repository signature, so a local plan checks the staged copy's
  SHA-256 and `.PKGINFO` identity instead, and its polkit action `org.holonight.packages.install-local` asks for an
  administrator password every time (`auth_admin`, never kept).
- The source of a local file is not the helper's concern: the caller (the HoloNight Packages build service) builds it
  as the user in a sandbox, and the helper treats it like any other package file it is asked to install.

## Client contract

Interface `org.holonight.PackageHelper1.Transactions` on the system bus, object `/org/holonight/PackageHelper1`
(`dbus/org.holonight.PackageHelper1.xml`).

1. `PreparePlan(action, names, options)` needs no authorization. `action` is `install` or `remove`; the options are
   `install_reason` = `"dependency"` (`ProtocolVersion` 4, `install` only), which installs every package of the plan
   with the reason "dependency", and `providers` (`ProtocolVersion` 6, item 13); any other key or value is
   `InvalidArgument`. The reply carries a status, a plan ID and a preview. **Use a call timeout above 10 seconds** (the call
   resolves dependencies; the default 25 s of most bindings is enough, a shorter one is not).
2. `Execute(plan_id)` takes only the plan ID. polkit is asked at this point (`org.holonight.packages.install` or
   `.remove`), then the helper re-resolves the plan and runs it only if it is unchanged. The reply arrives when the
   transaction ends, so **use a call timeout of at least one hour** and treat `NoReply` as "unknown", not as failure.
3. `Cancel(plan_id)` is accepted until the transaction starts changing the system; after that it answers
   `PastPointOfNoReturn`. Cancellation also returns `PastPointOfNoReturn` once the engine has retired its control, while its final result is awaiting delivery. A cancel that is accepted while the work runs ends the helper process after the `Cancelled`
   reply; the bus starts a new one on the next call.
4. A plan belongs to the connection that prepared it, lives for 5 minutes and can be executed once. A helper restart
   forgets all plans (`PlanNotFound`).
5. `Progress(plan_id, phase, current, total, item)` is sent only to the unique name of the plan's owner. Subscribe with a
   match rule on the helper's well-known name (or its unique name) for interface
   `org.holonight.PackageHelper1.Transactions`, member `Progress`, on the connection that called `PreparePlan`. Phases:
   `Resolving`, `Downloading`, `Verifying`, `Hooks`, `Installing`, `Removing`, `Done`. `Hooks` can occur twice (before and
   after `Installing`), and `Done` is always last and only after success.
6. Refusals and failures are normal replies with a code, never D-Bus errors. A reply never contains free text: only codes,
   package names, versions and enumerated warnings (`HookFailed`). Raw libalpm output goes to the journal.
7. One transaction runs at a time. A second `PreparePlan`, `PrepareUpgrade` or `Execute` answers `Busy`.
8. `PrepareUpgrade(options)` (`ProtocolVersion` 2) needs no authorization and takes only an empty options map. It syncs
   the databases, so **use a call timeout of 10 minutes**; the helper gives up its own sync after 480 seconds with
   `SyncFailed` (a link slower than about 160 kbit/s cannot sync today's `extra` database in that time). While it runs,
   `Progress("", "Syncing", i, n, repository)` goes to the caller only, and `Cancel("")` cancels it: the reply is
   `Cancelled` and the helper process ends, because a running download cannot be stopped. `NothingToDo` means the
   system is up to date and carries an empty plan ID. The preview lists upgrades, replacements, new packages, held-back
   packages (`IgnorePkg`/`IgnoreGroup`), the keyring flag with its packages, the download size and the installed-size
   change.
9. `Execute` of an upgrade plan asks polkit for `org.holonight.packages.upgrade` (counts only, no names). Before
   anything changes it downloads the packages into the cache; a cancel then is still accepted. A live database that
   changed since the preparation is `SyncDatabaseChanged` (prepare again). The point of no return is the replacement of
   the live databases (`Promoting`); after it `Cancel` answers `PastPointOfNoReturn`. An `archlinux-keyring` update is
   committed first with its required dependencies (`KeyringStep` 1 of 2), then the rest (`MainStep` 2 of 2, or 1 of 1). A failure after the point
   of no return is `UpgradePartiallyApplied` naming the step (`keyring` or `main`); running the upgrade again finishes
   it.
10. Clients check `ProtocolVersion` (now 6) before they call `PrepareUpgrade` (2), rely on `ExecutionFacts` (3), call
    `PrepareLocalPlan` or send `install_reason` (4), match the names of a refused local plan to its files (5), or send
    `providers` (6). A client may call `GetPlanTotals` (6) without checking and treat an unknown-method error as "no
    totals".
11. `ExecutionFacts(plan_id, version, commit_started, pacnew, pacsave, failed_hooks, failed_scriptlets)`
    (`ProtocolVersion` 3) is sent only to the owner's unique name, immediately before the `Execute` reply of a
    transaction that succeeded or whose libalpm commit began (also a `Failed` or `Cancelled` one), and never for a
    refusal or a failure before the commit. Subscribe like `Progress`. `version` is the schema of the arguments (1).
    `pacnew` and `pacsave` are absolute paths with their suffix; `failed_hooks` are (hook file name, hook file path) of
    hooks that logged an error; `failed_scriptlets` are (package, operation) of package operations that logged an error,
    usually a failing install script. These are file system names, not libalpm text, so item 6 still holds for the
    reply. A client must tolerate a missing signal (an older helper) and treat the facts as not reported. The helper
    keeps the facts in memory only; its journal line for the plan carries their counts.
12. `PrepareLocalPlan(build_id, files, selected, options)` (`ProtocolVersion` 4) needs no authorization. `files` holds
    one `(pkgname, pkgbase, version, arch, sha256, descriptor)` entry for each built package file (at most 16);
    `selected` must equal the set of their pkgnames and `options` must be empty. The helper copies each descriptor at
    once into a private staging directory under its `StateDirectory` (mode 0700, a regular file of at most 2 GiB, 4 GiB
    in all, 256 MiB of free space kept), checks the copy's SHA-256 and its `.PKGINFO` name, base, version and arch,
    and resolves from the copy with no sync database. Since `ProtocolVersion` 5 the names of a refused local plan are
    always the request's own packages that cause the refusal: an unmet dependency is `PackageNotFound` naming the
    package that has it, an update that breaks an installed package is `PartialUpgradeRequired` naming the request
    package, a conflict is `NeedsDecision` naming the request packages involved, and a file conflict at `Execute` is
    `FileConflicts` naming the request package; the dependency itself goes to the journal only. A local install of
    several files runs as one transaction: the batch update of AUR packages sends the files of every built member
    in one plan and uses the names of a refusal to let the user uncheck those members. **Use a call timeout of at
    least 120 seconds.** The preview's targets carry the repository token `local`.
    `build_id` (32 lowercase hex characters) only correlates journal lines. At most two local plans may be pending.
    `Execute` asks polkit for `org.holonight.packages.install-local`, which is never cached, re-checks the staged
    digests (`DigestMismatch` if a copy changed) and installs; every end of the plan removes the staged copies. New
    codes: `PackageFileInvalid`, `IdentityMismatch`, `DigestMismatch`.
13. `providers` (`ProtocolVersion` 6, `install` only) is an `a{ss}` inside the options: each entry maps a dependency
    that libalpm asks a provider for (the `subject` of a `Provider` choice of `NeedsDecision`) to the chosen package.
    At most 32 entries, each key and value a valid package name; a string or any other type, or the option on a
    remove, is `InvalidArgument` naming the key. A provider question whose dependency has an entry is answered
    with that package; a question without an entry is still `NeedsDecision` with the dependency and its candidates in
    libalpm's order (the first is pacman's default). A choice can bring in a dependency with its own providers, so a
    client should answer the first outstanding question and resend all confirmed answers. Later questions
    can depend on a temporary default. After the resolution an entry whose package is
    not among that question's candidates, or whose dependency was never asked, is `InvalidArgument` naming the
    dependency. The helper stores the answers and candidate names per subject. During `Execute`, a missing question,
    invalid answer or changed candidate membership gives `PlanChanged`. Order alone does not matter.
    Conflicts and replacements stay `NeedsDecision`. This app never removes or replaces a package to install another.
14. `GetPlanTotals(plan_id)` (`ProtocolVersion` 6) returns `(status, download_bytes t, size_change_bytes x)` for the
    caller's own install, remove or local plan: the bytes still to download (0 for a remove and a local plan) and the
    installed-size change from the preparation (negative for a net removal). It answers at once, also while another
    plan runs, needs no authorization, changes no plan and does not extend the 5 minutes. An unknown plan ID and
    another caller's plan are both `PlanNotFound`, and an expired plan returns `PlanExpired` without consuming it.
    Until normal cleanup, `Execute` can still report `PlanExpired` and discard the plan. Upgrade plans return
    `InvalidArgument` because their previews include totals. Both numbers are zero on any error. The
    previews of `PreparePlan` and `PrepareLocalPlan` are unchanged, so the interface only gained members.

If the helper was killed during a transaction, libalpm's lock file `/var/lib/pacman/db.lck` may be left behind. The helper
keeps the lock intact during the 150 ms reply grace period. Finalization then holds the transaction lifecycle mutex,
checks whether its own libalpm session owns the lock (libalpm writes no PID), removes only an owned lock, and exits
with status 0 without releasing the mutex. Worker acquisition, release and handle teardown cannot race this cleanup.
If the worker released first, a foreign replacement lock is preserved. Filesystem removal errors do not prevent exit.
After an external kill, check that no package manager is running before removing a stale lock by hand.

## The history tag in the pacman log

Just before each libalpm commit the helper writes one line into the pacman log (`LogFile` in `pacman.conf`) that names
the run and the Unix user who asked for it, so the GUI's History page can tell its own runs from pacman's
(`docs/sdd/transaction-history/`):

```
[2026-11-23T10:05:18+0200] [HOLONIGHT] Running 'install foo bar' (uid N)
[2026-11-23T10:07:02+0200] [HOLONIGHT] Running 'remove foo' (uid N)
[2026-11-23T10:09:40+0200] [HOLONIGHT] Running 'upgrade' (uid N)
```

- The format is fixed: `Running '<install|remove> <names…>' (uid N)` or `Running 'upgrade' (uid N)`, nothing after the
  closing parenthesis. A local plan (`PrepareLocalPlan`) is tagged `install` with its pkgnames. The names are the validated request names; no free text is part of the line.
- `N` is the uid of the bus connection that owns the plan, never a D-Bus argument.
- It is written after the last re-validation and the cancel check, right before `alpm_trans_commit`: once per Execute
  (a corrupt-package retry writes no second line), and once per libalpm commit of an upgrade, so an upgrade with a
  keyring step writes two lines. A refused, denied or cancelled-before-commit run writes nothing.
- A failed write is a journal warning (`the history tag was not written to the pacman log; the transaction continues`)
  and the transaction runs as usual; History then shows that run with origin `unknown`.
- `alpm_logaction` is called in `src/transaction/src/history_tag.cpp` only (layering rule H-014). The D-Bus interface
  is unchanged.

## Building and testing

```bash
cmake --build build/test --target holonight-package-helper test_holonight_package_helper \
  test_holonight_package_helper_polkit test_holonight_transaction test_holonight_transaction_userns
ctest --test-dir build/test -R 'holonight_(helper|transaction|userns)|helper_|userns_'
```

Tests run against throwaway fixture roots under the system temp directory and never need root. The hook tests run inside a
user namespace; `HOLONIGHT_REQUIRE_USERNS=1` makes them fail instead of skip when namespaces are unavailable.
`scripts/check-helper-artifacts.py` keeps the bus name, interface, action IDs, activation file, bus policy, polkit policy
and systemd unit in agreement.

## Manual verification (disposable Arch VM)

These steps need a real polkit agent, a real system bus and real root. Run on 2026-11-10 in an Arch cloud-image VM (QEMU/KVM, helper built with the release preset, signed throwaway repository, `pkttyagent` as the polkit agent): all 18 passed (one after a fix).

- [x] (passed 2026-11-10) Install a small official package from the GUI or a test client. The polkit prompt appears, and the transaction succeeds after authentication (REQ-F-063, REQ-F-065).
- [x] (passed 2026-11-10) Repeat an install within the same session without authentication if the `auth_admin_keep` cache is still valid, and confirm that it is accepted without a second prompt.
- [x] (passed 2026-11-10) Remove a package. The polkit prompt appears every time, with no cached authorization (REQ-F-064).
- [x] (passed 2026-11-10) Cancel at the polkit prompt. The reply is `NotAuthorized`, and the same plan can be executed afterwards within 5 minutes (REQ-F-009).
- [x] (passed 2026-11-10) Remove a package whose configuration file was modified. Confirm the `.pacsave` file exists (REQ-F-037).
- [x] (passed 2026-11-10) Confirm that no sync refresh happened: the modification times and sizes of `/var/lib/pacman/sync` files are unchanged after an install (REQ-F-027).
- [x] (passed 2026-11-10) Set `SigLevel = Optional` on a throwaway repository in the VM's `pacman.conf`. Confirm that install is refused with `InsecureSigLevel` and that the file is unchanged (REQ-F-039, REQ-F-041). Repeat with `SigLevel = Required TrustAll`.
- [x] (passed 2026-11-10) Install a package whose hook writes a marker in `/etc/pacman.d/hooks`. Confirm the marker exists and the hook appears in the preview (REQ-F-062).
- [x] (passed 2026-11-10) Under the hardened unit, install a package, remove a package, install a package that ships a hook and install one that ships an install scriptlet. All succeed (REQ-C-015, REQ-F-062).
- [x] (passed 2026-11-10) Install a package whose PostTransaction hook is made to fail. Confirm outcome `Succeeded` with the `HookFailed` warning (REQ-F-073).
- [x] (passed 2026-11-10) Remove a package that other installed packages require. Confirm `BreaksDependents` lists them and that nothing changed (REQ-F-033).
- [x] (failed on 2026-11-10, fixed and passed again the same day: Cancelled reply, helper exit and restart are correct, but `db.lck` stayed behind: libalpm 16.0.1 creates it empty, and `HelperTerminator` removed it only when it contained the helper's PID, so every later transaction answered `Busy`. The terminator now asks the engine whether this process's own transaction holds the lock) Cancel during a slow download (a throttled mirror in the VM). Confirm `Cancelled` and that `/var/lib/pacman/db.lck` is absent (REQ-F-056, REQ-F-046). Confirm the helper process ended and that the next call starts a new one.
- [x] (passed 2026-11-10) Create `/var/lib/pacman/db.lck` by hand, run an `Execute`, and confirm `Busy`, that the plan stays valid, and that the helper did not remove the lock (REQ-F-047).
- [x] (passed 2026-11-10) Request an HTTP mirror that answers 404 for a package file listed in the sync database. Confirm `SyncDatabaseStale` (REQ-F-028, rule 1).
- [x] (passed 2026-11-10) Call `Execute` from a client with a call timeout of at least one hour on a slow download and confirm the reply arrives (REQ-F-074).
- [x] (passed 2026-11-10) Let the helper stay idle. Confirm in the journal that it exits 60 seconds after the last plan or transaction (REQ-F-068).
- [x] (passed 2026-11-10) As an unprivileged user, call `PreparePlan` on the system bus and confirm the reply. As that user, confirm that the helper cannot own its name (REQ-C-006).
- [x] (passed 2026-11-10) Confirm that the journal holds raw libalpm text for a forced error and that the GUI or client receives only the code (REQ-F-052).

## Manual verification of the system upgrade (disposable Arch VM)

These steps need real mirrors, a real polkit agent and real root (`docs/sdd/system-upgrade/SPEC.md`, "Verification").
Each is recorded here with its date and result when it is run. These checks remain release gates by user
decision on 2026-11-12; automated fixture coverage does not mark them passed.

Run on 2026-11-27 in the Arch VM `hn-transactions-sdd` (QEMU/KVM): helper `0.1.0 (0d209f7)` built in the VM with the
release configuration and pinned providers, installed unit, system downgraded to the 2026-10-27 Archive snapshot with
`archlinux-keyring` pinned to 20260902-1 (no keyring has been released since 20260909-1), upgrade target the live
mirrors of 2026-11-27, a temporary polkit rule for the three actions, and a Gio test client on the system bus.

- [x] (failed on 2026-11-27, fixed and passed again the same day) A real `-Syu` from a month-old Arch Linux Archive
  snapshot that includes a keyring update. The keyring step runs first and the upgrade succeeds (system-upgrade
  REQ-F-055, SPIKES S-2). First run (helper `0d209f7`): the keyring step had 33 packages, because `keyringStep()`
  (`src/transaction/src/upgrade_resolver.cpp`) followed every dependency that a plan package satisfies even when the
  installed package already satisfied it (`archlinux-keyring` → `pacman` → `curl`, `openssl` 4.1.0, `systemd`, …),
  unlike DESIGN 5.5. After `Promoting`, `alpm_trans_prepare` of that step failed with "could not satisfy
  dependencies" (openssl 4.1.0 breaks `libssl.so=3-64` of sudo, openssh, freerdp, …), and `Execute` answered
  `UpgradePartiallyApplied` (`keyring`) with nothing committed; the journal held no libalpm text (REQ-F-052).
  The fix used for the second run skipped dependencies already satisfied by staying installed packages and logged the broken dependencies when
  libalpm could not prepare the step. Second run (helper `0d209f7+dirty.8ff94f8775b3b1d8`, VM reverted to the
  same state, empty package cache): the keyring step was `archlinux-keyring` alone; `Execute` returned `Succeeded`
  after 4.5 minutes with `KeyringStep` 1/2 then `MainStep` 2/2; `pacman.log` shows two `[HOLONIGHT] Running
  'upgrade'` tags, the first commit upgrading only `archlinux-keyring` (20260902-1 → 20260909-1), and 388 upgrades in
  all; `pacman -Qu` was then empty.
- [x] (passed 2026-11-27) A cancel during a throttled fetch. The result is `Cancelled`, `/var/lib/pacman/db.lck` is
  absent, and the scratch root under `/var/lib/holonight-package-helper` is gone (REQ-F-049). Packages came through a
  local pass-through mirror at 100 kB/s; `Cancel` 30 s into the `linux` download returned `Cancelled`, the helper
  process ended, the state directory was empty and the live sync databases were unchanged (checksums).
- [x] (passed 2026-11-27) A `pacman -Sy` run in a terminal between the preview and the confirmation. The result is
  `SyncDatabaseChanged`, and a new preparation succeeds (REQ-F-051). `Execute` answered `Failed`/`SyncDatabaseChanged`
  after the fetch, and the next `PrepareUpgrade` returned a plan.
- [x] (passed 2026-11-27, after a fix the same day) An install refused with `PartialUpgradeRequired`, then "Update
  system…", then the upgrade, then the same install, which succeeds (REQ-F-089). With synced live databases, installing
  `mbuffer` (needs `libcrypto.so=4-64`) first answered `PackageNotFound` naming `libcrypto.so` and `libssl.so`: the
  openssl 4 upgrade breaks installed packages, so libalpm's prepare fails, and `mapPrepareFailure` turned every
  unsatisfied dependency of an install into `PackageNotFound` (helper REQ-F-025). The fix classified the broken
  dependency as `PartialUpgradeRequired` and named the installed package that would be upgraded. With helper
  `0d209f7+dirty.3ea61769e3355713`, the GUI (Plasma session, real polkit agent, no polkit rule) showed the refusal
  for `mbuffer`, named `openssl`, and offered "Update system…". The keyring step and main step both succeeded,
  followed by a successful second install of `mbuffer`.
- [x] (passed 2026-11-27) Under the installed, hardened unit with `DownloadUser = alpm`, a `PrepareUpgrade` and an
  `Execute` succeed; the scratch root and the state directory are mode 0711 and owned by root (REQ-F-008, REQ-C-008,
  SPIKES S-1 f). During check 1's second run, with an empty package cache, a child of the root helper ran as `alpm`
  while the packages downloaded, the state directory and the scratch root were `drwx--x--x root:root` in all 129
  samples, and the scratch root was gone afterwards.
- [x] (passed 2026-12-01) Key-import refusal under the installed, hardened unit (REQ-F-029). Helper
  `0.1.0 (37d60d7)` built in the VM from the commit and installed, VM reverted to `upgrade-gates-ready-2026-11-27`.
  A fixture repository `[hn-keytest]` (`Server = file:///srv/hn-keytest`, unsigned database, global
  `SigLevel = Required DatabaseOptional`) was the only enabled repository; `hn-keytest 1.0-1` was installed and
  `2.0-1` was signed by a newly generated ed25519 key absent from `/etc/pacman.d/gnupg`. `PrepareUpgrade` returned a
  plan with one upgrade and no keyring step; `Execute` reported `Downloading 1/1`, then `Verifying`, and answered
  `Failed`/`KeyImportRequired` naming `hn-keytest`. The journal, from `holonight-package-helper.service` as UID 0, shows
  `libalpm question answered by policy: import-key` (twice) and `required key missing from keyring`. SHA-256
  manifests of the GPG directory and of `/var/lib/pacman/local`, `/var/lib/pacman/sync` and the installed files were
  identical before and after; `hn-keytest 1.0-1` stayed installed, `db.lck` was absent, the state directory was
  empty (`0711 root:root`) and only `CacheDir` held the downloaded package and its signature.

## Manual verification of the update advisor (disposable Arch VM)

The release gate of `docs/sdd/deterministic-advisor/` (REQ-C-011), recorded here with its date and result.

- [x] (passed 2026-12-01) A real system upgrade whose plan holds the running kernel's package, a package with an active
  unit and a modified backup file shows the advisor's findings before and after. VM `hn-transactions-sdd` reverted to
  `upgrade-gates-ready-2026-11-27` (running kernel `7.2.11-arch1-1`), helper and GUI
  `0.1.0 (432bd92+dirty.b02f660a4457f95e)` built in the VM with the release configuration and installed, Plasma
  session with a real polkit agent. No upgraded package changes a backup file between the snapshot and the mirror, so
  a signed fixture repository `[hn-gate]` (`Server = file:///srv/hn-gate`, key locally signed in the pacman keyring)
  offered `hn-gate-conf 2.0-1`, with `1.0-1` installed and `/etc/hn-gate.conf` edited. The upgrade held 391
  packages, among them `linux` 7.2.11 → 7.3.6, `openssh` (`sshd.service` active), `networkmanager`, `pipewire`,
  `dbus`, `linux-firmware` and `hn-gate-conf`.
  - Before: the card read "Analysing…", then "Reboot recommended" with "Expected: the running kernel will be
    replaced" and "+17 more". Details listed K1 (running kernel, package `linux`, installed and new version, module
    directory), B1 (`linux-firmware`), U1 with `sshd.service`, `NetworkManager.service` (system) and
    `pipewire.service` (user), and the coverage note "7 processes not inspected." (non-dumpable processes).
  - After: the result page showed the outcome at once, then "Reboot recommended" with "Detected: the running
    kernel's modules are gone" (P5: `/usr/lib/modules/7.2.11-arch1-1` missing), U1, and the task "Review
    /etc/hn-gate.conf.pacnew …" with "Copy path"; "Last update report" on the Updates page became available. In the
    VM: `/etc/hn-gate.conf.pacnew` held the 2.0 content and the edited file was kept, no unit was failed (so no P3),
    `sshd` and `NetworkManager` stayed active, and the helper's journal line read `Succeeded (1 pacnew, 0 pacsave, 0
    failed hooks or scripts)` with no path.
  - Found on the way and fixed after the run: the post-report listed "7 processes not inspected." twice (the baseline
    scan and the post-scan); baseline notes now read "Before the update: …".
  - Found on the way, not part of the advisor: the first attempt ended in `UpgradePartiallyApplied` (`keyring`, nothing
    installed) because `[hn-gate]` had no live database before the run (fixed 2026-12-03, see `docs/tech-debt.md`). Hook failures are
    covered by the user-namespace fixture tests only (REQ-F-030).

## Manual verification of Arch News matching (disposable Arch VM)

The release gate of `docs/sdd/arch-news-matching/` (REQ-C-011, OQ-N12), recorded here with its date and result.

- [x] (passed 2026-12-03) A real system upgrade shows a fixture Arch News item that names a package of the plan at
  Manual intervention required before the upgrade and at Info after it. VM `hn-transactions-sdd` reverted to
  `upgrade-gates-ready-2026-11-27` (the previous state saved as `post-advisor-gate-2026-12-03`), providers and
  helper, `holonight-packaged` and GUI `0.1.0 (38264240dd1c+dirty.24d58b1c4a450ddd)` built in the VM with the release
  configuration and installed, Plasma session. A user drop-in for `holonight-packaged.service` set
  `HOLONIGHT_PACKAGED_NEWS_URL=file:///home/andrii/upgrade-gates/feed.xml`, a feed with the item "openssh update
  requires manual intervention (gate fixture)" (published 2026-12-02 10:00 UTC, after the `openssh` install date
  2026-11-27) and one unrelated item; fetching stayed enabled, and `arch-news.json` was pre-seeded with the openssh
  item. No request went to `archlinux.org`.
  - Fetch: `CheckNow` on `org.holonight.Packages1.UpdateCheck` logged "Arch News feed overridden for testing" and
    "Arch News fetch: updated"; the cache then held both items once each (merged by guid with the seeded one), new
    `checkedAt`/`fetchedAt` and no `lastError`.
  - Before: the upgrade held 396 packages, `openssh` 10.6p1-2 → 10.6p2-1 among them. The card read "Manual
    intervention required" with "Expected: openssh update requires manual intervention (gate fixture)", the
    manual-intervention explanation, "Published 12/2/26", an "Open article" button and "Packages: openssh", followed
    by "Reboot recommended" (K1). The unrelated item was not shown. Update stayed enabled.
  - After: the upgrade succeeded (keyring step first). The card read "Reboot recommended" (P5: the modules of
    `7.2.11-arch1-1` are gone; U1 `pipewire.service`; replaced files of running processes), and under "Information"
    "Detected: openssh update requires manual intervention (gate fixture)" with the reminder explanation, "Published
    12/2/26", "Open article" and "Packages: openssh": matched against the baseline install date although `openssh`
    was reinstalled at 23:15. `holonight-packaged` restarted after the upgrade and fetched again with the override.
  - Found on the way: the fetch outcome log line ended in a space when there was no failure text (fixed after the
    run in `apps/packaged/ArchNewsService.cpp`). The findings area stays cramped (the 5a follow-up): the Information
    group is reached only by scrolling.

## Manual verification of AUR builds (disposable Arch VM)

The helper's part of the aur-build-workflow VM gate (REQ-C-013), run on 2026-12-08 and 2026-12-09 in the Arch VM
`hn-transactions-sdd` with the installed hardened unit and the KDE polkit agent; the setup, the build steps and the
defects found are in `apps/packages/README.md` ("Manual release gate: AUR builds").

- [x] (passed 2026-12-09) Install: plan (a) installed `scdoc` as a dependency, and the local plan of plan (b) for
  `cbonsai@1.4.2-1` ended `Succeeded` with only that file; `cbonsai` is explicitly installed.
- [x] (passed 2026-12-09) Update: the local plan for `downgrade@12.0.4-1` ended `Succeeded`, and `pacman.log` holds
  `[HOLONIGHT] Running 'install downgrade' (uid 1000)` and `upgraded downgrade (12.0.3-1 -> 12.0.4-1)`.
- [x] (passed 2026-12-09) `-git` rebuild: the local plan for `tty-clock-git@1:2.3.r40.f2f847c-2` ended `Succeeded`
  (`reinstalled` in `pacman.log`). A conflicting `sl-git` was refused with `NeedsDecision` ("libalpm question
  answered by policy: conflicting-package") and changed nothing.
- [x] (passed 2026-12-09) Split package: the local plan held only `ttf-raleway@4.101-1` of the three built files and
  ended `Succeeded`.
- [x] (passed 2026-12-09) Cancel: a cancelled build reached no helper plan, and nothing was installed.
- [x] (passed 2026-12-09) Cleanup: the remove plan for `scdoc` succeeded after the install and after a failed build;
  the explicitly installed `cbonsai` stayed.
- [x] (passed 2026-12-08) `$HOME` canary: the PKGBUILD in the build sandbox could not read a file in the real home;
  the helper is not involved in the build.
- [x] (recorded 2026-12-09) OQ-B4: the final values are those of DESIGN section 5.4, unchanged (see the packages
  README for the values each unit showed).
