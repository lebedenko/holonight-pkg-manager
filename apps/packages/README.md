# holonight-packages

The Qt Quick GUI of HoloNight Packages. It shows the Installed, Updates, Explore and History pages and can **install** one
official-repository package (Explore details panel), **remove** one (Installed details panel), or **update the whole
system** ("Update system…" on the Updates page). It also builds and installs AUR packages one at a time through
`holonight-packaged` (see "How an AUR build runs"), or all AUR updates in one batch (see "How a batch update of AUR
packages runs"). It never changes
packages itself: every change is a request to the privileged `holonight-package-helper` on the system bus
(`apps/helper/README.md` has the helper's client contract). The design and the requirements are in
`docs/sdd/gui-package-transactions/` and, for the system upgrade, `docs/sdd/system-upgrade/` (`SPEC.md`, `DESIGN.md`,
`TASKS.md`).

## How a change runs

1. The user activates Install or Remove. The GUI calls `PreparePlan(action, [name], {})` and shows the helper's preview
   in a confirmation dialog: the packages that will be installed or removed, the hooks that will run and when the
   confirmation expires. Once the helper answers `GetPlanTotals` (protocol 6), two lines are added: "Download: …"
   (or "Nothing to download" for an install whose packages are all cached) and "Disk usage: +…", "Disk usage: −…" or,
   for no change, "Disk usage: …" without a sign. They stay hidden while the answer is pending and when an older
   helper does not answer; Confirm never waits for them.
2. A dependency such as `qt6-multimedia-backend` can have several providers. With helper protocol 6 or later,
   a single install shows one question per choice page. The first candidate is checked by default, as in pacman.
   The Explore catalog supplies each candidate's repository, version and description when available.
   Continue prepares the same install with all confirmed answers in the `providers` option. Only questions
   still needed after that choice appear. The initial request, Continue and Try again each count toward eight
   preparations. You can confirm the eighth preview. Cancel closes the page without a helper call because no plan
   exists yet. AUR build and batch plans and system upgrades still refuse provider questions.
3. A refusal is shown at this step, before any authorization prompt, and has no Confirm button. A
   `PartialUpgradeRequired` refusal (the system must be updated first) offers "Update system…", which starts the system
   upgrade below; the install is not retried. A refusal for a decision the app does not make names it: "A conflicts
   with installed B", "B replaces installed A", "A can be provided by more than one package: …", or "The change needs
   several decisions: …" when there is more than one; each ends "Use pacman for it. Nothing was changed."
4. Confirm calls `Execute(plan_id)`. The helper asks polkit for authorization, re-resolves the plan and runs it.
   If a provider question disappears or its candidate names change, the helper stops before installing anything.
   A change in candidate order alone is harmless. A modal
   progress dialog shows the phase and the current item. Cancel is available until the first `Hooks` phase; after
   that the window cannot be closed until the transaction ends.
5. The dialog ends in a result (done, failed, cancelled, outcome unknown, or helper unavailable) with a fixed message
   per code, and the Installed list and the Explore index are re-read. The selected Explore details update their Installed indicator too.

## How an AUR build runs

The design and the requirements are in `docs/sdd/aur-build-workflow/`. The GUI runs no build tools and no network
code: `BuildsController` drives a `BuildFlow` over the session D-Bus interface `org.holonight.Packages1.Builds` of
`holonight-packaged`, with asynchronous calls only (status 10 s, plan 120 s, review 30 s, start 120 s, cancel 60 s).
Every package change of the flow is a helper plan with its own confirmation dialog and polkit prompt:

1. **Toolchain plan.** `CheckToolchain` names missing `git` and `base-devel` members; the GUI offers one install plan
   for them, with the reason explicit.
2. **Trust notice, plan and review.** The notice text comes from the AUR source descriptor (`ListSources`), never from
   the QML. `Plan` clones the recipe and pins its commit; the review lists the files at that commit (the diff since
   the approved commit for an update or rebuild) and shows all text as plain text. Only `Approve(id, commit)` approves.
3. **Plan (a).** After the approval, the missing official dependencies are installed by one helper plan with several
   names and the option `install_reason = "dependency"`. A helper older than protocol 4 installs them explicitly, and
   the dialog says so.
4. **Build.** `Start` runs `makepkg` in a transient user unit (`systemd-run --user`) with `ProtectHome=tmpfs` and the
   build directory bound in, `PrivateTmp`, `PrivatePIDs`, `NoNewPrivileges`, `MemoryMax` (8 GiB), `CPUQuota` (75 % per
   CPU, at least 100 %), `TasksMax` (4096) and `RuntimeMaxSec`, with the service's own 2-hour timeout. The network is
   allowed. A sandbox that cannot be applied refuses the build; it never runs unsandboxed. The log streams as
   `LogLine` signals; the service keeps the last 5 000 lines (1 MiB), and `Attach` refills the view after a reattach.
   The build goes on when the GUI closes.
5. **Plan (b).** `BeginInstall(selected)` hands the GUI read-only descriptors of the chosen built files, and the GUI
   sends them to the helper's `PrepareLocalPlan`; the helper's confirmation shows the staged versions and the trust
   notice. `EndInstall` reports the outcome; anything but success keeps the built package for 7 days. A helper
   reporting a version below protocol 4 disables installation with "Update the package helper to install built packages".
   Clicking **Install** in the package selection checks the helper again and can start it after it goes idle.
   If the check fails or times out, the selection and artifacts stay available so you can click **Install** again.
6. **Cleanup.** After an install, a failure or a cancel, `GetCleanup` names the build-only dependencies that nothing
   requires; removing them is one helper remove plan with several names. The toolchain and packages that were
   installed explicitly before the build are never offered.

## How a batch update of AUR packages runs

The design and the requirements are in `docs/sdd/aur-bulk-update/`. **Update all AUR packages** on the AUR group of
the Updates page opens the batch dialog (`BatchController` over a `BatchFlow`). The GUI calls only the session D-Bus
interface `org.holonight.Packages1.Batches` of `holonight-packaged`, with asynchronous calls (status 10 s, `Begin`
120 s, `Skip` and `Cancel` 60 s, the rest 30 s). A member's review and log use the `Builds` read methods
(`GetReviewPlan`, `GetReviewFiles`, `GetReviewText`, `Attach`); no member build is approved, started or installed
through `Builds`. One build or one batch runs at a time. The helper plans of a batch are the same kinds as for one
build, each with its own confirmation and polkit prompt, but there is one of each for the whole batch:

1. **Checklist.** One row per installed pkgbase with an AUR update, all checked; a split package lists every package
   it updates. Development packages (`-git` and similar) are not in the list; use **Rebuild** for them. A row whose
   built package waits to be installed or discarded is disabled with "A built package is waiting to be installed or
   discarded". The dialog counts the checked packages and their package files and shows no download size (the AUR
   gives none). **Start** is disabled above 16 package files or 16 packages: "A batch holds at most 16 package files".
2. **Toolchain plan.** Missing `git` and `base-devel` members are offered once for the batch, before any review.
3. **Trust notice and pre-checks.** The notice is shown once. Then every package is checked before the first review;
   a refused package shows its reason, for example "needs bar >= 2, which this batch is updating; update bar first,
   then foo" (a package whose dependency only the batch would bring is dropped, never built after the other).
4. **Review.** One package at a time, "1 of 3": the 4b review of its recipe at the pinned commit (the changes since
   the approved commit first for a package you approved before). **Approve this commit** approves exactly that
   commit; **Drop** leaves the package out; **Back** shows the previous package with its decision, **Next** goes on
   without deciding again. There is no control that skips a review. After an hour without a review action the
   service ends the batch ("review timed out"); the approvals already written stay.
5. **Summary.** The approved, dropped and refused packages with their reasons; **Continue** goes on, **Back** returns
   to the review, **Cancel batch** ends the batch.
6. **Plan (a).** One install plan with every missing official dependency of the approved packages, installed as
   dependencies. Its confirmation names, for each dependency, the packages that need it ("libfoo: needed by one,
   two"). If it is declined or fails, the batch ends ("The build dependencies were not installed").
7. **Builds.** The approved packages build one after another, unattended, each in the 4b sandbox, with the log of the
   one that builds now. A failed build drops only that package. **Skip this package** stops the current build
   ("skipped by the user") and starts the next; **Cancel batch** asks once inside the page, stops the current build
   and leaves the rest unbuilt ("batch cancelled"); the packages built so far go to the install step. **Hide** keeps
   the batch running; the workspace indicator shows it again. If `holonight-packaged` restarts during the batch, the
   batch ends, nothing more is built and the build that ran fails with "Service restarted during the build"; the
   packages built before are kept for 7 days.
8. **Install (plan (b)).** One row per built package with its installed and new version, all checked, and the trust
   notice. **Install…** sends the files of every checked package to the helper's `PrepareLocalPlan` in one plan. If
   the helper rejects the preview because of a conflict or an unmet dependency, it names the packages; the dialog
   says "Conflict or unmet dependency: <names>", and **Uncheck the named packages** clears them so the rest can be
   installed in a new plan. A helper below protocol 5 disables **Install…** with "Update the package helper to install
   batches". **Discard** ends the batch and deletes the built packages.
9. **Result and cleanup.** The result lists the installed packages and the others with their reasons. Then one remove
   plan offers the build-only dependencies of the batch that nothing requires; **Keep them** removes nothing.

Other refusals and end reasons of a batch: "a batch update is running", "“name” is not an installed AUR package
with an update", "None of the installed packages of “name” is built by its recipe any more", "dropped by the user",
"The toolchain was not installed", "No package was approved", "No package can be updated", "No package was built" and
"Every package needs a decision first". `holonight-packaged` sends no desktop notification at the end of the builds;
the dialog and the indicator show it.

## How a system upgrade runs

1. The Updates page asks the helper's `ProtocolVersion` without starting it. "Update system…" is enabled whatever the
   list shows (the list comes from the databases on disk, which may be stale), except for a version 1 helper, which
   disables it with "The package helper is too old for system updates", and while a transaction runs.
2. A click asks the version again (now starting the helper if needed), then calls `PrepareUpgrade({})`. The dialog shows
   "Syncing repository i of n" and offers Cancel (`Cancel("")`). "System is up to date" ends it when nothing changes.
3. The preview lists upgrades, replacements, new packages and held-back packages in sections, the keyring notice, the
   download size, the installed-size change and the expiry. Confirm calls `Execute(plan_id)` (polkit
   `org.holonight.packages.upgrade`).
4. The progress dialog shows "Step i of n" for an upgrade with a keyring step. Cancel is available until the databases
   are replaced (`Promoting`); from then on the window cannot be closed until the result.
5. Every outcome, refusals and "up to date" included, re-reads the Installed, Updates and Explore lists and calls
   `CheckNow()` of `holonight-packaged`, so the session update count follows at once.

The transaction dialog receives keyboard focus when opened. Escape dismisses confirmation and result pages;
it is disabled while a transaction executes.

Where the code lives:

| Part | Location |
|------|----------|
| Port (`TransactionService`) and plain value types | `src/domain/include/holonight_packages_domain/transaction_service.h` |
| State machine (`TransactionFlow`) and `PackageListRefresh` port | `src/application/` |
| D-Bus adapter and wire decoding | `apps/packages/app/DBusTransactionService.*`, `HelperWire.*` |
| View-model, row models, message table | `apps/packages/app/TransactionController.*`, `TransactionRowModel.*`, `TransactionMessages.*` |
| Window close guard | `apps/packages/app/WindowCloseGuard.*` |
| Dialogs | `qml/transactions/` |

## The update advisor

Every confirmation and every result shows an advisor card (`docs/sdd/deterministic-advisor/`). It is deterministic: a
fixed set of rules reads the planned changes and the running system, unprivileged and read-only, and says what the
change needs afterwards. The levels, from low to high, are: restart an application, restart affected services, log out
and back in, reboot recommended, reboot strongly recommended, and manual intervention required.

- **Before** (`Expected: …`). The card appears at the top of the confirmation while the analysis runs ("Analysing…")
  and stays hidden when there is nothing to say. It looks at the running kernel and whether its package changes, the
  loaded out-of-tree kernel modules and the packages pinned to them, microcode and firmware, the message bus, the
  user's running applications that map files of a changed package, and the active services the changed packages ship.
  Confirm never waits for it, and no finding ever disables Confirm.
- **After** (`Detected: …`). The result page shows the card below the outcome whenever the change began, also when it
  failed. It adds what the helper saw while the change ran: `.pacnew` and `.pacsave` files (with a "Copy path" action),
  hooks and install scripts that reported an error (a failed initramfs or boot loader hook says "do not reboot until
  fixed"), units that failed after the change, processes still using replaced files, and a running kernel whose
  modules are gone.
- **Details** expands a scrollable list of findings and evidence, tasks, and coverage notes. A note names what the
  advisor could not inspect, such as a process memory map or a systemd manager. With partial coverage and no
  recommended action, the headline reads "No action detected".
- **Last update report** on the Updates page reopens the most recent result's card until the application ends. The
  popup takes keyboard focus and keeps Close visible while the details scroll. In a narrow window the action moves
  to the right of a second toolbar row.

**Arch News** (`docs/sdd/arch-news-matching/`). Both cards also match the Arch News items that `holonight-packaged`
caches (see the root README, "Arch News") against the changed packages, by title only. Before the change, a news title
saying "manual intervention" is a *Manual intervention required* finding; any other match, and every match after the
change, is information. A news finding shows its publication date and an **Open article** button that opens the
`https` link in the desktop browser; the GUI itself sends no request. Coverage notes say when the cache is missing,
stale, failed to refresh, or disabled: silence is not "no news".

The result and **Last update report** show confirmed system and user services with copyable restart
commands. Run user service commands from the affected user's session. Confirmed desktop applications
show **Close and reopen**, and unverified processes appear with their PID and replaced file in
**Detection details**. Newly failed units prompt you to review their status. Successful system upgrades
show the actual changed-package count and a **Show changed packages** disclosure.
See [Actionable post-update reports](../../docs/sdd/post-update-actions/DESIGN.md).

The card offers no reboot, log-out, restart or merge action. The rules, their evidence and the three fixed name lists
are described in `docs/sdd/deterministic-advisor/DESIGN.md` section 8.

| Part | Location |
|------|----------|
| Rules, report model (pure C++) | `src/advisor/` |
| Fact collectors (`/proc`, `/sys`, modules, DKMS, systemd port) | `src/platform/` |
| Use case (`AdvisorService`) and input conversion | `src/application/` |
| Local package facts (read-only libalpm) | `src/backends/src/alpm_local_package_facts_source.cpp` |
| Helper's execution facts (`ExecutionFacts` signal) | `src/transaction/src/execution_facts_*`, `apps/helper/` |
| View-model and systemd D-Bus adapter | `apps/packages/app/Advisor*`, `DBusSystemdPort.*` |
| Card and dialog | `qml/advisor/` |
| Arch News rule and tokenizer (pure C++) | `src/advisor/src/arch_news_rule.cpp`, `news_tokenizer.cpp` |
| Arch News fetch, parser and cache (service side) | `src/backends/src/arch_news_*`, `src/persistence/src/json_news_cache_store.cpp`, `apps/packaged/ArchNewsService.*` |

## The History page

History is the last page entry of the sidebar. It lists the transactions recorded in the pacman log (`LogFile` in
`/etc/pacman.conf`, by default `/var/log/pacman.log`), newest first and grouped by local day. The design and the
requirements are in `docs/sdd/transaction-history/`. History follows nested `Include` directives in pacman order
and takes the first `LogFile` and `DBPath` definitions in `[options]`.

- **Read-only.** The page only reads the log (opened `O_RDONLY`) and `pacman.conf`; it writes no file, setting or cache,
  has no action that changes a package, and never calls the helper.
- **When it reads.** Nothing is read at startup. The first open runs one full parse on a worker thread and shows a
  loading state; later refreshes (the refresh button, or after any install, remove or upgrade from this app) read only
  the appended bytes and keep the rows and the selection. A shrunk or replaced log (rotation) is parsed again in full
  and selects the newest transaction that matches the current search.
- **Rows.** Time, origin, a summary such as `12 upgraded · 1 installed · 2 removed`, and the status: `Completed`,
  `In progress` (the transaction is still open and pacman's lock is held) or `Interrupted`. Origin is `Packages` for
  runs of this app by the current user (`Packages · <user>` for another user's), `pacman` for runs of pacman itself,
  and `unknown` when the log names neither (`apps/helper/README.md` describes the `[HOLONIGHT]` tag).
- **Filter.** The search field keeps the transactions that touched a package whose name contains the text, ignoring
  case.
- **Details.** Each package with `old → new` versions, the hooks that ran before and after the transaction, the
  warnings and errors, and for pacman runs the command line. Scriptlet output is never shown. On short windows,
  scroll the page below the toolbar to reach the detail panel.
- **Empty state.** A missing or unreadable log, `pacman.conf`, or included configuration file is shown inline with its reason, never as a dialog.

| Part | Code |
|---|---|
| Log reader (Qt-free, libalpm-free) | `src/backends/src/pacman_log_*`, `holonight_packages_backends/pacman_log_history_source.h` |
| Port and labels | `holonight_packages_domain/history_source.h`, `holonight_packages_application/history_presentation.h` |
| View-models | `apps/packages/app/HistoryModel.*`, `HistoryFilterModel.*` |
| Page | `qml/history/` |

`task bench:history` measures the parse budgets in a Release build; `HOLONIGHT_HISTORY_BENCH_LOG=<log>` adds a
measurement of a real log to it.

## Running it with the helper

Install the helper and its polkit policy and bus configuration (`apps/helper/README.md`), make sure a polkit agent is
running in the session, then start `holonight-packages`. Without the helper (or without a system bus) Install and
Remove show "The package helper is not available" and change nothing.

## Manual verification: package transactions

These steps need a real polkit agent, a real system bus and real root, so they run on a disposable Arch VM (not in CI).
The change counts as done only when all seven items have passed. Record each result with the date; a failed item is
fixed and re-run, and the failure and the fix are recorded in the same line (REQ-C-005).

1. Install a small official package from the Explore page. The polkit prompt appears, the progress dialog shows the
   phases, and the Installed list shows the package after the result. — passed 2026-11-11; result: initially failed
   (Installed list refreshed but Explore details stayed stale); fixed by binding the detail Installed indicator to
   refreshed package state; tester confirmed authorization, progress and the successful rerun; date: 2026-11-11
2. Remove a package from the Installed page. The polkit prompt appears, the Confirm button shows the package count, and
   the list no longer shows the package after the result. — passed 2026-11-11; result: tester confirmed
   confirmation count, authorization and refreshed list; date: 2026-11-11
3. Cancel during a slow download on a throttled mirror. The result is "Cancelled", `/var/lib/pacman/db.lck` is absent
   and the Installed list is unchanged. — passed 2026-11-11; result: tester cancelled the throttled `figlet`
   download; installed-package manifest matched the baseline and no database lock remained; date: 2026-11-11
4. Install a package that needs a newer version of an installed package. The refusal is `PartialUpgradeRequired`, the
   dialog offers only Close and nothing changes. — passed 2026-11-11; result: `spdlog` with installed
   `fmt` 11.2.0-1 was refused before authorization; only Close was offered; package manifest unchanged and no
   database lock remained; date: 2026-11-11
5. Deny the polkit prompt. The dialog returns to the preview with the note, and Confirm again succeeds with the same
   plan within five minutes. — passed 2026-11-11; result: tester denied authorization for `sl`, observed
   the note on the same preview and then authenticated successfully; only `sl` was added and no lock remained;
   date: 2026-11-11
6. Try to close the window after the first `Hooks` phase. The window stays open with the close-unavailable message,
   and the transaction finishes before the window closes. — passed 2026-11-11; result: tester attempted
   window close during the 30-second `cowsay` PreTransaction hook, observed the close-unavailable notice and
   uninterrupted completion; only `cowsay` was added and no lock remained; date: 2026-11-11
7. Start the GUI with the helper package removed or not activatable. Install and Remove show the helper-unavailable
   message with Close only, and no polkit prompt appears. — passed 2026-11-11; result: tester verified
   Install for `figlet` and Remove for `sl` while the helper unit was runtime-masked; neither prompted for
   authorization; package manifest unchanged and no lock remained; date: 2026-11-11

## Verification status (2026-11-11)

Final `task check` and `task check:integration` passed with the published AppStreamQt-capable image
pinned in `scripts/ci/image.txt` and unchanged pinned providers. Both runs report 918 CTest cases, zero
failures and five namespace-dependent skips, including both runtime styles. Quality gates and Release
installation/runtime checks passed. The initial image lacked AppStreamQt; publishing and pinning the
verified replacement resolved that failure. T-026 is complete.

The helper and transaction trees are unchanged from `main`; the helper interface XML SHA-256 matches `main`.

The disposable `hn-transactions-sdd` has independent storage, UUID, MAC address and UEFI state; the original
`hn-plasma` remains powered off and unchanged. Initial boot and console issues were resolved by resetting guest
identity and UEFI state, using software virtio graphics and replacing the failing custom greeter with SDDM.
Arch, a non-root Plasma administrator session, system D-Bus and the graphical polkit agent were verified.
The Release build with pinned providers is installed; desktop-entry launch and real helper activation passed.
Quiesced checkpoints were taken before scenarios and after the Explore detail fix.

All seven human checks and Escape dismissal/protection passed on 2026-11-11. The normal mirror and helper
activation were restored, and the test delay hook was retired. Detailed evidence stays under ignored `build/`
and in the disposable guest. T-027 is complete and the SDD is finalized.

## Manual release gate: AUR (2026-12-05)

The external-sources-aur gate (REQ-C-011, DESIGN 11.5) ran against the live `aur.archlinux.org` on 2026-12-05. The
build was the uncommitted change on `548f9a5`, with build identity `548f9a5…+dirty.d87da7a2794282b8`. The dev build
was staged with `DESTDIR` under `build/`; nothing was deployed. The run used an isolated `HOME` and XDG directories,
a private session bus and the real `/var/lib/pacman`. `packages.toml` had no `[aur]` table, so AUR support was on by
default; Arch News was off because it is not part of this gate.

1. **Lookup.** One `CheckNow` made one AUR info request for the 13 foreign packages. `ExternalUpdates` was
   `{"aur": 2}`, and `Count` (14, the repository updates) did not include the AUR updates.
2. **Comparison with `yay -Qua`.** Both reported `chatgpt-desktop 26.1111.21308-1 -> 26.1201.41126-1` and
   `google-chrome 157.0.8103.50-1 -> 158.0.8127.107-1`. The only difference: `yay -Qua` also lists `md-viewer-git
   0.3.2.r13.g5d857b4-1 -> 0.3.22-2`, which is classified `development` and not compared (REQ-F-015). The three
   `*-debug` packages and `qmarkdown` are not in the AUR and are classified `notFound`. No split-package difference
   was seen.
3. **Live search.** `Sources.Search("aur", "yay")` returned 58 records, and `Search("aur", "holonight")` returned 0.
4. **Disable.** Writing `[aur] enabled = false` produced exactly one `SourcesChanged` signal. `ListSources` then
   reported `aur` unavailable with "AUR is disabled", `ExternalUpdates` was empty, and a search was refused with
   "AUR is disabled".
5. **No request while disabled.** The next `CheckNow` logged "AUR lookup: AUR is disabled" and left
   `aur-status.json` unchanged. A second run, disabled from the start, showed that during a check the service
   connects only to the pacman mirror (`fastly.mirror.pkgbuild.com`), never to the AUR address.

6. **GUI check.** On 2026-12-05 the tester ran the dev GUI (`task run`) against the dev service
   (`task run:packaged`, with the installed service stopped). Explore, the Installed page and the Updates page
   showed what was expected. The only difference found was the one in item 2: the Updates page shows 2 AUR updates
   and `yay -Qua` shows 3, because `md-viewer-git` is a development package and is not compared (REQ-F-015,
   SPEC R-A7). Passed.

## Manual release gate: AUR builds (2026-12-08)

The aur-build-workflow VM gate (REQ-C-013, DESIGN 10.5) ran on 2026-12-08 and 2026-12-09 in the Arch VM
`hn-transactions-sdd` (state saved first as snapshot `post-news-gate-2026-12-08`; system upgraded to the mirrors of
2026-12-03, systemd 262, 4 vCPUs). `holonight-packaged`, the GUI and the helper were built in the VM with the release
configuration from `81ab989` (a `git archive`, so the build identity reads `0.1.0 (unknown)`) against the umbrella
pins of `holonight-config`, `holonight-images` and `holonight-qt`, and installed with `cmake --install`: installed
hardened helper unit, installed user service, Plasma session with the KDE polkit agent, live `aur.archlinux.org`.
The gate found four defects; each was fixed with a regression test, rebuilt and reinstalled in the VM, and the
affected step was run again (uncommitted on `81ab989`, see "Found and fixed" below). Evidence is under the ignored
`build/aur-gate-vm/`.

1. **Install (passed 2026-12-09).** `cbonsai` 1.4.2-1: review of commit `6a643ec`, approval, plan (a) installed the
   make dependency `scdoc` with reason "Installed as a dependency", the build ran in
   `holonight-build-7ddb98259f806680305d4f8b39a3f370.service`, the outputs list showed `cbonsai-debug` not
   preselected, and plan (b) installed only `cbonsai` (explicitly). Earlier attempts failed on defects 1 and 2.
2. **Update (passed 2026-12-09).** `downgrade` 12.0.3-1 (built from the AUR history and installed by the tester)
   showed as an AUR update to 12.0.4-1; **Update** built it and plan (b) upgraded it (`upgraded downgrade (12.0.3-1
   -> 12.0.4-1)` in `pacman.log`), still explicitly installed.
3. **`-git` rebuild (passed 2026-12-09).** `tty-clock-git` was installed, then **Rebuild** in the Installed details
   (after the next update check classified it `development`) built kind `rebuild` with the approved commit
   `1a1a6c1` as baseline; plan (b) reinstalled `1:2.3.r40.f2f847c-2`. Upstream had no new commit, so the version was
   unchanged; a changed `pkgver` is covered by `BuildEngineBuildTest.AGitPackageWithANewPkgverIsAccepted` only. A
   first choice, `sl-git`, built but was refused by the helper with `NeedsDecision` because it conflicts with the
   installed `sl`; nothing changed, and the waiting package was discarded.
4. **Split package (passed 2026-12-09).** `raleway-font` built `otf-raleway`, `ttf-raleway` and
   `ttf-raleway-variable`; with only `ttf-raleway` selected, plan (b) installed `ttf-raleway` 4.101-1 alone.
5. **Cancel (passed 2026-12-09, after fixing defect 3).** **Cancel build** on `peaclock` during the CMake configure
   stopped the unit (SIGTERM, exit 143), the build ended `cancelled`, nothing was installed and no unit or build
   process remained. The first run left its work directory behind (defect 3); the second run, on the fixed service,
   removed it.
6. **Cleanup (passed 2026-12-09).** After the `cbonsai` install the dialog offered `scdoc`; **Remove…** removed it
   (`removed scdoc` in `pacman.log`) and `cbonsai` stayed installed. The cleanup offer after a failed build (service
   restart) also listed `scdoc` and removed it.
7. **`$HOME` canary (passed 2026-12-08).** A PKGBUILD whose `prepare()` runs `cat /home/andrii/hn-canary-secret`,
   started with the service's exact `systemd-run` command and properties, failed with `No such file or directory`
   (makepkg exit 4); the same PKGBUILD outside the sandbox read the file. The sandbox probe of every build passed;
   after defect 4 was fixed its canary-directory write check also took effect, and it still passed.
8. **OQ-B4 values (recorded 2026-12-09).** Every build unit showed `ProtectHome=tmpfs`, `ProtectSystem=strict`,
   `BindPaths` and `ReadWritePaths` of the box only, `PrivateTmp=yes`, `PrivateDevices=yes`, `PrivatePIDs=yes`,
   `NoNewPrivileges=yes`, `MemoryMax=8589934592`, `CPUQuotaPerSecUSec=3s` (300 % on 4 CPUs), `TasksMax=4096`,
   `RuntimeMaxUSec=2h 1min`, `TimeoutStopUSec=30s` and `Nice=10`. No build came near a limit, so the provisional
   values stay as designed.

Found and fixed (regression tests in brackets):

1. Every real build crashed `holonight-packaged` (SIGSEGV) at its first output: the merged-channel unit process was
   read on its absent error channel, which leaves `QIODevice` without a read buffer
   (`QtProcessRunnerTest.StartWithMergedChannelsForwardsBothStreams`). The GUI then showed "The build service is
   not available." with only **Cancel build**, and the build later ended `service_restarted`.
2. A debug output of an `arch = any` recipe is built as `any`, but only the host architecture was accepted, so
   `cbonsai` failed with "The built package does not match the reviewed recipe"
   (`BuildEngineBuildTest.TheDebugPackageIsAllowedAndNotPreselected`).
3. makepkg leaves its `pkg` directory at mode 0111 when it is stopped, so the work directory of a cancelled build was
   never removed (`BuildEngineLifecycleTest.CancelStopsTheUnitOnceAndRemovesTheWorkDirectory`).
4. systemd expanded `${CANARY%/*}` in the probe script to an empty string, so the canary-directory write check could
   not fail; the units now run with `--expand-environment=no` (`SandboxCommandTest.SystemdDoesNotExpandTheCommandLine`).

Open GUI findings, not fixed: the "Build log: <pkgbase>" chip stays after its dialog is closed and after the build is
installed, and on the Updates page it covers the **Update** button of the AUR updates group; the group text reads
"Not part of Update system…." with a doubled period; the dependency-install result dialog shows the advisor card "No
action detected"; after an AUR install the AUR status is not refreshed, so **Rebuild** and **Update** for that
package appear only after the next update check; a conflict with an installed package is found only by the helper
after the build.
