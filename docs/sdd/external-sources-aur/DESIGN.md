# External sources and read-only AUR support (Phase 4a) — DESIGN (HoloNight Packages)

Status: Draft, 2026-12-04. This design implements `docs/sdd/external-sources-aur/SPEC.md` (69 live requirements: 52 REQ-F, 4 REQ-NF, 13 REQ-C; REQ-NF-004 is withdrawn) and settles its open questions OQ-A1 to OQ-A11 (section 13). It follows the structure of `docs/sdd/arch-news-matching/DESIGN.md`, whose fetch, store, thread and test patterns the AUR client reuses. It adds one D-Bus interface (`org.holonight.Packages1.Sources`), one property (`ExternalUpdates` on `org.holonight.Packages1.Updates`) and one file (`aur-status.json`). It does not touch `apps/helper`, `src/transaction`, `src/helper_protocol`, `src/advisor`, `docs/sdd/deterministic-advisor/` or `docs/sdd/arch-news-matching/`.

## 1. Intent in one paragraph

`holonight-packaged` gains an `AurService` that owns one worker thread. On that thread an `AurEngine` makes every request to the AUR RPC v5 through a shared hardened HTTP helper (extracted from the Arch News fetcher), parses the answer with a strict, bounded JSON parser, and runs two jobs: the lookup of all installed foreign packages with each started update check (`aur-status.json`, the `ExternalUpdates` count), and the interactive `Search` and `Details` calls of the GUI. The GUI reaches the AUR only through the new D-Bus interface `Sources`, whose methods use delayed replies; a generic `SourceCallScheduler` in the service keeps one second between interactive requests of a remote source and lets only the newest pending call survive. The GUI never opens a socket: a new `ExploreSourcesController` shows a segmented source selector, a result table and a details panel from typed records, and a read-only `AurStatusReader` shows the stored status of foreign packages on the Installed and Updates pages. Everything AUR-specific that a user reads (trust notice, updates-group note, install note, link labels, fact labels) is data produced by `AurSource`; the QML contains no AUR text. Installing, building and fetching a PKGBUILD stay out of scope.

## 2. Findings that shape the design

Each finding comes from reading the tree and changes something the SPEC does not state.

| # | Finding | Consequence |
|---|---------|-------------|
| F-1 | `ArchNewsFetcher` (`src/backends/src/arch_news_fetcher.cpp`, 294 lines) already holds the redirect rule (`UserVerifiedRedirectPolicy`, `onRedirected`), the single overall `QTimer` deadline, the `Content-Length` plus running-count body cap, identity encoding, the sanitised error text, `isLoopbackHttp` and `file://` reading, and `detail::classifyNewsReply` (`arch_news_reply.h`). | OQ-A3 is decided: extract (D-2). The AUR client needs exactly these hardenings with different numbers (4 MiB, 2 MiB, 10 s, 5 s, a host check). Copying would fork security code. |
| F-2 | `UpdateCheckService::checkStarted(CheckOrigin)` is emitted once per started check in `beginCheck()`; a joined or cooled-down `CheckNow` starts no check. `ArchNewsService` already hooks it in `apps/packaged/main.cpp`. | The AUR lookup hooks the same signal (D-8). A `CheckNow` inside the 10 s cooldown therefore makes no lookup. The tests advance `FakeClock` past the cooldown, as the news tests do. |
| F-3 | `StatusChanged` is declared on `org.holonight.Packages1.UpdateCheck`, not on `Updates` (`apps/packaged/dbus/org.holonight.Packages1.Updates.xml`), and `UpdateStatusService::connect(... checkCompleted ...)` emits it once per completed check. The `Updates` interface has only properties. | REQ-F-011 says a change of `ExternalUpdates` "shall emit `StatusChanged`". The design emits `UpdateCheck.StatusChanged` an extra time when the map changes after a lookup, and also `PropertiesChanged` on `Updates` (D-5). The XML comment of `StatusChanged` is extended; no member is added. |
| F-4 | Only `apps/packaged/PackagedConfig.cpp` reads `packages.toml` (through `HoloNight::Config::readDocument`), and `archNewsEnabled()` re-reads the file at every call. There is no reload signal. `UpdatePathWatcher` (`src/application`) already watches files and missing ancestors with a debounce and emits `reconciled`. | `[aur] enabled` gets `packaged_config::aurEnabled()`; a new `SourceSettings` re-reads it on every watcher event and before every outbound request (D-10). REQ-F-009 needs a change notification, which the news setting never needed. |
| F-5 | `alpm_pkg_vercmp` is allowed in exactly two files by rule `F-007` of `scripts/check-layering.py`: `src/backends/src/pending_update_computation.cpp` and `src/transaction/src/version_policy.cpp`. `holonight_packages_application` links no libalpm; `holonight_packages_backends` links it privately. | OQ-A10 is decided (D-3): the pure classification lives in the domain and takes the comparison as an injected function; the single new call site is `src/backends/src/alpm_version_compare.cpp`, added to the rule's exclusion list. |
| F-6 | Foreign is computed by `AlpmPackageSource::toPackage` (a local package that no registered sync database holds) and skipped by `computePendingUpdates`. `AlpmPackageSource::enumerateInstalledPackages` also builds `requiredBy` for every package, which the lookup does not need. | A small new port `ForeignPackageSource` and `AlpmForeignPackageSource` give `{name, version}` pairs with the same definition of foreign and no extra work (D-3). The Installed page and the lookup therefore agree on what "foreign" means. |
| F-7 | `holonight_packages_news_cache` compiles `src/atomic_file.cpp` privately. A second store that compiles the same file into a second target would link two copies into `holonight-packaged`. | `atomic_file.{h,cpp}` moves to its own tiny target `holonight_packages_atomic_file`, linked by both stores (T-A01). No behaviour change. |
| F-8 | `InstalledPackagesFilterModel` filters the Foreign tab on `SourceLabelRole == "foreign"` (`InstalledPackagesFilterModel.cpp:183`) and `SourceType` has exactly `Official` and `Foreign`. | The `AUR` label must be new roles (`OriginLabelRole`, `ForeignStatusRole`) and must not change `SourceLabelRole` (D-12). REQ-F-032 then holds by construction. |
| F-9 | `test_runtime_controls` compiles the GUI model sources directly (not a library) and links no network target. `WorkspaceWindow.qml` has `required property ExploreModel exploreModel` and every other model is optional. | New GUI sources are added to that source list; new QML properties are optional, so the existing QML tests and runtime acceptance load unchanged (REQ-F-042). |
| F-10 | `LoopbackFeedServer` (`tests/support/loopback_feed_server.h`) scripts one response per connection (the last repeats), supports `Content-Length`, chunked bodies, stalled responses, and custom headers. | AUR tests also use stalled bodies after headers and record `received_at_ms` for spacing tests. |
| F-11 | `HelperProtocol` (`src/helper_protocol`) is the precedent for wire structs shared by the GUI and a D-Bus service, with `qDBusRegisterMetaType`, a `ProtocolVersion` (`u`) property, and Qt introspection checked against the XML in `apps/helper/dbus`. | The same shape for `Sources` (D-5): a new `holonight_packages_sources_protocol` target and a `ProtocolVersion` property (OQ-A2). |
| F-12 | `UpdateStatusClient` uses `DBusOwnerTracker` and `DBusUpdateSubscription` (GetAll plus `PropertiesChanged`) and never starts the service; `DBusUpdateCheckClient::CheckNow` does. `holonight-packaged` is D-Bus-activated (`org.holonight.Packages1.service`), not started at login. | `DBusSourcesClient` follows `UpdateStatusClient`, except for one call: opening Explore while the service does not own its name sends `ListSources` with auto-start enabled (D-21, REQ-F-053). Until the service owns its name, the selector shows `repositories` only (D-11). |
| F-13 | AUR RPC v5 puts the type in the path: `GET /rpc/v5/info?arg[]=a&arg[]=b` answers `type":"multiinfo"`, `GET /rpc/v5/search/<keyword>?by=name-desc` answers `type":"search"`, and an error answers `type":"error"`. A search that matches more than 5000 packages answers `Too many package results.` as an error. | The request forms and the three accepted response types are fixed in section 5.4. The SPEC's `type=multiinfo` is the response type. The "too many results" error becomes the error state with a refine hint. |
| F-14 | The AUR cgit tree path is `…/cgit/aur.git/tree/PKGBUILD?h=<branch>` and the branch is the package base, not the package name. REQ-F-038 writes `?h=<name>`. | The link is built from `PackageBase`. It equals the SPEC text for every non-split package (section 14, G-4). |

## 3. Components and module placement

### 3.1 Diagram and dependency direction

```
  holonight-packaged (one process)                                           holonight-packages (GUI, no network code)
 +--------------------------------------------------------------+          +-----------------------------------------------------+
 | main.cpp  wires  UpdateCheckService --checkStarted--> AurService         | qml/explore: ExploreSourceSelector, remote table,    |
 |                                                                          |   remote details; qml/updates: ExternalUpdateGroups; |
 | main thread                                                              |   qml/packages: ForeignStatusSection, origin label   |
 |  SourcesAdaptor (QDBusAbstractAdaptor, delayed replies)                  |                                                      |
 |  SourcesService (ListSources/Search/Details -> registry)                 | apps/packages/app (all new unless noted)             |
 |  SourceRegistry  [repositories entry] [AurSource] [fake: tests only]     |  DBusSourcesClient --- SourcesClient (port)          |
 |  SourceCallScheduler (src/application; spacing, superseding)             |  SourceListModel   RemoteResultsModel                |
 |  SourceSettings ([aur] enabled; UpdatePathWatcher)                       |  ExploreSourcesController (uses ExploreModel,        |
 |  UpdateStatusService + UpdatesAdaptor (+ ExternalUpdates)                |     InstalledPackagesModel names, LinkOpener)        |
 |        | queued calls / queued results                                   |  AurStatusReader (const store, QFileSystemWatcher)   |
 | AUR worker thread (AurService owns the QThread)                          |  ForeignStatusPresenter  ExternalUpdatesModel        |
 |  AurEngine: AurClient + RequestLimiter + AurLookupRunner                 |  InstalledPackagesModel (+2 roles)  UpdateStatusClient|
 |      | HardenedHttpGet (src/backends, holonight_packages_http_fetch)     |      (reads ExternalUpdates)                          |
 |      v                                                                   +---------------------------+---------------------------+
 |  JsonAurStatusStore::save  (src/persistence, atomic write)               |                           |
 +----------------------------+-------------------------------------------+                           | JsonAurStatusStore::load (const)
                              |  $XDG_CACHE_HOME/holonight-packages/aur-status.json  (next to update-snapshot.json)
                              +------------------------------------------------------------------------>
          D-Bus: org.holonight.Packages1.Sources (new), Updates.ExternalUpdates (new property)
```

Dependency direction (unchanged): `qml` -> `apps/packages/app` -> `src/application` -> (`src/platform` -> `src/advisor`) and `src/domain` <- `src/backends`, `src/persistence`. New edges, all pointing the same way:

- `holonight_packages_aur` (new) -> `holonight_packages_application` (port, scheduler types, limiter), `holonight_packages_domain`, `holonight_packages_http_fetch`.
- `holonight_packages_http_fetch` (new) -> Qt Core and Qt Network only. `holonight_packages_news_fetcher` -> `holonight_packages_http_fetch`.
- `holonight_packages_aur_status_store` (new, persistence) -> `holonight_packages_domain`, `holonight_packages_snapshot_store`, `holonight_packages_atomic_file`, Qt Core.
- `holonight_packages_sources_protocol` (new) -> `holonight_packages_domain`, Qt Core, Qt DBus.
- `holonight-packaged` -> `holonight_packages_aur`, `holonight_packages_aur_status_store`, `holonight_packages_sources_protocol`, `holonight_packages_backends` (version compare, foreign source).
- `holonight-packages` (GUI) -> `holonight_packages_aur_status_store` (read only), `holonight_packages_sources_protocol`, `holonight_packages_application`, `holonight_packages_domain`. It never links `holonight_packages_aur` or `holonight_packages_http_fetch` (ctest `aur_not_in_gui`, policy S-001).
- `src/advisor` still links nothing and gets no change (REQ-C-002). `apps/helper`, `src/transaction`, `src/helper_protocol` are not touched (REQ-C-003).

### 3.2 New and changed files

All names are new unless the column says "changed". Namespaces: `holonight_packages_domain`, `holonight_packages_application`, `holonight_packages_backends`, `holonight_packages_persistence`, `holonight_packages_aur`.

| Path | Target | Status | Content |
|---|---|---|---|
| `src/domain/include/holonight_packages_domain/external_source.h`, `src/external_source.cpp` | `holonight_packages_domain` | new | `SourceTrust`, `SourceDescriptor`, `RecordStatus`, `RecordLink`, `RecordExtra`, `ExternalRecord`, `ExternalSearchResult`, `ExternalDetails`, `SourceErrorCode`, `SourceError`, `sortRecordsByRank()` |
| `.../aur_status.h`, `src/aur_status.cpp` | same | new | `AurClassification`, `AurRecord`, `AurEntry`, `AurStatus`, `AurLinkTemplate`, `VersionCompare`, `isDevelopmentName()`, `classify()`, `applyLookup()`, `reclassify()`, `externalUpdateCounts()`, limits (section 4.1) |
| `.../aur_status_store.h`, `src/aur_status_store.cpp` | same | new | `AurStatusStore` port, `AurStatusLoad`, `AurStoreError` |
| `.../foreign_package_source.h`, `src/foreign_package_source.cpp` | same | new | `ForeignPackage`, `ForeignPackageSource` port |
| `src/application/include/holonight_packages_application/remote_package_source.h` | `holonight_packages_application` | new | `RemotePackageSource` port, `InteractivePolicy`, outcome aliases |
| `.../source_call_scheduler.h`, `src/source_call_scheduler.cpp` | same | new | `SourceCallScheduler`: spacing and superseding for sources with `remote` true |
| `.../request_limiter.h`, `src/request_limiter.cpp` | same | new | `RequestLimiter`: rolling 24 h budget and rate-limit back-off, injected `Clock` |
| `src/backends/include/holonight_packages_backends/alpm_version_compare.h`, `src/alpm_version_compare.cpp` | `holonight_packages_backends` | new | `int alpmVersionCompare(std::string_view, std::string_view)`, the one new `alpm_pkg_vercmp` call site |
| `.../alpm_foreign_package_source.h`, `src/alpm_foreign_package_source.cpp` | same | new | `AlpmForeignPackageSource` (reuses `AlpmConnectionCache` for the sync databases, fresh handle for the local one) |
| `src/backends/include/holonight_packages_backends/hardened_http_get.h`, `src/hardened_http_get.cpp`, `url_override.h`, `src/url_override.cpp`, `src/http_reply.h` | new `holonight_packages_http_fetch` (STATIC; Qt Core, Qt Network; no libalpm, no domain) | new (code moved) | `HardenedHttpGet`, `resolveUrlOverride()`, `sanitizeDetail()`, `classifyReply()` (the moved `classifyNewsReply`) |
| `src/backends/src/arch_news_fetcher.cpp`, `arch_news_reply.h` (removed), `include/.../arch_news_fetcher.h` | `holonight_packages_news_fetcher` | changed | rebuilt on `HardenedHttpGet`; every public name, constant and failure text unchanged (D-2) |
| `src/backends/include/holonight_packages_backends/aur_rpc_parser.h`, `src/aur_rpc_parser.cpp` | new `holonight_packages_aur` (STATIC; links application, domain, http_fetch, Qt Core, Qt Network; no libalpm) | new | `parseAurResponse()` for `search` and `multiinfo`, strict types, drop counting |
| `.../aur_client.h`, `src/aur_client.cpp` | same | new | `AurClient`: `multiinfo`, `search`, `info`; limiter, timeouts, caps, redirect rule, override |
| `.../aur_lookup.h`, `src/aur_lookup.cpp` | same | new | `AurLookupRunner`: foreign list, batches, merge, store, counts; `reevaluate()` |
| `.../aur_source.h`, `src/aur_source.cpp` | same | new | `AurSource : RemotePackageSource` (the only implementation), `AurEngine` (QObject on the worker thread), descriptor texts, extras builder |
| `src/persistence/include/holonight_packages_persistence/cache_locations.h` | `holonight_packages_snapshot_store` | changed | `kAurStatusFileName = "aur-status.json"` |
| `src/persistence/src/atomic_file.{h,cpp}` | new `holonight_packages_atomic_file` (STATIC) | moved | unchanged content; header made public |
| `.../json_aur_status_store.h`, `src/json_aur_status_store.cpp` | new `holonight_packages_aur_status_store` (STATIC; libalpm-free) | new | JSON codec, `load()` const, `save()` atomic, hook `beforeRename` |
| `src/sources_protocol/CMakeLists.txt`, `SourcesProtocol.{h,cpp}` | new `holonight_packages_sources_protocol` (STATIC; domain, Qt Core, Qt DBus) | new | wire structs, `qDBusRegisterMetaType`, `toWire`/`fromWire`, error-name mapping |
| `apps/packaged/dbus/org.holonight.Packages1.Sources.xml` | install data | new | the interface of section 5.1 (installed to `share/dbus-1/interfaces`) |
| `apps/packaged/dbus/org.holonight.Packages1.Updates.xml` | install data | changed | `ExternalUpdates` property, extended `StatusChanged` comment |
| `apps/packaged/SourcesAdaptor.{h,cpp}`, `SourcesService.{h,cpp}`, `SourceRegistry.{h,cpp}`, `SourceSettings.{h,cpp}`, `AurService.{h,cpp}` | `holonight_packaged_service` | new | section 5.6 |
| `apps/packaged/PackagedConfig.{h,cpp}`, `UpdateStatusService.{h,cpp}`, `UpdatesAdaptor.{h,cpp}`, `main.cpp`, `CMakeLists.txt` | same, `holonight-packaged` | changed | `aurEnabled()`, `setExternalUpdates()`, `ExternalUpdates` property, wiring, links, install line |
| `apps/packages/app/SourcesClient.h`, `DBusSourcesClient.{h,cpp}`, `SourceListModel.{h,cpp}`, `RemoteResultsModel.{h,cpp}`, `ExploreSourcesController.{h,cpp}`, `AurStatusReader.{h,cpp}`, `ForeignStatusPresenter.{h,cpp}`, `ExternalUpdatesModel.{h,cpp}`, `LinkOpener.{h,cpp}` | `holonight-packages` | new | section 5.7 |
| `apps/packages/app/InstalledPackagesModel.{h,cpp}`, `UpdateStatusClient.{h,cpp}`, `PackagesApplication.{h,cpp}`, `apps/packages/CMakeLists.txt` | same | changed | two roles and `foreignNames()`; `ExternalUpdates` read; wiring; links |
| `qml/explore/ExploreSourceSelector.qml`, `ExploreRemoteTable.qml`, `ExploreRemoteRow.qml`, `ExploreRemoteDetails.qml`, `ExploreRemoteStates.qml`; `qml/updates/ExternalUpdateGroups.qml`; `qml/packages/ForeignStatusSection.qml` | QML module | new | generic, no AUR text |
| `qml/explore/ExploreView.qml`, `qml/updates/UpdatesView.qml`, `qml/workspace/WorkspaceWindow.qml`, `qml/packages/PackageTableRow.qml`, `PackageDetailHeader.qml`, `PackageDetailPanel.qml`, `PackageOriginBadge.qml` | QML module | changed | optional properties only (section 5.8) |
| `scripts/check-layering.py`, `tests/policy/test_layering_policy.py` | policy | changed | rules S-001 to S-009 and the `F-007` exclusion (section 11.3) |
| `tests/...`, `Taskfile.yml` (none), `README.md`, `apps/helper/README.md`, `AGENTS.md` (structure sentence) | tests, docs | new/changed | sections 11 and 15 |

## 4. Data model

### 4.1 Domain types (`src/domain`, Qt-free; members in `snake_case` like the news types)

```cpp
// external_source.h
enum class SourceTrust : std::uint8_t { Distribution, Community };          // wire: "distribution", "community"

struct SourceDescriptor {
  std::string id;                  // "repositories", "aur", "fake"
  std::string label;               // "Repositories", "AUR"
  bool available = true;
  std::string unavailable_reason;  // non-empty when !available
  SourceTrust trust = SourceTrust::Distribution;
  bool remote = false;             // a capability of the source, never inferred from the id (REQ-F-008)
  bool has_details = false;
  bool can_install = false;
  std::string trust_notice;        // shown while the source is selected; empty: none (REQ-F-039)
  std::string updates_note;        // note of the Updates group; empty: the source has no group (REQ-F-012)
  std::string install_note;        // shown instead of an install action when !can_install (REQ-F-040)
  bool operator==(const SourceDescriptor&) const = default;
};

enum class RecordStatus : std::uint8_t { Available, Unavailable };           // wire: "available", "unavailable"
struct RecordLink  { std::string label; std::string url; };                  // https only is checked by the consumer
struct RecordExtra { std::string key; std::string label; std::string value; };  // display only (REQ-F-007)

struct ExternalRecord {            // the typed common fields
  std::string name;
  std::string id;                  // source-local key for Details; the AUR uses the package name
  std::string version;
  std::string description;
  RecordStatus status = RecordStatus::Available;
  bool out_of_date = false;
  bool orphan = false;
  bool installed = false;          // set by the source when it knows; AUR search records leave it false (OQ-A5)
  SourceTrust trust = SourceTrust::Community;
  double rank = 0.0;               // source-defined ordering weight, higher first (AUR: Popularity)
  std::vector<RecordLink> links;
};

struct ExternalSearchResult { std::vector<ExternalRecord> records; std::uint32_t dropped = 0; };   // REQ-F-050
struct ExternalDetails      { ExternalRecord record; std::vector<RecordExtra> extras; };

enum class SourceErrorCode : std::uint8_t {
  UnknownSource, LocalSource, Disabled, Unavailable, InvalidArgument, NoDetails, NotFound,
  Superseded, RateLimited, Network, BadResponse, Remote };
struct SourceError {
  SourceErrorCode code;
  std::string message;                          // developer-presentable, also shown (section 8)
  std::optional<std::int64_t> retry_at;         // Unix seconds, RateLimited only
};

// The one ordering used by AurSource and by RemoteResultsModel: rank descending, then name ascending, then id.
void sortRecordsByRank(std::vector<ExternalRecord>& records);
```

```cpp
// aur_status.h
enum class AurClassification : std::uint8_t { AurUpdate, UpToDate, InstalledNewer, Development, NotFound };
                                              // wire/file: "aurUpdate" "upToDate" "installedNewer" "development" "notFound"
using VersionCompare = std::function<int(std::string_view left, std::string_view right)>;   // <0, 0, >0 like alpm_pkg_vercmp

struct AurRecord {                 // what the lookup needs from one RPC record
  std::string name, package_base, version;
  std::optional<std::string> maintainer;        // absent: orphan
  std::optional<std::int64_t> out_of_date;      // Unix seconds, absent: not flagged
};

struct AurEntry {                  // one foreign package in aur-status.json
  std::string name;                // the installed package name
  std::optional<AurClassification> classification;   // absent: unknown (no successful lookup yet)
  std::string installed_version;   // the version the classification was made for
  std::string aur_version;         // empty for NotFound and unknown
  std::string package_base;        // empty when equal to name
  std::optional<std::string> maintainer;             // at most kMaxMaintainerBytes
  std::optional<std::int64_t> out_of_date;
  std::int64_t last_lookup_at = 0;                   // Unix seconds of the last successful lookup of this entry (a failure
                                                     // keeps it, so a repeated outage does not rewrite the file)
  std::string last_error;          // non-empty: the last lookup failed; the entry is stale (REQ-F-019)
};
struct AurLinkTemplate { std::string label; std::string url; };      // "{name}" and "{base}" are placeholders
struct AurStatus {
  std::vector<AurLinkTemplate> link_templates;
  std::vector<AurEntry> entries;                     // sorted by name
};

inline constexpr std::array<std::string_view, 7> kDevelopmentSuffixes{"-git","-svn","-hg","-bzr","-fossil","-cvs","-darcs"};
inline constexpr std::size_t kMaxStatusEntries = 4000;     // names beyond this are not looked up
inline constexpr std::size_t kMaxMaintainerBytes = 64;     // the AUR user name limit; longer text is cut at a UTF-8 boundary
inline constexpr std::size_t kMaxErrorBytes = 160;         // as the news lastError

[[nodiscard]] bool isDevelopmentName(std::string_view name);          // the single documented name list (glossary)
// REQ-F-014..018. `record` is the record whose Name equals the installed name, or nullptr when none does.
[[nodiscard]] AurClassification classify(std::string_view installed_name, std::string_view installed_version,
                                         const AurRecord* record, const VersionCompare& compare);
struct LookupBatch { std::vector<std::string> names; std::variant<std::vector<AurRecord>, std::string> outcome; };  // records or error text
// Pure merge (REQ-F-014..021): successful batches reclassify their names; failed batches keep the previous entry and set
// last_error (an unknown entry stays unknown); names no longer installed are dropped only when at least one batch succeeded.
[[nodiscard]] AurStatus applyLookup(const AurStatus& previous, std::span<const ForeignPackage> foreign,
                                    std::span<const LookupBatch> batches, std::int64_t now, const VersionCompare& compare);
// D-17: no request. Entries whose installed version changed are reclassified against the stored aur_version, uninstalled
// ones are dropped. Returns nullopt when nothing changed.
[[nodiscard]] std::optional<AurStatus> reclassify(const AurStatus& status, std::span<const ForeignPackage> foreign,
                                                  const VersionCompare& compare);
// Counts of AurUpdate entries per source id: {"aur": n}; the key is absent when n == 0 or no entry has a classification.
[[nodiscard]] std::map<std::string, std::uint32_t> externalUpdateCounts(const AurStatus& status);
```

`classify`: `record == nullptr` gives NotFound. Otherwise a development name gives Development; else `compare(aur_version, installed_version)` > 0 gives AurUpdate, 0 gives UpToDate, < 0 gives InstalledNewer. A Development entry stores maintainer, orphan state (absent maintainer), out-of-date and links like any found package (REQ-F-015). Names are matched case-sensitively and exactly against `AurRecord::name` (split packages match by their own Name, REQ-F-014).

```cpp
// foreign_package_source.h
struct ForeignPackage { std::string name; std::string version; };
class ForeignPackageSource {            // special members as UpdateSnapshotStore
 public:
  virtual ~ForeignPackageSource();
  // Blocking, read-only, a fresh local handle per call. Sorted by name, unique.
  [[nodiscard]] virtual std::expected<std::vector<ForeignPackage>, ForeignSourceError> listForeign() const = 0;
};
// aur_status_store.h
enum class AurFileState : std::uint8_t { Absent, Valid, Invalid };
struct AurStatusLoad { std::optional<AurStatus> status; AurFileState state = AurFileState::Absent; };
class AurStatusStore {
 public:
  virtual ~AurStatusStore();
  [[nodiscard]] virtual std::expected<AurStatusLoad, AurStoreError> load() const = 0;      // read-only, any process
  [[nodiscard]] virtual std::expected<void, AurStoreError> save(const AurStatus&) = 0;     // holonight-packaged only
};
```

The GUI holds a `std::shared_ptr<const AurStatusStore>`; `save` is not callable through it (the device of `SnapshotFileReader` and the news store).

### 4.2 `aur-status.json` (schema version 1)

```json
{
  "schemaVersion": 1,
  "linkTemplates": [
    { "label": "View on AUR",   "url": "https://aur.archlinux.org/packages/{name}" },
    { "label": "View PKGBUILD", "url": "https://aur.archlinux.org/cgit/aur.git/tree/PKGBUILD?h={base}" }
  ],
  "packages": [
    { "name": "tool", "classification": "aurUpdate", "installedVersion": "1.0-1", "aurVersion": "1.1-1",
      "maintainer": "alice", "outOfDate": 1764300000, "lastLookupAt": 1764400000 },
    { "name": "gone", "classification": "notFound", "installedVersion": "2.0-1", "lastLookupAt": 1764400000,
      "lastError": "HTTP 503" }
  ]
}
```

- `schemaVersion` (integer) must be 1. Keys are exactly those shown; unknown keys are ignored on read. `classification` is one of the five strings and is absent for an unknown entry; `aurVersion`, `base`, `maintainer`, `outOfDate`, `lastError` are present only when set. Times are integer Unix seconds (compact, no parse ambiguity). The array is sorted by `name`, written compact (no indentation), so output is deterministic.
- **Stale marker.** An entry is stale if and only if `lastError` is present. A separate boolean would only add a way to be inconsistent (G-5). A successful lookup that reaches the entry removes `lastError`.
- **Links.** REQ-F-038 requires the file to store the links, and REQ-NF-003 bounds it at 512 KiB for 1000 entries with 200-byte texts. Per-entry URLs (about 170 bytes) cannot fit (G-3). The two links are stored once as `linkTemplates` produced by `AurSource`; the GUI substitutes `{name}` (percent-encoded) and `{base}` (the entry's `base` when present, else the name). The GUI contains no URL and no AUR host string; the templates reach it as data. `ForeignStatusPresenter` accepts a link only if the substituted URL parses as `https`.
- **Bounds.** `maintainer` is cut to 64 bytes and `lastError` to 160 bytes at a UTF-8 boundary before saving. With compact keys one entry is about 190 bytes plus those two texts, so 1000 entries with both texts at their caps are about 0.41 MB, under 512 KiB with margin (verified by a test with 200-byte inputs, which are cut). The reader rejects a file over 2 MiB, over `kMaxStatusEntries` entries, with a duplicate name, an unknown classification string, a non-integer time, or a missing `name`/`installedVersion`; such a file is `Invalid` and is treated as absent by every reader (the next successful lookup replaces it).
- **Writer.** Only `holonight-packaged` (the `AurLookupRunner`) writes, through `holonight_packages_atomic_file::writeFileAtomically(file, ".aur-status-XXXXXX", bytes, beforeRename)`: `mkstemp`, full write, `fsync`, hook, `rename`, directory `fsync`, temporary file removed on every failure (the sequence of `JsonUpdateSnapshotStore` and the news store). A failed save leaves the previous file byte-identical (REQ-F-020).
- **When it is written.** After each lookup that changed the content, including `lastLookupAt` (a successful lookup always changes it). A failed lookup writes only when the stored `lastError` text of some entry changes or the file was absent or invalid, so a repeated outage does not rewrite the file (the rule of the news store, G-4 there). Disabled runs and `reclassify` runs that change nothing never write (REQ-F-031).

## 5. Interfaces

### 5.1 D-Bus: `org.holonight.Packages1.Sources` (new, OQ-A1, OQ-A2)

`apps/packaged/dbus/org.holonight.Packages1.Sources.xml`, the complete new file (the record for REQ-C-004):

```xml
<!DOCTYPE node PUBLIC "-//freedesktop//DTD D-BUS Object Introspection 1.0//EN"
 "http://www.freedesktop.org/standards/dbus/1.0/introspect.dtd">
<node>
  <interface name="org.holonight.Packages1.Sources">
    <!-- 1: this interface. A client that reads another value treats the interface as absent. -->
    <property name="ProtocolVersion" type="u" access="read"/>

    <!-- One descriptor per source, "repositories" first, then in registration order:
         (id, label, available, unavailable_reason, trust, remote, has_details, can_install,
          trust_notice, updates_note, install_note). trust: "distribution" or "community".
         "repositories" is described here but searched in process by the application: Search and Details
         for it return LocalSource. can_install is false for every source in this version. -->
    <method name="ListSources">
      <arg direction="out" name="sources" type="a(ssbssbbbsss)"/>
    </method>

    <!-- The reply is delayed; clients use a call timeout of at least 20 seconds. Errors (D-Bus error names under
         org.holonight.Packages1.Error): UnknownSource (message "unknown source: <id>"), LocalSource, Disabled,
         Unavailable, InvalidArgument (query shorter than 2 characters), Superseded (a newer Search for the same
         source replaced this call before it started), RateLimited (message "retry-at=<Unix seconds>", then a space
         and the reason when there is one), Network (message: "request timeout", "HTTP <code>",
         "network error: <text>", "redirect rejected", "response larger than <N> MiB"), BadResponse
         ("malformed response: <reason>"), Remote (the source's own error message, for the AUR
         "AUR error: <text>").
         records: (name, id, version, description, status, out_of_date, orphan, installed, trust, rank, links)
         with status "available" or "unavailable" and links as (label, https url). The records arrive ordered by
         rank descending then name. dropped: records the source discarded for a missing Name or Version. -->
    <method name="Search">
      <arg direction="in" name="source" type="s"/>
      <arg direction="in" name="query" type="s"/>
      <arg direction="out" name="records" type="a(sssssbbbsda(ss))"/>
      <arg direction="out" name="dropped" type="u"/>
    </method>

    <!-- The reply is delayed; clients use a call timeout of at least 20 seconds. Errors as for Search, plus
         NoDetails (the source's has_details is false; no request is made) and NotFound (no record has this id).
         extras: (key, label, value) display triples; no logic may read them. -->
    <method name="Details">
      <arg direction="in" name="source" type="s"/>
      <arg direction="in" name="id" type="s"/>
      <arg direction="out" name="record" type="(sssssbbbsda(ss))"/>
      <arg direction="out" name="extras" type="a(sss)"/>
    </method>

    <!-- Emitted once when the availability of any source changed; the payload equals the next ListSources. -->
    <signal name="SourcesChanged">
      <arg name="sources" type="a(ssbssbbbsss)"/>
    </signal>
  </interface>
</node>
```

`apps/packaged/dbus/org.holonight.Packages1.Updates.xml` (changed; the diff is these two hunks):

```xml
    <!-- Informational updates of external sources: source id -> count. A source with no known updates, with no
         successful lookup yet, or that is disabled has no key. Never part of Count (REQ-F-010). -->
    <property name="ExternalUpdates" type="a{su}" access="read"/>
...
    <!-- Emitted once per completed check, success or failure, and once more when ExternalUpdates changes. -->
    <signal name="StatusChanged"/>
```

Properties: `ExternalUpdates` is exported by `UpdatesAdaptor` as `QMap<QString, uint>` (registered with `qDBusRegisterMetaType`) and announced through `PropertiesChanged` on `org.holonight.Packages1.Updates` (the existing `emitPropertiesChanged()` pattern).

**Introspection source.** `SourcesAdaptor` carries `Q_CLASSINFO("D-Bus Introspection", ...)` holding the interface element above verbatim, because Qt cannot derive the out arguments of a delayed-reply slot. The D-Bus test compares members and argument types of the live introspection with the checked-in file (a stricter helper than `membersOf`, which compares names only), so the file and the adaptor cannot drift (REQ-C-004).

**Marshalling.** The structs live in `holonight_packages_sources_protocol` (`sources_wire`): `SourceDescriptorWire`, `RecordWire`, `RecordLinkWire`, `ExtraWire`, `QDBusArgument` operators, `qDBusRegisterMetaType` for each and for the `QList` types, and `toWire`/`fromWire` between the domain types and the wire. Both sides decode through the same code. The library also owns the error mapping (`errorName`, `errorMessage`, `fromDBusError`; an error name outside `org.holonight.Packages1.Error.` is left to the caller, an unknown name under it is `BadResponse`) and the argument builders and decoders of `Search` and `Details` (`searchResultArguments`/`searchResultFromArguments`, `detailsArguments`/`detailsFromArguments`, `descriptorsFromVariant`). A decoder never throws: a wrong field count or signature becomes `BadResponse` in the client.

### 5.2 Protocol version and degradation (OQ-A2, REQ-C-005)

The mechanism is the interface plus a `ProtocolVersion` property (value 1), the helper precedent (F-11). `DBusSourcesClient` reads `GetAll` of the interface when the service owner appears (autoStart false). When Explore opens and no owner exists, it sends one `ListSources` with auto-start enabled (D-21); a failed activation is treated as "no sources service". It treats any of these as "no sources service" with no error text: the owner is absent, the call fails with `UnknownInterface`, `UnknownObject`, `UnknownMethod`, `ServiceUnknown` or a timeout, `ProtocolVersion` is missing or not 1, or `ListSources` returns something that does not decode. `SourceListModel` then holds the synthesised `repositories` descriptor only (`id` "repositories", label "Repositories", trust `distribution`, available, no notices). A service that returns its own `repositories` descriptor replaces it. An older `holonight-packaged` also lacks `ExternalUpdates`; `UpdateStatusClient::apply` reads the key with a default of an empty map, so the Updates page shows the group of no source and no error.

### 5.3 Source port, scheduler and limiter (`src/application`)

```cpp
// remote_package_source.h
using SearchOutcome  = std::expected<holonight_packages_domain::ExternalSearchResult, holonight_packages_domain::SourceError>;
using DetailsOutcome = std::expected<holonight_packages_domain::ExternalDetails, holonight_packages_domain::SourceError>;

using TransportAdmission = std::function<void(std::optional<std::chrono::steady_clock::time_point>)>;

struct InteractivePolicy {                 // applied by the service only to a source whose descriptor says remote
  std::chrono::milliseconds min_spacing{0};      // between the starts of two interactive requests
  std::size_t min_query_length = 0;              // shorter queries are refused with InvalidArgument, no call
};

// The port of every non-local source. All sources are compiled in; AurSource is the only implementation in src and apps
// (REQ-F-003); the fake source is defined under tests/ only.
class RemotePackageSource {
 public:
  virtual ~RemotePackageSource();
  [[nodiscard]] virtual holonight_packages_domain::SourceDescriptor descriptor() const = 0;     // thread-safe snapshot
  [[nodiscard]] virtual InteractivePolicy interactivePolicy() const { return {}; }
  // Both return immediately. `done` is invoked exactly once, queued onto the event loop of `replyContext`'s thread,
  // never from inside the call (REQ-F-002). A disabled or unavailable source completes with the error, makes no request.
  virtual void search(std::string query, QObject* replyContext, std::function<void(SearchOutcome)> done,
                      TransportAdmission admission = {}) = 0;
  virtual void details(std::string id, QObject* replyContext, std::function<void(DetailsOutcome)> done,
                       TransportAdmission admission = {}) = 0;
};
```

`SourceCallScheduler` (plain class, main thread; monotonic clock and a `OneShotTimer` factory injected, one timer per remote source):

```cpp
class SourceCallScheduler {
 public:
  enum class Kind : std::uint8_t { Search, Details };
  using Now = std::function<std::chrono::steady_clock::time_point()>;
  using Start = std::function<void(TransportAdmission)>;
  using Superseded = std::function<void()>;     // sends the Superseded error
  using TimerFactory = std::function<std::unique_ptr<OneShotTimer>()>;
  SourceCallScheduler(Now, TimerFactory);
  // Local source (descriptor.remote == false): start() runs at once, no spacing, no superseding (REQ-F-008).
  // Remote source: one pending slot per (source, kind). A new submit for a filled slot calls the old slot's `superseded`
  // and takes its place. A pending call waits for the prior transport admission or refusal and for min_spacing from
  // the last acknowledged monotonic start. When both slots are pending, the older submission goes first.
  void submit(std::string_view source, Kind, bool remote, std::chrono::milliseconds min_spacing, Start, Superseded);
};
```

REQ-F-027 holds: two searches 100 ms apart start at least `min_spacing` apart and the first (which started at once) is not superseded; A, B, C inside the window give `Superseded` to A and B and one request for C. Details has its own slot because a details request must not be dropped by a search; the spacing is shared, so a request never starts within one second of any other interactive request of the same source. The scheduler never delays lookups; they do not pass through it.

`RequestLimiter` (Qt-free, thread-safe with a mutex, `Clock` injected):

```cpp
struct LimiterRefusal { std::int64_t retry_at; bool backoff; };      // backoff: false means the daily budget
class RequestLimiter {
 public:
  static constexpr std::size_t kDailyBudget = 1000;                  // REQ-NF-002, OQ-A8
  static constexpr std::chrono::hours kBudgetWindow{24};
  static constexpr std::chrono::minutes kDefaultBackoff{15};         // OQ-A6
  static constexpr std::chrono::hours kMaxRetryAfter{24};
  explicit RequestLimiter(std::shared_ptr<Clock>);
  [[nodiscard]] std::expected<void, LimiterRefusal> tryAcquire();    // counts one outbound request on success
  std::int64_t onRateLimited(std::optional<std::chrono::seconds> retry_after);   // HTTP 429 or 503; returns the end (Unix s)
};
```

`tryAcquire` refuses while a back-off runs (`retry_at` = its end) or while the 1000 timestamps of the last 24 h are full (`retry_at` = oldest timestamp + 24 h). Retry-After values are integers in seconds (an HTTP-date is not parsed and gets the default), clamped to 1 s to 24 h. The count is in memory only: a restart of the service resets it (R-8; a persisted counter would be a second file, which REQ-C-006 forbids).

### 5.4 Shared HTTP helper and AUR client (`src/backends`)

**`HardenedHttpGet`** (target `holonight_packages_http_fetch`; a QObject used from the thread that owns it, one request at a time):

```cpp
struct HttpGetOptions {
  QUrl url;                                         // already validated by the caller (override rule or fixed)
  std::chrono::milliseconds timeout;                // one overall deadline from the start (QTimer, not inactivity)
  std::size_t max_bytes;                            // Content-Length plus running count, exactly max passes, +1 aborts
  std::function<bool(const QUrl&)> redirect_allowed;     // news: scheme https; AUR: https and host aur.archlinux.org
  std::vector<std::pair<QByteArray, QByteArray>> extra_headers;   // news: If-None-Match, If-Modified-Since
  QByteArray accept;                                // fixed Accept value
};
enum class HttpFailure : std::uint8_t { None, Timeout, TooLarge, RedirectRejected, Network };
struct HttpResult {
  HttpFailure failure = HttpFailure::None;
  int status = 0;                                   // 0 for file:// success and for network failures
  QByteArray body;
  QByteArray etag, last_modified, retry_after;      // raw header values, empty when absent
  std::string detail;                               // sanitised, at most 160 bytes, no control characters
};
class HardenedHttpGet : public QObject {
  Q_OBJECT
 public:
  explicit HardenedHttpGet(QObject* parent = nullptr);
  void start(HttpGetOptions options);               // file:// URLs are read from disk with the same cap
  void abort();                                     // used by shutdown; finished() is not emitted afterwards
 signals:
  void finished(const holonight_packages_backends::HttpResult& result);   // exactly once per start()
};
```

It owns what `ArchNewsFetcher` owned: the lazy `QNetworkAccessManager`, `User-Agent: holonight-packaged`, `Accept-Encoding: identity`, `Accept-Language: en`, manual cookie control, `UserVerifiedRedirectPolicy` with at most 3 redirects, the deadline timer, the byte cap, `sanitizeDetail`, and `classifyReply`. `resolveUrlOverride(env, variable_name, default_url)` is the generic form of `resolveFeedUrl`: unset or empty gives the default, a set value is accepted only as a `file://` URL or an `http://` URL whose host is `127.0.0.1` or `localhost`, and anything else returns a rejection.

**News refactor (D-2).** `ArchNewsFetcher` keeps its public header, `kArchNews*` constants, `resolveFeedUrl`, `NewsFetchResult`, `news_failure::*` texts and its single-flight queue. Its request building, timer, caps and reply classification are replaced by one `HardenedHttpGet`. `news_failure::kTooLarge` ("response larger than 1 MiB") and the other texts are produced from `HttpFailure` exactly as before. The existing tests `test_holonight_packages_news` run unchanged before and after (the regression guard), and the news SPEC is not edited.

**`AurClient`** (target `holonight_packages_aur`; lives on the AUR worker thread):

```cpp
inline constexpr std::string_view kAurRpcBase = "https://aur.archlinux.org/rpc/v5/";             // REQ-F-044
inline constexpr std::string_view kAurHost = "aur.archlinux.org";
inline constexpr std::string_view kAurOverrideVariable = "HOLONIGHT_PACKAGED_AUR_URL";           // OQ-A4
inline constexpr std::chrono::milliseconds kAurInfoTimeout{10'000};                               // REQ-F-046
inline constexpr std::chrono::milliseconds kAurSearchTimeout{5'000};
inline constexpr std::size_t kAurInfoMaxBytes = 4'194'304;                                        // REQ-F-047
inline constexpr std::size_t kAurSearchMaxBytes = 2'097'152;
inline constexpr std::size_t kAurMaxNamesPerRequest = 150;                                        // REQ-F-023
inline constexpr std::size_t kAurMaxUrlBytes = 8'192;

struct AurBase { QUrl url; std::string rejection; };    // resolveAurBase(env); non-empty rejection: no request is made
[[nodiscard]] bool aurRedirectAllowed(const QUrl&);      // https and kAurHost only
[[nodiscard]] QUrl infoRequestUrl(const QUrl& base, std::span<const std::string> names);
[[nodiscard]] QUrl searchRequestUrl(const QUrl& base, std::string_view keyword);
struct AurClientOptions {
  AurBase base;
  std::chrono::milliseconds info_timeout = kAurInfoTimeout, search_timeout = kAurSearchTimeout;   // injectable
  std::size_t info_max_bytes = kAurInfoMaxBytes, search_max_bytes = kAurSearchMaxBytes;
  std::shared_ptr<RequestLimiter> limiter;               // required
  std::function<bool()> enabled;                        // live settings probe
};
struct AurRequestFailure {
  enum class Kind : std::uint8_t { Disabled, OverrideRejected, RateLimited, Network, BadResponse, Remote };
  Kind kind; std::string text; std::optional<std::int64_t> retry_at;   // retry_at: RateLimited only
};
using AurResult = std::expected<AurParsed, AurRequestFailure>;
class AurClient : public QObject {
  Q_OBJECT
 public:
  explicit AurClient(AurClientOptions, QObject* parent = nullptr);
  void multiinfo(std::vector<std::string> names, std::function<void(AurResult)> done);   // GET info?arg[]=a&arg[]=b
  void info(std::string name, std::function<void(AurResult)> done);                        // GET info?arg[]=name
  void search(std::string_view keyword, std::function<void(AurResult)> done);             // GET search/<kw>?by=name-desc
};
```

- After checking the live opt-in, each request calls `limiter->tryAcquire()`; a refusal completes with `RateLimited` and sends nothing. The request URL is `base + "info?arg[]=" + percent-encoded names` or `base + "search/" + percent-encoded keyword + "?by=name-desc"`. `splitIntoBatches(names)` fills a batch until it holds 150 names or the URL would exceed 7 936 bytes (a 256-byte margin below 8 KiB), whichever comes first.
- Redirects: `redirect_allowed(url)` is always `scheme == https && host == aur.archlinux.org`, in production and under the override. The override never loosens it.
- The AUR opts into completion at headers for 429 and 503, which call `limiter->onRateLimited(Retry-After)` and fail with `retry_at`; any other status other than 200 fails with `"HTTP <code>"`; a transfer failure fails with `"request timeout"`, `"response larger than <N> MiB"`, `"redirect rejected"` or `"network error: <text>"`; a 200 body goes to the parser.
- For a `file://` base URL (tests, integration run) the client reads `<dir>/info.json` for `multiinfo` and `info` and `<dir>/search.json` for `search`, ignoring the names and the keyword (G-6).

**`parseAurResponse`** (`aur_rpc_parser.h`), pure over bytes:

```cpp
enum class AurResponseType : std::uint8_t { Search, MultiInfo };
// AurPackage: every typed field of OQ-A1 (name, version, package_base, description, upstream_url, maintainer, num_votes,
// popularity, out_of_date, first_submitted, last_modified, licenses, depends, make_depends, opt_depends). AurSource maps
// it to ExternalRecord and extras; toAurRecord() gives the lookup's AurRecord.
struct AurParsed { std::vector<AurPackage> packages; std::uint32_t dropped = 0; };
// Either error kind carries the text: AurParseError{AurError, "<AUR error text>"} or AurParseError{Rejected, "<reason>"}.
[[nodiscard]] std::expected<AurParsed, AurParseError> parseAurResponse(const QByteArray& body, AurResponseType expected);
[[nodiscard]] holonight_packages_domain::AurRecord toAurRecord(const AurPackage&);
```

Field types (OQ-A1, REQ-F-048). Top level: a JSON object with `version` integer equal to 5, `type` string, `resultcount` integer, `results` array of objects, and `error` string when `type` is `error`. `type` must be `error`, or the expected one of `search` and `multiinfo`; otherwise it is rejected. Record fields: `Name` and `Version` strings (required), `PackageBase` string, `Description`, `URL` and `Maintainer` string or null, `NumVotes` integer, `Popularity` number, `OutOfDate` integer or null, `FirstSubmitted` and `LastModified` integers, `License`, `Depends`, `MakeDepends`, `OptDepends` arrays of strings; every other key is ignored. Rules:

1. A key that is absent or null is "not set". A required key that is not set drops the record and counts it (REQ-F-050).
2. A key that is set with another type (a number `Version`, a string `resultcount`, an array element that is not a string) rejects the whole response with `"malformed response: <field>"`; the stored status is untouched (REQ-F-048).
3. `type == "error"` gives the `AurError` failure with the AUR `error` text, truncated to 160 bytes (REQ-F-049).
4. A top-level array, a non-object or a non-JSON body is rejected as `"malformed response: not a JSON object"`.

The parser walks `QJsonDocument` with typed accessors and builds the domain records in one pass (no per-field temporaries beyond the value being moved), so REQ-NF-005 has headroom (D-18).

**Record mapping** (`AurSource`): `ExternalRecord{ name, id = name, version, description (empty when null), status Available, out_of_date = OutOfDate set, orphan = Maintainer not set, installed false, trust Community, rank = Popularity, links }`, links `View on AUR` = `https://aur.archlinux.org/packages/<name>` and `View PKGBUILD` = `https://aur.archlinux.org/cgit/aur.git/tree/PKGBUILD?h=<PackageBase or name>` with the name percent-encoded.

**Extras** (OQ-A1, `Details` only; labels are display text, no code reads a key): `maintainer` "Maintainer" (the name, or "Orphan"), `votes` "Votes", `popularity` "Popularity" (two decimals), `first_submitted` "First submitted" (`YYYY-MM-DD`, UTC), `last_modified` "Last modified", `out_of_date` "Out of date" (date; omitted when not flagged), `upstream_url` "Upstream URL" (omitted when empty), `licenses` "Licences", `depends` "Depends", `makedepends` "Make dependencies", `optdepends` "Optional dependencies" (lists joined by ", "; an empty list is omitted), `package_base` "Package base" (only when it differs from the name). Dates are ISO text in UTC, not locale text, because extras are strings.

### 5.5 Lookup runner (`holonight_packages_aur`, on the worker thread)

```cpp
struct AurLookupOptions {
  std::shared_ptr<holonight_packages_domain::ForeignPackageSource> foreign;
  std::shared_ptr<holonight_packages_domain::AurStatusStore> store;
  holonight_packages_domain::VersionCompare compare;                       // alpmVersionCompare in production
  std::function<bool()> enabled;                                           // SourceSettings, atomic
  std::function<std::int64_t()> now;                                       // Unix seconds
};
struct LookupReport { std::map<std::string, std::uint32_t> external_updates; bool wrote = false; std::string detail; };
class AurLookupRunner {                        // not a QObject: AurEngine drives it with AurClient on the same thread
 public:
  [[nodiscard]] static std::vector<std::vector<std::string>> batches(std::span<const std::string> names);   // tested directly
  void run(AurClient&, std::function<void(LookupReport)> done);            // asynchronous: batches go one after another
  [[nodiscard]] LookupReport loadStored() const;                           // counts from the file; no request, no write
  [[nodiscard]] std::optional<LookupReport> reevaluate();                  // D-17
};
```

`run`: (1) `enabled()` false: finish with the stored counts hidden and no write (REQ-F-030, F-031). (2) `foreign->listForeign()` failing: log, finish, no write. (3) Load the previous status (invalid or absent: empty). (4) Names above `kMaxStatusEntries` are not looked up; the report says so in the log. An empty list issues no request and removes stale entries (REQ-F-021 when the list is empty and the previous file had entries). (5) Split into batches (REQ-F-023) and send them one after another; a batch outcome is either the parsed records or the failure text (including `"rate limited until <local time>"` or `"request budget reached"` from a limiter refusal; after a refusal the remaining batches are marked failed without a request). (6) `applyLookup` (domain, pure), save per section 4.2, publish `externalUpdateCounts` with the report. Records are matched to names by exact `Name`; a name found by the last successful lookup and absent from a later successful answer becomes NotFound.

### 5.6 Service wiring in `holonight-packaged`

`AurService` (QObject on the main thread, the pattern of `ArchNewsService`): owns a `QThread` named `aur`, an `AurEngine` moved to it, the `AurSource` facade, and the `RequestLimiter`.

```cpp
class AurService : public QObject {
  Q_OBJECT
 public:
  explicit AurService(AurServiceOptions options, QObject* parent = nullptr);   // starts the thread
  ~AurService() override;                                                       // aborts a request, joins
  [[nodiscard]] std::shared_ptr<holonight_packages_application::RemotePackageSource> source() const;   // the AurSource
 public slots:
  void onCheckStarted();          // queues one lookup; at most one lookup is pending (a second request coalesces)
  void onLocalPackagesChanged();  // D-17, queues reevaluate()
  void publishStored();           // main.cpp, once at start and on enable: counts from the file, no request, no write
 signals:
  void externalUpdatesChanged(const QMap<QString, uint>& counts);          // main thread; empty while disabled
  void lookupFinished(const holonight_packages_aur::LookupReport& report); // logging and tests
};
```

`AurEngine` owns the runner and one `AurClient` on the worker thread. The lookup runner submits its batches sequentially.
Each admitted interactive request has its own hardened GET, so a stalled lookup cannot delay it. All transfers use the
same `RequestLimiter`. The live settings probe runs before acquiring a slot, before approving each redirect, and before
returning an interactive result. `AurSource` sends admissions and results through a service-thread relay. The relay checks
the receiver on that thread and survives until the worker joins. The descriptor reads the watched settings snapshot.
`interactivePolicy()` is `{min_spacing = 1000 ms, min_query_length = 2}`.

As built (T-A13):

- **Trigger.** `AurService::onLocalPackagesChanged` is connected to a new signal, `UpdateMonitor::evaluationFinished`,
  not to `statusChanged` as D-17 says. The monitor emits `evaluationFinished` after every completed local evaluation.
  It emits `statusChanged` only when the repository status differs, so an AUR package upgraded with a helper, which
  leaves the repository updates unchanged, would never be re-evaluated. Tested by
  `UpdateMonitorTest.AnUnchangedStatusStillReportsEachFinishedEvaluation`.
- **Runner.** `AurLookupRunner::reevaluate()` returns nullopt, with no write, in four cases: AUR is disabled (and then
  it does not list packages), the foreign list fails, the file is absent or invalid, or `reclassify` changes
  nothing. Otherwise it saves the status and reports the counts.
- **Engine.** `AurEngine::reevaluate()` emits `reevaluated` only on a change. During a lookup it is deferred and runs
  once after lookup completion. The runner checks the live setting before lookup completion and before either save.
  The store checks it again before atomic replacement. If a save fails, the runner reports the error and publishes
  counts from the retained valid file, or empty counts when there is none. The service publishes empty counts
  while disabled and discards late counts.
- **Tests.** `AurReevaluateTest` also covers a dropped uninstalled package and a change during a lookup.
  `PackagedExternalUpdatesTest.ALocalUpgradeClearsExternalUpdatesWithoutARequest` checks the same over D-Bus.

`SourceRegistry` (main thread): an ordered list `repositories` (a built-in descriptor entry, no search object), then the registered `RemotePackageSource`s. `add(std::shared_ptr<RemotePackageSource>)` is called by `main.cpp` for `AurSource`; a test calls it for its fake. `descriptors()` returns the list; `refresh()` recomputes and, if the list differs from the last one emitted, emits `sourcesChanged(list)` exactly once.

`SourceSettings` (main thread): `bool aurEnabled()` (an `std::atomic<bool>`), `reload()` (re-reads `[aur] enabled` through `packaged_config::aurEnabled`), a `UpdatePathWatcher` on the configuration file whose `reconciled` signal calls `reload()`, and `changed()` emitted only when the value differs. `AurEngine` also reads the file before each outbound request through `reload()`-equivalent `enabled()` (cheap, a few hundred bytes), so a missed watcher event can never cause a request while disabled (D-10). `main.cpp` connects `SourceSettings::changed` to `SourceRegistry::refresh` and to `AurService`, which republishes the counts (empty when disabled, the stored counts when enabled).

`SourcesService` (main thread) implements the three methods in plain C++ over `ReplySink = std::function<void(std::expected<..., SourceError>)>` so the logic is testable without D-Bus:

1. Find the entry; unknown id: `UnknownSource` naming the id. `repositories`: `LocalSource`.
2. `!descriptor.available`: `Disabled` when the source is the AUR and the reason is its disabled reason, otherwise `Unavailable`, with the descriptor's reason as the message (REQ-F-030).
3. `Details` with `has_details` false: `NoDetails`. `Search` with a query shorter than `min_query_length` (trimmed, in UTF-16 code units of `QString`): `InvalidArgument`. No request in any of these cases.
4. Otherwise hand the call to `SourceCallScheduler::submit(...)` (remote sources) or run it directly (local); the `Start` lambda forwards the admission callback to the source.

`SourcesAdaptor` (child of `UpdateStatusService`, `ExportAdaptors`) has slots `ListSources()`, `Search(source, query, const QDBusMessage&)`, `Details(...)` that call `message.setDelayedReply(true)` and return at once; the sink sends `message.createReply(...)` or `createErrorReply("org.holonight.Packages1.Error.<Name>", text)` later (REQ-F-002). `ProtocolVersion` returns 1; `SourcesChanged(descriptors)` is emitted from the registry signal.

`UpdateStatusService::setExternalUpdates(QMap<QString,uint>)` stores the map and, when it differs from the stored one, emits `PropertiesChanged` for `ExternalUpdates` and then `UpdateCheckAdaptor::StatusChanged` (F-3). `UpdatesAdaptor::externalUpdates()` returns it. `Count` and the monitor are not touched (REQ-F-010).

```cpp
// PackagedConfig.h (changed)
// [aur] enabled = true|false. A missing file, key or table is true. A present non-bool value, or an unreadable file, is
// true with a warning in `warning`. Read from the file on every call.
[[nodiscard]] bool aurEnabled(const std::optional<std::filesystem::path>& path, std::string* warning = nullptr);
```

`main.cpp` (changed, after the news block): build `SourceSettings`, `AurStatusStore`, `AlpmForeignPackageSource` (same root, dbpath), `AurService`, `SourceRegistry`, `SourcesService`, `SourcesAdaptor`; connect `UpdateCheckService::checkStarted` to `AurService::onCheckStarted` and `UpdateMonitor::statusChanged` to `AurService::onLocalPackagesChanged`; call `AurService::publishStored()` once so the stored counts reach `ExternalUpdates` before the first check. Without a cache directory there is no `AurService` (the same condition that disables online checks); `Sources` is then still exported with the AUR entry unavailable ("AUR needs a cache directory").

**As built (T-A09).** The shapes above, with these concrete signatures:

- `AurServiceOptions{engine, enabled}`: `engine` is the `AurEngineOptions` (its `lookup.enabled` is `SourceSettings::aurEnabledProbe()`, which re-reads the file on every call, D-10); `enabled` is `SourceSettings::aurEnabledSnapshot()`, the atomic flag the `AurSource` descriptor reads. `publishStored()` posts `AurEngine::loadStored()`, which answers through the engine signal `storedLoaded(LookupReport)`. `onLocalPackagesChanged()` arrives with `reevaluate()` in T-044.
- `SourcesService(SourceRegistry*, SourceCallScheduler::TimerFactory)`; its sinks are `std::function<void(SearchOutcome)>` and `std::function<void(DetailsOutcome)>`. A refusal is delivered at once; a source result arrives later through the source's queued completion.
- `SourcesAdaptor(QObject* parent, SourcesService*, SourceRegistry*, ConnectionGetter)`: the getter returns the connection that carries the delayed replies (`UpdateStatusService::connection()`). Its introspection literal is generated by CMake from the checked-in XML (the pattern of `apps/helper`).
- `SourceRegistry::find(id)` returns null for `repositories` and for an unknown id; `refresh()` compares with the list at the last emission or registration.

### 5.7 GUI components (`apps/packages/app`)

Explore activates the service after its component is ready and the workspace selects the page. An empty or too-short
query clears the selected record, stops the details timer, and invalidates outstanding details. Remote name, description
and version tooltips use plain text in both styles.


| Class | Responsibility |
|---|---|
| `SourcesClient` (port, QObject) | `descriptors()`, `serviceReachable()`, `search(source, query) -> quint64 token`, `details(source, id) -> quint64 token`; signals `descriptorsChanged`, `searchFinished(token, expected<ExternalSearchResult, SourceError>)`, `detailsFinished(token, ...)`. Tests use a fake. |
| `DBusSourcesClient` | Follows `UpdateStatusClient` (`DBusOwnerTracker`, GetAll, `SourcesChanged` subscription); asynchronous calls with a 20 s timeout and `setAutoStartService(false)`, except the single activating `ListSources` when Explore opens (D-21); decodes with the shared protocol lib; maps a D-Bus error name to `SourceErrorCode` and parses `retry-at=<n>`. Section 5.2 for degradation. |
| `SourceListModel` | `QAbstractListModel` over descriptors, roles `sourceId`, `label`, `available`, `unavailableReason`, `trust`, `remote`, `hasDetails`, `canInstall`, `trustNotice`, `updatesNote`, `installNote`. Built from the client; always contains `repositories` first. |
| `RemoteResultsModel` | `QAbstractListModel` for one result set: `setResult(ExternalSearchResult, query, label)` sorts with `sortRecordsByRank`, keeps at most 250 rows, publishes `totalCount`, `capText` ("Showing 250 of N — refine your search" only when N > 250), roles `name`, `version`, `description`, `trust`, `sourceLabel`, `outOfDate`, `orphan`, `installed`, `links`, `recordId`. The Installed marker is `record.installed` or, for `trust == community`, a name in the local foreign set (OQ-A5). |
| `ExploreSourcesController` | QML-facing glue. Observes `ExploreModel::searchTextChanged`. Properties: `sources`, `currentSource`, `localSelected`, `results`, `state`, `stateText`, `retryAtText`, `trustNotice`, `installNote`, `currentRecord`, `facts`. Invokables: `select(id)`, `retry()`, `selectRow(row)`, `openLink(url)`. Keeps `QHash<QString, SourceResults>` (query, records, state) so the last result set of each source survives the selector. |
| `AurStatusReader` | Read-only view of `aur-status.json`, the pattern of `SnapshotFileReader` (const store, `QFileSystemWatcher` on the file and its directory, debounce, load on a worker, signal when the content changed). |
| `ForeignStatusPresenter` | Pure presentation over `AurStatusReader`, `SourceListModel` (is `aur` available) and the local package versions: label, status text, maintainer row, out-of-date row, last-lookup row, links (section 8). It reads the cache only and never calls a client (REQ-F-033). |
| `ExternalUpdatesModel` | One row per source with a non-zero count in `UpdateStatusClient::externalUpdates()`: `sourceId`, `label`, `count`, `note` (the descriptor's `updatesNote`), `stale`, `staleText`, `items` (name, installed version, AUR version, read from the status file). No action role exists. |
| `LinkOpener` | `openIfHttps(QUrl)`: opens through `QDesktopServices::openUrl` (injectable for tests) only if the scheme is `https` and the host is non-empty; makes no request (REQ-F-038). It duplicates the three-line check of `AdvisorReportView::isOfferableLink` rather than coupling the Explore page to the advisor. |
| `InstalledPackagesModel` (changed) | New roles `OriginLabelRole` ("AUR", "Foreign", "") and `ForeignStatusRole` (`QVariantMap`), set through `setForeignStatus(ForeignStatusPresenter*)`; new `foreignNames()` accessor and `statusChanged` already exists. `SourceLabelRole` is untouched. |
| `UpdateStatusClient` (changed) | `apply()` reads `ExternalUpdates` (default empty), exposes `externalUpdates()` and `externalUpdatesChanged()`; `UpdateStatusPresentation` and `badgeText` are unchanged. |

`ExploreModel` is **not changed**. It remains the in-process searcher of `repositories` with its 150 ms debounce (REQ-F-042). While a remote source is selected its local index is still searched when the shared text changes (about 1 ms, no I/O); the QML shows the remote branch.

As built (T-A10):

- `SourcesClient` has `activate()` (the page was opened) instead of `serviceReachable()`. An absent or older service
  shows as an empty `descriptors()`. `DBusSourcesClient` takes an injectable `Sender` so tests can record each
  message and its auto-start flag. It reads `ProtocolVersion` with GetAll before `ListSources`. A reply is dropped
  when the owner generation has changed.
- `RemoteResultsModel::setResult(result, label)` takes no query; the controller keeps the query of each source.
  `setLocalForeignNames()` is fed from `InstalledPackagesModel::foreignNames()` whenever the installed list loads.
- `ExploreSourcesController(client, opener, Timing{400 ms search debounce, 250 ms details delay})`:
  - `PackagesApplication` connects `ExploreModel::searchTextChanged` to `setQuery`.
  - The controller owns the `SourceListModel` and the `RemoteResultsModel`.
  - It adds the properties `currentLabel`, `errorMessage`, `detailsLoading` and the invokable `activate()`.
  - Its states are `Idle`, `TooShort`, `Loading`, `Results`, `NoMatches`, `Error` and `RateLimited`.
  - A reply carrying a stale token, or `Superseded`, changes nothing.
  - Facts are kept per record id for the shown result set.
  - A selected source that disappears or becomes unavailable falls back to `repositories`.
- `ForeignStatusPresenter::status(name, local_version)` returns a map with these keys: `originLabel`, `statusText`,
  `maintainerText`, `outOfDateText`, `lastCheckedText`, `stale` and `links`.
- `ExternalUpdatesModel::setStatus` and `ForeignStatusPresenter::setStatus` are fed by `AurStatusReader::statusChanged`.
- `PackagesApplication` constructs and owns these objects and passes `exploreSources`, `externalUpdates` and
  `linkOpener` to the QML root (T-A11).
- `ExploreView.qml`, not C++, forwards `ExploreModel::searchText` to `setQuery` and calls `activate()` when the page
  is shown, so the QML debounce test covers the real path.
- `externalUpdates()` and `externalUpdatesChanged` live on `UpdateStatusPresentation`, so `ExternalUpdatesModel`
  takes the presentation (no D-Bus type) and the runtime fake status can drive it.
- The controller also exposes `currentRow`, for the row highlight and the details panel.
- `test_runtime_controls` compiles `SourceListModel`, `ForeignStatusPresenter` and `LinkOpener`, because they are
  needed by `InstalledPackagesModel`.

### 5.8 QML (generic, no AUR text; `import QtQuick.Controls as Controls`, qualified)

- `ExploreView.qml`: new optional `property ExploreSourcesController sourcesController: null`. With it null the page is exactly as today. With it set, `ExploreSourceSelector` is shown above the search field; when `!sourcesController.localSelected` the remote branch replaces the local results `GridLayout` (the local one is `visible: localSelected && state === Results`).
- `ExploreSourceSelector.qml`: a `Flow` of `HnListDelegate` chips over `sourcesController.sources` (the pattern of `InstalledFilterTabs.qml`), `enabled` from `available`, a `Controls.ToolTip` with `unavailableReason`, one chip per descriptor in model order. A new source appears with no QML edit (REQ-F-034).
- `ExploreRemoteTable.qml` and `ExploreRemoteRow.qml`: common columns Package (generic icon, name, description), Version, Source (a `PackageOriginBadge` coloured by `trust`), Status markers (`HnStatusIndicator`: "Out of date", "Orphan", "Installed"), then the cap footer `Controls`-free `HnLabel`. `PackageOriginBadge` gets an optional `property string trust: "distribution"`; `"community"` uses `HoloniightPalette.warning` instead of `accentCyan`, the default behaviour is unchanged. Horizontal scroll of the table and independent vertical scroll of list, details and page are kept as in `ExploreTable.qml` (the runtime test of scroll ends is extended).
- `ExploreRemoteDetails.qml`: `PackageDetailFrame` with `PackageDetailContent` (`showActions: false`) and a facts `Column` from `sourcesController.facts` (label/value rows, plain text), one `Controls.Button` per link, and the `installNote` `HnLabel` in place of an action. The trust notice is an `UpdatesInlineNotice` above the table, outside the scrolled list, so it stays visible while scrolling (REQ-F-039).
- `ExploreRemoteStates.qml`: five `HnEmptyState`/`HnLoadingState` items, one per state, exactly one visible, plus a retry `Controls.Button` in the error state.
- `UpdatesView.qml`: new optional `property ExternalUpdatesModel externalUpdates: null`; `ExternalUpdateGroups.qml` is placed below the `Item` that holds the table and states, capped in height and scrollable, hidden when the model is empty or null. Each group: label with count, note, optional stale line, the item list; no button.
- `PackageDetailPanel.qml`: for a foreign package adds `ForeignStatusSection.qml` (status line, maintainer or "Orphan", out-of-date date, last lookup with stale text, link buttons) through `extraSections`; `PackageTableRow.qml` and `PackageDetailHeader.qml` show `originLabel` when non-empty (new `required property string originLabel`; the role always exists in `InstalledPackagesModel`).
- All AUR strings render through `HnLabel { rawText: ... }`, which is plain text; no `textFormat: Text.RichText` or `Text.StyledText` appears (REQ-F-052, policy S-007).
- `WorkspaceWindow.qml`: three new optional properties (`exploreSources`, `externalUpdates`) forwarded to the pages; the existing required set is unchanged.

As built (T-A11):

- `ExploreSourceSelector` wraps each `HnListDelegate` chip in an `Item`. The wrapper carries the hover handler and
  `toolTipText`, because a disabled chip receives no hover. A caption below the selector repeats each unavailable
  reason, so "AUR is disabled" is visible text (REQ-F-031).
- Remote result columns live in `ExploreRemoteColumns.qml`. The state items of `ExploreRemoteStates.qml` show the
  controller's `stateText` only while visible.
- Every remote and status part of `ExploreView` and `UpdatesView` is behind a `Loader` that is active only with its
  optional object. A null object therefore causes no binding warnings.
- `ForeignStatusSection` reads the `foreignStatus` map and opens links through `LinkOpener`; `PackageDetailHeader` and
  `PackageDetailContent` gained optional `originLabel` and `trust`.
- The `RuntimeControls` fixture moved to `tests/runtime/runtime_workspace.h`, with two hooks: `installedPackages()`
  and `prepareInstalled()`. `runtime_external_sources.h` adds the `FakeSourcesClient`, controller, presenter and
  recording opener.
- The repositories-mode check allows the pre-existing scope note "AUR and local-only packages are not covered"
  (REQ-F-042).

## 6. Data flow

### 6.1 Periodic check or CheckNow: lookup

```
 UpdateCheckScheduler / UpdateCheckAdaptor::CheckNow
   -> UpdateCheckService::handleRequest (cooldown, join, capability) -> beginCheck
        -> emit checkStarted(origin)                                      (main thread)
        -> QtConcurrent::run(checker->checkForUpdates ...)                (existing; never waits for AUR or news)
   AurService::onCheckStarted -> queued -> AurEngine::runLookup           (AUR worker thread)
     enabled?                no  -> finish, nothing written, counts hidden                       [REQ-F-030, F-031]
     listForeign() (alpm, read-only)  -> names (sorted, unique, <= 4000)
     for each batch of <= 150 names / <= 7.9 KiB URL, one after another:
        limiter.tryAcquire ->  refused: batch fails ("request budget reached" / "rate limited until ...")  [NF-002, F-051]
        AurClient GET info?arg[]=...  (10 s deadline, 4 MiB cap, https + aur.archlinux.org redirects only)
          200 + parse ok -> records    429/503 -> limiter.onRateLimited(Retry-After), batch fails
          other failure  -> batch fails with its text                                          [F-044..F-049]
     applyLookup(previous, foreign, batches, now, compare)  (pure; stale rules, NotFound, drop uninstalled)
     JsonAurStatusStore::save (atomic; skipped for an unchanged failure)
     emit report -> main thread: UpdateStatusService::setExternalUpdates -> PropertiesChanged + StatusChanged
```

The repository check and the lookup share no state, no lock and no signal path back (REQ-F-024): the check result signal cannot wait for AUR, and an AUR stall changes neither `Count` nor the check status. A second `checkStarted` while a lookup runs sets one "pending" flag and a single follow-up lookup runs after the first (never a queue of N, never concurrent lookups).

### 6.2 Interactive search

```
 user types in HnSearchField -> ExploreModel::searchText -> ExploreSourcesController (remote source selected)
   trimmed length 0     -> state Idle (hint)                      no call
   trimmed length 1     -> state TooShort at once                 no call              [REQ-F-025]
   length >= 2          -> 400 ms single-shot timer restarts on every change; on expiry:
                             same query as the stored result of this source -> show it, no call
                             else state Loading, DBusSourcesClient::search(source, query) -> token
   packaged main thread: SourcesAdaptor::Search(message) -> setDelayedReply(true), return           [REQ-F-002]
        SourcesService: checks (section 5.6) -> SourceCallScheduler::submit(source, Search, remote, 1000 ms, start, superseded)
        start at once if >= 1 s since the previous interactive start, else when the timer fires; a newer submit replaces a
        waiting one, whose superseded() sends the Superseded error                                    [REQ-F-027]
        AurSource::search -> AUR thread: limiter.tryAcquire -> GET search/<kw>?by=name-desc (5 s, 2 MiB)
        parse -> sortRecordsByRank -> queued back to the main thread -> sink -> reply a(...) + dropped
   GUI: reply with the current token -> RemoteResultsModel::setResult (sort, cap 250), per-source store,
        state Results / NoMatches;  error -> Error, RateLimited(retry-at), or ignored when Superseded or stale token
```

No cache exists in the service (REQ-F-028): the same query twice is two requests. The GUI keeps the last result set of each source in memory while the page exists and writes nothing. Switching the selector back shows the stored set when its query equals the current trimmed text, without a call. If the text changed in between, the normal rule runs (the debounced search of the selected source); this is the reading of "user action" (G-7).

### 6.3 Details of a result row

Selecting a row starts a 250 ms timer; on expiry the controller calls `Details(source, id)` unless it already holds details for that id in the current result set (kept in memory, dropped when the result set is replaced, so arrow-key browsing does not spend budget twice). The details request is an info request (10 s, 4 MiB), goes through the same scheduler (its own slot), and fills `facts`. Until it arrives the panel shows the typed fields of the search record and "Loading details…". A `Superseded` or stale reply is ignored.

### 6.4 Configuration change

```
 packages.toml edited -> UpdatePathWatcher (debounced) -> reconciled -> SourceSettings::reload()
   value differs?  yes -> atomic flag set, changed() -> SourceRegistry::refresh() -> descriptors differ -> sourcesChanged (once)
                                                    -> SourcesAdaptor emits SourcesChanged(list)  (== next ListSources)
                                                    -> AurService republishes ExternalUpdates (empty when disabled)
   GUI: DBusSourcesClient updates SourceListModel; a selected source that became unavailable falls back to repositories
```

While disabled, `aur-status.json` is never opened for writing (REQ-F-031) and `Search`, `Details` return `Disabled` with the reason "AUR is disabled".

### 6.5 Updates and Installed pages

- `UpdateStatusClient` reads `ExternalUpdates` with each `PropertiesChanged`; `ExternalUpdatesModel` joins it with the descriptors (label, note) and the status file (items). `Count`, the badge and "Update system…" use only repository values (REQ-F-010). An absent key (never looked up, disabled, zero) yields no group.
- `AurStatusReader` reloads when the cache changes. Installed reads `[aur] enabled` through the shared settings target before presenting cached records and uses `UpdatePathWatcher` for live edits. Disabled status hides cached links without activating the service. `InstalledPackagesModel` asks `ForeignStatusPresenter` per foreign package: `OriginLabelRole` is "AUR" when the entry's classification is AurUpdate, UpToDate, InstalledNewer or Development, "Foreign" otherwise (NotFound, unknown, no entry, AUR disabled, or no file) (REQ-F-032).

## 7. Threading

| Thread | Work |
|---|---|
| `holonight-packaged` main | `UpdateCheckService`, `SourceRegistry`, `SourcesService`, `SourceCallScheduler` (timer), `SourceSettings`, the D-Bus adaptors, `UpdateStatusService`. Never blocked by a request or a parse (REQ-F-002). |
| AUR worker (`QThread` "aur", owned by `AurService`) | `AurEngine`: `QNetworkAccessManager`, deadline timers, `parseAurResponse`, `applyLookup`, the foreign-list read (alpm, read-only), status load and atomic save. One event loop; lookups and interactive requests interleave because every request is asynchronous. |
| news worker | unchanged. |
| GUI main | models, controller, `DBusSourcesClient` (async calls). |
| GUI worker (`QtConcurrent`) | `AurStatusReader` file read, as `SnapshotFileReader`. |

Shutdown: `~AurService` interrupts the thread, deletes the engine on its thread (its destructor aborts a request in flight and drops pending replies), quits and joins (the pattern of `~ArchNewsService`). Replies still pending at shutdown are not sent.

## 8. Texts and failure vocabulary (OQ-A11)

Every stored or shown failure text comes from one function in `aur_client.cpp`, so tests and screens share a vocabulary: `"request timeout"`, `"HTTP <code>"`, `"network error: <detail>"` (control characters removed, at most 160 bytes), `"response larger than 4 MiB"` / `"response larger than 2 MiB"`, `"redirect rejected"`, `"malformed response: <reason>"`, `"AUR error: <text>"` (the AUR's `error` field), `"AUR URL override rejected"`, `"request budget reached"`, `"rate limited until <local time>"`. The stored text never contains a body or a header value other than the AUR's own `error` string.

**Descriptor texts** (produced by `AurSource`, the only place they exist): label "AUR"; unavailable reason "AUR is disabled" (or "AUR needs a cache directory"); trust notice "AUR packages are user-produced build recipes. They are not reviewed by Arch Linux. Review the PKGBUILD before building."; updates note "Not part of Update system…. Update these with an AUR helper such as yay."; install note "Installing from the AUR is not supported yet. Use an AUR helper.". The `repositories` descriptor has label "Repositories" and no notices.

**Explore states** (`%1` is the source label, `%2` the trimmed query):

| State | Text | Extra |
|---|---|---|
| Idle | "Enter a search term to search %1." | |
| Query too short | "Enter at least 2 characters to search %1." | |
| Loading | "Searching %1…" | indeterminate bar |
| Error | "Couldn't search %1" and the message ("request timeout", "HTTP 500", "AUR error: Too many package results. Refine your search.") | "Retry" button |
| Rate-limited | "%1 is limiting requests. Try again after %3." (`%3` the local time of `retry-at`, `QLocale::ShortFormat`) | |
| No matches | "No packages match '%2' in %1." | |
| Results footer | "Showing 250 of N — refine your search" (exact, with the em dash, only when N > 250) | |
| Details loading | "Loading details…" | |

**Foreign package status** (REQ-F-033), from the entry and the local version:

| Entry | Status line |
|---|---|
| AurUpdate | "Update available 1.0-1 → 1.1-1" (installed, then AUR version) |
| UpToDate | "Up to date" |
| InstalledNewer | "Installed version newer" |
| Development | "Development package, not compared" |
| NotFound | "Not found in AUR" |
| unknown or no entry, AUR enabled | "Not checked yet" |
| AUR disabled | "AUR is disabled" |
| stored `installed_version` differs from the local version | "Installed version changed since the last lookup" |

Further rows: "Maintainer: alice" or "Orphan"; "Out of date since <local date>" when set; "Last checked: <local date and time>"; when stale: "Last checked: <time> (may be out of date: <lastError>)"; for an unknown entry with an error: "Not checked: <lastError>". The Updates group, when any shown item is stale, adds "Some AUR data may be out of date: <lastError>".

## 9. Security and robustness

- **Transport.** The production base is the constant `kAurRpcBase`. Redirects: only `https://aur.archlinux.org` (never loosened by the override), at most 3. TLS is the platform default (no pinning).
- **Override (OQ-A4, D-6).** `HOLONIGHT_PACKAGED_AUR_URL` is honoured in every build and only for `file://` or `http://127.0.0.1|localhost`; anything else, including the production URL itself, is rejected with `"AUR URL override rejected"` and no request (REQ-F-045). It is logged once with `qWarning` when set. Not compiling it out follows the news decision: `check:integration` and the manual gate run Release-staged binaries.
- **Request content.** Only the foreign package names (lookups) or the typed query (search) leave the machine, plus the fixed headers of `HardenedHttpGet`. No cookie, no identifier, no host data. This disclosure is the default and is documented (R-1, REQ-C-012).
- **Response bounds.** 4 MiB info and 2 MiB search, from `Content-Length` and from the running count (chunked bodies); identity encoding only (no decompression bomb); strict types; `Name` and `Version` required; every string is treated as plain text; the AUR `error` text is cut at 160 bytes before display.
- **Stored data trust.** `aur-status.json` is written by the user's own service and is still strictly validated on read (size, entry count, schema, types). Links are substituted from templates and shown only if the result parses as `https`; `LinkOpener` checks the scheme again.
- **Plain text.** No AUR string is rendered as rich text and no link inside a description is activated; the only clickable URLs are the buttons built from typed `links`.
- **No privilege.** The helper and `src/transaction` are untouched and have no network code (policy S-008).

## 10. Performance (D-18)

- REQ-NF-001: `RemoteResultsPerfTest` builds the model for a 250-row fixture reply five times (sort, cap, `setResult`, one pass over every role of every row) and fails when the median exceeds 50 ms. It is a ctest in `test_holonight_packages`.
- REQ-NF-005: `AurParserPerfTest` parses a generated 4 MiB `multiinfo` fixture (about 4 000 records) five times through `parseAurResponse` and fails when the median exceeds 200 ms. It is a ctest in `test_holonight_packages_aur`.
- Both run in every configuration. T-A06 measures Debug and Release first; if the Debug median misses, the threshold is relaxed only with a recorded reason in the SPEC decision log, as the SPEC allows, never by skipping the test.

## 11. Test plan

### 11.1 Support code and executables

New support: `tests/support/aur_fixtures.h` (multiinfo and search JSON builders, oversize and malformed body builders, `FakeForeignSource`, `InMemoryAurStatusStore`, `FakeRemoteSource` with scripted outcomes, call log and start times; the fake is defined here, under `tests/`, REQ-F-003); `tests/fixtures/aur/` (`multiinfo-small.json`, `search-small.json`, `error-incorrect-api.json`, `array-top-level.json`, `type-unknown.json`, `resultcount-string.json`, `version-number.json`, `missing-version.json`, `lookup-4mib.json` generated at test time, `info.json` and `search.json` for `file://`). `LoopbackFeedServer` is reused with the additive `received_at_ms` field (F-10). No test contacts `aur.archlinux.org` (REQ-C-007).

| Executable | Change | Contents |
|---|---|---|
| `test_holonight_packages_checks` | changed | `tests/domain/external_source_test.cpp`, `tests/domain/aur_classify_test.cpp` (fake comparator, table of suffixes, merge, stale rules), `tests/application/source_call_scheduler_test.cpp`, `tests/application/request_limiter_test.cpp` (both with `FakeClock`), `tests/persistence/json_aur_status_store_test.cpp`. Stays libalpm-free and QtDBus-free. |
| `test_holonight_packages_news` | unchanged | the regression guard of the news refactor. |
| `test_holonight_packages_aur` | new (`tests/aur/`) | `hardened_http_get_test.cpp`, `aur_parser_test.cpp` (incl. perf gate), `aur_client_test.cpp`, `aur_lookup_test.cpp` (with `alpmVersionCompare`), `aur_source_test.cpp`, `aur_override_test.cpp`. Links `holonight_packages_aur`, `holonight_packages_aur_status_store`, `holonight_packages_backends`, GTest, `Qt6::Test`. |
| `test_holonight_packages` | changed | `tests/backends/alpm_version_compare_test.cpp`, `alpm_foreign_package_source_test.cpp`; `tests/packaged/packaged_sources_dbus_test.cpp` (private bus, `FakeRemoteSource` plus the real `AurSource` on loopback), `packaged_aur_test.cpp` (periodic and `CheckNow` counts, disabled, isolation, stalled server), `source_settings_test.cpp`, `packaged_external_updates_test.cpp`; additions to `packaged_config_test.cpp`; `tests/apps/remote_results_model_test.cpp` (incl. perf gate), `explore_sources_controller_test.cpp`, `explore_sources_view_test.cpp` (QML debounce), `source_list_model_test.cpp`, `dbus_sources_client_test.cpp`, `foreign_status_presenter_test.cpp`, `external_updates_model_test.cpp`, `link_opener_test.cpp`; an addition to `installed_packages_model_test.cpp`; an addition to `tests/application/advisor_service_test.cpp`. |
| `test_runtime_controls` | changed | `tests/runtime/test_explore_sources.cpp` (class `RuntimeExploreSources`), `test_installed_aur.cpp` (`RuntimeInstalledAur`), `test_updates_external.cpp` (`RuntimeUpdatesExternal`); the new GUI sources are added to its source list (F-9). Data: `MockPackageSource` with the real `InstalledPackagesModel`/`InstalledPackagesFilterModel`, `FakeSourcesClient`, a fixture `aur-status.json`. Run in `runtime_controls_Holonight` and `runtime_controls_Fusion`. No `QTest::mouseClick`, `QTest::keyClick` or `forceActiveFocus` (REQ-C-009): states and selections are set through the controller and model APIs and signals. |
| ctest `aur_not_in_gui` | new | the `news_fetcher_not_in_gui` pattern: the GUI binary contains none of `AurClient`, `HardenedHttpGet`, `rpc/v5`, `aur.archlinux.org`; the service binary contains them. |

### 11.2 Mapping of the acceptance set

| # | Acceptance point | Where |
|---|---|---|
| 1 | Source seam (F-001, F-003..F-009) | `PackagedSourcesDbusTest.*` with the fake second source, `SourcesServiceTest.*`, policy S-001..S-003, `RuntimeExploreSources.*Fake*` |
| 2 | Updates (F-010..F-013) | `PackagedExternalUpdatesTest.*`, `RuntimeUpdatesExternal.*` in both styles |
| 3 | Classification (F-014..F-021) | `AurClassifyTest.*` (table), `AlpmVersionCompareTest.*`, `AurLookupTest.*`, `JsonAurStatusStoreTest.*` |
| 4 | Lookup timing (F-022..F-024) | `PackagedAurTest.*` with the loopback server |
| 5 | Search (F-025..F-028) | `ExploreSourcesViewTest.*` (QML), `SourceSchedulerTest.*`, `PackagedSourcesDbusTest.*`, `RuntimeExploreSources.SwitchingBack*` |
| 6 | Opt-out and Installed (F-029..F-033) | `PackagedAurTest.Disabled*`, `ForeignStatusTest.*`, `RuntimeInstalledAur.*` |
| 7 | Explore (F-034..F-043) | `RuntimeExploreSources.*`, `RemoteResultsTest.*` |
| 8 | Hardening (F-044..F-052) | `AurClientTest.*`, `AurParserTest.*`, `AurOverrideTest.*`, `HardenedHttpGetTest.*` |
| 9 | Integration and release (C-010, C-011) | `task check`, `task check:integration`, the manual gate (section 11.5) |

### 11.3 Policy rules (`scripts/check-layering.py`, new, with fixtures in `tests/policy/test_layering_policy.py`)

| Rule | Check |
|---|---|
| S-001 | `QNetwork`, `aur.archlinux.org`, `rpc/v5`, `AurClient`, `HardenedHttpGet`, `holonight_packages_aur\b`, `HOLONIGHT_PACKAGED_AUR_URL` do not appear in `apps/packages`, `src/application`, `src/advisor`, `src/platform`, `qml` (REQ-F-001). |
| S-002 | `QPluginLoader`, `dlopen`, `QLibrary` do not appear in `src`, `apps` (REQ-F-003). |
| S-003 | A class that derives from `RemotePackageSource` appears only in `src/backends/**/aur_source.*` under `src` and `apps`, and in `tests/` (REQ-F-003). |
| S-004 | The extra labels of section 5.4 (`"Maintainer"`, `"Upstream URL"`, ...) appear in `src/backends/**/aur_source.*` only inside the extras builder file; they do not appear in `apps/packaged`, `src/application`, `src/advisor`, `apps/packages/qml`, `qml` (REQ-F-007). |
| S-005 | Test sources contain `aur.archlinux.org` only in `tests/fixtures/aur`, in the REQ-F-044 test that records the request URL without sending it, and in assertions about the default URL (REQ-C-007). |
| S-006 | `qml` has no `Install` action bound to a non-local source and no button whose text contains `Install` in `ExploreRemote*.qml` (REQ-F-040). |
| S-007 | `textFormat: Text.RichText`, `Text.StyledText`, `TextEdit.RichText` do not appear in `qml/explore`, `qml/updates`, `qml/packages` (REQ-F-052). |
| S-008 | `aur`, `AurStatus`, `ExternalUpdates`, `QNetwork`, `rpc/v5` do not appear in `apps/helper`, `src/transaction`, `src/helper_protocol` (REQ-C-003). |
| S-009 | `src/domain/include/holonight_packages_domain/package.h` and `apps/packages/app/InstalledPackagesFilterModel.{h,cpp}` have no change against the base commit (`check_against_base`) (REQ-F-032). |
| F-007 (changed) | `alpm_pkg_vercmp` is also allowed in `src/backends/src/alpm_version_compare.cpp`. |

As built (T-A12):

- S-003 matches class heads (`class X : ... RemotePackageSource`), so `shared_ptr<RemotePackageSource>` members of
  the registry and the service do not count as implementations.
- S-004 lists only the AUR-specific labels ("Votes", "Popularity", "First submitted", "Last modified", "Upstream URL",
  "Licences", "Make dependencies", "Package base") and their keys. "Maintainer", "Out of date", "Depends" and
  "Optional dependencies" are also ordinary UI texts, so they are not listed. The scanned directories are
  `apps/packaged`, `src/application`, `src/advisor`, `apps/packages` and `qml`.
- S-005 matches the RPC endpoint (`aur.archlinux.org/rpc`, `kAurRpcBase`) outside `EXPECT`/`ASSERT` lines, like N-004.
  Web links (`packages/`, `cgit/`) are browser targets that tests hand to a recording opener; they are never fetched.
  Two more files may name the endpoint: `tests/aur/aur_lookup_test.cpp`, which measures the production URL length
  without a request, and `tests/aur/aur_override_test.cpp`, which shows that the production URL is refused as an
  override without a request.
- S-006 scans `qml/explore/ExploreRemote*.qml` for an "Install" text, `actionKind: "install"`, `showActions: true`,
  `transactionController` and `requestInstall`. The "Installed" marker does not match.
- S-009 is part of `--base`. Run with `--base`, the older rules Y-004 (transaction-history: `apps/packaged` unchanged)
  and F-040 (online check: the Updates block byte-identical) also fire, because this change adds files to
  `apps/packaged` and the `ExternalUpdates` property, as REQ-C-004 allows. Neither `task layering-check` nor ctest
  passes `--base`.
- The four D-Bus tests named in 11.4 (`PackagedSourcesDbusTest.SearchReturnsTheFakeSourcesTypedRecords`,
  `.AurDetailsReturnCommonFieldsAndTheOq1Extras` and `.DisabledSearchAndDetailsReturnDisabledAndListSourcesGivesTheReason`, and
  `PackagedExternalUpdatesTest.TheUpdatesInterfaceHasExactlyTheRecordedMembers`) were added in T-043. `typedMembersOf` moved
  into `packaged_sources_rig.h`. `AurReevaluateTest` is T-044.

### 11.4 Traceability: REQ -> component -> test

Suites: `AurParserTest`, `AurClientTest`, `AurOverrideTest`, `HardenedHttpGetTest` (all in `test_holonight_packages_aur`), `AurLookupTest`, `AurSourceTest`; `AurClassifyTest`, `SourceSchedulerTest`, `RequestLimiterTest`, `AurStatusStoreTest` (checks); `PackagedSourcesDbusTest`, `PackagedAurTest`, `PackagedExternalUpdatesTest`, `SourceSettingsTest`, `SourcesServiceTest`, `AlpmVersionCompareTest`, `RemoteResultsTest`, `RemoteResultsPerfTest`, `ExploreSourcesTest`, `ExploreSourcesViewTest`, `DBusSourcesClientTest`, `ForeignStatusTest`, `ExternalUpdatesModelTest` (`test_holonight_packages`); `RuntimeExploreSources`, `RuntimeInstalledAur`, `RuntimeUpdatesExternal` (`test_runtime_controls`).

| REQ | Component | Test (proposed name) |
|---|---|---|
| F-001 | GUI has no network code | policy S-001, ctest `aur_not_in_gui`, `ExploreSourcesTest.PopulatingFromTheListSourcesFixtureMakesNoRequest` (server records zero) |
| F-002 | `SourcesAdaptor`, `SourcesService`, `AurEngine` | `SourcesServiceTest.SearchReturnsWithoutAReplyAndRepliesFromTheCompletion`, `PackagedSourcesDbusTest.UpdatesPropertyIsReadWithinASecondDuringAStalledSearch` |
| F-003 | `RemotePackageSource`, registry | policy S-002, S-003 |
| F-004 | `SourcesService::listSources`, `AurSource::descriptor` | `PackagedSourcesDbusTest.ListSourcesReturnsRepositoriesAndAurWithTrustAndNoInstall`, `.ListSourcesWithTheFakeSourceReturnsThreeInOrder` |
| F-005 | `SourcesService::search`, wire records | `PackagedSourcesDbusTest.SearchReturnsTheFakeSourcesTypedRecords`, `.UnknownSourceErrorNamesTheIdentifier` |
| F-006 | `AurSource::details`, extras builder | `PackagedSourcesDbusTest.AurDetailsReturnCommonFieldsAndTheOq1Extras`, `.DetailsForASourceWithoutDetailsErrorsAndMakesNoRequest` |
| F-007 | typed fields, extras display-only | policy S-004, `RemoteResultsTest.ExtrasSayingOutdatedSetNoMarker`, `RuntimeExploreSources.AFakeSourceCarriesItsOwnNoticeNoteAndLinks` |
| F-008 | `descriptor.remote`, `SourceCallScheduler` | `PackagedSourcesDbusTest.RemoteIsFalseForRepositoriesAndTrueForAur`, `SourceSchedulerTest.ALocalSourceIsNeverSpaced` |
| F-009 | `SourceSettings`, `SourceRegistry::refresh` | `SourceSettingsTest.TogglingEnabledEmitsExactlyOneSourcesChanged`, `PackagedSourcesDbusTest.SourcesChangedPayloadEqualsTheNextListSources` |
| F-010 | `UpdateStatusService`, `Count` untouched | `PackagedExternalUpdatesTest.CountIgnoresAnAurUpdate`, `ExternalUpdatesModelTest.TheUpgradeRequestCarriesNoExternalNames` |
| F-011 | `UpdatesAdaptor::externalUpdates`, `setExternalUpdates` | `PackagedExternalUpdatesTest.OneAurUpdateReadsAsAurOneAndEmitsStatusChangedOnce`, `.NoAurUpdateReadsAnEmptyMap` |
| F-012 | `ExternalUpdatesModel`, `ExternalUpdateGroups.qml` | `RuntimeUpdatesExternal.GroupShowsTheCountAndTheDescriptorNote`, `.GroupHasNoButton` |
| F-013 | advisor receives no external input | `AdvisorServiceTest.ReportsAreEqualWithAndWithoutExternalUpdates` (D-16) |
| F-014 | `classify`, `applyLookup` | `AurClassifyTest.SplitPackageMatchesByNameNotByPackageBase` |
| F-015 | `isDevelopmentName`, `classify` | `AurClassifyTest.EveryDevelopmentSuffixIsDevelopmentAndNeverCounted`, `AurLookupTest.DevelopmentNamesAreSentAndKeepTheirMetadata` |
| F-016 | `classify`, `externalUpdateCounts` | `AurClassifyTest.NewerAurVersionIsAnUpdateAndCounted` |
| F-017 | `classify` | `AurClassifyTest.EqualNewerInstalledAndAbsentGiveUpToDateInstalledNewerNotFound`, `ExternalUpdatesModelTest.InstalledNewerOffersNoItem` |
| F-018 | `alpmVersionCompare` | `AlpmVersionCompareTest.EpochPkgrelAndPrereleasePairs`, `AurLookupTest.ClassificationUsesTheRealComparison`, policy F-007 |
| F-019 | `applyLookup` stale rules | `AurLookupTest.A503AfterASuccessKeepsTheUpdateMarksItStaleAndNames503`, `.AFirstFailureIsUnknownAndHasNoCount` |
| F-020 | `JsonAurStatusStore` | `AurLookupTest.OneLookupCreatesOnlyAurStatusJsonNextToTheSnapshot`, `AurStatusStoreTest.FailureBeforeRenameLeavesThePreviousFileByteIdentical` |
| F-021 | `applyLookup` | `AurLookupTest.AnUninstalledPackageIsDroppedOnASuccessfulLookup`, `.APackageDroppedByTheAurBecomesNotFound` |
| F-022 | `AurService::onCheckStarted` | `PackagedAurTest.OnePeriodicCheckAndOneCheckNowEachMakeOneInfoRequestWithTheForeignNames` |
| F-023 | `AurLookupRunner::batches` | `AurLookupTest.FourHundredNamesMakeBatchesOf150150And100UnderEightKiB`, `.OneHundredFiftyNamesMakeOneRequest` |
| F-024 | separate thread, no shared state | `PackagedAurTest.AStalledAurDoesNotDelayTheCheckResultBeyond500ms`, `.A500FromTheAurLeavesCountAndStatusEqualToDisabled` |
| F-025 | controller, service `min_query_length` | `ExploreSourcesTest.OneCharacterIsTooShortWithNoSearchCall`, `SourcesServiceTest.ShortQueryMakesNoRequest`, `RuntimeExploreSources.QueryTooShortState` |
| F-026 | controller 400 ms timer | `ExploreSourcesViewTest.FiveChangesWithin300msMakeOneSearchWithTheFinalQuery`, `.OneChangeMakesOneSearchAfter500ms` |
| F-027 | `SourceCallScheduler` | `SourceSchedulerTest.TheSecondStartIsAtLeastOneSecondAfterTheFirst`, `.ABAndCLeaveOnlyCAndSupersedeTheOthers`, `PackagedSourcesDbusTest.SpacingAndSupersedingOverTheBus` |
| F-028 | no cache, GUI per-source set | `PackagedSourcesDbusTest.TheSameSearchTwiceMakesTwoRequests`, `AurSourceTest.ASearchWritesNoFile`, `ExploreSourcesTest.SwitchingBackShowsTheLastResultsWithoutACall` |
| F-029 | `aurEnabled`, default | `PackagedAurTest.AnEmptyConfigurationMakesOneLookup`, `PackagedConfigTest.AurEnabledDefaultsToTrueAndReadsFalse` |
| F-030 | engine and source checks | `PackagedAurTest.DisabledMakesNoRequestOnCheckCheckNowSearchOrDetails`, `PackagedSourcesDbusTest.DisabledSearchAndDetailsReturnDisabledAndListSourcesGivesTheReason` |
| F-031 | no write while disabled; selector and Installed text | `PackagedAurTest.ADisabledCheckLeavesTheStatusFileByteIdentical`, `RuntimeExploreSources.ADisabledSourceShowsItsReason`, `RuntimeInstalledAur.DisabledShowsAurIsDisabled` |
| F-032 | `OriginLabelRole`, `ForeignStatusPresenter` | `ForeignStatusTest.TheLabelIsAurForFourClassificationsAndForeignOtherwise`, policy S-009, `InstalledPackagesModelTest.SourceLabelRoleIsUnchanged` |
| F-033 | `ForeignStatusPresenter`, `ForeignStatusSection.qml` | `RuntimeInstalledAur.ForeignDetailsShowEveryStatusTextMaintainerLinksAndStale`, `ForeignStatusTest.OpeningDetailsMakesNoRequest` |
| F-034 | `SourceListModel`, `ExploreSourceSelector.qml` | `RuntimeExploreSources.SelectorShowsThreeSegmentsInOrderAndDefaultsToRepositories`, `.AnUnavailableSegmentIsDisabledWithItsReasonAsTooltip` |
| F-035 | `RemoteResultsModel`, `ExploreRemoteRow.qml` | `RuntimeExploreSources.MarkersAndTrustBadgesComeFromCommonFields` |
| F-036 | `RemoteResultsModel` | `RemoteResultsTest.FourHundredRecordsGive250RowsInPopularityOrderAndTheCapText`, `.FortyRecordsGiveFortyRowsAndNoCapText` |
| F-037 | `ExploreRemoteDetails.qml`, extras | `RuntimeExploreSources.DetailsShowEveryFactOfTheAurFixture` |
| F-038 | `LinkOpener`, link buttons | `LinkOpenerTest.OpensOnlyHttpsAndMakesNoRequest`, `ExploreSourcesTest.TheTwoLinksReachTheOpenerWithTheAurUrls`, `RuntimeExploreSources.BothLinkButtonsAreShown` |
| F-039 | descriptor `trust_notice`, `ExploreRemoteStates` | `RuntimeExploreSources.TheTrustNoticeComesFromTheDescriptorAndStaysWhileScrolling` (AUR and fake text) |
| F-040 | descriptor `install_note` | `RuntimeExploreSources.NoInstallActionAndTheInstallNoteIsShown`, policy S-006 |
| F-041 | `ExploreSourcesController::state`, `ExploreRemoteStates.qml` | `RuntimeExploreSources.EachStateShowsOnlyItsOwnText`, `.RetryMakesOneNewSearchCall` |
| F-042 | `ExploreModel` unchanged | existing `ExploreStartup` and `explore_view_test` cases unchanged, `RuntimeExploreSources.RepositoriesModeShowsNoNoticeAndNoAurText` |
| F-043 | `RemoteResultsModel` marker from `foreignNames()` | `RuntimeExploreSources.TheInstalledMarkerIsOnTheMatchingRowOnly` |
| F-044 | `AurClient`, `HardenedHttpGet` redirect rule | `AurClientTest.TheProductionRequestIsHttpsToTheAurHost`, `.ARedirectToAForeignHostIsRejectedWithoutASecondRequest` |
| F-045 | `resolveUrlOverride` | `AurOverrideTest.TheProductionUrlIsRejectedWithoutARequest`, `.ALoopbackUrlReadsTheFixtureServer`, `.AFileUrlReadsTheFixtureFiles` |
| F-046 | timeouts | `AurClientTest.AStalledServerAbortsAtTheInjectedTimeoutAndKeepsTheStatus`, `.ProductionTimeoutsAre10And5Seconds` |
| F-047 | body caps | `AurClientTest.InfoBodyOf4MiBIsAcceptedAndPlusOneRejectedWithLengthAndChunked`, `.SearchBodyPlusOneByteIsRejectedNamingTheLimit` |
| F-048 | `parseAurResponse` | `AurParserTest.RejectsEveryMalformedShapeAndKeepsTheStatus` (table) |
| F-049 | `parseAurResponse` | `AurParserTest.ErrorResponseSurfacesTheAurMessage` |
| F-050 | `parseAurResponse` | `AurParserTest.DropsRecordsWithoutVersionAndCountsThem` |
| F-051 | `RequestLimiter`, `AurClient` | `AurClientTest.A429WithRetryAfter120BacksOffAndSendsNothingMore`, `.A503WithoutRetryAfterBacksOffFor15Minutes`, `RequestLimiterTest.BackoffAndRetryAfterClamp` |
| F-052 | QML plain text | policy S-007, `RuntimeExploreSources.MarkupInADescriptionIsShownLiterally` |
| F-053 | `DBusSourcesClient`, `ExploreSourcesController` (D-21) | `DBusSourcesClientTest.OpeningExploreActivatesOnceAndOtherCallsDoNot`, `RuntimeExploreSources.AFailedActivationShowsRepositoriesOnly` |
| F-054 | `reclassify`, `AurService::onLocalPackagesChanged` (D-17) | `AurReevaluateTest.ALocalUpgradeClearsTheUpdateWithoutARequest`, `.AnUnchangedSetWritesNothing`, `.DisabledDoesNothing` |
| NF-001 | `RemoteResultsModel` | `RemoteResultsPerfTest.Build250RowsMedianUnder50ms` |
| NF-002 | `RequestLimiter`, runner | `RequestLimiterTest.TheThousandAndFirstRequestIsRefusedWithARetryTime`, `AurLookupTest.FourThousandNamesMake27Requests` |
| NF-003 | `JsonAurStatusStore` | `AurStatusStoreTest.ThousandEntriesWith200ByteTextsAreUnder512KiB` |
| NF-005 | `parseAurResponse` | `AurParserPerfTest.Parse4MiBMedianUnder200ms` |
| C-001 | CMake | review of the CMake diff: no `find_package` component, no new external target (`Qt6::Network`, `Qt6::DBus`, `Qt6::Concurrent` exist) |
| C-002 | `src/advisor` untouched | `advisor_links_no_qt`, `task layering-check`, policy A-101, N-002 |
| C-003 | untouched helper and shell | policy S-008, empty `git diff --stat apps/helper src/transaction src/helper_protocol` (the shell is a sibling repository this change does not touch) |
| C-004 | the two XML files | `PackagedSourcesDbusTest.IntrospectionMatchesTheCheckedInContractMembersAndTypes`, `PackagedExternalUpdatesTest.TheUpdatesInterfaceHasExactlyTheRecordedMembers`, `tests/packaged/check_install.cmake` (installed XML) |
| C-005 | `DBusSourcesClient` degradation | `DBusSourcesClientTest.AnAbsentInterfaceDegradesSilentlyToRepositories`, `ExternalUpdatesModelTest.AnOlderServiceHasNoExternalValueAndNoGroup`, `RuntimeExploreSources.AnOlderServiceShowsOneSegmentAndNoError` |
| C-006 | one file, one key | `PackagedAurTest.TheFullFeatureAddsExactlyAurStatusJsonToTheStateDirectory`, empty diff of `docs/sdd/deterministic-advisor/` and `docs/sdd/arch-news-matching/` |
| C-007 | loopback only | policy S-005, `task check` without network |
| C-008 | formatting, tidy, layering | `task format-check`, `task tidy`, `task layering-check` |
| C-009 | UI checks | `task qml-lint`, policy fixtures, `runtime_controls_Holonight`, `runtime_controls_Fusion`, grep of `tests/runtime` |
| C-010 | integration | `task check`, `task check:integration` |
| C-011 | release gate | section 11.5 |
| C-012 | user documentation | `tests/policy/test_aur_docs.py` (ctest `aur_documentation_statements`): the five statements and the snippet |
| C-013 | this table | each row above names a test |

### 11.5 Manual release gate (REQ-C-011)

Run after `task check` and `task check:integration` are green, on the change commit, with the installed copies (`./scripts/install.sh holonight-pkg-manager` from the umbrella checkout, only when the user asks for a live deployment; otherwise a staged install) and the live `aur.archlinux.org`:

1. Isolated `HOME`, `XDG_CONFIG_HOME`, `XDG_CACHE_HOME` and a private session bus; no `[aur]` table (default enabled); real `/var/lib/pacman`.
2. Start the installed `holonight-packaged`; trigger `CheckNow` through `busctl --user call org.holonight.Packages1 /org/holonight/Packages1 org.holonight.Packages1.UpdateCheck CheckNow`; wait for `StatusChanged`.
3. Record `busctl --user get-property ... org.holonight.Packages1.Updates ExternalUpdates` and the names and versions in the isolated `aur-status.json` whose classification is `aurUpdate`; compare with `yay -Qua` (or `paru -Qua`). Differences must be only development packages (REQ-F-015) and listed split-package cases; each is written down.
4. Call `org.holonight.Packages1.Sources.Search "aur" "<a real query>"` once and record the query and the result count; open the GUI on Explore, select AUR, and confirm the notice, the 250 cap text when applicable and the links.
5. Set `[aur] enabled = false`, confirm `SourcesChanged` and that no further request is made by the next `CheckNow` (journal and `ss -tnp` for the service).
6. Record the date, commit, result and the differences next to the earlier gates in `apps/helper/README.md`. No VM gate is required (no privileged component changes).

As built (T-046 to T-048, 2026-12-05):

- **Gates.** `task format-check`, `task tidy`, `task qml-lint` and `task layering-check` exit 0.
- **Acceptance.** `task check` and `task check:integration` both pass in the pinned image with `--network=none`:
  1729 of 1729 CTest cases. The 12 user-namespace hook tests are skipped in the container. Both runs used the
  uncommitted working tree on `548f9a5`; no change commit had been requested.
- **Manual gate.** It ran against a `DESTDIR` staging of the dev build; nothing was deployed. It ran while
  `task check` was still running, not after it. The record is in `apps/packages/README.md`, as T-048 asks, not in
  `apps/helper/README.md` as step 6 says, because REQ-C-003 keeps the helper tree unchanged.
- **Result.** The only difference from `yay -Qua` was the development package `md-viewer-git`, which is not compared
  (REQ-F-015).
- **Disabled run.** When AUR is disabled, the only connection during a check is to the pacman mirror.

## 12. Key decisions, alternatives, risks

### 12.1 Decisions

| # | Decision | Rationale |
|---|----------|-----------|
| D-1 | All AUR traffic, parsing, lookups and status writes run on a dedicated worker thread of `holonight-packaged` (`AurService`), the pattern of `ArchNewsService`. The GUI has no network code. `Search` and `Details` use delayed D-Bus replies. | REQ-F-001, REQ-F-002. A 4 MiB parse (up to 200 ms by REQ-NF-005) and an `fsync` write on the main thread would block D-Bus calls; the news service proved the pattern. |
| D-2 | OQ-A3: extract. `holonight_packages_http_fetch` (`HardenedHttpGet`, `resolveUrlOverride`, reply classifier, sanitiser) is built from the news fetcher's code, and `ArchNewsFetcher` is rebuilt on it with no change of public names, constants or texts. `atomic_file` becomes its own target for the same reason. The first implementation task is this refactor alone, with the news tests green before and after. | F-1: redirect rule, deadline, body cap, override and sanitiser already exist and are security code; a copy would fork them. The news SPEC and tests are not edited. |
| D-3 | OQ-A10. Pure parts in `domain` (types, `classify`, `applyLookup`, `reclassify`, `externalUpdateCounts`, with the comparison injected as `VersionCompare`). The only `alpm_pkg_vercmp` call is `alpmVersionCompare` in `src/backends` (rule F-007 extended by one file). `ForeignPackageSource` is a domain port with `AlpmForeignPackageSource` in backends. The network client, parser, lookup runner and `AurSource` are a new libalpm-free target `holonight_packages_aur`, linked only by `holonight-packaged` and tests. | REQ-C-001 (compare where libalpm already is), REQ-C-002 (nothing in `src/advisor`), F-5, F-6, and "GUI contains no AUR client" true in the link (S-001, `aur_not_in_gui`). |
| D-4 | One port `RemotePackageSource` in `src/application`. Spacing and superseding are applied by the service's `SourceCallScheduler` to every source whose descriptor says `remote`, parameterised by the source's `InteractivePolicy`; budget and back-off live in the AUR layer (`RequestLimiter`) because they depend on HTTP answers. `repositories` is a descriptor entry in the registry, served by `ListSources` and searched in process by the GUI (`ExploreModel`); `Search`/`Details` for it return `LocalSource`. The fake source exists only under `tests/`. | REQ-F-003, REQ-F-008: a remote flag that does not trigger generic behaviour would make the fake-source test vacuous (R-A3). Local search stays where it is fast and unchanged (REQ-F-042). |
| D-5 | OQ-A1, OQ-A2. A separate interface file `org.holonight.Packages1.Sources.xml`; `ProtocolVersion` (u, value 1) like the helper; descriptor `(ssbssbbbsss)` including the three notice texts; record `(sssssbbbsda(ss))`; extras `a(sss)`; `Search` returns records plus a `dropped` count; errors are D-Bus errors `org.holonight.Packages1.Error.*`; `SourcesChanged` carries the descriptors; `ExternalUpdates` is `a{su}` on `Updates`; a change also emits `UpdateCheck.StatusChanged`. `status` is `available`/`unavailable`; `rank` is a typed ordering weight. | REQ-C-004, REQ-C-005, REQ-F-009 ("emitted state equals ListSources"), F-3, F-11. Typed fields and typed extras avoid `a{sv}` (section 12.2). |
| D-6 | OQ-A4. The variable is `HOLONIGHT_PACKAGED_AUR_URL`, honoured in every build, restricted to `file://` and `http://127.0.0.1|localhost`, logged once when set; it never loosens the redirect rule. | Same as the news decision D-5 there: staged Release binaries need it, the restriction removes the "redirect production traffic" risk. |
| D-7 | `aur-status.json` v1: compact sorted array, integer Unix times, `linkTemplates` stored once, `maintainer` cut at 64 bytes, `lastError` at 160, stale means `lastError` present, `classification` absent means unknown. | REQ-F-020, REQ-F-038, REQ-NF-003 are only jointly satisfiable this way (G-3). |
| D-8 | The lookup hooks `UpdateCheckService::checkStarted`, runs on the AUR thread, coalesces to one pending lookup, sends batches sequentially, and merges per batch (a failed batch marks only its names stale). `ExternalUpdates` is computed from the merged status and published at once; the stored counts are published at service start and on enable. | F-2, REQ-F-022..024, REQ-F-019. Partial success keeps correct data for the names that did succeed. |
| D-9 | The 1000-request budget and the back-off are in memory, in one `RequestLimiter` shared by lookups and interactive requests. Retry-After in integer seconds is clamped to 1 s .. 24 h; otherwise 15 minutes. | REQ-NF-002, REQ-F-051, OQ-A6, OQ-A8. A persisted counter would be a second file (REQ-C-006). |
| D-10 | OQ on configuration reload: `SourceSettings` uses `UpdatePathWatcher` (it handles a missing file and missing ancestors) and re-reads `[aur] enabled` on every `reconciled`; the AUR engine also reads the file before every outbound request. `changed()` fires only when the value differs, so `SourcesChanged` is emitted once. | F-4, REQ-F-009. Watching alone could miss an event; re-reading a few hundred bytes per request is cheaper than one wrong request while disabled (REQ-F-030). |
| D-11 | `ExploreModel` stays unchanged. A new `ExploreSourcesController` (with `SourceListModel`, `RemoteResultsModel`) adds the selector and the remote branch; `ExploreView` gets one optional property. Debounce 400 ms in the controller, minimum 2 characters, the last result set per source in memory, details debounced 250 ms and kept per result set. `DBusSourcesClient` starts the service only through D-21. | REQ-F-025..028, REQ-F-042, F-9, F-12. Zero edits to the repositories path keeps its tests green. |
| D-12 | The Installed label is two new roles; `SourceLabelRole`, `SourceType` and the filter model are untouched. `ForeignStatusPresenter` over `AurStatusReader` reads the file only. | REQ-F-032, REQ-F-033, F-8. |
| D-13 | The Updates group shows count, note and the list of items read from the status file; it has no action. `Count` and the system upgrade are not touched. | REQ-F-010..012. The list lets the user act with the helper; the count and note are the contract, the list is optional data. |
| D-14 | OQ-A5. The Installed marker is computed in the GUI from `InstalledPackagesModel::foreignNames()` (the list the GUI already reads) plus `record.installed`; it is not a `Search` reply field and sends no request. | REQ-F-043. The service does not know the GUI's local list state. |
| D-15 | OQ-A11. The status, state and note texts are those of section 8. Labels of extras come from `AurSource`. | REQ-F-033, REQ-F-041. |
| D-16 | No advisor note for external updates. The advisor gets no input about them, so REQ-F-013 holds by construction; a test proves the reports are equal. | "May add one note" is optional; a new advisor input would widen `AdvisorService` for a line of text. |
| D-17 | Offline re-evaluation (required, REQ-F-054): when the local package set changes (`UpdateMonitor::statusChanged`), the engine reclassifies entries whose installed version changed against the stored AUR version and drops uninstalled ones, with no request and no write when nothing changes. It never runs while AUR is disabled. | After the user updates an AUR package with a helper the count would otherwise stay up to six hours. Required by the user on 2026-12-05 (REQ-F-054); the task stays last in the order. |
| D-18 | The two performance targets are ordinary ctests that run in every configuration. A relaxation needs a recorded reason. | SPEC user review of 2026-12-04. |
| D-19 | PKGBUILD link uses `PackageBase` (the real cgit branch); `base` is stored only when it differs from the name. | F-14, G-4. |
| D-20 | `Details` is an info request (10 s, 4 MiB), shares the one-second spacing but has its own pending slot, and `Superseded` applies per slot. | A details click must not cancel a running search, and vice versa. |
| D-21 | Opening Explore while `holonight-packaged` does not own its name sends one `ListSources` with auto-start enabled; every other sources call keeps auto-start disabled. A failed activation degrades to `repositories` only with no error text. | REQ-F-053. The service is D-Bus-activated, not started at login, so without this the AUR source would depend on the shell or a `CheckNow` having started it. Activation starts the normal schedule, the same as any other activation. |

### 12.2 Alternatives considered

| Alternative | Why not |
|---|---|
| One D-Bus interface per source (`...Sources.Aur`). | Every new source would add a D-Bus contract and a GUI change; the selector must appear from data (REQ-F-034). One interface with a `source` argument is generic. |
| The GUI queries the AUR itself. | Forbidden by REQ-F-001 and the project rule that the GUI does no network access; it would also duplicate the budget and back-off. |
| `a{sv}` for extras or the record. | Untyped values invite logic on keys (R-A5) and have no introspectable shape; typed `a(sss)` and a struct are checked by the XML test. |
| A service-side search cache. | Rejected by the user (REQ-F-028, REQ-NF-004 withdrawn): debounce, spacing and the budget bound the rate. |
| Excluding development packages from lookups. | Rejected by the user (REQ-F-015): it would hide orphaned and deleted VCS packages for no real saving. |
| Copy the news fetcher's HTTP code. | Forks security-critical code; the extraction is mechanical and guarded by the news tests (D-2). |
| Classify in the GUI or in the advisor. | The GUI would need libalpm and a second comparison (rule F-007); the advisor must stay pure (REQ-C-002). |
| A separate daemon for AUR traffic. | Another process, another D-Bus name and activation file for one HTTP client; the thread inside `holonight-packaged` gives the same isolation. |
| Persist the request budget. | A second persistent file (REQ-C-006); the service restarts rarely and the 1 s spacing plus the 10 s `CheckNow` cooldown bound a restart loop (R-8). |
| Hook the lookup on `checkCompleted`. | It would serialise AUR after a repository check that can take a minute; `checkStarted` is already the news hook and lets both run in parallel. |
| Per-package link URLs in `aur-status.json`. | About 170 bytes each; with the other fields they exceed REQ-NF-003 (G-3). |
| Parallel lookup batches. | Up to 27 simultaneous requests from one IP against a service that rate-limits by IP; sequential is polite and bounded by 10 s each. |
| `QPluginLoader` for sources. | Out of scope and forbidden (REQ-F-003). |
| Segmented selector as a QML `TabBar`. | The workspace uses `HnListDelegate` chips already (`InstalledFilterTabs.qml`); the chips keep one visual language in both styles. |

### 12.3 Risks

| # | Risk | Mitigation |
|---|------|------------|
| R-1 | Default-on disclosure of installed foreign package names to `aur.archlinux.org` (SPEC R-A1). | `[aur] enabled = false` (REQ-F-029), documented in the README with the statements of REQ-C-012 and a test that greps for them. |
| R-2 | The AUR rate-limits or is down. | Batching, spacing, the 1000 budget, back-off, stale marking (sections 5.3, 5.5). |
| R-3 | JSON parse time of 4 MiB misses 200 ms in Debug. | T-A06 measures first and writes the typed walk for speed; a relaxation needs a recorded reason (D-18). |
| R-4 | The news refactor regresses a working fetcher. | It is the first task, alone in its commit; `test_holonight_packages_news` and the loopback tests run unchanged before and after. |
| R-5 | Qt's adaptor introspection cannot describe a delayed reply with out arguments. | The adaptor embeds the XML with `Q_CLASSINFO("D-Bus Introspection")`, and the test compares it with the checked-in file member by member including types. |
| R-6 | AUR search returns up to 5000 records; the D-Bus reply and the sort grow. | At most 2 MiB of JSON; the model sorts and caps in about 1 ms; the "too many results" AUR error becomes a refine hint. |
| R-7 | `?h=<PackageBase>` differs from the SPEC text for split packages. | D-19; identical for every non-split package; the REQ-F-038 test uses a non-split fixture and a split fixture (G-4). |
| R-8 | A service restart resets the in-memory budget. | Accepted; bounded by spacing and the check cooldown; documented. |
| R-9 | A wall-clock jump shifts the rolling window. | The window uses the injected `Clock` (system time) like the other scheduler code; a backwards jump can only be more permissive for at most the jump. Accepted. |
| R-10 | The stored status describes an older installed version (user upgraded by hand). | GUI shows "Installed version changed since the last lookup"; D-17 repairs counts without a request. |
| R-11 | `StatusChanged` is emitted twice around a check (once for the repository check, once for the lookup). | Documented in the XML comment; the GUI treats it as "re-read"; REQ-F-011 requires it. |
| R-12 | The 1 s spacing test is timing-sensitive over a real bus. | The scheduler is tested with `FakeClock` exactly; the bus test uses the fake source's recorded dispatch times, and the loopback arrival times allow 50 ms of network jitter (G-8). |
| R-13 | A repository removed from `pacman.conf` makes its packages foreign and sends their names. | Same definition as the Installed page; documented in the disclosure text. |
| R-14 | `required property originLabel` breaks QML tests that use fake models without the role. | All current tests use the real `InstalledPackagesModel`; the policy fixtures and `task qml-lint` run in T-A11. |
| R-15 | AUR returns `type":"info"` instead of `multiinfo` for a future API. | The parser accepts only the SPEC types and rejects others (REQ-F-048); a future version bumps `version` and is rejected with a clear text. |

## 13. Resolution of the open questions

| OQ | Decision |
|----|----------|
| OQ-A1 | Section 5.1: the full introspection text. Descriptor `(ssbssbbbsss)`; record `(sssssbbbsda(ss))` with `status` as string `available`/`unavailable`, `rank` as `d`, `links` as `a(ss)` (label, https URL); extras `a(sss)` (key, label, value); `Search` returns `a(record)` and `dropped u`; `Details` returns the record and the extras; errors `UnknownSource`, `LocalSource`, `Disabled`, `Unavailable`, `InvalidArgument`, `NoDetails`, `NotFound`, `Superseded`, `RateLimited` (message `retry-at=<Unix seconds>`), `Network`, `BadResponse`, `Remote`. AUR extra keys: `maintainer`, `votes`, `popularity`, `first_submitted`, `last_modified`, `out_of_date`, `upstream_url`, `licenses`, `depends`, `makedepends`, `optdepends`, `package_base`. JSON field types of REQ-F-048: section 5.4. D-5. |
| OQ-A2 | The interface name plus a `ProtocolVersion` (`u`, 1) property. The GUI reads it with `GetAll`; any absence, error or other value means "no sources service": `repositories` only, no error text. `ExternalUpdates` defaults to an empty map. Section 5.2, D-5. |
| OQ-A3 | Extract into `holonight_packages_http_fetch`; `ArchNewsFetcher` is rebuilt on it with no behaviour change; the news SPEC is not edited. D-2. |
| OQ-A4 | `HOLONIGHT_PACKAGED_AUR_URL`, all builds, `file://` or loopback `http` only, never loosens redirects, logged once. D-6. |
| OQ-A5 | The GUI computes the marker from `InstalledPackagesModel::foreignNames()` and `record.installed`; no new `Search` field beyond `installed`, no request. D-14. |
| OQ-A6 | Resolved: `Retry-After` when present (integer seconds, clamped to 1 s .. 24 h), else 15 minutes. D-9. |
| OQ-A7 | Resolved: no search cache. |
| OQ-A8 | Resolved: 1000 outbound requests in a rolling 24 hours, shared by lookups and interactive requests. D-9. |
| OQ-A9 | Resolved: development names are looked up, never compared or counted. Section 4.1. |
| OQ-A10 | Classification: pure in `domain` with an injected comparison; `alpmVersionCompare` in `src/backends`; client, parser, runner and source in `holonight_packages_aur` (libalpm-free, linked by `holonight-packaged` and tests only). D-3, section 3.1. |
| OQ-A11 | Section 8 (status lines, stale text, state texts, notes). D-15. |

## 14. Problems found in the SPEC (gaps and conflicts)

| # | Finding | Handling |
|---|---------|----------|
| G-1 | REQ-F-011 says a change of `ExternalUpdates` "shall emit `StatusChanged`", but `StatusChanged` belongs to `UpdateCheck`, not `Updates`, and is documented as once per completed check (F-3). | `UpdateCheck.StatusChanged` is also emitted once when the map changes; `PropertiesChanged` on `Updates` carries the value. Comment-only XML change to the signal. |
| G-2 | REQ-F-005 and REQ-F-004 name a common field `status` without defining it, and its meaning beside `outOfDate` and `orphan` is unclear. | `status` is the record's availability: `available` or `unavailable`; the AUR always `available`. A typed `rank` is added to carry the popularity ordering (REQ-F-036) without logic on extras. |
| G-3 | REQ-NF-003 (512 KiB for 1000 entries with 200-byte maintainer and error texts) cannot hold together with REQ-F-038's "aur-status.json stores the links" if each entry stores two URLs (about 540 to 730 KB). | Links are stored once as templates; `maintainer` is cut at 64 bytes (the AUR name limit) and `lastError` at 160 bytes. The test with 200-byte inputs checks the cut file size. Proposed SPEC wording: "the file shall store the link templates". |
| G-4 | REQ-F-038 fixes the PKGBUILD URL as `...PKGBUILD?h=<name>`; the cgit branch is the package base, so the link is dead for a split package whose name differs. | The link uses `PackageBase` (equal to the name otherwise). Proposed SPEC wording: `?h=<PackageBase>`. |
| G-5 | REQ-F-019 asks for a "stale marker" and `lastError`; a boolean and a text can disagree. | Stale is exactly "`lastError` is present". |
| G-6 | REQ-F-045 allows a `file://` override, but a file URL cannot answer `info?arg[]=...` and `search/<kw>`. | For a `file://` base the client reads `info.json` and `search.json` from that directory and ignores the arguments (test and integration convenience). |
| G-7 | REQ-F-025 and REQ-F-028 do not say what switching the selector to a source with no stored results does. | A query of two or more characters starts the normal debounced search of that source; a stored result of the same query is shown with no call. |
| G-8 | REQ-F-027's "records the second request start at least 1 s after the first" measured at the server includes network jitter. | The scheduler guarantees exactly the configured spacing between acknowledged starts (tested with a fake monotonic clock); the bus test checks loopback starts and allows 50 ms of jitter on loopback arrival times. |
| G-9 | REQ-F-022 requires a lookup for each `CheckNow` call, but `UpdateCheckService` joins or ignores a `CheckNow` inside its cooldown (F-2). | The lookup follows a started check. The tests advance the clock past the cooldown, as the news tests do. |
| G-10 | REQ-F-013's acceptance ("at most one note") is vacuous when the design adds none. | D-16: no input reaches the advisor; the test compares equal reports. |
| G-11 | REQ-C-003 names a "top-bar shell directory" that is not in this repository. | The check is the empty diff of the three directories here and that no file outside the design's list changes; the shell repository is not touched. |
| G-12 | REQ-F-004 says `canInstall` is false for `repositories`, which the GUI can install from. | `can_install` describes the `Sources` interface (no install through it) and is false for every source in this version; the GUI's install path is unchanged. |

## 15. Implementation order

Providers before consumers; tasks on one row of "can run with" are independent. The task groups are the pause points for review.

| Task | Content | Depends on | Can run with |
|------|---------|-----------|--------------|
| T-A01 | Group 1, refactors without behaviour change: `holonight_packages_atomic_file` (move); `holonight_packages_http_fetch` (`HardenedHttpGet`, `resolveUrlOverride`, `classifyReply`, `sanitizeDetail`) and `ArchNewsFetcher` rebuilt on it; `tests/aur/hardened_http_get_test.cpp`. News tests green before and after. | none | T-A02, T-A03 |
| T-A02 | Group 2, domain: `external_source`, `aur_status` (`classify`, `applyLookup`, `reclassify`, `externalUpdateCounts`), `aur_status_store`, `foreign_package_source`; their tests in the checks executable. | none | T-A01, T-A03 |
| T-A03 | Backends: `alpmVersionCompare`, `AlpmForeignPackageSource`, rule F-007 exclusion and fixture; tests. | T-A02 | T-A01 |
| T-A04 | Persistence: `kAurStatusFileName`, `JsonAurStatusStore`, target `holonight_packages_aur_status_store`; store tests (schema, corrupt, atomic fault, size). | T-A01, T-A02 | T-A05 |
| T-A05 | Application: `RemotePackageSource`, `SourceCallScheduler`, `RequestLimiter`; tests with `FakeClock`. | T-A02 | T-A04 |
| T-A06 | Group 3, AUR client: `parseAurResponse` (with the perf gate), `AurClient`, override; fixtures, loopback server timestamp field; parser, client and override tests. | T-A01, T-A02, T-A05 | T-A07 |
| T-A07 | `AurLookupRunner`, `AurEngine`, `AurSource` (descriptor texts, extras, mapping); lookup and source tests. | T-A03, T-A04, T-A06 | T-A08 |
| T-A08 | `holonight_packages_sources_protocol` (wire, converters, error mapping) and the two XML files. | T-A02 | T-A07 |
| T-A09 | Group 4, service: `aurEnabled`, `SourceSettings`, `SourceRegistry`, `SourcesService`, `SourcesAdaptor`, `AurService`, `UpdateStatusService::setExternalUpdates`, `UpdatesAdaptor::ExternalUpdates`, `main.cpp`, CMake and install line; D-Bus, config and isolation tests (`PackagedSourcesDbusTest`, `PackagedAurTest`, `PackagedExternalUpdatesTest`, `SourceSettingsTest`). | T-A05, T-A07, T-A08 | T-A10 |
| T-A10 | Group 5, GUI data layer: `SourcesClient`, `DBusSourcesClient`, `SourceListModel`, `RemoteResultsModel` (perf gate), `ExploreSourcesController`, `AurStatusReader`, `ForeignStatusPresenter`, `ExternalUpdatesModel`, `LinkOpener`, `InstalledPackagesModel` roles, `UpdateStatusClient`, `PackagesApplication` wiring; GTests. | T-A04, T-A08 | T-A09 |
| T-A11 | QML: selector, remote table, details, states, Updates groups, Installed label and section, optional properties; runtime acceptance in both styles; `task qml-lint`, policy fixtures. | T-A10 | none |
| T-A12 | Group 6, policy and documentation: rules S-001..S-009 with fixtures, `aur_not_in_gui`, README (the AUR section with the five statements and the opt-out snippet, target table rows), `AGENTS.md` structure sentence, `tests/policy/test_aur_docs.py`; `task check`, `task check:integration`; the manual gate and its record (section 11.5). | T-A09, T-A11 | none |
| T-A13 | D-17 offline re-evaluation (REQ-F-054) (`reclassify` wiring, `onLocalPackagesChanged`, tests). | T-A09 | T-A12 |

Rationale: T-A01 is first and alone because it changes working code; the domain and the protocol are the contracts everything else shares, so they come before the client and the service; the service (T-A09) is the first task that changes a running process, so it follows the tested client and port; the GUI data layer needs only the store, the protocol and a fake client, so it runs beside the service; QML comes last because it consumes the controller and models.

## 16. Verification notes (proportional)

- Run `task format-check`, `task tidy`, `task layering-check`, `task qml-lint` and `task test` after each group; run `task check` and `task check:integration` once on the final commit (REQ-C-010). Per-test timing gates run with `task test`.
- The only check that touches the live AUR is the manual gate (section 11.5); every test uses the loopback server, `file://` fixtures or injected fakes (REQ-C-007).
- No network namespaces and no fault injection beyond the `beforeRename` hook, the injected timeouts and clocks, and the loopback server. No VM gate (no privileged component changes).
- A change to this design that moves a component between targets, adds a D-Bus member, or changes a field of `SourceDescriptor`, `ExternalRecord` or `aur-status.json` needs this document updated in the same commit.
