# Spikes — deterministic-advisor

Each section records the question, the method, the observed result and the consequence for SPEC.md and DESIGN.md.
Environment unless stated otherwise: pacman 7.1.0.r9 (libalpm 16), Arch Linux developer host, run inside the user
namespace of `tests/transaction/userns_main.cpp` against a `FixtureRoot` world under the temp dir.

## S-1 — where libalpm reports hook and scriptlet failures, `.pacnew` and `.pacsave` (T-001) — DONE 2026-12-01

Question (DESIGN 11.1, risk R-1): does libalpm log the error of a failing hook between `HOOK_RUN_START` and
`HOOK_RUN_DONE` of that hook, and the error of a failing scriptlet between `PACKAGE_OPERATION_START` and
`PACKAGE_OPERATION_DONE` of that package? What do the `.pacnew` and `.pacsave` events carry?

Method: a throwaway test in `test_holonight_transaction_userns` (not kept: layering rule C-005 keeps raw libalpm
transaction calls out of the tests; `tests/transaction/userns_facts_test.cpp` is the regression through the engine). It
opens libalpm directly on the fixture root with a recording event callback
and a log callback (errors and warnings), runs one transaction per case and prints the ordered stream. The static
marker tool is the hook command (`/usr/bin/marker`) and the scriptlet shell. `PackageSpec` gained an `install` field
that writes `.INSTALL` into the package file and `install` into the local database entry.

Observed streams (events after `TRANSACTION_START` and log lines; the numbered checking events before it omitted):

```text
post hooks, removal of app       pre hook with AbortOnFail          post_install fails (install)
TRANSACTION_START                HOOK_START                         TRANSACTION_START
PACKAGE_OPERATION_START app      HOOK_RUN_START name=10-pre.hook    PACKAGE_OPERATION_START scripted
PACKAGE_OPERATION_DONE app       log ERROR: command failed ...      log ERROR: command failed ...
TRANSACTION_DONE                 HOOK_RUN_DONE name=10-pre.hook     PACKAGE_OPERATION_DONE scripted
HOOK_START                       HOOK_DONE                          TRANSACTION_DONE
HOOK_RUN_START name=20-fails.hook   (commit returns non-zero, no package operation)
log ERROR: command failed ...
HOOK_RUN_DONE name=20-fails.hook
HOOK_RUN_START name=30-passes.hook
HOOK_RUN_DONE name=30-passes.hook
HOOK_DONE

upgrade with a modified backup file                       removal with a modified backup file
PACKAGE_OPERATION_START conf                              PACKAGE_OPERATION_START saved
PACNEW_CREATED file=<root>/etc/conf.conf from_noupgrade=0 PACSAVE_CREATED file=<root>/etc/saved.conf
PACKAGE_OPERATION_DONE conf                               PACKAGE_OPERATION_DONE saved
```

Results:

1. Hooks: the failing hook's single `ALPM_LOG_ERROR` lies strictly inside its own `HOOK_RUN_START`/`HOOK_RUN_DONE`
   bracket, for a post-transaction hook and for an `AbortOnFail` pre-transaction hook. The passing hook's bracket
   holds no error. `HOOK_RUN_DONE` carries no status. Pass.
2. Scriptlets: a failing `pre_install`, `post_install` and `post_remove` each log one `ALPM_LOG_ERROR` strictly inside
   the package operation bracket of their package. A failing `pre_install` does not stop the package: the operation
   completes and the commit returns 0. Pass (the scriptlet bracket is the package operation, as DESIGN 11.1 assumed).
3. Hook name: `hook_run.name` is the file name with the `.hook` suffix (`20-fails.hook`); `hook_run.desc` is the
   `Description` line. The event does not carry the directory, so the helper resolves the path against its hook
   directories (DESIGN 6, T-005).
4. `.pacnew` and `.pacsave`: the `file` string is the absolute path **under the install root and without the
   suffix** (`<root>/etc/conf.conf`). The helper appends `.pacnew` or `.pacsave`; with the production root `/` the
   result is the system path. Each event lies inside the package operation bracket, so it can also be attributed to
   its package. A clean transaction logs no error at all.
5. Scriptlet shell: Arch's libalpm runs scriptlets with `/usr/bin/bash` (build option `scriptlet-shell`), not
   `/bin/sh`. With no shell in the root, libalpm reports `SCRIPTLET_INFO call to execv failed` followed by the same
   error inside the bracket, so a missing shell is also recorded as a failed scriptlet.

Consequences:

- REQ-F-030 holds as specified: bracketing by the log level only, no message text. None of the fallbacks (a), (b) or
  (c) of DESIGN 11.1 is needed.
- REQ-F-029: the helper appends the suffix to the event's `file` string and strips nothing for the production root;
  fixture tests compare against `<root>/<path>.pacnew`.
- Fixture tests for scriptlets (T-007) install the marker tool as `/usr/bin/bash`.

## S-2 — cost of the local database reads, the pin scan and the maps scan (T-002) — DONE 2026-12-01

Question (DESIGN 11.2, risk R-4): do the reads the pre-report needs fit REQ-NF-001's 1000 ms? Targets: file lists of
300 packages ≤ 300 ms, a pin scan over all installed packages ≤ 100 ms, a maps scan of the user's processes ≤ 250 ms.

Method: a throwaway program (not kept), `-O2`, linked against libalpm, read-only on the developer host (16 threads,
1039 installed packages, a desktop session): `alpm_initialize("/", "/var/lib/pacman")` and the local package cache;
`alpm_pkg_get_files` for 300 packages, copying every name into a `std::string`; one `alpm_pkg_get_depends` pass over
every installed package counting `ALPM_DEP_MOD_EQ`; a scan of `/proc/*/status` for the real uid, then every `maps`
file of the user's processes, interning the paths into an `unordered_map` over a `deque`. Three runs; the first
includes a cold page cache for libalpm's `files` entries.

| Step | Run 1 | Runs 2–3 | Size |
|---|---|---|---|
| handle and local package cache | 2.2 ms | 1.1 ms | 1039 packages |
| file lists of 300 packages | 19.0 ms | 13.9 ms | 144 985 paths |
| pin scan (`=` dependencies) | 6.2 ms | 5.5–5.7 ms | 865 exact pins |
| maps scan with interning | 13.8 ms | 13.2–13.7 ms | 88 processes, 17 570 map lines, 816 distinct paths, 5 unreadable |

Results: every step is one to two orders of magnitude under its target; the sum is about 40 ms. Five of the user's
own processes had an unreadable `maps` (non-dumpable processes), so REQ-F-037's "not inspected" note will be common
and is expected wording, not an error.

Consequences: no fallback of DESIGN 11.2 is needed. The pre-report budget is dominated by the systemd calls, which S-2
did not measure; REQ-NF-001's bench (T-042) measures the whole path. Interning reduces 17 570 lines to 816 paths, so
the ChangeIndex lookup per report is about a thousand hash lookups (D-20).

## Benchmark and live check (T-042) — 2026-12-01

`task bench:advisor` (Release, `build/bench`) on the developer host, three runs:

| Measure | Result | Budget |
|---|---|---|
| Pre-report of a 300-package upgrade, real collectors and systemd (REQ-NF-001), median of 5 | 75–78 ms | ≤ 1000 ms |
| Baseline capture (REQ-NF-002), median of 5 | 53–55 ms | ≤ 200 ms |
| Largest event delay of a 10 ms timer while a pre-report runs (REQ-NF-004) | 0 ms | < 50 ms |

Live read-only check (REQ-F-013): a synthetic "upgrade nvidia-open", never executed, yields G1 at Reboot strongly
recommended for the loaded modules `nvidia`, `nvidia_drm`, `nvidia_modeset` and `nvidia_uvm`, each citing
`/sys/module/<m>/version` = `620.73.04` (the file's content at the time), with the lock group `nvidia-open,
nvidia-utils` found through the exact pin.
