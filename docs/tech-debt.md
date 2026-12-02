# Tech debt backlog

Seed items for future `/sdd` sessions. Each entry captures a known problem and the evidence behind it, not a
design — architecture and task breakdown belong to the SDD run that picks the item up (typically landing in
`docs/sdd/<slug>/`).

## Linear repository lookup per installed package in AlpmPackageSource

**Status:** Open, low priority. Revisit only if profiling shows it.

**Problem:** `toPackage()` in `src/backends/src/alpm_package_source.cpp` scans every registered sync database for
each installed package to find its repository, which costs O(n·m) (n = installed packages, m = registered repos).
With m≈3 this was negligible in the measurements taken for the former sync-database re-parse item (1595 installed
packages, 110-400 ms per enumeration, almost all of it sync-database parsing). That re-parse was fixed by
`AlpmConnectionCache` in `src/persistence/` (`docs/sdd/alpm-sync-db-cache`, commit `4e5055d`, 2026-09-05), so this
scan is the one remaining per-enumeration cost from that review.

**Suggested scope:** profile an enumeration with the cache warm first. Fix this only if the scan shows up there,
for example with a name-to-repository map that is built once per cached connection.

## Review: download sandbox for the system upgrade (libalpm, bubblewrap or systemd-run)

**Status:** Closed 2026-12-01. Decision: keep libalpm's `DownloadUser` sandbox (system-upgrade DESIGN D-9); no
bubblewrap or systemd-run worker.

**Evidence:** the system-upgrade VM gates (`apps/helper/README.md`, 2026-11-27 and 2026-12-01). Under the installed,
hardened unit, the sync and fetch ran in a child process as `alpm` with the `0711` scratch root; a cancel during a
throttled fetch returned `Cancelled` and left no `db.lck`, no scratch root and unchanged live sync databases; a
package signed by an unknown key was refused with `KeyImportRequired` and the keyring stayed unchanged.

**Why:** the remaining cost, that a cancel, the sync timeout or the scratch size cap end the helper process (DESIGN
D-4), is handled cleanly and is invisible to the user because the helper is D-Bus activated. A worker would add
`bubblewrap` as a hard dependency or systemd1 unit management, a worker protocol, an untested read-only `GPGDir`
setup and a sandbox that the CI container cannot exercise.

**Reopen if:** ending the helper on cancel becomes visible to users (for example, another client loses a
transaction), libalpm drops or weakens the `DownloadUser` sandbox, or downloads start handling untrusted input
beyond signed packages and databases (for example AUR sources).

## System upgrade fails its keyring step when a repository has no live database yet

**Status:** Open, found 2026-12-01 during the deterministic-advisor VM gate (`apps/helper/README.md`).

**Problem:** `UpgradeDriver` opens the live libalpm handle before it promotes the scratch databases. A repository
that is configured in `pacman.conf` but has never been synced (no `/var/lib/pacman/sync/<repo>.db`) is registered on
that handle without a database; promotion then writes the file, but the handle does not see it, and
`alpm_trans_prepare` of the keyring step fails with "could not find database". The result is the safe
`UpgradePartiallyApplied` (`keyring`, nothing installed, databases promoted), and pressing "Update system…" again
succeeds. Reproduce: add a new `[repo]` with a `file://` server and run "Update system…" without a prior `pacman -Sy`.
Journal: `the keyring step could not be prepared: could not find database`.

**Suggested scope:** open (or re-register the sync databases of) the live handle after promotion, or refuse the
preparation early with a clear code when a configured repository has no live database. Add a fixture-world test with
a repository whose live database is absent.
