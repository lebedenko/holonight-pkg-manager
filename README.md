# HoloNight Packages

For current build, test, container acceptance and provider workflows, see [DEVELOPMENT.md](DEVELOPMENT.md).

A standalone C++23/Qt 6 package-management application for the HoloNight desktop.

The application currently shows a read-only, filterable Installed page for Arch Linux packages, loaded
asynchronously via libalpm: a data table (package, origin, installed version, size, install reason) with
per-category tabs (Explicit / Dependencies / AUR-Foreign / Orphans), search, sort, a repository filter, and a
detail panel with metadata, dependency, and orphan-reclaim information. An Updates page lists pending
official-repository updates by comparing installed packages with the sync databases already on disk, and an Explore
page searches every package in configured sync repositories, including third-party repositories (with an installed badge and a read-only details panel).
Both pages' Reload buttons only re-read the databases, so they must be synced with your package manager outside the
application. The GUI can **install** one package from the Explore details panel and **remove** one package from the
Installed details panel: it asks the privileged `holonight-package-helper` for a plan, shows what will change in a
confirmation dialog, and runs the plan only after you confirm (polkit asks for authorization). The Updates page has an
**Update system…** button that runs a full system upgrade (`pacman -Syu`) through the same helper: the helper syncs a
private copy of the databases, shows every upgrade, replacement, new and held-back package in a preview, and changes
the system only after you confirm. An install that would need a newer version of an installed package (a partial
upgrade) is refused, and its dialog offers **Update system…**. The Updates page also has an opt-in **Check now**
control, and `holonight-packaged` checks online on a schedule: it refreshes a private copy of the sync databases under
`$XDG_CACHE_HOME/holonight-packages/checkdb`, never the system databases. A read-only **History** page lists past
transactions from the pacman log (`LogFile` in `pacman.conf`, normally `/var/log/pacman.log`), newest first, with
their origin (`pacman`, or `Packages` for runs tagged by the helper), package changes, hooks and warnings; it never
writes to the log. Per-package updates and AUR support are not implemented; see `apps/packages/README.md` for the
manual verification checklist.

## Requirements

- Qt >=6.11 (`Core`, `Gui`, `Quick`, `Qml`, `Network`, `Sql`, `DBus`, `Concurrent`, and `QuickControls2`)
- libalpm (ships with `pacman` on Arch Linux; no separate `-dev` package needed)
- ICU (`uc`, for Unicode case-insensitive Explore search)
- AppStreamQt >=1.0 (`appstream-qt` on Arch Linux, required for the GUI)
- Installed [`holonight-images`](../holonight-images) (`HolonightImages::Images`, GUI only)
- CMake 3.25+
- Ninja
- [Task](https://taskfile.dev/)
- [`holonight-qt`](../holonight-qt) and [`holonight-config`](../holonight-config) installed at the revisions in scripts/ci/providers.json
- Python 3 and ripgrep for acceptance/policy checks
- Installed GTest >=1.14 CONFIG with GMock and Qt Test/QmlPrivate (only when tests are enabled); private Qt must match public Qt exactly
- clang-format, clang-tidy, REUSE and dbus/ldd test helpers; gcovr only for coverage

## Package icons

Installed, Updates and Explore use local application icons, preserving their original colors. Installed icons come
from package-owned visible desktop entries, followed by NoDisplay entries (Hidden entries are excluded). Explore also
uses exact AppStream package associations for official repositories, trying desktop applications before other component
types such as add-ons. Explore details show the selected package's icon when available. Unresolved packages retain
initial-letter tiles.
Candidates are tried in deterministic order until decoded pixels are available. Local files use bounded
HolonightImages decoding; all successful images are cached as PNG data URLs with a 64px bound.
No icons or catalogs are downloaded by the GUI.

On supported Arch installations, required `archlinux-appstream-data` supplies the catalog and cached icons. Required `kimageformats` supplies
Qt's JPEG XL decoder for current Arch cached icons. Without either, missing or unreadable icons silently use tiles.
Image plugins must be available on Qt's plugin search path in the installed runtime, as well as during development.

## Development

See [DEVELOPMENT.md](DEVELOPMENT.md) for current native and container commands.

Application standard controls use `import QtQuick.Controls as Controls`; Core and composites retain their
explicit HoloNight appearance. The executable embeds a Holonight default. Set `QT_QUICK_CONTROLS_STYLE=Fusion`,
pass `-style Fusion`, or point `QT_QUICK_CONTROLS_CONF` at an external `[Controls]` configuration to override it.
The exact build executable discovers its configured dependencies; installed copies discover QML relative to
`../lib/qt6/qml` (using the configured install libdir).

The [UQC-105 acceptance](docs/sdd/unified-qtquick-controls/SPEC.md) covers both styles, preserved scroll geometry,
independent policy fixtures, and eight isolated executable launches. Useful focused commands after building:

```bash
ctest --test-dir build/dev -R 'runtime_controls|runtime_qml_import' --output-on-failure
QT_QUICK_CONTROLS_STYLE=Fusion ctest --test-dir build/dev -R InstalledPackagesViewTest --output-on-failure
bash scripts/check-qmltypes.sh build
python3 scripts/check-runtime-launches.py build/dev/holonight-packages build/deps/prefix --logs build/uqc105/build-launch
```

Launch acceptance isolates HOME/XDG and desktop activation, observes only existing read-only ALPM enumeration,
and terminates/reaps each process. Tests use MockPackageSource/FakeUpdateSource/FakeExploreSource and real models; they never perform package
transactions, synchronize repositories or invoke external links.

## Architecture

The code is a modular monolith with dependency direction toward the domain:

| Target | Responsibility |
| --- | --- |
| `holonight_packages_domain` | `Package`/`PendingUpdate`/`SyncPackage`/`HistoryEntry` models, `PackageSource`/`UpdateSource`/`ExploreSource`/`HistorySource` ports, source/trust/install-reason concepts |
| `holonight_packages_application` | Use cases, presentation policies, and Qt Core/Concurrent update orchestration |
| `holonight_packages_backends` | Native package-manager adapters (`AlpmPackageSource`, `AlpmUpdateSource`, `AlpmExploreSource` via libalpm; `PacmanLogHistorySource` reads the pacman log) |
| `holonight_packages_snapshot_store` | libalpm-free JSON store for the last online update snapshot (`update-snapshot.json` under the XDG cache) |
| `holonight_packages_advisor` | The deterministic update advisor: pure C++ rules and the evidence-linked report model; links no other target |
| `holonight_packages_news_fetcher` | The Arch News feed fetch and RSS parser (Qt Network); linked only by `holonight-packaged` and tests, never by the GUI |
| `holonight_packages_news_cache` | libalpm-free JSON store for the Arch News cache (`arch-news.json` next to the update snapshot) |
| `holonight_packages_http_fetch` | The hardened HTTPS GET (timeout, size limit, redirect check) shared by the news fetcher and the AUR client |
| `holonight_packages_aur` | The AUR RPC client, parser, lookup runner and `AurSource` (Qt Network); linked only by `holonight-packaged` and tests, never by the GUI |
| `holonight_packages_aur_status_store` | libalpm-free JSON store for the AUR status of foreign packages (`aur-status.json` next to the update snapshot); the GUI only reads it |
| `holonight_packages_sources_protocol` | Qt D-Bus wire types of the `org.holonight.Packages1.Sources` interface shared by the service and the GUI |
| `holonight_packages_persistence` | Cache (e.g. `AlpmConnectionCache`) and settings |
| `holonight_packages_platform` | The advisor's read-only fact collectors (`/proc`, `/sys`, kernel modules, DKMS, the `SystemdPort` interface); plain C++, no Qt |
| `holonight_packages_helper_protocol` | Qt D-Bus wire types and codecs shared by the GUI and privileged helper |
| `holonight-packages` | Qt Quick user interface, QML-facing view-models, and composition root |

`domain`, `application`, `backends`, `persistence`, `advisor` and `platform` are `STATIC` libraries. The update advisor
is described in [`apps/packages/README.md`](apps/packages/README.md#the-update-advisor). The `holonight-packaged` user service owns online update checks and publishes their snapshots.
It shares the offline snapshot lifecycle with the GUI through the application library. The privileged
`holonight-package-helper` owns package transactions and uses the shared codec to exchange D-Bus messages with
the GUI. Each endpoint maps the wire types to its own domain operations.

See [the high-level project idea](docs/ideas/01-high-level-project-idea.md) for the product and security model.

## Online update check

Run the service directly from the build tree without installing it:

```sh
task run:packaged
task run:packaged -- --check-interval-minutes 30
```

This builds the selected preset (`debug` by default) and runs the service in the foreground on your current session
D-Bus. Run the GUI in another terminal with `task run`; stop the service with Ctrl+C. Use `PRESET=test` or
`PRESET=release` to select another build, and pass service arguments after `--`.

Only `holonight-packaged` checks. It runs the first check 60 s after start and then every 6 h (±10 min jitter), with 5 min,
15 min and 1 h backoff after failures. Set the interval in `$XDG_CONFIG_HOME/holonight/packages.toml`
(`HOLONIGHT_PACKAGES_FILE` overrides the path) or with `holonight-packaged --check-interval-minutes N`:

```toml
[updates]
check_interval_minutes = 360   # minimum 15; a missing key uses the default
```

The GUI's **Check now** calls `org.holonight.Packages1.UpdateCheck.CheckNow()` (bus-activating the service) and reads the
resulting list from the snapshot file.

### Arch News

With every update check, periodic or **Check now**, `holonight-packaged` also fetches the Arch Linux news feed from
`https://archlinux.org/feeds/news/`: one conditional HTTPS GET (15 s timeout, 1 MiB limit, no retry), so an unchanged
feed costs a `304 Not Modified`. The news fetch never delays or changes the update check result. Items are kept in
`arch-news.json` next to the update snapshot (`$XDG_CACHE_HOME/holonight-packages/`), merged by guid and pruned after
one year, so the history covers at most one year, counted from the first run; the file stays well under 100 KiB.
Only the service contacts archlinux.org; the GUI reads the cache file and makes no request.

To stop the request, turn it off in `packages.toml`; the change applies at the next check, without a restart:

```toml
[updates]
arch_news = false   # default true; any other value keeps it on with a warning in the journal
```

The advisor card matches the cached items by **title only**: an item counts when a whole word of its title is the name
of a package the transaction installs, upgrades, removes or replaces, and it was published after that package was
installed (or in the last 30 days for a new package). A title that says "manual intervention" raises the confirmation's
card to *Manual intervention required*; other matches are information. Silence is not "no news": a news item that
names a package only in its body, or names it differently, is not matched, and the card says when the cache is
missing, older than 24 h, failed to refresh, or disabled. Read the news yourself before a large upgrade. Tests may sync only fixture repositories under a temp dir via `file://`; run
`task layering-check` for the policy checks.

### AUR

AUR support is on by default. With every update check, periodic or **Check now**, `holonight-packaged` sends the
names of all foreign packages (installed packages that no sync repository provides) to `aur.archlinux.org`, in
batches of at most 150 names per HTTPS request. Searching the AUR source on the **Explore** page also sends the typed
query to `aur.archlinux.org`. Only the service contacts the AUR; the GUI reads `aur-status.json` from
`$XDG_CACHE_HOME/holonight-packages/` and receives search results over D-Bus. Searches start at least 1 s apart.
Requests have a 10 s (lookups) or 5 s (searches) timeout and a size limit. After an HTTP 429 or 503 answer the
service sends no AUR request until the retry time, and **Explore** shows the source as rate-limited.

To disable AUR support, set it off in `packages.toml`; the change applies without a restart:

```toml
[aur]
enabled = false   # default true; any other value keeps it on with a warning in the journal
```

While AUR support is disabled, **Explore** marks the AUR source unavailable and **Installed** labels foreign
packages "Foreign", shows "AUR is disabled", and hides cached AUR links. **Updates** clears the external update count.
The service keeps the existing cache for use when AUR support is enabled again.

What the AUR data means:

- AUR packages are user-produced build recipes. They are not reviewed by Arch Linux; review the PKGBUILD before you
  build one.
- HoloNight Packages does not install AUR packages. **Explore** shows AUR results and their details only, and the
  **Updates** page lists AUR updates for information next to the repository updates; **Update system** never
  includes them. Use an AUR helper such as `yay` to install or update them.
- AUR data can be stale after a failed lookup: the previous status is kept and marked "may be out of date" with the
  error, until a later lookup succeeds.
- Development packages (names ending in `-git`, `-svn`, `-hg`, `-bzr`, `-fossil`, `-cvs` or `-darcs`) are not
  compared, because their version comes from the build.

## Installed application

The application menu entry **HoloNight Packages** opens the **Installed** page.
Run `holonight-packages --updates` to open **Updates** directly. The shell’s package-update counter uses this flag.
CMake installs `org.holonight.Packages.desktop` and the `holonight-pkg-manager` SVG into the hicolor fallback theme.

Build provenance is available without starting the GUI or reading package databases:

```sh
holonight-packages --build-info
holonight-packaged --build-info
/usr/libexec/holonight-package-helper --build-info
holonight-packages --diagnostics
```

Diagnostics compare the GUI build with the already-running system helper over D-Bus.
They do not activate an inactive helper. An unavailable, older, or different helper
returns a nonzero status. Building or running the GUI does not install the helper;
use the umbrella's `task install -- holonight-pkg-manager` for coordinated deployment.
An existing helper process retains its executable until it exits; allow ongoing
transactions to finish. The next D-Bus activation uses the installed helper.
