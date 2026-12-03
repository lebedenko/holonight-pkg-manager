# Arch News matching (Phase 5b) — DESIGN (HoloNight Packages)

Status: Draft, 2026-12-03. This design implements `docs/sdd/arch-news-matching/SPEC.md` (50 REQ-F, 5 REQ-NF, 13 REQ-C) and settles its open questions OQ-N1 to OQ-N13 (section 13). It extends the Phase 5a advisor (`docs/sdd/deterministic-advisor/DESIGN.md`) through the `ExtraRule` seam of `advise()` and does not touch 5a's `kRules` table. It adds no D-Bus method, property or signal (section 5.9).

## 1. Intent in one paragraph

`holonight-packaged` already runs every online update check (`UpdateCheckService`). It gains a small `ArchNewsService` that reacts to each started check: on its own worker thread it reads the enable setting, makes at most one conditional HTTPS GET of `https://archlinux.org/feeds/news/`, parses the feed with `QXmlStreamReader` into `{guid, title, link, pubDate}`, merges the items into `arch-news.json` (next to `update-snapshot.json`) and writes it atomically. The GUI never fetches. When the GUI builds an advisor report, the `AdvisorService` worker reads that file (a few KB), turns it into a plain-C++ `NewsRuleInput`, and passes the pure `ExtraRule` made by `makeArchNewsRule()` to `advise()`. The rule tokenizes each title, compares tokens with the package names of the transaction, applies the install-date or 30-day window, and emits one `N1` finding per matching item (Action and Manual intervention required for a "manual intervention" title in a pre-report, Info otherwise, Info always in a post-report). The `AdvisorCard` shows the finding with its localised date, the matched packages and an "Open article" button that hands an `https` link to the desktop opener. News never blocks a transaction.

## 2. Findings that shape the design

Each finding comes from reading the code and changes something the SPEC does not state.

| # | Finding | Consequence |
|---|---------|-------------|
| F-1 | `update-snapshot.json` lives in `appCacheDir()` = `$XDG_CACHE_HOME/holonight-packages` (else `$HOME/.cache/holonight-packages`), `src/persistence/src/cache_locations.cpp`; `kSnapshotFileName` is declared in `cache_locations.h`. `JsonUpdateSnapshotStore::save()` writes with `mkstemp` + `write` + `fsync` + the `beforeRename` fault hook + `rename` + directory `fsync`. | `arch-news.json` takes a sibling constant `kNewsCacheFileName` there. The news store copies this write sequence and the hook (D-6). The history of a year therefore sits in a *cache* directory; wiping it loses history (R-3). |
| F-2 | Settings are read only by `holonight-packaged`: `apps/packaged/PackagedConfig.{h,cpp}` reads `$XDG_CONFIG_HOME/holonight/packages.toml` (`HOLONIGHT_PACKAGES_FILE` overrides) through `HoloNight::Config::readDocument`; values are a `std::variant<bool, int64, double, string, AggregateValue>`. `online-update-check` DESIGN P-9 says only `PackagedConfig` and `main.cpp` know holonight-config. `apps/packages/CMakeLists.txt` does not link `HoloNight::Config`. | The setting lives in `packages.toml`, key `[updates] arch_news` (bool). The GUI must not read it (it would add a dependency to the GUI); `packaged` mirrors the effective state into the cache file instead (D-4). |
| F-3 | `UpdateCheckService::requestCheck()` -> `handleRequest()` drops a request when `!capabilities.canCheckForUpdates`, joins a running check, and drops an `OnDemand` request inside `policy_.onDemandCooldown`; only `beginCheck()` starts a check. `checkCompleted` fires after the check. | The one honest hook for "once per check" is `beginCheck()`. A new signal `checkStarted(CheckOrigin)` is emitted there (new, additive; D-3). A `CheckNow` that is joined or cooled down is not a check and fetches no news; the tests advance `FakeClock` past the cooldown (tests/application/fake_clock.h). |
| F-4 | `src/advisor` links no target (`src/advisor/CMakeLists.txt`). `RuleContext` has `phase, changes, host*, baseline*, execution*, index*`; `ChangeIndex::installed(name)` returns the `PackageFacts*` of an installed changed package (used in `rule_k2.cpp`). `finish()` in `advise.cpp` prefixes every title with `Expected: ` or `Detected: ` and sets `Level::None` for Info findings. Rule `A-101` of `scripts/check-layering.py` bans Q includes, `<filesystem>`, `<fstream>`, `<thread>`, `<cstdio>` and `::now(` under `src/advisor`; `<chrono>` types are allowed. | The matcher uses `std::chrono::sys_seconds` as input, never `now()` (REQ-F-026). It mirrors the news types instead of including domain headers (5a D-2). The prefix is added by the engine for free (D-12). |
| F-5 | `AdvisorService::captureBaseline` stores `Baseline::old_packages` = the `PackageFacts` that `LocalPackagesCollector` read at Apply (collector `wanted()` for every purpose). `PackageFacts` has no install date; `LocalPackageFacts` (domain) has none; `AlpmLocalPackageFactsSource::factsOf()` does not read `alpm_pkg_get_installdate`. | Adding `install_date` to the three structs makes the baseline carry install dates with no new baseline field (REQ-F-029, D-8, OQ-N7). |
| F-6 | Aggregate initialisation in the code base lists every member (`PackageFacts{... .dkms_trees = {}}`, every `Finding{...}` in 11 rule files, `tests/support/fake_advisor_port.h`, `tests/advisor/advisor_engine_test.cpp`; `Change{... .replaced_by = {}}`). | Adding a member to `PackageFacts` or `Finding` may need a mechanical edit of those initialisers if the warning set flags omitted designated members. T-N05 builds first and fixes exactly what the compiler reports (R-9). |
| F-7 | `AdvisorService` jobs run on `WorkRunner::run(work, done)` workers and call `advise()` there; `done` runs on the service thread. `AdvisorService(WorkRunner&, collector, hook_reader)` is built in `apps/packages/app/PackagesApplication.cpp`. `SystemClock` (`update_check_runtime.h`) and `Clock` (`update_check_ports.h`) exist. | The cache read happens inside the worker job: no new thread, no new signal. The service gains one defaulted constructor argument (D-9). |
| F-8 | `AdvisorReportView::detailRows()` maps findings to `QVariantMap` rows (`kind`: group, finding, evidence, task, coverage); `AdvisorCard.qml` renders them in a `ListView` with a `Loader` per row; `advisor` (an `AdvisorController`) is passed for the copy action. 5a REQ-F-053 says the card has exactly two kinds of control (expand, copy). | A news finding adds `published` and `link` keys to its row and one `Controls.Button` in `findingRow`. This is a third control kind: the 5a control-enumeration test changes (section 14, gap G-2). |
| F-9 | `Qt6::Network` is a public link of `holonight_packages_backends` and the GUI links `holonight_packages_backends`, so the GUI binary can reach `QNetworkAccessManager` transitively. The SPEC's grep (REQ-F-008) is source-based. | The fetcher goes in its own libalpm-free target `holonight_packages_news_fetcher` that only `holonight-packaged` and tests link. A new layering rule N-001 keeps network code out of the GUI sources (D-2, section 11.3). |
| F-10 | `QXmlStreamReader` (`QtCore/qxmlstream.h` lines 349-350) has `setEntityExpansionLimit(int)` / `entityExpansionLimit()`. It never loads external entities: an external entity reference is reported as an unresolved `EntityReference` token. | REQ-F-045 holds by construction; the design adds the explicit expansion limit and rejects any DOCTYPE (D-11, OQ-N13). |
| F-11 | The tests have no loopback HTTP server; `tests/packaged/private_bus.h` and `packaged_update_check_dbus_test.cpp` run a private session bus and the service in-process. `tests/main.cpp` provides a `QCoreApplication`. Task targets: `task test`, `task layering-check`, `task bench:advisor`, `task check:integration` (Taskfile.yml). | A small `LoopbackFeedServer` (`QTcpServer`, scripted responses, request recorder) is new test support (section 11.1). Benchmarks extend `bench:advisor`. |
| F-12 | `README.md` documents `packages.toml` under "Online update check" with `[updates] check_interval_minutes`. | The same table documents `arch_news`; the user documentation of REQ-C-012 goes there (T-N11). |

## 3. Components and module placement

### 3.1 Diagram and dependency direction

```
  holonight-packaged (session service, one process)                    holonight-packages (GUI, unprivileged)
 +-----------------------------------------------------------+        +------------------------------------------------+
 | main.cpp  wires  UpdateCheckService --checkStarted--+      |        | qml/advisor/AdvisorCard.qml  (+ link button)   |
 |                                                      v      |        |     ^ detailRows(published, link, packages)    |
 | apps/packaged/ArchNewsService   (main thread, QThread owner)|        | apps/packages/app  AdvisorReportView,          |
 | apps/packaged/PackagedConfig    ([updates] arch_news)       |        |     AdvisorController::openNewsLink            |
 |      | queued call                                          |        |     PackagesApplication (composition root)     |
 |      v   worker thread                                      |        |            | ReportDone                        |
 | src/backends  ArchNewsFetcher  (QNetworkAccessManager)      |        | src/application  AdvisorService                |
 |               ArchNewsParser   (QXmlStreamReader)           |        |   buildNewsInput(store, now) --NewsRuleInput-->|
 |      | NewsCache  (domain types, merge functions)           |        |            | ExtraRule                         |
 |      v                                                      |        | src/advisor  advise() + makeArchNewsRule()     |
 | src/persistence  JsonNewsCacheStore::save (atomic write)    |        |   tokenizer, windows, N1 finding, notes        |
 +-----------------------------+-------------------------------+        +----------------------+-------------------------+
                               |  $XDG_CACHE_HOME/holonight-packages/arch-news.json  (next to update-snapshot.json)
                               +--------------------------------------------------------------> JsonNewsCacheStore::load (const)
                                                           no D-Bus change; no other channel
```

Dependency direction (unchanged): `qml` -> `apps/packages/app` -> `src/application` -> (`src/platform` -> `src/advisor`) and `src/domain` <- `src/backends`, `src/persistence`. New edges: `holonight-packaged` -> `holonight_packages_news_fetcher` -> `holonight_packages_domain`; `holonight_packages_news_cache` (persistence) -> `holonight_packages_domain`; `holonight_packages_application` and the GUI -> `holonight_packages_news_cache` (read-only through the domain port). `src/advisor` still links nothing. `apps/helper`, `src/transaction` and `src/helper_protocol` are not touched (REQ-C-004).

### 3.2 New and changed files

| Path | Target | New/changed | Content |
|---|---|---|---|
| `src/domain/include/holonight_packages_domain/arch_news.h`, `src/domain/src/arch_news.cpp` | `holonight_packages_domain` | new | `NewsItem`, `NewsCache`, `NewsFetchFailure`, pure merge functions `applyFeed`, `applyNotModified`, `applyFailure`, `reconcileEnabled`, constants (section 5.1) |
| `src/domain/include/holonight_packages_domain/news_cache_store.h` | same | new | `NewsCacheStore` port, `NewsCacheLoad`, `NewsStoreError` |
| `src/domain/include/holonight_packages_domain/local_package_facts.h` | same | changed | `LocalPackageFacts::install_date` |
| `src/persistence/include/holonight_packages_persistence/cache_locations.h` | `holonight_packages_snapshot_store` | changed | `kNewsCacheFileName = "arch-news.json"` |
| `src/persistence/include/.../json_news_cache_store.h`, `src/json_news_cache_store.cpp`, `src/atomic_file.{h,cpp}` | new `holonight_packages_news_cache` (STATIC; links `holonight_packages_domain`, `holonight_packages_snapshot_store`, `Qt6::Core`; no libalpm) | new | JSON codec, `load()` const, `save()`, atomic write helper with the `beforeRename` hook |
| `src/backends/include/holonight_packages_backends/arch_news_parser.h`, `src/arch_news_parser.cpp` | new `holonight_packages_news_fetcher` (STATIC; links `holonight_packages_domain`, `Qt6::Core`, `Qt6::Network`; no libalpm) | new | `parseArchNewsFeed()` |
| `.../arch_news_fetcher.h`, `src/arch_news_fetcher.cpp` | same | new | `ArchNewsFetcher`, `resolveFeedUrl()`, `ArchNewsOptions` |
| `src/backends/src/alpm_local_package_facts_source.cpp` | `holonight_packages_backends` | changed | `factsOf()` sets `install_date` from `alpm_pkg_get_installdate` |
| `src/advisor/include/holonight_packages_advisor/arch_news.h` | `holonight_packages_advisor` | new | `NewsItem`, `NewsCacheState`, `NewsRuleInput`, `tokenizeTitle()`, `makeArchNewsRule()` |
| `src/advisor/src/arch_news_rule.cpp`, `news_tokenizer.cpp` | same | new | matcher, windows, finding, coverage notes |
| `src/advisor/include/.../host_facts.h` | same | changed | `PackageFacts::install_date` |
| `src/advisor/include/.../report.h` | same | changed | `NewsRef`, `Finding::news` |
| `src/platform/src/local_packages_collector.cpp` | `holonight_packages_platform` | changed | `toAdvisor()` copies `install_date` |
| `src/application/include/.../arch_news_input.h`, `src/arch_news_input.cpp` | `holonight_packages_application` | new | `buildNewsInput()` (store + now -> `advisor::NewsRuleInput`) |
| `src/application/include/.../advisor_service.h`, `src/advisor_service.cpp` | same | changed | `AdvisorNewsSource` argument; passes the rule to `advise()` |
| `src/application/include/.../update_check_service.h`, `src/update_check_service.cpp` | same | changed | signal `checkStarted(CheckOrigin)`, emitted in `beginCheck()` |
| `apps/packaged/ArchNewsService.{h,cpp}` | `holonight_packaged_service` | new | thread owner, `checkStarted` slot, outcome logging |
| `apps/packaged/PackagedConfig.{h,cpp}`, `apps/packaged/main.cpp`, `apps/packaged/CMakeLists.txt` | same, `holonight-packaged` | changed | `archNewsEnabled()`, wiring, link `holonight_packages_news_fetcher`, `holonight_packages_news_cache` |
| `apps/packages/app/AdvisorReportView.cpp`, `AdvisorController.{h,cpp}`, `PackagesApplication.cpp`, `apps/packages/CMakeLists.txt` | `holonight-packages` | changed | news row keys, `openNewsLink`, store and clock wiring, link `holonight_packages_news_cache` |
| `qml/advisor/AdvisorCard.qml` | QML module | changed | date label and link button in `findingRow` |
| `scripts/check-layering.py`, `tests/policy/test_layering_policy.py` | policy | changed | rules N-001 to N-004 (section 11.3) |
| `tests/...`, `Taskfile.yml`, `README.md`, `apps/helper/README.md`, `AGENTS.md` (structure sentence) | tests, docs | new/changed | section 11, T-N11 |

`apps/packaged/dbus/org.holonight.Packages1.Updates.xml`, the polkit policy, the bus policy, `apps/helper`, `src/transaction`, `src/helper_protocol` and `docs/sdd/deterministic-advisor/` do not change.

## 4. Data model

### 4.1 Domain types (`src/domain`, `holonight_packages_domain`, namespace `holonight_packages_domain`; Qt-free)

```cpp
// arch_news.h
using NewsTime = std::chrono::sys_seconds;                      // UTC, whole seconds

struct NewsItem {
  std::string guid;     // non-empty, at most 512 bytes
  std::string title;    // non-empty, at most 512 bytes
  std::string link;     // non-empty, at most 2048 bytes; scheme is NOT checked here (REQ-F-037 is a display rule)
  NewsTime published;   // pubDate, UTC
  bool operator==(const NewsItem&) const = default;
};

struct NewsCache {
  bool enabled = true;                         // the setting as packaged last saw it (D-4)
  std::optional<NewsTime> checked_at;          // last 200 or 304
  std::optional<NewsTime> fetched_at;          // last 200
  std::string etag;                            // empty: not stored
  std::string last_modified;                   // empty: not stored
  std::string last_error;                      // empty: the last fetch did not fail
  std::vector<NewsItem> items;                 // sorted: published descending, then guid ascending
  bool operator==(const NewsCache&) const = default;
};

inline constexpr std::chrono::days kNewsRetention{365};        // REQ-F-012
inline constexpr std::size_t kMaxNewsItems = 500;              // load rejects more; merge keeps the newest 500
inline constexpr std::size_t kMaxFeedItems = 100;              // parser rejects a feed with more

// Pure state transitions; no I/O, no clock (the caller passes `now`). Each returns the new cache.
[[nodiscard]] NewsCache applyFeed(NewsCache cache, std::vector<NewsItem> feed, std::string etag,
                                  std::string last_modified, NewsTime now);          // REQ-F-004, 011, 012
[[nodiscard]] NewsCache applyNotModified(NewsCache cache, NewsTime now);             // REQ-F-003
// nullopt: the text equals the stored last_error (no write, REQ-F-015).
[[nodiscard]] std::optional<NewsCache> applyFailure(const NewsCache& cache, std::string message);  // REQ-F-005
[[nodiscard]] std::optional<NewsCache> reconcileEnabled(const NewsCache& cache, bool enabled);     // nullopt: unchanged
```

`applyFeed` upserts by guid (`title`, `link`, `published` taken from the feed), keeps stored items absent from the feed, removes items with `published < now - 365 days` (`published == now - 365 d` is kept: OQ-N11), sorts, clears `last_error`, sets `checked_at = fetched_at = now`, stores both validators (an absent header clears the stored one), and trims to `kMaxNewsItems` newest. `applyNotModified` sets only `checked_at` and clears `last_error`.

```cpp
// news_cache_store.h
enum class NewsFileState : std::uint8_t { Absent, Valid, Invalid };    // Invalid = unreadable or not a valid document
struct NewsCacheLoad { std::optional<NewsCache> cache; NewsFileState state = NewsFileState::Absent; };
struct NewsStoreError { std::string message; };
class NewsCacheStore {
 public:
  /* special members as UpdateSnapshotStore */
  virtual ~NewsCacheStore();
  [[nodiscard]] virtual std::expected<NewsCacheLoad, NewsStoreError> load() const = 0;     // read-only; any process
  [[nodiscard]] virtual std::expected<void, NewsStoreError> save(const NewsCache& cache) = 0;   // holonight-packaged only
};
```

The GUI holds a `std::shared_ptr<const NewsCacheStore>`; `save` is not callable through it (the same device as `SnapshotFileReader`).

```cpp
// local_package_facts.h: one new member, last, defaulted
struct LocalPackageFacts { /* existing */ std::int64_t install_date = 0; };   // Unix seconds; 0 = unknown
```

### 4.2 Advisor types (`src/advisor`, std types only)

```cpp
// host_facts.h
struct PackageFacts { /* existing members */ std::int64_t install_date = 0; };  // Unix seconds; 0 = unknown

// report.h
struct NewsRef {                              // the structured part of a news finding (D-10)
  std::string link;                           // as stored; the view decides whether to offer it
  std::chrono::sys_seconds published;
  std::vector<std::string> packages;          // transaction order
};
struct Finding { /* existing members */ std::optional<NewsRef> news; };   // nullopt for every 5a finding

// arch_news.h
struct NewsItem { std::string guid, title, link; std::chrono::sys_seconds published; };    // mirror of the domain type
enum class NewsCacheState : std::uint8_t { Disabled, Missing, Available };
struct NewsRuleInput {
  NewsCacheState state = NewsCacheState::Missing;
  std::vector<NewsItem> items;                                // used only when Available
  std::optional<std::chrono::sys_seconds> checked_at;
  std::string last_error;                                     // empty: none
  std::chrono::sys_seconds now;                               // the report's current time (REQ-F-026)
};
inline constexpr std::chrono::days kFreshInstallWindow{30};   // REQ-F-025
inline constexpr std::chrono::hours kStaleAfter{24};          // REQ-F-038

[[nodiscard]] std::vector<std::string> tokenizeTitle(std::string_view title);        // REQ-F-021, exposed for tests
[[nodiscard]] ExtraRule makeArchNewsRule(NewsRuleInput input);                       // REQ-F-034
```

Install dates are not a factory argument: the rule reads them from `RuleContext` (pre-report: `context.index->installed(name)->install_date`; post-report: the entry of `context.baseline->old_packages`). The factory carries only what is not already in the context (D-8).

### 4.3 `arch-news.json` (schema version 1)

```json
{
  "schemaVersion": 1,
  "enabled": true,
  "checkedAt": "2026-12-03T09:00:00Z",
  "fetchedAt": "2026-12-02T09:00:00Z",
  "etag": "\"5f1c...\"",
  "lastModified": "Tue, 02 Dec 2026 08:12:00 GMT",
  "lastError": "HTTP 503",
  "items": [
    { "guid": "https://archlinux.org/news/glibc-241-corrupting-discord-installation/",
      "title": "glibc 2.41 corrupting Discord installation",
      "link": "https://archlinux.org/news/glibc-241-corrupting-discord-installation/",
      "pubDate": "2026-11-20T10:30:00Z" }
  ]
}
```

- `schemaVersion` (integer) must be 1. `enabled` (bool) is optional on read and means `true` when absent. `checkedAt`, `fetchedAt`, `etag`, `lastModified`, `lastError` are present only when set (REQ-F-014: `lastError` only while the last fetch failed). Times are ISO 8601 UTC strings ending in `Z`, whole seconds (`Qt::ISODate`), parsed strictly; a time with an offset or a fraction makes the file Invalid.
- Each item has exactly the four keys `guid`, `title`, `link`, `pubDate`, all strings, the first three non-empty. No other item key is ever written (REQ-F-013); unknown keys in the file are ignored on read.
- Limits on read: file at most 1 MiB, at most `kMaxNewsItems` items, each string within its cap; anything else is Invalid (treated as missing, REQ-F-016).
- Size: a 100-item cache with 300-byte items is about 34 KiB with `QJsonDocument::Indented`, under the 64 KiB bound of REQ-NF-003 (verified by a test, not assumed).

## 5. Interfaces

### 5.1 Parser (`holonight_packages_backends/arch_news_parser.h`)

```cpp
enum class NewsParseError : std::uint8_t { NotXml, DtdNotAllowed, NoItems, MissingField, BadDate, TooManyItems, EntityLimit };
[[nodiscard]] std::string_view parseErrorText(NewsParseError error) noexcept;      // "malformed XML", "DOCTYPE not allowed", ...

// Pure over bytes. Reads only rss/channel/item/{guid,title,link,pubDate}; every other element is skipped.
[[nodiscard]] std::expected<std::vector<holonight_packages_domain::NewsItem>, NewsParseError>
parseArchNewsFeed(std::span<const std::byte> document);
```

Implementation rules (REQ-F-042 to REQ-F-046, D-11):

- One `QXmlStreamReader`, `setEntityExpansionLimit(1024)` (set explicitly, independent of the Qt default), no `QDomDocument`.
- A `DTD` token ends the parse with `DtdNotAllowed`. The real feed has no DOCTYPE. External entities are unreachable (F-10); rejecting the DOCTYPE also removes internal entity declarations.
- `readElementText(QXmlStreamReader::ErrorOnUnexpectedElement)` for the four fields; whitespace trimmed; `pubDate` with `QDateTime::fromString(text, Qt::RFC2822Date)` converted to UTC (`toSecsSinceEpoch`), invalid -> `BadDate`.
- An `<item>` lacking any of the four fields (or with an empty one), a document with zero items, a feed with more than `kMaxFeedItems` items, or an unclosed document gives an error and no items. Strings above their caps are `MissingField` (a bad item rejects the feed: partial feeds are not merged, REQ-F-042).
- An empty body is `NotXml` (REQ-F-044).

### 5.2 Fetcher (`holonight_packages_backends/arch_news_fetcher.h`)

```cpp
inline constexpr std::string_view kArchNewsUrl = "https://archlinux.org/feeds/news/";
inline constexpr std::chrono::milliseconds kArchNewsTimeout{15'000};     // REQ-F-007 (a GTest asserts it)
inline constexpr std::size_t kArchNewsMaxBytes = 1'048'576;              // REQ-F-043
inline constexpr std::string_view kArchNewsOverrideVariable = "HOLONIGHT_PACKAGED_NEWS_URL";   // OQ-N5

struct FeedUrl { QUrl url; std::string rejection; };                      // rejection non-empty: no request, lastError
// REQ-F-047, REQ-F-049: unset or empty -> the fixed URL. Set -> only file:// or http://127.0.0.1 / http://localhost.
[[nodiscard]] FeedUrl resolveFeedUrl(const std::function<std::optional<std::string>(std::string_view)>& env);

struct ArchNewsOptions {
  QUrl url;                                                   // from resolveFeedUrl
  std::string url_rejection;                                  // non-empty: fetch() records it and sends nothing
  std::chrono::milliseconds timeout = kArchNewsTimeout;       // injectable (REQ-F-007)
  std::function<holonight_packages_domain::NewsTime()> now;   // injectable clock; required
  std::function<bool()> enabled;                              // the setting; read at every fetch (REQ-F-018)
  std::shared_ptr<holonight_packages_domain::NewsCacheStore> store;
};

enum class NewsFetchOutcome : std::uint8_t { Disabled, Updated, NotModified, Failed };
struct NewsFetchResult { NewsFetchOutcome outcome; bool wrote; std::string detail; };   // detail: lastError text or ""

// A QObject so that its QNetworkAccessManager and timer belong to one thread. Created on, and used from, the thread
// that runs its event loop (the worker of ArchNewsService, or the test thread). Single flight: a second fetch()
// while one runs adds a pending turn (REQ-NF-004).
class ArchNewsFetcher : public QObject {
  Q_OBJECT
 public:
  explicit ArchNewsFetcher(ArchNewsOptions options, QObject* parent = nullptr);
 public slots:
  void fetch();                                // at most one request, no retry (REQ-NF-004)
 signals:
  void finished(const holonight_packages_backends::NewsFetchResult& result);   // exactly once per fetch()
 private:
  /* QNetworkAccessManager (lazy), QNetworkReply*, deadline QTimer, byte buffer, ArchNewsOptions */
};
```

`fetch()` sequence:

1. `enabled()` false: load the cache (absent/invalid -> a fresh `NewsCache`), `reconcileEnabled(cache, false)`; save when it returns a value; emit `Disabled`. No request (REQ-F-018, REQ-F-019: the file and items stay).
2. `url_rejection` non-empty: `applyFailure("feed URL override rejected")`, save when changed, emit `Failed`; no request (REQ-F-049).
3. Load the cache (`Invalid` -> empty cache, REQ-F-016); set `enabled = true` on it.
4. Build the request: the URL; `User-Agent: holonight-packaged`; `If-None-Match` and `If-Modified-Since` only when stored (REQ-F-002); `Accept-Encoding: identity` (no compression, so the 1 MiB cap bounds real bytes and there is no decompression bomb); cookies and cache control set to manual / always-network; `RedirectPolicyAttribute = UserVerifiedRedirectPolicy`, at most 3 redirects. No package, host or user data is ever added (REQ-F-050).
5. Start one `QTimer::singleShot(timeout)` as the overall deadline (not an inactivity timeout, so REQ-F-007 holds literally); on expiry `reply->abort()` and the failure is "request timeout".
6. `redirected(QUrl)`: accept (`reply->redirectAllowed()`) only when the target scheme is `https`; otherwise abort with "redirect rejected" (REQ-F-047, REQ-F-048). A redirect is part of the same fetch, not a retry.
7. On `metaDataChanged`, a `Content-Length` above `kArchNewsMaxBytes` aborts with "response larger than 1 MiB". On every `readyRead`, bytes are appended and the buffer is checked against the cap (chunked bodies); exactly 1 MiB passes, 1 MiB + 1 aborts (REQ-F-043).
8. A reply with status 200 and `QNetworkReply::NoError` passes the body to `parseArchNewsFeed` and applies it with `applyFeed`. A successful `file://` read takes the same path. Status 304 with `NoError` renews freshness through `applyNotModified` only if the request sent a conditional header. A reply error on status 200 or 304 follows the network failure path. HTTP failures include the status code, including an unsolicited 304. Network failures include the sanitized error string, with control characters removed and a 160-byte limit. Feed parse failures include the reason from `parseErrorText()`.
9. Save: success always saves once (REQ-F-015). Failure saves only when `applyFailure` returns a value (the text changed) or when the file was absent or Invalid (so the GUI can show the note). The save is `store->save()`; a save error is logged and reported as `Failed` without changing the in-memory result.

The pure part (steps 8 and 9 without I/O) is the domain functions of section 4.1, so merge, pruning, 304 and failure rules are tested without a network (section 11).

### 5.3 Cache store (`holonight_packages_persistence/json_news_cache_store.h`)

```cpp
struct JsonNewsCacheStoreHooks { std::function<bool()> beforeRename; };   // fault injection, as for the snapshot store

class JsonNewsCacheStore final : public holonight_packages_domain::NewsCacheStore {
 public:
  static constexpr int kSchemaVersion = 1;
  static constexpr std::uintmax_t kMaxFileBytes = 1ULL << 20;
  explicit JsonNewsCacheStore(std::filesystem::path file, JsonNewsCacheStoreHooks hooks = {});
  [[nodiscard]] std::expected<NewsCacheLoad, NewsStoreError> load() const override;
  [[nodiscard]] std::expected<void, NewsStoreError> save(const NewsCache& cache) override;
 private: /* file_, hooks_ */
};
```

`save()` serialises and validates the bytes against the same schema and limits as `load()`. Validation failure returns a save error before any temporary file is created. For valid bytes, it calls `writeFileAtomically(directory, ".arch-news-XXXXXX", bytes, hooks.beforeRename)` from `atomic_file.cpp`: `mkstemp`, full `write` loop, `fsync`, hook, `rename`, directory `fsync`, temp file removed on every failure path. `load()` returns `Absent` when the file does not exist, `Invalid` for a non-regular file, a file over the cap, a read that yields non-JSON, or a schema violation, and an error only for an I/O failure on an existing file. It takes no lock: the atomic rename is the publication point. `JsonUpdateSnapshotStore` is not refactored onto the new helper in this change (D-6).

### 5.4 Matcher and rule (`src/advisor/src/arch_news_rule.cpp`, `news_tokenizer.cpp`)

Tokenizer (REQ-F-021, byte-wise over UTF-8, locale-free):

1. Split at ASCII whitespace and at every ASCII punctuation character except `-`, `+`, `.`, `_`. Also split at these Unicode code points (decoded from UTF-8 in a ten-entry constexpr table): U+00A0, U+2013, U+2014, U+2018, U+2019, U+201C, U+201D, U+2026, U+00AB, U+00BB. Any other byte >= 0x80 stays in the token.
2. Strip leading and trailing `-`, `.`, `_` (never `+`); lower-case ASCII only; drop empty tokens.

The eight table rows of REQ-F-021 are the golden test; the Unicode splits are additional rows (D-13).

Rule `N1`, in order, for `makeArchNewsRule(input)`'s function `(const RuleContext& context, RuleOutput& out)`:

1. `state == Disabled`: one coverage note `{source "news", text "Arch News checking is disabled"}`; return (no finding, no stale, no missing, no error note: REQ-F-040).
2. `state == Missing`: note "Arch News has not been checked yet."; return (REQ-F-039).
3. Notes for `Available`: stale when `checked_at` and `now - checked_at > 24h` (strict): "Arch News matching may be incomplete: the news cache is N hours old." with `N = duration_cast<hours>(now - checked_at).count()` (24h + 1 s gives "24"); error when `last_error` is non-empty: "Arch News could not be refreshed: " + last_error + "."; and the missing note when `checked_at` is absent and `last_error` is empty (a file that has never held a successful check). Notes do not stop matching: the stored items are still matched.
4. Build `names`: for each change, `change.name` and, for `Replace`, `replaced_by`, lower-cased, de-duplicated, keeping transaction order. Each name gets a basis: **installed** for a change of kind Upgrade, Remove or Replace (the installed side), **fresh** for kind Install and for `replaced_by`.
5. For an installed name, the install date is found as above (pre: `context.index->installed(name)`; post: the entry in `context.baseline->old_packages`). A date of 0, an entry that is absent, or a post-report whose baseline or `old_packages` is null makes the date unknown: the name falls back to the fresh window. Candidate construction counts each distinct installed name with a missing date, even if no title matches it. If the count is non-zero, one note "Install dates were unavailable for N packages; the news of the last 30 days was used for them." (D-8).
6. For each item (items arrive sorted newest first): `tokens = tokenizeTitle(title)`; for each token that equals a name (hash lookup), the name passes the item's window when: installed with a known date -> `published > date` (strict); otherwise -> `published >= now - 30 days` (no upper bound: a clock that runs behind must not hide an item that is already published, D-14). Collect passing names in transaction order, without duplicates.
7. No passing name: no finding. Otherwise exactly one finding (REQ-F-028):
   - `rule_id "N1"`, `title` = the item's title (the engine adds `Expected: ` or `Detected: `, D-12).
   - Severity: `Phase::Pre` and `isManualIntervention(title)` -> `Action`, `Level::ManualIntervention`; every other case (non-manual title, or any title in `Phase::Post`) -> `Info`, `Level::None` (REQ-F-030 to REQ-F-032). `isManualIntervention` lower-cases the title, collapses ASCII whitespace runs to one space and searches for `manual intervention`.
   - `explanation`: Action: "Arch News says this update needs manual intervention. Read the article before you apply it."; Info (pre): "An Arch News item mentions a package of this transaction."; Info (post): "An Arch News item mentioned a package that was just changed. It is shown as a reminder."
   - `evidence`: one row `{"Packages", "glibc, pacman"}`.
   - `news = NewsRef{link, published, packages}`.

The rule never reads the system clock, a file, or a setting; every input is in `NewsRuleInput` or `RuleContext` (REQ-F-026, REQ-C-002). Cost: one pass over `items x tokens` with hash lookups; no per-item scan of the changes (REQ-NF-001).

### 5.5 Application layer (`src/application`)

```cpp
// arch_news_input.h — Qt-free
[[nodiscard]] holonight_packages_advisor::NewsRuleInput buildNewsInput(
    const holonight_packages_domain::NewsCacheStore& store, std::chrono::sys_seconds now);
```

`buildNewsInput` calls `store.load()`: an I/O error, `Absent` or `Invalid` gives `Missing`; `Valid` with `enabled == false` gives `Disabled` (items dropped); otherwise `Available` with the items mapped to the advisor mirror, `checked_at` and `last_error` copied. It does not format any text; the wording is in the rule.

```cpp
// advisor_service.h
struct AdvisorNewsSource {
  std::shared_ptr<const holonight_packages_domain::NewsCacheStore> store;   // null: no news rule at all
  std::shared_ptr<Clock> clock;                                              // required when store is set
};
AdvisorService(WorkRunner&, std::shared_ptr<const HostFactsCollector>, HookFileReader, AdvisorNewsSource news = {});
```

In `startPreReport` and `startPostReport` the worker lambda, after the collectors, does `std::array<ExtraRule,1> extra{makeArchNewsRule(buildNewsInput(*news.store, floorToSeconds(news.clock->now())))}` and calls `advise(phase, changes, host, baseline, facts, extra)`; with a null store it passes an empty span, so every existing test and the 5a behaviour are unchanged. The baseline job is untouched: `Baseline::old_packages` already carries the install dates (F-5).

### 5.6 Service wiring in `holonight-packaged`

```cpp
// UpdateCheckService (changed): in beginCheck(), after setStatus(checking)
signals: void checkStarted(holonight_packages_application::CheckOrigin origin);

// apps/packaged/ArchNewsService.h (new)
class ArchNewsService : public QObject {
  Q_OBJECT
 public:
  explicit ArchNewsService(ArchNewsOptions options, QObject* parent = nullptr);   // starts the worker QThread
  ~ArchNewsService() override;                                                    // quits and joins the thread
 public slots:
  void onCheckStarted();           // main thread; queues ArchNewsFetcher::fetch on the worker
 signals:
  void fetchFinished(const holonight_packages_backends::NewsFetchResult& result);   // for logging and tests
};
```

`ArchNewsService` creates the `ArchNewsFetcher` and moves it to its own `QThread`, so the `QNetworkAccessManager`, the deadline timer, the file reads of the setting and the cache, and the atomic write all run on that thread (REQ-NF-005). `main.cpp` builds the options: `resolveFeedUrl(processEnvironment)`, `now` from `SystemClock` floored to seconds, `enabled` = `[]{ return packaged_config::archNewsEnabled(path); }`, `store` = a `JsonNewsCacheStore(cache_dir / kNewsCacheFileName)`; it connects `UpdateCheckService::checkStarted` to `ArchNewsService::onCheckStarted`. When `cache_dir` has no value the service is not created (the same condition that disables online update checks) and the existing warning covers it. `fetchFinished` is logged with `qInfo` (outcome and `detail`; never item text).

```cpp
// PackagedConfig.h (changed)
// [updates] arch_news = true|false.  Missing file, missing key -> true.  A present non-bool value -> true plus a warning.
// Read from the file on every call (a small file), so an edit applies at the next check without a restart.
[[nodiscard]] bool archNewsEnabled(const std::optional<std::filesystem::path>& path, std::string* warning = nullptr);
```

A warning for a bad value is logged once per distinct text, not per check.

### 5.7 GUI view-model and controller

`AdvisorReportView::detailRows()` (changed): for a finding with `news`, the finding row gets two more keys: `published` (a `QString`: `QLocale().toString(QDateTime::fromSecsSinceEpoch(secs).date(), QLocale::ShortFormat)`, the user's local date, OQ-N9) and `link` (the stored link when `isOfferableLink(link)`, otherwise an empty string; REQ-F-037). Everything else about the row (title, explanation, evidence "Packages: ...", level group) is as in 5a.

```cpp
// AdvisorReportView.h (changed, static helper, unit-tested)
[[nodiscard]] static bool isOfferableLink(const QString& link);   // QUrl(link, StrictMode) valid, scheme "https", non-empty host

// AdvisorController.h (changed)
using UrlOpener = std::function<void(const QUrl&)>;
void setUrlOpener(UrlOpener opener);                              // default: QDesktopServices::openUrl
Q_INVOKABLE void openNewsLink(const QString& link) const;         // re-validates with isOfferableLink, then opener_(QUrl)
```

`openNewsLink` is the only new invokable. It makes no network request (REQ-F-036); a non-`https` string is dropped silently.

QML (`AdvisorCard.qml`, `findingRow`): below the title, `HnLabel { objectName: "advisorNewsDate"; role: HnTypographyRole.Caption; rawText: qsTr("Published %1").arg(row.modelData.published); visible: row.modelData.published !== undefined && row.modelData.published.length > 0 }` and `Controls.Button { objectName: "advisorNewsLink"; text: qsTr("Open article"); visible: row.modelData.link !== undefined && row.modelData.link.length > 0; onClicked: root.advisor.openNewsLink(row.modelData.link) }`. Qualified `Controls.` import, no colour literal (A-108), no pointer or focus automation in tests.

### 5.8 Application wiring (composition root)

`PackagesApplication.cpp`: `appCacheDir(processEnvironment())` gives the directory; `auto news_store = std::make_shared<const JsonNewsCacheStore>(dir / kNewsCacheFileName)`; `AdvisorService(..., AdvisorNewsSource{news_store, std::make_shared<SystemClock>()})`. With no cache directory, the news source is empty and reports say "has not been checked yet" via an `Absent` store pointing at a non-existent path (the store is still built with the fallback path `std::filesystem::path()`, as `main.cpp` of packaged does for the snapshot).

### 5.9 D-Bus change: none

No method, property or signal is added or changed on `org.holonight.Packages1.Updates`, `org.holonight.Packages1.UpdateCheck` or `org.holonight.PackageHelper1`. `apps/packaged/dbus/org.holonight.Packages1.Updates.xml` has an empty diff; the existing test `IntrospectionOfTheCheckInterfaceMatchesTheCheckedInContractAndTypes` (tests/packaged/packaged_update_check_dbus_test.cpp) is the check of REQ-C-006. The GUI learns of a new cache only by reading the file when it builds a report (OQ-N2).

## 6. Data flow

### 6.1 Periodic check or CheckNow: fetch

```
 UpdateCheckScheduler / UpdateCheckAdaptor::CheckNow
   -> UpdateCheckService::requestCheck -> handleRequest (cooldown, join, capability) -> beginCheck
        -> emit checkStarted(origin)                                       (main thread)
        -> QtConcurrent::run(checker->checkForUpdates ...)                 (existing, unchanged, never waits for news)
   ArchNewsService::onCheckStarted  -> queued -> ArchNewsFetcher::fetch()  (news worker thread)
     enabled()?                      no -> load cache; reconcileEnabled(false) -> save if changed -> Disabled   [REQ-F-018/019]
     override rejected?              yes-> applyFailure -> save if text changed or file bad -> Failed          [REQ-F-049]
     load cache (Invalid -> empty); conditional GET (<= 1 request, 15 s deadline, 1 MiB cap)
        200 + parse ok   -> applyFeed(merge by guid, prune 365 d, validators, checkedAt = fetchedAt = now) -> save (always)
        304              -> applyNotModified (checkedAt only)                                                   -> save (always)
        any failure      -> applyFailure(text) -> save only if the text changed or the file was absent/invalid
     -> emit finished(result)  -> ArchNewsService::fetchFinished -> qInfo log
```

A fetch failure, a stalled server or a disabled setting changes nothing in the update check (REQ-F-006): the two jobs share no state, no lock and no signal path back.

### 6.2 Pre-report

```
 Preview opens -> TransactionController -> AdvisorController::planPreviewed -> AdvisorService::startPreReport(changes)
   worker: collector.collect(PreReport)             (host.packages now carry install_date)
           input = buildNewsInput(*news.store, now) (reads arch-news.json, no lock)
           report = advise(Pre, changes, host, nullptr, nullptr, {makeArchNewsRule(input)})
   service thread: done(report) -> AdvisorReportView::setReport -> card
```

### 6.3 Apply and the baseline

Unchanged from 5a (`AdvisorController::apply` -> `AdvisorService::captureBaseline` -> `flow_.confirm()`), with one difference in content: the baseline's `old_packages` entries now hold `install_date`, read from the local database at Apply, before the transaction starts (REQ-F-029). The 500 ms deadline and the late-baseline rule are as in 5a; a missing baseline leaves `old_packages` null and the post-report uses the 30-day window with a note (D-8).

### 6.4 Post-report

```
 result -> AdvisorController::transactionCommitted(changed, facts) -> AdvisorService::startPostReport
   worker: host = collect(PostReport)               (post-state: host.packages install dates are NOT used by the news rule)
           input = buildNewsInput(store, now)       (the cache as it is now, possibly newer than at preview time)
           report = advise(Post, changes, host, &baseline, &facts, {makeArchNewsRule(input)})
           -> N1 finding, always Info                (REQ-F-032)
```

## 7. Threading

| Thread | Work |
|---|---|
| `holonight-packaged` main thread | `UpdateCheckService`, the `checkStarted` connection, `ArchNewsService::onCheckStarted` (queues one call, returns), D-Bus service (never blocked by news, REQ-NF-005). |
| News worker thread (`QThread` owned by `ArchNewsService`) | `ArchNewsFetcher`: setting read, cache load and save, `QNetworkAccessManager`, deadline `QTimer`, parse. Its event loop is the QNAM's; no other component runs there. |
| GUI worker (existing `QtConcurrentWorkRunner` pool) | `buildNewsInput` (one small file read) and `advise()` inside the existing job. |
| GUI main thread | `AdvisorReportView` rows, `openNewsLink`. |

Each started check adds one turn to the fetch worker’s pending count. The worker drains turns in arrival order with one request in flight. Each turn loads the current cache and setting, so it uses the previous turn’s validators and completes without a request if news is disabled. Shutdown deletes the fetcher on its thread, discards pending turns, aborts the active reply, and joins the thread.

## 8. Failure vocabulary and `lastError` texts

One function `describeFailure(...)` in `arch_news_fetcher.cpp` produces every stored text, so tests and notes share one vocabulary (REQ-F-041): `"request timeout"`, `"HTTP <code>"`, `"network error: <detail>"`, `"response larger than 1 MiB"`, `"malformed feed: <reason>"` (reasons from `parseErrorText`), `"redirect rejected"`, `"feed URL override rejected"`. The stored text never contains the response body, a header value or an item string. The card note appends it verbatim (`"Arch News could not be refreshed: HTTP 503."`).

## 9. Presentation

- The collapsed card is unchanged: a news finding takes part in the 5a ordering (Action first, Info last) and may be the `reasonLine` when it is the highest finding.
- Expanded, a news finding reads: the title (`Expected: <news title>` or `Detected: <news title>`), the explanation, `Packages: ...`, `Published <local date>`, and an "Open article" button when the link is `https`. A finding with a non-`https` link shows no button and keeps the date (REQ-F-037).
- Coverage notes use the existing muted `advisorCoverageNote` rows; they appear in the pre-report, the post-report and the reopened last report without change (all three go through the same `AdvisorReportView`).
- Behaviour never changes the Apply action: nothing in the news path touches `TransactionController::confirm` or the confirm buttons (REQ-F-033).

## 10. Security and robustness

- **Transport:** the production URL is the constant `kArchNewsUrl`. Redirects are accepted only to `https`, at most 3. The override variable is honoured in every build but only for `file://` and `http://127.0.0.1|localhost`; it is logged once with `qWarning` when set (D-5). TLS is the platform default (system CA store, no pinning, no custom `QSslConfiguration`).
- **Request content:** the allowed request headers are exactly `Host`, `User-Agent: holonight-packaged`, `Accept`, `Accept-Encoding: identity`, `Accept-Language: en` (fixed, replacing Qt's locale-derived default), `Connection`, and the two conditional headers; no cache attributes are set, because `AlwaysNetwork` adds `Cache-Control` and `Pragma` and no network cache is installed; no cookie, no `Authorization`, no package data (REQ-F-050; the test asserts an allow-list because Qt always adds `Host` and `Connection`).
- **Response bounds:** 1 MiB raw cap checked from `Content-Length` and from the running byte count; identity encoding only; at most 100 items, strings at most 512/512/2048 bytes; entity expansion limit 1024 and DOCTYPE rejected; the cache file is also bounded on read (1 MiB, 500 items).
- **Stored data trust:** the file is written by the user's own service in the user's cache directory. It is still treated as untrusted on read (strict schema, caps), and its `link` is validated again before it is opened (`openNewsLink`).
- **No privilege:** the helper and `src/transaction` are untouched and have no network code (REQ-C-004; policy rule N-003).

## 11. Test plan

### 11.1 Support code and executables

New support: `tests/support/loopback_feed_server.h` (`QTcpServer` on 127.0.0.1, port 0; scripted responses: 200 with ETag/Last-Modified, 304, 302, 503, stall, exact-size and +1 byte bodies with `Content-Length` or chunked; records every request line and header set); `tests/support/news_fixtures.h` (feed builders, cache builders, `FakeNewsCacheStore`); `tests/fixtures/arch-news/` holding `real-feed.xml` (a feed captured once by hand from `archlinux.org`; the capture is a development step, never a test step), `empty-channel.xml`, `no-guid.xml`, `bad-date.xml`, `malformed.xml`, `external-entity.xml`, `entity-expansion.xml`, `description-marker.xml`. Every test sets the override to a loopback or `file://` source or constructs the fetcher with explicit options (REQ-C-007); policy rule N-004 greps for it.

| Executable | Change | Contents |
|---|---|---|
| `test_holonight_packages_advisor` | changed | `tests/advisor/advisor_news_test.cpp`: tokenizer table, matcher, windows, severity, coverage notes, one-finding rule, `advise()` equivalence with and without the rule. Still links only the advisor; `advisor_links_no_qt` stays. |
| `test_holonight_packages_checks` | changed | `tests/domain/arch_news_test.cpp` (merge, prune, 304, failure transitions with a fixed `NewsTime`), `tests/persistence/json_news_cache_store_test.cpp` (schema, corrupt, atomic, size), `tests/application/arch_news_input_test.cpp`, additions to `tests/application/advisor_service_test.cpp` (news rule wired, baseline install dates, no store means no rule). Libalpm-free and QtDBus-free as today. |
| `test_holonight_packages_news` | new (`tests/news/`) | `arch_news_parser_test.cpp`, `arch_news_fetcher_test.cpp` (loopback server and `file://`), `news_override_test.cpp`. Links `holonight_packages_news_fetcher`, `holonight_packages_news_cache`, GTest, `Qt6::Test`. A CTest `news_fetcher_not_in_gui` fails when the link line of `holonight-packages` (`link.txt` of the target) names `holonight_packages_news_fetcher` (N-001 covers the sources; this covers the link). |
| `test_holonight_packages` | changed | `tests/packaged/packaged_config_test.cpp` (`archNewsEnabled`), `tests/packaged/packaged_news_test.cpp` (periodic and `CheckNow` request counts through `UpdateCheckService` with `FakeClock`, disabled, update-result independence with a stalled server, D-Bus property read answered before a stalled fetch ends, within 1 s on the private bus), `tests/backends/alpm_local_package_facts_source_test.cpp` (install date read). |
| `test_holonight_packages_platform` | changed | `collectors_test.cpp`: `install_date` copied by `LocalPackagesCollector`. |
| `test_runtime_controls` | changed | `tests/runtime/test_transaction_dialogs.cpp` (class `RuntimeAdvisorCard`): news finding with date, packages, link; non-https link; Apply stays enabled; both styles through the existing `runtime_controls_Holonight` and `runtime_controls_Fusion` tests. Uses `FakeAdvisorPort` with a report built from `makeArchNewsRule` or a hand-built report; no feed server (REQ-F-008). |
| `test_holonight_advisor_bench` | changed | `tests/bench/advisor_bench_test.cpp`: news read plus rule on 100 items and a `-Syu`-sized change set (REQ-NF-001); cache write of 100 items (REQ-NF-002). Release only, median of five, recorded in the change's verification notes, never a ctest gate; `task bench:advisor`. |

Policy and fixtures: `tests/policy/test_layering_policy.py` gets fixtures for N-001 to N-004.

### 11.2 Mapping of the six-point acceptance set

| # | Acceptance point | Where |
|---|---|---|
| 1 | Parser (F-042 to F-046) | `ArchNewsParser.*` in `test_holonight_packages_news`: the real fixture, the four failure fixtures, oversized and empty bodies through the fetcher, external-entity and entity-expansion fixtures, plus the grep for `QDomDocument`. |
| 2 | Cache (F-004, F-009 to F-016) | `NewsMerge.*` (domain, pure), `JsonNewsCacheStore.*` (checks), `ArchNewsFetcher.*` against the loopback server and `file://` (merge by guid across two feeds, prune boundary, 304, atomic-write fault, corrupt file). |
| 3 | Matcher (F-020 to F-029) | `NewsTokenizer.*` (the REQ-F-021 table plus Unicode rows), `NewsMatcher.*` (windows at +/-1 s and 30 days, replace, one finding, baseline dates). |
| 4 | Rule and coverage (F-030 to F-032, F-038 to F-041) | `NewsRule.*`: severity table, headline, and the four note kinds. |
| 5 | UI (F-035 to F-037, F-033) | `NewsViewModel.*` (rows, link offer), `RuntimeAdvisorCard.News*` in both styles. |
| 6 | Integration (C-011) | `task check:integration` and the VM gate (section 13, OQ-N12). |

### 11.3 Policy rules (scripts/check-layering.py, new)

| Rule | Check |
|---|---|
| N-001 | `QNetwork`, `arch_news_fetcher`, `ArchNewsFetcher`, `feeds/news` and `HOLONIGHT_PACKAGED_NEWS_URL` do not appear in `apps/packages`, `src/application`, `src/advisor`, `src/platform`, `qml` (REQ-F-008, REQ-C-003). |
| N-002 | `QSettings`, `QFile`, `QXmlStreamReader`, `QNetwork` do not appear in `src/advisor` (REQ-C-003; the existing A-101 already bans `Q` includes, this adds the symbol check). |
| N-003 | `arch-news`, `arch_news`, `QNetwork` do not appear in `apps/helper`, `src/transaction`, `src/helper_protocol` (REQ-C-004). |
| N-004 | A test source under `tests/news` or `tests/packaged/packaged_news_test.cpp` that constructs `ArchNewsOptions` or calls `resolveFeedUrl` and contains `archlinux.org` outside `tests/fixtures` and the one REQ-F-047 test is a violation (REQ-C-007). |

### 11.4 Traceability: REQ -> component -> test

Suites: `NewsParser` = `ArchNewsParser`, `NewsFetch` = `ArchNewsFetcher`, `NewsMerge`, `NewsStore` = `JsonNewsCacheStore`, `NewsTok` = `NewsTokenizer`, `NewsMatch` = `NewsMatcher`, `NewsRule`, `NewsInput`, `NewsView` = `NewsViewModel`, `RtNews` = `RuntimeAdvisorCard.News*`, `PkgdNews` = `packaged_news_test`.

| REQ | Component | Test (proposed name) |
|---|---|---|
| F-001 | `UpdateCheckService::checkStarted`, `ArchNewsService` | `PackagedNewsTest.OnePeriodicCheckAndOneCheckNowEachMakeOneRequest` |
| F-002 | `ArchNewsFetcher` request build | `NewsFetchTest.SecondFetchSendsStoredValidators`, `NewsFetchTest.NoValidatorsSendsNoConditionalHeaders` |
| F-003 | `applyNotModified`, fetcher | `NewsMerge.NotModifiedRenewsOnlyCheckedAt`, `NewsFetchTest.Answer304KeepsItemsAndFetchedAt` |
| F-004 | `applyFeed`, fetcher | `NewsFetchTest.Answer200StoresItemsValidatorsAndTimes`, `NewsMerge.SuccessClearsLastError` |
| F-005 | `applyFailure`, fetcher | `NewsFetchTest.Status503KeepsItemsAndSetsLastError`, `NewsFetchTest.ConnectionRefusedKeepsItems` |
| F-006 | `ArchNewsService` (own thread) | `PackagedNewsTest.StalledNewsServerDoesNotDelayTheCheckResult`, `PackagedNewsTest.FailingNewsDoesNotChangeTheCheckResult` |
| F-007 | deadline timer, `kArchNewsTimeout` | `NewsFetchTest.StalledServerAbortsAtTheInjectedTimeout`, `NewsFetch.ProductionTimeoutIs15Seconds` |
| F-008 | N-001, composition root | policy fixture N-001, `news_fetcher_not_in_gui`, `AdvisorService.TheNewsRuleRunsInThePreAndThePostReport` |
| F-009 | `kNewsCacheFileName`, `JsonNewsCacheStore` | `NewsFetch.CacheIsWrittenNextToTheSnapshotFile` |
| F-010 | `atomic_file.cpp` | `NewsStoreTest.FailureBeforeRenameLeavesThePreviousFileByteIdentical` |
| F-011 | `applyFeed` | `NewsMerge.MergeByGuidKeepsAddsAndUpdates` |
| F-012 | `applyFeed` | `NewsMerge.Prunes366DaysKeeps365And364` |
| F-013 | parser, `JsonNewsCacheStore::serialize` | `NewsStoreTest.OnlyTheFourItemKeysAreWritten`, `ArchNewsParser.DescriptionIsNeverStored` |
| F-014 | `NewsCache`, store | `NewsStoreTest.MetadataFieldsRoundTrip`, `NewsFetchTest.FailureKeepsPreviousTimes` |
| F-015 | fetcher save policy | `NewsFetchTest.SameFeedTwiceWritesTwiceWithLaterCheckedAt`, `NewsFetchTest.TwoConsecutive503WriteOnce` |
| F-016 | `load()` Invalid, `buildNewsInput` | `NewsFetchTest.CorruptCacheIsReplacedByTheNextSuccess`, `NewsInputTest.CorruptFileIsMissing` |
| F-017 | `archNewsEnabled`, fetcher | `PackagedNewsTest.EmptySettingsFetches`, `PackagedConfigTest.ArchNewsDefaultsToTrue` |
| F-018 | fetcher step 1 | `PackagedNewsTest.DisabledMakesNoRequestOnCheckOrCheckNow` |
| F-019 | `reconcileEnabled`, `buildNewsInput` | `NewsFetchTest.DisablingKeepsTheFileAndItems`, `NewsInputTest.DisabledCacheIsDisabledState` |
| F-020 | rule step 6 | `NewsMatcher.LinkWordDoesNotMatch`, `NewsMatcher.TitleWordMatches` |
| F-021 | `tokenizeTitle` | `NewsTokenizer.Table` (eight REQ rows), `NewsTokenizer.UnicodePunctuationSplits` |
| F-022 | rule step 6 | `NewsMatcher.WholeTokenCaseInsensitive`, `NewsMatcher.ProvidesAreNotUsed`, `NewsMatcher.ValkeyOnlyNamesValkey` |
| F-023 | rule step 6 | `NewsMatcher.VersionTokensAreNotCompared` |
| F-024 | rule step 5, 6 | `NewsMatcher.InstalledWindowIsStrictlyAfterInstallDate` |
| F-025 | rule step 6 | `NewsMatcher.FreshInstallWindowIsThirtyDaysInclusive` |
| F-026 | `NewsRuleInput::now`, A-101 | `NewsMatcher.AllCasesUseAFixedNow`, policy A-101 |
| F-027 | rule step 4 | `NewsMatcher.ReplaceCountsBothNames` |
| F-028 | rule step 7 | `NewsMatcher.OneFindingNamesEveryPassingPackage`, `NewsMatcher.OnlyPassingPackagesAreNamed` |
| F-029 | baseline `old_packages`, rule step 5 | `NewsMatcher.PostUsesBaselineInstallDates`, `NewsMatcher.PostFreshInstallUsesThirtyDays`, `AdvisorService.BaselineCarriesInstallDates` |
| F-030 | rule step 7 | `NewsRule.ManualInterventionTitleIsActionAndRaisesHeadline` (both fixture titles) |
| F-031 | rule step 7 | `NewsRule.OtherTitlesAreInfoAndLevelNone` |
| F-032 | rule step 7 | `NewsRule.PostReportIsInfoOnly` |
| F-033 | design (no coupling), runtime | `RuntimeAdvisorCard.ANewsFindingShowsItsDateAndOpensOnlyItsArticle` |
| F-034 | `ExtraRule`, `advise()` | `NewsRule.AdviseWithoutTheRuleEqualsFiveAGolden`, `NewsRule.RuleAddsOnlyNewsFindings`; `git diff` of `rules.cpp` empty |
| F-035 | `AdvisorReportView::detailRows`, card | `AdvisorReportView.ANewsFindingCarriesItsDateAndItsHttpsLink`, `RuntimeAdvisorCard.ANewsFindingShowsItsDateAndOpensOnlyItsArticle` |
| F-036 | `openNewsLink`, `UrlOpener` | `AdvisorHookup.OpenNewsLinkHandsOnlyAnHttpsLinkToTheOpener`, `RuntimeAdvisorCard.ANewsFindingShowsItsDateAndOpensOnlyItsArticle` |
| F-037 | `isOfferableLink` | `AdvisorReportView.ANonHttpsNewsLinkIsNotOffered`, `RuntimeAdvisorCard.ANewsFindingWithANonHttpsLinkShowsTheDateWithoutTheButton` |
| F-038 | rule step 3 | `NewsRule.StaleNoteAfter24HoursPlusOneSecond` |
| F-039 | rule step 2 | `NewsRule.MissingCacheGivesOneNoteAndNoFinding` |
| F-040 | rule step 1 | `NewsRule.DisabledGivesTheSingleNote` |
| F-041 | rule step 3, `describeFailure` | `NewsRule.LastErrorNoteForEachFailureClass` |
| F-042 | parser | `ArchNewsParser.FourFailureFixturesKeepTheCache`, `ArchNewsParser.RealFeedParses` |
| F-043 | fetcher step 7 | `NewsFetchTest.OneMiBIsAcceptedAndOneMiBPlusOneIsRejected` (Content-Length and chunked) |
| F-044 | parser, fetcher | `NewsFetchTest.EmptyBodyKeepsItems` |
| F-045 | parser | `ArchNewsParser.ExternalEntityIsNotResolvedAndFileNotOpened`, `ArchNewsParser.EntityExpansionIsRejected` |
| F-046 | parser | policy grep (N-002 extended to `QDomDocument`), `ArchNewsParser.RealFeedParses` |
| F-047 | `resolveFeedUrl`, redirect check | `NewsOverride.UnsetUsesTheFixedUrl`, `NewsFetchTest.RedirectToHttpIsRejected` |
| F-048 | redirect check | same test, asserts "redirect rejected" |
| F-049 | `resolveFeedUrl` | `NewsOverride.RemoteHttpsIsRejectedWithoutARequest`, `NewsFetchTest.FileUrlReadsTheFixture` |
| F-050 | request build | `NewsFetchTest.RequestHeadersAreOnTheAllowList` |
| NF-001 | `buildNewsInput`, rule | `NewsBench.ReadAndMatch100Items` (bench, not a gate) |
| NF-002 | `JsonNewsCacheStore::save` | `NewsBench.Write100Items` (bench) |
| NF-003 | store | `NewsStoreTest.HundredItemsOf300BytesIsUnder64KiB` |
| NF-004 | single flight, no retry | `PackagedNewsTest.Status503IsOneRequestPerCheck` |
| NF-005 | news worker thread | `PackagedNewsTest.DBusReadIsAnsweredDuringAStalledFetch` |
| C-001 | CMake | review of the CMake diff (no new component, no new external target) |
| C-002 | advisor target | `advisor_links_no_qt`, `task layering-check` |
| C-003 | placement | policy N-001, N-002 |
| C-004 | untouched helper | `git diff --stat apps/helper src/transaction` empty; policy N-003 |
| C-005 | one file, one setting | `AdvisorService.NewsRuleWritesNothing` (directory listing unchanged), empty diff of `docs/sdd/deterministic-advisor/` |
| C-006 | no D-Bus change | introspection test unchanged and green; XML diff empty |
| C-007 | tests | policy N-004 |
| C-008 | layering | `task layering-check` |
| C-009 | style | `task format-check`, `task tidy` |
| C-010 | UI | `task qml-lint`, policy fixtures, `runtime_controls_Holonight`, `runtime_controls_Fusion` |
| C-011 | release gate | `task check:integration`; VM gate (OQ-N12) |
| C-012 | docs | grep of README and user docs for the four statements (T-N11) |
| C-013 | this table | each row above names a test |

## 12. Key decisions, alternatives, risks

### 12.1 Decisions

| # | Decision | Rationale |
|---|----------|-----------|
| D-1 | Fetch and write in `holonight-packaged`; the GUI reads the file; the matcher is a pure `ExtraRule`. | SPEC overview and REQ-F-008, REQ-C-008; one writer, no GUI network. |
| D-2 | The fetcher and parser are a separate libalpm-free target `holonight_packages_news_fetcher` in `src/backends`; only `holonight-packaged` and tests link it. Policy N-001 enforces the GUI boundary. | F-9: the GUI links `holonight_packages_backends`, which exposes `Qt6::Network`. A separate target makes "the GUI contains no fetcher" true in the link, not only in the sources. |
| D-3 | The hook is a new `UpdateCheckService::checkStarted(CheckOrigin)` signal emitted in `beginCheck()`; `ArchNewsService` listens in `main.cpp`. | F-3: `beginCheck()` is the only place that means "a check really started"; cooldown and join rules stay in one place. The signal is additive; the update path does not wait for the news path. |
| D-4 | The enable setting is `[updates] arch_news` in `packages.toml`, read by `packaged` at every fetch. `packaged` writes the effective value into the cache as `enabled`; the GUI reads `enabled` from the cache and never the toml (OQ-N1). | F-2: only `packaged` knows holonight-config. No D-Bus property is needed. Reading at each fetch means an edit takes effect at the next check without a restart. |
| D-5 | The override variable is `HOLONIGHT_PACKAGED_NEWS_URL`, honoured in every build, restricted to `file://` and loopback `http`, logged once when set (OQ-N5). | `check:integration` and the VM gate run Release-staged binaries and need it. The restriction removes the "redirect production traffic" risk (R-N8): a value naming any other host is rejected before a request. An attacker who can set the service's environment already controls the user session. |
| D-6 | A new `JsonNewsCacheStore` with its own `atomic_file.cpp` copies the snapshot store's write sequence and `beforeRename` hook; the snapshot store is not refactored. | Same atomicity (REQ-F-010) with no risk to a working writer; a later change may migrate it. The news store has no catalog lock or provenance sidecars, so sharing code beyond the helper adds nothing. |
| D-7 | Domain holds the state transitions (`applyFeed`, `applyNotModified`, `applyFailure`, `reconcileEnabled`) as pure functions of `(cache, input, now)`. | REQ-F-003, 004, 005, 011, 012, 015 are testable with a fixed clock and no network; the fetcher only does I/O and calls them. |
| D-8 | Install dates travel in `PackageFacts::install_date` (and `LocalPackageFacts::install_date`), read by `AlpmLocalPackageFactsSource` through `alpm_pkg_get_installdate`. The rule reads them from `RuleContext`: pre from the index, post from `baseline->old_packages`. An unknown date (0, entry absent, no baseline) falls back to the 30-day window with one coverage note (OQ-N7). | The baseline already stores old `PackageFacts` at Apply (F-5), so REQ-F-029 needs no new baseline field. A factory argument would duplicate data the context holds. The fallback errs toward showing an Info reminder rather than hiding news, which is the safe direction for an advisory feature. |
| D-9 | `AdvisorService` takes a defaulted `AdvisorNewsSource{store, clock}`; the cache is read inside the existing worker job, once per report (OQ-N2). | The product-owner preference; a read of a few KB is far under REQ-NF-001; no D-Bus signal and no watcher. Stale data is caught by the 24 h note. |
| D-10 | `Finding` gains `std::optional<NewsRef> news` (link, published, packages). | The card needs a localised date and a link, which the pure rule cannot format. Parsing evidence strings in the view would be brittle. The cost is the initialiser edits of R-9. |
| D-11 | The parser rejects any DOCTYPE and also sets `setEntityExpansionLimit(1024)` (OQ-N13). | Defence in depth: the 1 MiB cap bounds raw bytes only; rejecting the DOCTYPE removes entity declarations entirely, and the limit still protects if the DOCTYPE rule is ever relaxed. The real feed has no DOCTYPE, so nothing legitimate is lost. |
| D-12 | News findings keep 5a's engine prefixes: `Expected: ` in a pre-report, `Detected: ` in a post-report (OQ-N8). | Zero engine change (`finish()` stays as is); REQ-F-035 asks for the 5a prefix. The explanation text of a post-report finding says it is a reminder of a news item, so "Detected:" is not read as an observation of the system. A neutral prefix would need a `Finding` field and an engine edit; revisit if users find it confusing. |
| D-13 | The tokenizer also splits at ten Unicode punctuation code points (curly quotes, dashes, NBSP, ellipsis, guillemets). | The REQ-F-021 rules are ASCII-oriented; Arch titles may contain typographic quotes that would glue to a package name and hide a match. Every other byte >= 0x80 stays in the token; ASCII-only lower-casing keeps it locale-free. |
| D-14 | The fresh-install window has no upper bound: `published >= now - 30 d`. | A host clock that runs behind must not hide an item that is already in the cache. Items cannot be "published in the future" in a meaningful way. |
| D-15 | The post-report reads the cache again (not the pre-report's copy) and uses the baseline dates. | The service may have fetched new items between preview and result; the reminder should reflect the latest cache, with the dates that were true at Apply. |
| D-16 | A cache file with `lastError` and no `checkedAt` shows the error note and not the "not checked yet" note; the missing note is for an absent or Invalid file, or a file with neither `checkedAt` nor `lastError`. | A first-ever failure still writes the file (so the user sees why), and one reason per state keeps the notes from piling up. |
| D-17 | A `Content-Length` check plus a running byte count, `Accept-Encoding: identity`, and a single overall `QTimer` deadline. | Meets REQ-F-043 for chunked bodies, removes decompression bombs, and makes "15 s after it started" literal (Qt's `setTransferTimeout` is inactivity-based). |
| D-18 | News tests use one `LoopbackFeedServer` and `file://`; no network namespaces; timing as recorded benchmarks; the timeout is injected. | Product-owner preference; REQ-C-007 and the review decision of 2026-12-03. |
| D-19 | New directory structure is avoided: persistence for the store, backends for the network adapter, application for the input builder, packaged for the service. `AGENTS.md` gets one sentence naming the new targets. | "Preserve the current ownership and dependency direction." The sentence update is a documentation task (T-N11), not a layering change. |

### 12.2 Alternatives considered

| Alternative | Why not |
|---|---|
| A D-Bus signal or property `NewsChanged` / `ArchNewsEnabled` for the GUI. | Adds API surface and a failure mode (a missed signal) for data that is already in a file read once per report. OQ-N2 preference. |
| The GUI reads `packages.toml` for the setting. | Adds `HoloNight::Config` to the GUI and a second reader of the setting (F-2). Mirroring `enabled` into the cache costs one boolean. |
| Run the fetch on the main thread with async `QNetworkAccessManager`. | Async I/O would not block, but the file reads, parse and `fsync` write would. REQ-NF-005 says off the main thread; a dedicated thread is simple and testable. |
| `QtConcurrent::run` per fetch. | A `QNetworkAccessManager` needs an event loop; a pool thread has none. A long-lived `QThread` with an object is the standard pattern. |
| Put news types and the rule's input in `src/domain` and include them from the advisor. | Violates 5a D-2 (the advisor links nothing; F-4). Two mirrored small structs and a tested converter are cheaper than breaking the link check. |
| Evidence-string parsing in the view instead of `Finding::news`. | Brittle; a label rename silently breaks the card. |
| `QNetworkRequest::NoLessSafeRedirectPolicy`. | Allows `http` to `http` redirects; REQ-F-047 requires rejecting any non-`https` target. User-verified policy with a scheme check is the exact rule. |
| Compile the override out of release builds. | The integration run and the VM gate use staged Release binaries (OQ-N5 / D-5). |
| One refactor of `JsonUpdateSnapshotStore` onto the shared atomic helper. | Out of scope; risk to a working writer for no user value. |

### 12.3 Risks

| # | Risk | Mitigation |
|---|------|------------|
| R-1 | The feed format or URL changes, so parsing fails. | A parse failure keeps the old items and shows the error note; the real-feed fixture test catches schema drift in future captures. |
| R-2 | Qt's `QXmlStreamReader` behaviour differs from F-10's reading (for example DOCTYPE handling). | T-N03 starts with the `external-entity.xml` and `entity-expansion.xml` fixtures before anything else is built; the DOCTYPE rejection does not depend on entity semantics. |
| R-3 | History lives in the cache directory and can be wiped by the user or a cleaner (the SPEC fixes the location). | Accepted: the missing note says "not checked yet", the next fetch repopulates from the 10 items in the feed (R-N2). Documented in the user text. |
| R-4 | Install date moves on upgrade (SPEC R-N5), hiding news about the earlier version. | Accepted as specified; documented. |
| R-5 | `QNetworkAccessManager` off the main thread: object and thread affinity bugs. | The fetcher is created and used on the worker thread only; a test runs it on a `QThread` and on the test thread; shutdown test joins with a fetch in flight. |
| R-6 | Redirect handling differs between Qt versions (`redirected` and `redirectAllowed` semantics). | Qt 6.11 is pinned; a loopback redirect test (302 to `http://`) covers the exact rule. |
| R-7 | A toml edit to disable applies only at the next check. | The fetch reads the file at every check (D-4), so the request stops at once; the GUI note follows at the same time because `enabled` is written then. Documented: "takes effect at the next update check". |
| R-8 | No UI toggle exists, so "the user disables" means editing a file. | G-1 in section 14; the SPEC does not require a UI. Documented in README. |
| R-9 | Adding members to `PackageFacts` and `Finding` breaks aggregate initialisers under the project's warnings. | T-N05 starts with the two member additions and a build; the compiler lists every site (about 13 files); each gets `.install_date = 0` or `.news = std::nullopt`. No behaviour change. |
| R-10 | The post-report shows a news item as `Detected:` and confuses users. | D-12 explanation text; revisit after use. |
| R-11 | Cooldown or join drops a `CheckNow`, so no news request. | By design (F-3): it is not a check. The 6 h periodic check still fetches; the stale note appears only after 24 h. |
| R-12 | Time zone and locale make the date test flaky. | View tests set `TZ=UTC` and `QLocale::setDefault`; the runtime test compares with the same `QLocale` call. |

Accepted by the product owner on 2026-12-03: G-1 (toml only, no settings UI), G-2 (third control kind), R-3 (history in the cache directory, documented), D-13, D-8 note, G-4; REQ-NF-005 bound loosened to 1 s (SPEC decision log).

## 13. Resolution of the open questions

| OQ | Decision |
|----|----------|
| OQ-N1 | Setting: `[updates] arch_news = true|false` in `$XDG_CONFIG_HOME/holonight/packages.toml` (`HOLONIGHT_PACKAGES_FILE` overrides), read by `packaged_config::archNewsEnabled()` at every fetch; default true. `packaged` writes the effective value into `arch-news.json` as `enabled` (written on every save, and by a reconcile write when it differs, creating the file if absent); the GUI reads `enabled` from the cache for the disabled note. No D-Bus property. D-4. |
| OQ-N2 | The GUI reads `arch-news.json` inside the worker job of every report (pre and post); no signal, no watcher. D-9, section 5.5. |
| OQ-N3 | Stale: "Arch News matching may be incomplete: the news cache is N hours old." (N = whole hours, floor). Missing: "Arch News has not been checked yet." Disabled: "Arch News checking is disabled" (exactly, no full stop). Failure: "Arch News could not be refreshed: <lastError>." plus one more note, "Install dates were unavailable for N packages; the news of the last 30 days was used for them." Source of all: `news`. Section 5.4. |
| OQ-N4 | Resolved in the SPEC: `checkedAt` renews on 200 and 304. |
| OQ-N5 | `HOLONIGHT_PACKAGED_NEWS_URL`, honoured in all builds, `file://` and `http://127.0.0.1|localhost` only, rejected otherwise with `lastError "feed URL override rejected"` and no request, logged once at startup when set. D-5. |
| OQ-N6 | Resolved in the SPEC: `+` is never stripped. |
| OQ-N7 | `install_date` (Unix seconds, 0 = unknown) added to `LocalPackageFacts` (domain), `AlpmLocalPackageFactsSource::factsOf()` (backends, `alpm_pkg_get_installdate`), `LocalPackagesCollector::toAdvisor()` (platform) and `PackageFacts` (advisor). The baseline's `old_packages` carries it; no new `Baseline` field. D-8, F-5. |
| OQ-N8 | Keep the 5a prefixes (`Expected:` / `Detected:`); the post-report explanation says it is a news reminder. D-12. |
| OQ-N9 | Local time zone, local date only (no time of day), formatted with `QLocale::ShortFormat`. Section 5.7. |
| OQ-N10 | A corrupt or unreadable cache gives the same "has not been checked yet" note as a missing one, as REQ-F-016's acceptance says; the next successful fetch heals it. No distinct note (it would need a second state with no user action to offer). |
| OQ-N11 | 365 days; an item exactly 365 days old is kept (`published < now - 365 d` prunes). Section 4.1. |
| OQ-N12 | The VM gate leaves fetching enabled and sets `HOLONIGHT_PACKAGED_NEWS_URL` for the user service to a `file://` feed that holds the fixture manual-intervention item (and one unrelated item). The cache is then written by the real service, merge keeps items, and no live request to `archlinux.org` is made. The gate also pre-seeds the cache with the same item first so the check does not depend on the fetch timing. The record in `apps/helper/README.md` names the snapshot `upgrade-gates-ready-2026-11-27`, the date, the package and the pre- and post-report findings. |
| OQ-N13 | Yes: `QXmlStreamReader::setEntityExpansionLimit(1024)` is set explicitly, any DOCTYPE is rejected, and the parser also caps items (100) and field lengths (512/512/2048). F-10, D-11. |

## 14. Problems found in the SPEC (gaps and conflicts)

| # | Finding | Handling |
|---|---------|----------|
| G-1 | REQ-F-018 says "when the user disables", but the SPEC defines no UI and OQ-N1 offers only stores. | Disabling is a `packages.toml` edit in this change; documented. A settings page is a later change. |
| G-2 | 5a REQ-F-053 limits the card to two control kinds (expand, copy); REQ-F-036 adds a link button. | Section 5.7 adds the button; the 5a control-enumeration test (`advisor_ui`) is updated to allow `advisorNewsLink`, and no 5a text is edited (REQ-C-005). The button triggers no transaction action. |
| G-3 | REQ-F-050 says the only headers are `User-Agent` and the conditional ones; Qt always sends `Host` and `Connection`, and a normal client sends `Accept`. | The test asserts an allow-list (section 10). The intent (no identifying data) is kept. |
| G-4 | REQ-F-015 says a failure writes "only when `lastError` changes"; a first failure on an absent or Invalid file has no text to compare. | Section 5.2 step 9: such a file is written once so the GUI can show the reason. |
| G-5 | REQ-F-039 ties the missing note to "no cache file"; a file with `lastError` and no `checkedAt` is neither missing nor stale. | D-16. |
| G-6 | REQ-F-029 covers a post-report with a baseline; the SPEC says nothing when the 500 ms baseline deadline passes with no baseline. | D-8: the 30-day window plus a coverage note, so the reminder still appears. |
| G-7 | REQ-F-001's `CheckNow` fetch is subject to the 10 s cooldown and the join rule of `UpdateCheckService`, so some `CheckNow` calls start no check. | F-3: not a check, no news request; test advances the clock. |
| G-8 | REQ-F-014 lists five metadata fields; the design adds `enabled` (OQ-N1 allows the cache to record the setting). | Documented in section 4.3; `enabled` is optional on read. |
| G-9 | 5a DESIGN says "nothing in `apps/packaged`" (5a REQ-C-007); 5b changes `apps/packaged`. | 5a's constraint belongs to 5a; REQ-C-006 here is satisfied by the empty introspection diff. |
| G-10 | REQ-F-025's "within the 30 days before the current time" is silent on future-dated items. | D-14. |

## 15. Implementation order

Providers before consumers; tasks on one row of "can run with" are independent.

| Task | Content | Depends on | Can run with |
|------|---------|-----------|--------------|
| T-N01 | Domain: `arch_news.h/.cpp` (types, `applyFeed`, `applyNotModified`, `applyFailure`, `reconcileEnabled`), `news_cache_store.h`; `tests/domain/arch_news_test.cpp`. | none | T-N05, T-N06 |
| T-N02 | Persistence: `kNewsCacheFileName`, `atomic_file`, `JsonNewsCacheStore`, target `holonight_packages_news_cache`; store tests (schema, corrupt, atomic fault, size). | T-N01 | T-N03 |
| T-N03 | Backends: target `holonight_packages_news_fetcher`, `parseArchNewsFeed`, fixtures (real feed capture, entity fixtures first, R-2); parser tests. | T-N01 | T-N02 |
| T-N04 | Backends: `resolveFeedUrl`, `ArchNewsFetcher` (request, deadline, redirect rule, size cap, save policy), `LoopbackFeedServer`; fetcher and override tests. | T-N02, T-N03 | T-N07 |
| T-N05 | Advisor: add `PackageFacts::install_date`, `NewsRef`, `Finding::news`; build and fix initialisers (R-9); `arch_news.h`, tokenizer, `makeArchNewsRule`; `advisor_news_test.cpp`; `advisor_links_no_qt` still green. | none | T-N01, T-N06 |
| T-N06 | Install-date plumbing: `LocalPackageFacts::install_date`, `AlpmLocalPackageFactsSource`, `LocalPackagesCollector::toAdvisor`; backends and platform tests. | none (type shapes agreed in 4.1, 4.2) | T-N01, T-N05 |
| T-N07 | Application: `buildNewsInput`, `AdvisorNewsSource` in `AdvisorService`, `UpdateCheckService::checkStarted`; tests in the checks executable. | T-N01, T-N05, T-N06 | T-N04 |
| T-N08 | Packaged: `archNewsEnabled`, `ArchNewsService`, `main.cpp` wiring, CMake links; `PkgdNews.*` tests including the stalled-server D-Bus read and update-result independence. | T-N04, T-N07 | T-N09 |
| T-N09 | GUI: `AdvisorReportView` keys, `isOfferableLink`, `AdvisorController::openNewsLink`, `PackagesApplication` wiring, `AdvisorCard.qml`; `AdvisorReportView.ANews*`, `AdvisorHookup.OpenNewsLink*`, runtime acceptance in both styles, update the 5a control-enumeration test (G-2); `task qml-lint`. | T-N07 | T-N08 |
| T-N10 | Policy rules N-001 to N-004 with fixtures; benchmarks (`NewsBench.*`, `bench:advisor`) and recorded medians. | T-N04, T-N07 | T-N09 |
| T-N11 | Documentation: README (setting, request to archlinux.org, title-only, silence is not "no news", one year of history from first run), `AGENTS.md` structure sentence, `apps/helper/README.md` VM record, `task check:integration`, the VM gate run (OQ-N12). | T-N08, T-N09, T-N10 | none |

Rationale for the order: T-N01 defines the one data contract that every other task shares; the advisor (T-N05) and plumbing (T-N06) have no dependency on the network side and can start at once. T-N08 is the first task that changes a running process, so it comes after the fetcher and the application seam are tested. The VM gate is last because it needs the staged binaries and the whole path.

## 16. Verification notes (proportional)

- Run `task format-check`, `task tidy`, `task layering-check`, `task qml-lint`, `task test` once the tasks are done; run `task check:integration` once, on the final commit (REQ-C-011). Run benchmarks once in Release and record the five-run medians (REQ-NF-001, REQ-NF-002) in the change description; they are not ctest gates.
- No network namespaces, no fault injection beyond the `beforeRename` hook, the injected timeout and the loopback server. Real `archlinux.org` is never contacted by a test; the one real-feed fixture is captured by hand once.
- A change to this design that moves a component between targets, adds a D-Bus member, or changes a `Finding`/`PackageFacts` field beyond `news` and `install_date` needs this document updated in the same commit.
