# Repository Guidelines

Before changing package lists and actions, read the umbrella theme usage rules
([coordinated checkout](../docs/design/theme-usage.md) · [standalone](https://github.com/lebedenko/holonight/blob/main/docs/design/theme-usage.md)).

## Codex session scope

The repository where the session starts defines its scope for the entire session.
Start cross-repository work and umbrella work, including changing component
pins and coordinated installation, from the HoloNight umbrella root.

If the session starts in a component checkout or any directory within it,
keep edits, Git operations, and verification scoped to that component. If the
task requires work in the umbrella or another component, stop and tell the
user which work must be done from a new session at the umbrella root. Changing
directories or invoking tools against another checkout does not broaden the
session's scope.

Use Conventional Commits for every new commit: `type(scope): imperative summary`, or `type: imperative summary` when a scope adds no clarity.

## Structure

`apps/packages/` owns the `holonight-packages` executable, application wiring, and QML module registration.
`apps/packaged/` owns the `holonight-packaged` session D-Bus service (adaptor, activation files, introspection XML);
its `UpdateMonitor` lives in `src/application/`. `apps/helper/` owns `holonight-package-helper`, the privileged system
D-Bus transaction helper (adaptor, polkit client, polkit/bus/systemd artifacts); its libalpm core is `src/transaction/`
(see `apps/helper/README.md`). Reusable
C++ targets live in `src/domain/`, `src/application/`, `src/backends/`, `src/advisor/`, `src/persistence/`, and
`src/platform/`. QML sources are feature-scoped under `qml/`; design notes and mockups live in `docs/`; tests live in
`tests/`.

## Commands

Use `task` as the primary workflow. Start with focused tests and use `task check:local` for routine verification.
See Development and documentation below for acceptance levels.

## Style and tests

Use C++23 and the checked-in clang-format/clang-tidy configuration. Classes use `CamelCase`, functions use
`camelBack`, and private data members use `lower_case_`. Add focused GTest coverage with behavior changes and keep QML
files grouped by feature.

`domain`, `application`, `backends` and `persistence` are static libraries (`application` links Qt Core and
Concurrent for `UpdateMonitor`); `holonight_packages_snapshot_store` is a libalpm-free static library (JSON update
snapshot store); `advisor` is the pure deterministic
update advisor (links no target) and `platform` holds its Qt-free fact collectors (see `docs/sdd/deterministic-advisor/`). `src/transaction` is a Qt-free static library (`holonight_packages_transaction`) that links libalpm and
runs install/remove and system-upgrade plans; `holonight_packages_pacman_config` is the libalpm-free `pacman.conf` parser it shares with
`backends`. `holonight_packages_news_fetcher` (Qt Network Arch News fetch and parser) is linked only by
`holonight-packaged` and tests, never by the GUI; `holonight_packages_news_cache` is the libalpm-free JSON store of
`arch-news.json`, which the GUI only reads (see `docs/sdd/arch-news-matching/`). `holonight_packages_aur` (AUR RPC client, parser,
lookup runner and `AurSource`) and `holonight_packages_http_fetch` (the hardened HTTPS GET it shares with the news
fetcher) are linked only by `holonight-packaged` and tests, never by the GUI; `holonight_packages_aur_status_store` is
the libalpm-free JSON store of `aur-status.json`, which the GUI only reads, and `holonight_packages_sources_protocol`
holds the `Sources` D-Bus wire types (see `docs/sdd/external-sources-aur/`). Preserve the current ownership and dependency direction.

Application QML imports `QtQuick.Controls as Controls` and qualifies instances, enums and attached properties.
Keep Core/composite imports and semantic painting. Use public composite enums; HnSelectableDelegate is internal.
The executable embeds its overridable Holonight default; do not set the style imperatively. Build discovery is
restricted to the exact configured executable; installed copies use executable-relative discovery.

Run policy fixtures, dual-style runtime acceptance and existing QML tests for UI changes. Keep the compiled
acceptance module under `tests/runtime` separate from source-based tests. Its source boundary is MockPackageSource,
with real presentation/filter models. Preserve table horizontal and independent list/detail/page vertical scrolling.
Production launch checks may only enumerate ALPM read-only with isolated HOME/XDG and desktop activation.
No pointer/focus automation. Production code in the GUI and in `holonight-packaged` does not itself change packages: the GUI requests install and remove one package at a time (with the provider choices of a single install passed as the `providers` option), or a full system upgrade, from the privileged `holonight-package-helper` over D-Bus (the helper authorizes through polkit and performs the change). For an AUR build the GUI also requests, each as its own helper plan with its own confirmation: the toolchain plan (missing `git` and `base-devel` members, installed explicitly), plan (a) (the missing official dependencies of an approved build, several names, installed as dependencies), the local-package install of plan (b) (the built files handed over as descriptors through `PrepareLocalPlan`), and the cleanup (a remove plan of several build-only dependencies). `holonight-packaged` clones and builds reviewed AUR recipes as the user in a sandboxed transient unit (`docs/sdd/aur-build-workflow/`) and never changes packages. A batch update of AUR packages (`docs/sdd/aur-bulk-update/`) requests the same kinds of helper plans once for the whole batch, each with its own confirmation: one toolchain plan, one plan (a) with the missing official dependencies of every approved member, one plan (b) (`PrepareLocalPlan` with the built files of every checked member), and one cleanup plan; the batch itself runs in `holonight-packaged` behind its `Batches` interface.
Carve-out: tests may run package transactions only against a fixture root under a temporary directory, with file:// fixture repositories, and never automate pointer or focus input.
See `docs/sdd/unified-qtquick-controls/SPEC.md`.



## Development and documentation

- During development use `task build`, `task test -- -R '<pattern>'` and `task tidy:changed`
  after building. Native builds use installed packages and accept an explicit `CMAKE_PREFIX_PATH`.
  `task configure:ccache` opts the local dev build into compiler caching.
- For routine changes run `task check:local` before committing. It includes the native tests,
  both runtime styles in sequence, formatting checks, QML lint and incremental clang-tidy.
  The incremental selection compares the working tree with HEAD. Use `task tidy` for full analysis.
- Use `task check` for standalone container acceptance of substantial changes.
  For installation or runtime changes run `task check:integration` instead. It includes
  `task check`, so run only the integration gate for the same source and provider revisions.
  CI runs integration. Container builds use fresh build and prefix directories separate from native builds.

Use `task format` for the pinned formatter. clangd reads `build/dev/compile_commands.json` directly.

Routine changes need tests and a commit explanation; update user documentation when
behavior changes. Substantial designs need one local SDD describing intent, decisions,
interfaces and acceptance. Cross-project changes need one umbrella note linking local
designs and stating contracts, dependency order and integration checks. Historical SDDs
remain historical. No separate planning, readiness, handoff or closure commits are required.
Keep routine logs and generated evidence in ignored build directories or CI artifacts.
Provider and consumer implementation may proceed together; publish providers before
consumer commits that reference them. Update umbrella pins per coherent milestone.

Clang-tidy translates GCC-only direct-access flags in temporary analysis databases;
no manual database edits are needed. See the umbrella
[translation contract](../docs/initiatives/clang-tidy-compatibility.md) when working
in the coordinated checkout. Standalone helper regressions: `python3 scripts/test-quality.py`.

## Package-manager deployment

Use the build tree, a staging directory, or a disposable root for development.
For an explicitly requested live package-manager deployment, run
`./scripts/install.sh holonight-pkg-manager` from the umbrella checkout. If a required
check fails or the installer refuses deployment, report the blocker. Never copy the
helper directly into the live system, run a privileged component install, or edit the
installer's ownership records to bypass deployment checks.
