# External sources and read-only AUR support (Phase 4a) — SPEC (HoloNight Packages)

Status: Draft, 2026-12-04. Requirements are written in EARS. This SPEC states what the external source abstraction and the read-only AUR support must do and how each requirement is verified. It does not fix class names, file layouts, the exact D-Bus signatures or the record struct. Those are settled by Design and recorded under "Open questions". No open question changes a requirement.

Template labels: **[U]** Ubiquitous, **[E]** Event-driven, **[S]** State-driven, **[O]** Optional feature, **[X]** Unwanted behaviour (the "If…, then…" template). Requirement IDs: `REQ-F` functional, `REQ-NF` non-functional, `REQ-C` constraints.

## Overview

The Explore page searches the local sync databases only. The Updates page covers the repositories only. A foreign package (an installed package that no sync database holds) gets no status from anywhere in the application. The Arch User Repository (AUR) is the main source of such packages, and it is not covered.

Phase 4a adds a generic external source abstraction and one real source, the AUR. It is read-only. The application shows what the AUR holds, reports whether an installed foreign package has a newer AUR version, and links to the AUR. It never installs, builds or fetches a build recipe.

The feature has five parts:

- The source abstraction: a `RemotePackageSource` port in the application layer, the `AurSource` implementation, and the D-Bus interface `org.holonight.Packages1.Sources` that exposes the sources to the GUI.
- The AUR client in `holonight-packaged`: the HTTPS requests to the AUR RPC v5, the bounded and strict JSON parse, the back-off, and the lookups that run with each periodic update check and each `CheckNow` call.
- The classification of each foreign package, and its store `aur-status.json` next to `update-snapshot.json`.
- The Updates extension: the `ExternalUpdates` property, and an informational group per external source on the Updates page.
- The presentation: the source selector and the result table of Explore, the AUR status of foreign packages on the Installed page, and the trust notice.

Flatpak and AppImage are planned for later phases with the same approach. They are not implemented here, and no stub, placeholder entry or empty plugin point is added for them.

## Scope

In scope:

- The `Sources` D-Bus interface: `ListSources`, `Search`, `Details`, and the `SourcesChanged` signal.
- The `RemotePackageSource` port, the compiled-in `AurSource`, and a fake second source used by tests to prove the seam.
- The `ExternalUpdates` property, its change signals, and the informational Updates group.
- The classification of foreign packages after an AUR info lookup, the version comparison, the development-package rule, the stale marking, and the store `aur-status.json`.
- The periodic and `CheckNow` lookups, their batching, and their isolation from the repository check.
- The interactive search: its trigger, debounce, minimum length, spacing and superseding, with no search cache.
- The `[aur] enabled` setting, its default, and its effect on requests and on the presentation.
- The Explore source selector, the result table, the details panel, the states, and the trust notice.
- The Installed label and the AUR status in the details panel of a foreign package.
- The hardening of the AUR client: scheme, host, redirects, timeouts, body caps, strict JSON validation, rate limits, and plain-text rendering.
- GTest, D-Bus, runtime and integration acceptance, the manual release gate, and the user documentation.

## Non-goals

- Installing, building or removing AUR packages, and any call to an AUR helper (`yay`, `paru`) from the application.
- Fetching, displaying or diffing a PKGBUILD inside the application. The "View PKGBUILD" link opens the browser only.
- `--devel` tracking: VCS packages are classified as development packages and are never compared (REQ-F-015).
- AUR comments, votes, flagging or any other account action.
- Flatpak and AppImage implementations, stubs or placeholder entries.
- Plugin loading (no `dlopen`, no plugin directory, no `QPluginLoader`). All sources are compiled in.
- A settings user interface. The only setting is the `packages.toml` key of REQ-F-029.
- Changes to the top bar (shell), including any consumer of `ExternalUpdates`.
- Icons for AUR results. AUR rows use the generic icon.
- Changes to `holonight-package-helper`, `apps/helper` and `src/transaction`, and any network access by the GUI or by the helper.
- Persistence of search results.

## Glossary

- **Source**: an origin of packages that the application can list, search and describe. The source identifiers of this SPEC are `repositories`, `aur`, and the fake source `fake` that exists only in tests.
- **Local source**: a source served in process from the local sync databases. Only `repositories` is a local source.
- **Remote source**: a source whose search or details call may leave the machine. The `remote` capability flag states this. A source sets it from its own behaviour. Nothing else in the feature infers it from the source identifier.
- **Source descriptor**: the entry of `ListSources` for one source: `id`, `label`, `available`, `unavailableReason`, `trust`, and the capability flags `remote`, `hasDetails`, `canInstall`.
- **Trust level**: `distribution` (the repositories) or `community` (the AUR and any later community source).
- **Common fields**: the typed fields of a search or details record that the application may use for logic: name, version, description, status (`available` or `unavailable`), rank (the source's ordering value, popularity for the AUR), outOfDate, orphan, installed, trust, and links (label and `https` URL).
- **Extras**: display-only key, label and value triples of a details record (for example "Maintainer"). No logic reads an extra.
- **Foreign package**: an installed package that no sync database holds (5a glossary; `SourceType::Foreign`).
- **AUR status**: the classification of one foreign package from REQ-F-017 and REQ-F-018, with its `lastLookupAt` time and its `lastError` text, if any.
- **Lookup**: one info request to the AUR RPC (`type=multiinfo`) that covers a batch of foreign package names.
- **Stale status**: an AUR status whose last lookup failed. It keeps the previous classification and carries the error text (REQ-F-019).
- **Development name**: a package name that ends with one of the suffixes `-git`, `-svn`, `-hg`, `-bzr`, `-fossil`, `-cvs` or `-darcs`. This is the single documented name list.
- **Superseded search**: a search request that a newer request replaced while it waited for the spacing of REQ-F-027.
- **Rate-limited**: the state of a source after an HTTP 429 or 503 answer, until the retry time of REQ-F-051.
- **Override variable**: the environment variable that may replace the AUR RPC base URL for tests (REQ-F-045, OQ-A4).
- **Trust notice**: the text of REQ-F-039, shown while the AUR source is selected.

## Requirements

### 1. Source abstraction and D-Bus contract

### REQ-F-001: All AUR traffic goes through holonight-packaged [U]
**Statement:** All network traffic to the AUR shall be made by `holonight-packaged`. The GUI (`holonight-packages`) shall perform no network access for any external source.
**Acceptance criteria:**
- A grep of `apps/packages` and `src/application` for `QNetworkAccessManager`, `QNetworkRequest`, `aur.archlinux.org` and `rpc/v5` returns no match. The link URLs of REQ-F-038 reach the GUI as data (from the service or the status store), not as code.
- A GTest with a loopback override records zero requests when the GUI-side Explore model is populated from the fixture `ListSources` result, because the GUI code under test has no network manager.

### REQ-F-002: Delayed replies keep the service responsive [E]
**Statement:** When `holonight-packaged` handles a `Search` or `Details` call, it shall return the D-Bus reply when the result is ready, and while the request is pending the service event loop shall remain free to answer other calls.
**Acceptance criteria:**
- A test with a loopback server that stalls a `Search` request issues a property read on `org.holonight.Packages1.Updates` during the stall and receives the reply within 1 s, before the stalled search completes.
- A GTest asserts that the `Search` method of the adaptor returns without a reply and that the reply is sent later from the completion callback of the request.

### REQ-F-003: One compiled-in port and one real source [U]
**Statement:** The application layer shall define a `RemotePackageSource` port that every remote source implements. `AurSource` shall be the only real implementation. All sources shall be compiled in, and the feature shall load no plugin at run time.
**Acceptance criteria:**
- A grep of `src` and `apps` for `QPluginLoader`, `dlopen` and `QLibrary` returns no match.
- A grep of `src` and `apps` for classes deriving from `RemotePackageSource` finds `AurSource` only; the fake source is defined only under `tests/`.

### REQ-F-004: ListSources describes every source [E]
**Statement:** When a client calls `ListSources` on `org.holonight.Packages1.Sources`, `holonight-packaged` shall return one descriptor per source with the fields `id`, `label`, `available`, `unavailableReason`, `trust`, `remote`, `hasDetails` and `canInstall`. The `repositories` descriptor shall come first.
**Acceptance criteria:**
- A D-Bus test with the production sources returns `repositories` and `aur` with the trust levels `distribution` and `community`, and with `canInstall` false for both (no install through the `Sources` interface; the repositories keep their existing install path).
- A D-Bus test with the fake source registered returns three descriptors in the order `repositories`, `aur`, `fake`.

### REQ-F-005: Search returns typed records [E]
**Statement:** When a client calls `Search(source, query)`, `holonight-packaged` shall return the matching records of that source, each with the common fields of the glossary, or it shall return an error that names the reason.
**Acceptance criteria:**
- A D-Bus test with the fake source returns its fixture records with name, version, description, status, outOfDate, orphan, installed and trust set for each.
- A D-Bus test with an unknown source identifier returns an error that names the identifier.

### REQ-F-006: Details returns common fields and display extras [E]
**Statement:** When a client calls `Details(source, id)`, `holonight-packaged` shall return the common fields of the record and a list of extras, each with a key, a label and a value, or shall return an error that names the reason.
**Acceptance criteria:**
- A D-Bus test with the AUR loopback fixture returns the common fields and the extras whose keys are the AUR fields of OQ-A1.
- A D-Bus test with a `Details` call for a source whose `hasDetails` is false returns an error and makes no request.

### REQ-F-007: Typed common fields carry all logic; extras are display only [U]
**Statement:** The application shall use the common fields for every decision, filter, sort, marker and badge. No code shall branch on the key or the value of an extra, and an extra shall only be shown.
**Acceptance criteria:**
- A grep of `src/application`, `src/advisor`, `apps/packages/qml` and `apps/packaged` for the extra keys of OQ-A1 (for example `"Maintainer"` and `"Upstream"`) returns matches only in the display text and the fixtures, never in a condition.
- A GTest with a fake record whose extras say "outdated" but whose `outOfDate` is false yields no out-of-date marker.
- A runtime acceptance run with a fake source whose descriptor carries its own group note, trust notice and links shows those texts, with no QML change.

### REQ-F-008: repositories is local; other sources are remote through the flag [U]
**Statement:** `repositories` shall be the in-process local source and shall report `remote` false. Every other source shall report `remote` from its own capability, and the application shall not assume that a remote source is a network source or that a local source is an offline source.
**Acceptance criteria:**
- A D-Bus test asserts `remote` false for `repositories` and `remote` true for `aur`.
- A GTest with the fake source reporting `remote` false and a search that completes in-process gets its results without the spacing of REQ-F-027 applied to it.

### REQ-F-009: SourcesChanged on configuration change [E]
**Statement:** When the availability of a source changes, `holonight-packaged` shall emit `SourcesChanged` on `org.holonight.Packages1.Sources` once, and the emitted state shall equal the result of `ListSources`.
**Acceptance criteria:**
- A test that toggles `[aur] enabled` from true to false through the configuration reload records exactly one `SourcesChanged` signal, and a following `ListSources` reports `aur` unavailable with the reason of REQ-F-030.

### 2. Updates

### REQ-F-010: Counts and system upgrade stay repositories-only [U]
**Statement:** The `Count` property and the "Update system…" action shall count and apply only repository updates. External updates shall not change `Count`, and they shall not add to the system upgrade plan.
**Acceptance criteria:**
- A test with one repository update and one AUR update reports `Count` equal to 1, and the system upgrade request carries the repository plan only.

### REQ-F-011: ExternalUpdates counts informational updates [E]
**Statement:** `holonight-packaged` shall publish the property `ExternalUpdates` of type `a{su}` on `org.holonight.Packages1.Updates`, mapping each external source identifier to the number of its informational updates. A change of the map shall emit `PropertiesChanged` on `org.holonight.Packages1.Updates` and `StatusChanged` on `org.holonight.Packages1.UpdateCheck`, also when the change comes from a lookup that completes after the check result.
**Acceptance criteria:**
- A D-Bus test with one AUR update reads `ExternalUpdates` as `{"aur": 1}`, and a change from zero to one emits `PropertiesChanged` on `Updates` and `StatusChanged` once each.
- A D-Bus test with no AUR update reads `ExternalUpdates` as an empty map.

### REQ-F-012: Informational group per external source [E]
**Statement:** When the Updates page shows external updates, it shall show one group for each external source with a count. The group shall carry the note of its source descriptor; for the AUR it is "Not part of Update system…. Update these with an AUR helper such as yay." The group shall offer no apply action.
**Acceptance criteria:**
- A runtime acceptance run with `ExternalUpdates` of `{"aur": 2}` shows the group, the count 2 and the note text, in both styles.
- A runtime acceptance run shows no button of the group in either style.

### REQ-F-013: The pre-update advisor ignores external updates [S]
**Statement:** While external updates exist, the pre-update advisor shall ignore them in its rules and may add one informational note that names the number of external updates.
**Acceptance criteria:**
- A GTest runs the advisor with the 5a fixtures with and without `ExternalUpdates` set. The findings and notes are equal (Design D-16 adds no note; a later note must name the count and stay single).

### 3. Classification of foreign packages

### REQ-F-014: Exact name match after the info lookup [E]
**Statement:** When an info lookup returns records, `holonight-packaged` shall classify a foreign package as found only when a record has a `Name` equal to the package name. A split package shall match by its own `Name`, not by `PackageBase`.
**Acceptance criteria:**
- A GTest with a fixture record whose `Name` is `foo-libs` and whose `PackageBase` is `foo` classifies the installed package `foo-libs` as found and the installed package `foo` as not found.

### REQ-F-015: Development packages are looked up but never compared or counted [U]
**Statement:** A foreign package whose name ends with a development suffix of the glossary shall be sent in the info lookup like any other foreign package. When it is found, it shall be classified as Development, its version shall not be compared, and it shall not be counted in `ExternalUpdates`; its maintainer, orphan state, out-of-date flag and links shall be stored like those of any found package. When it is not found, it shall be classified NotFound.
**Acceptance criteria:**
- A table-driven GTest with the names `tool-git`, `tool-svn`, `tool-hg`, `tool-bzr`, `tool-fossil`, `tool-cvs` and `tool-darcs`, each with a fixture AUR record of a newer version, classifies each as Development and produces no count.
- A GTest asserts that `tool-git` appears in the request URL of the lookup, that a found orphaned `tool-git` stores the orphan state and out-of-date flag, and that a `tool-git` absent from the response is NotFound.

### REQ-F-016: AUR newer version is an update [E]
**Statement:** When a foreign package is found and the AUR version is newer than the installed version by `alpm_pkg_vercmp`, the classification shall be AurUpdate, and the package shall be counted in `ExternalUpdates["aur"]`.
**Acceptance criteria:**
- A GTest with installed `tool 1.0-1` and AUR `tool 1.1-1` classifies AurUpdate, with the counted value 1 in `ExternalUpdates`.

### REQ-F-017: Equal, newer installed and not found [E]
**Statement:** When a foreign package is found and its version equals the AUR version, the classification shall be UpToDate. When the installed version is newer, the classification shall be InstalledNewer, which is never counted and never offered as a downgrade. When no record has the name, the classification shall be NotFound.
**Acceptance criteria:**
- A GTest with installed and AUR versions equal, installed newer and absent from the response yields UpToDate, InstalledNewer and NotFound, and `ExternalUpdates` counts none of them.
- A GTest asserts that no code path produces a downgrade offer for InstalledNewer (the Updates page shows no item for it).

### REQ-F-018: Version comparison by libalpm [U]
**Statement:** Version comparison shall use `alpm_pkg_vercmp`. Epoch and pkgrel shall take part in the comparison, and the application shall not implement its own version parser.
**Acceptance criteria:**
- A table-driven GTest asserts the classification of these pairs: installed `1:1.0-1` against AUR `1.5-1` is InstalledNewer; `1.0-2` against `1.0-1` is InstalledNewer; `1.0-1` against `1.0-1.1` is AurUpdate; `1.0rc1-1` against `1.0-1` is AurUpdate (a pre-release sorts before its release).
- A grep of `apps/packaged` and `src/backends` for a hand-written version comparison returns no match.

### REQ-F-019: A failed lookup keeps the previous status, marked stale [X]
**Statement:** If a lookup fails (a network error, a timeout, a rejected response under REQ-F-047 to REQ-F-049, a back-off under REQ-F-051), then the service shall keep the previous classification of each affected package, shall set `lastError` to the reason (an entry is stale exactly when `lastError` is present), and shall not report zero AUR updates as fresh.
**Acceptance criteria:**
- A test with a successful lookup followed by a 503 lookup keeps the AUR update of the first lookup, sets the stale marker on it, and sets `lastError` to a text that contains "503".
- A test whose first lookup fails with no earlier status shows the package as unknown, and `ExternalUpdates` has no `aur` key rather than a zero count.

### REQ-F-020: aur-status.json stores the AUR status [U]
**Statement:** `holonight-packaged` shall store the AUR status of every foreign package in `aur-status.json` in the cache directory next to `update-snapshot.json`. The file shall hold, per package, the classification, the AUR version, `maintainer` (absent for an orphan), `outOfDate` (the date or absent), `lastLookupAt`, and `lastError` when the last lookup failed. The file shall be written atomically by the same approach as the snapshot store.
**Acceptance criteria:**
- A test with a temporary state directory performs one successful lookup and lists `aur-status.json` next to `update-snapshot.json` and in no other directory.
- A test with an injected failure after the temporary file is written leaves the previous `aur-status.json` byte-identical and parseable.

### REQ-F-021: Removed and vanished packages [E]
**Statement:** When a successful lookup runs, `holonight-packaged` shall remove from `aur-status.json` every package that is no longer installed as a foreign package. A package found by an earlier lookup and absent from a later successful response shall be classified NotFound.
**Acceptance criteria:**
- A test that uninstalls a foreign package, runs a successful lookup, and reads `aur-status.json` finds no entry for it.
- A test whose AUR fixture drops `tool` between two successful lookups shows `tool` as NotFound after the second.

### 4. Lookup timing and isolation

### REQ-F-022: Lookups run with each periodic check and CheckNow [E]
**Statement:** When a periodic update check or a `CheckNow` call runs and AUR is enabled (REQ-F-029), `holonight-packaged` shall run one info lookup batch for all foreign packages, development packages included (REQ-F-015). A `CheckNow` call that starts no check (joined to a running check or refused by the cooldown) runs no lookup, as for Arch News.
**Acceptance criteria:**
- A test with a loopback override runs one periodic check and one `CheckNow` call and records one info request for each, whose names equal the foreign package names.

### REQ-F-023: Batches of at most 150 names [U]
**Statement:** An info lookup shall carry at most 150 package names in one request. When the names do not fit, the service shall split them into several requests, each within the limit, and shall keep the URL below 8 KiB.
**Acceptance criteria:**
- A GTest with 400 foreign package names issues three requests whose name counts are 150, 150 and 100, and each URL is below 8 KiB.
- A GTest with 150 names issues one request.

### REQ-F-024: Lookup failures never change the repository result [U]
**Statement:** The repository update check result shall be published without waiting for an AUR lookup, and a lookup failure or stall shall not change `Count`, the update check status or the signal that reports the check result.
**Acceptance criteria:**
- A test with a loopback server that accepts the connection and never answers: the repository check result signal is emitted in under 500 ms, and it equals the result of the same check with AUR disabled.
- A test in which the lookup returns 500 leaves `Count` and the check status equal to those of the same check with AUR disabled.

### REQ-F-054: Offline re-evaluation after local package changes [E]
**Statement:** When the set of installed foreign packages or their versions changes and AUR is enabled, `holonight-packaged` shall reclassify the stored entries against the stored AUR versions, shall drop entries of uninstalled packages, and shall update `ExternalUpdates`, without any request to the AUR. It shall write `aur-status.json` only when an entry changed.
**Acceptance criteria:**
- A test with a stored AurUpdate for `tool 1.0-1 → 1.1-1` that installs `tool 1.1-1` locally reclassifies it UpToDate, sets `ExternalUpdates` to an empty map, and records zero requests on the loopback override.
- A test with an unchanged local package set leaves `aur-status.json` byte-identical with an unchanged modification time.
- A test with AUR disabled records no reclassification and no write.

### 5. Interactive search

### REQ-F-025: Search only on user action, at least two characters [E]
**Statement:** When the user changes the Explore query, the GUI shall send a `Search` call only after the user enters the query. A query shorter than two characters shall be answered with the state "query too short" without any request to the AUR.
**Acceptance criteria:**
- A runtime acceptance run that sets the query to "a" shows the state "query too short" and records zero `Search` calls.
- A GTest of the service with the query "a" records zero requests to `aur.archlinux.org` or to the loopback override.

### REQ-F-026: Debounce of about 400 ms in the GUI [E]
**Statement:** When the query changes, the GUI shall wait about 400 ms without a further change before it sends the `Search` call, so that a burst of changes produces one call.
**Acceptance criteria:**
- A QML test that changes the query five times within 300 ms records one `Search` call with the final query.
- A QML test that changes the query once and waits 500 ms records one `Search` call.

### REQ-F-027: Spacing of at least one second, superseded queries [E]
**Statement:** The service shall keep at least one second between the starts of two AUR search requests. While a query waits for that spacing, a newer query shall replace it, and the replaced call shall receive a reply with the error "superseded".
**Acceptance criteria:**
- A D-Bus test that issues two searches 100 ms apart records the second request start at least 1 s after the first (exact with an injected clock; a bus-level test allows 50 ms of jitter), and the first reply carries its results without the error "superseded".
- A D-Bus test that issues searches A, B and C within the spacing window receives "superseded" for A and B, and results for C, and the request log contains one request for C.

### REQ-F-028: No search cache in the service, nothing persisted [U]
**Statement:** The service shall not cache search results: every `Search` call that is not superseded or refused shall send one request. No search result shall be written to any file. While the Explore page stays open, the GUI shall keep the last result set of each source, so that switching the source selector back shows it again without a new `Search` call.
**Acceptance criteria:**
- A D-Bus test that issues the same search twice, 2 s apart, records two requests.
- A test that runs a search in a temporary state directory lists no file that holds the search results after the call.

### 6. Opt-out and disclosure

### REQ-F-029: AUR is enabled by default and configured in packages.toml [S]
**Statement:** While the file `packages.toml` holds no `[aur] enabled` key, AUR support shall be enabled. The key `enabled` shall take the values `true` and `false`, and it shall be read through `holonight-config` from `$XDG_CONFIG_HOME/holonight/packages.toml`.
**Acceptance criteria:**
- A test with an empty configuration performs a periodic check and records one info lookup.
- A test with `enabled = false` in the `[aur]` table of a temporary configuration reads the value as false.

### REQ-F-030: Disabled means no request and an unavailable source [E]
**Statement:** When AUR support is disabled, `holonight-packaged` shall make no request to `aur.archlinux.org`, including on `CheckNow`, and `Search` and `Details` for `aur` shall return the error "disabled". `ListSources` shall report `aur` with `available` false and the reason "AUR is disabled".
**Acceptance criteria:**
- A test with `enabled = false` runs a periodic check, a `CheckNow` call, a `Search` and a `Details` call against the loopback override and records zero requests.
- A D-Bus test asserts that `Search` and `Details` for `aur` return the error "disabled" and that `ListSources` reports the reason of this requirement.

### REQ-F-031: Disabling keeps the stored data and shows the state [S]
**Statement:** While AUR support is disabled, `holonight-packaged` shall leave `aur-status.json` unchanged, and the GUI shall show "AUR is disabled" in the Explore source selector and on the Installed page wherever an AUR status would appear.
**Acceptance criteria:**
- A test that disables AUR after a successful lookup asserts that `aur-status.json` exists and is byte-identical before and after the disabled periodic check.
- A runtime acceptance run with the disabled descriptor shows the text "AUR is disabled" in both styles.

### 7. Installed page

### REQ-F-032: Installed label is presentation only [E]
**Statement:** The Installed page shall label a foreign package `AUR` when its AUR status is found in the AUR, and `Foreign` otherwise, including when the package was never looked up or AUR is disabled. `SourceType` shall keep its values `Official` and `Foreign`, and the Foreign filter shall include AUR-labelled packages. The feature shall add no filter.
**Acceptance criteria:**
- A GTest over the classification fixtures yields the label `AUR` for UpToDate, AurUpdate, InstalledNewer and Development, and `Foreign` for NotFound, unknown and disabled.
- A grep of the domain header that defines `SourceType` shows the enum with its two values and no diff against the base commit; the Installed filter model has no new entry.

### REQ-F-033: Foreign details show the AUR status from the cache only [E]
**Statement:** When the user selects a foreign package, the details panel shall show its AUR status (for example "Update available 1.0-1 → 1.1-1", "Up to date", "Installed version newer", "Development package, not compared" or "Not found in AUR"), the maintainer or "Orphan", the out-of-date date when set, the time of the last lookup with the stale marker when stale, and the two links of REQ-F-038. The panel shall read the cache only and shall not trigger any request.
**Acceptance criteria:**
- A runtime acceptance run with a fixture `aur-status.json` shows each status text, the maintainer or "Orphan", and the links in both styles.
- A test that opens the details panel of a foreign package with a loopback override records zero requests.

### 8. Explore

### REQ-F-053: Opening Explore makes the sources available [E]
**Statement:** When the Explore page is opened and `holonight-packaged` does not own its bus name, the GUI shall call `ListSources` with D-Bus service activation allowed, so that the remote sources appear without another client starting the service. Every other call of the sources client shall not start the service. A failed activation shall leave the repositories-only selector of REQ-C-005 without an error text.
**Acceptance criteria:**
- A GTest with a fake bus that records the auto-start flag shows exactly one `ListSources` call with auto-start enabled when Explore opens, and auto-start disabled on every other call.
- A runtime acceptance run whose fake activation fails shows the `repositories` segment only and no error text, in both styles.

### REQ-F-034: Source selector from the source list model [E]
**Statement:** The Explore page shall show a segmented selector built from the source list model. The default selection shall be `repositories`. A source with `available` false shall be shown disabled with a tooltip that gives its `unavailableReason`. A new source shall appear without any change to the QML.
**Acceptance criteria:**
- A runtime acceptance run with the fake source shows three segments in the order `repositories`, `aur`, `fake` and the default selection `repositories`, in both styles.
- A runtime acceptance run with `aur` unavailable shows its segment disabled and its tooltip text equal to the reason, and no QML file is changed by the fake source test (grep of the QML diff).

### REQ-F-035: One result table with common columns, trust badge and markers [E]
**Statement:** The Explore result table shall have one set of common columns for every source. The source badge shall be coloured by the trust level. The markers Out-of-date, Orphan and Installed shall be shown from the common fields. AUR rows shall use the generic icon.
**Acceptance criteria:**
- A runtime acceptance run with an AUR fixture shows the markers Out-of-date and Orphan on their fixture rows, and the Installed marker on a row whose name is a local foreign package, in both styles.
- A runtime acceptance run shows the `distribution` and `community` badges in two different colours, and the AUR rows show the generic icon and no source-specific icon.

### REQ-F-036: Sorted by popularity and capped at 250 rows [E]
**Statement:** The AUR results shall be sorted by popularity, descending. The table shall show at most 250 rows, and when the result holds more, it shall show the text "Showing 250 of N — refine your search", with N the number of results.
**Acceptance criteria:**
- A GTest with 400 fixture records produces a model of 250 rows in descending popularity order and the text "Showing 250 of 400 — refine your search".
- A GTest with 40 records produces 40 rows and no cap text.

### REQ-F-037: AUR details show the extras as a facts list [E]
**Statement:** When the user selects an AUR row, the details panel shall show the extras of the record as a facts list, including the maintainer, the votes, the popularity, the first-submitted date, the last-modified date, the out-of-date date, the upstream URL, the licences, and the depends, makedepends and optdepends lists.
**Acceptance criteria:**
- A runtime acceptance run with an AUR fixture shows each of the listed facts with its fixture value, in both styles.

### REQ-F-038: Link buttons open the browser and make no request [E]
**Statement:** A record shall carry a typed list of links (label and `https` URL), built by the source. For the AUR the links are "View on AUR" and "View PKGBUILD", and `aur-status.json` stores them for foreign packages. The details panel shall show one button per link. When the user activates a button, the GUI shall pass the URL to the desktop opener only if its scheme is `https`, and shall make no network request for it.
**Acceptance criteria:**
- A QML or GTest run with a fake desktop opener records one call per button, whose argument is `https://aur.archlinux.org/packages/<name>` or `https://aur.archlinux.org/cgit/aur.git/tree/PKGBUILD?h=<PackageBase>` (the cgit branch is the package base, so split packages link correctly), and no network manager is constructed.
- A runtime acceptance run shows both buttons in both styles.

### REQ-F-039: Persistent trust notice for AUR [U]
**Statement:** While the AUR source is selected, the Explore page shall show the notice "AUR packages are user-produced build recipes. They are not reviewed by Arch Linux. Review the PKGBUILD before building." The text shall come from the source entry of `ListSources` and shall not be hard-coded in the QML for the AUR.
**Acceptance criteria:**
- A runtime acceptance run with the AUR selected shows the notice text in both styles, and the notice stays visible when the results are scrolled.
- A test with a fake source whose descriptor carries a different trust notice text shows that text instead.

### REQ-F-040: No install action [U]
**Statement:** The AUR results and the AUR details shall have no install, build or remove action. In their place the page shall show the text "Installing from the AUR is not supported yet. Use an AUR helper."
**Acceptance criteria:**
- A runtime acceptance run with an AUR row selected shows the text and no button whose label contains "Install" in both styles.
- A grep of `apps/packages/qml` for an install action bound to the AUR source returns no match.

### REQ-F-041: Distinct states of the result area [S]
**Statement:** While the Explore result area shows a search, it shall be in exactly one of these states: loading, error with the message and a retry action, rate-limited with the retry time, query too short, or no matches. Each state shall have its own text.
**Acceptance criteria:**
- A runtime acceptance run with a fixture for each state shows that state's text and no other state's text, in both styles.
- A runtime acceptance run with the "error" state shows its retry control, and activating the control sends one new `Search` call.

### REQ-F-042: Repositories mode behaves as before [U]
**Statement:** While the `repositories` source is selected, the Explore page shall behave exactly as it did before this feature: the same query rules, the same results, the same columns and no trust notice.
**Acceptance criteria:**
- The existing QML tests and the existing runtime acceptance of the Explore page pass unchanged in both styles.
- The runtime acceptance run with `repositories` shows no trust notice and no AUR text.

### REQ-F-043: Installed marker in search results [E]
**Statement:** When an AUR search result has the same name as a local foreign package, the result row shall show the Installed marker. The GUI shall compute the marker from its local foreign package names and shall not send any request for it.
**Acceptance criteria:**
- A runtime acceptance run with a fixture local foreign package `tool` and an AUR result `tool` shows the Installed marker on that row only.

### 9. Hardening of the AUR client

### REQ-F-044: HTTPS to the AUR host only [U]
**Statement:** The production AUR client shall request only `https://aur.archlinux.org/rpc/v5/`. It shall follow a redirect only to an `https` URL whose host is `aur.archlinux.org`, and any other redirect shall fail the request.
**Acceptance criteria:**
- A GTest with the override unset records the request URL, whose scheme is `https` and host is `aur.archlinux.org`.
- A loopback server that redirects with 302 to `https://example.invalid/` causes no second request and sets `lastError` to a text that names a rejected redirect.

### REQ-F-045: Test-only override of the RPC base URL [O]
**Statement:** Where the override variable (OQ-A4) is set, the AUR client shall use its value as the RPC base URL. It shall accept only a `file://` directory URL, from which the client reads the fixtures `info.json` and `search.json`, or an `http://` URL whose host is `127.0.0.1` or `localhost`. Any other value shall be rejected with an error and no request.
**Acceptance criteria:**
- A GTest with the variable set to `https://aur.archlinux.org/rpc/v5/` makes no request and reports a rejected override.
- A GTest with the variable set to a loopback URL reads the fixture responses from that server.

### REQ-F-046: Request timeouts [U]
**Statement:** The AUR client shall abort an info request 10 s after it starts and a search request 5 s after it starts. The timeouts shall be injectable for tests, and their production values shall be 10 s and 5 s.
**Acceptance criteria:**
- A test with a stalled loopback server and an injected timeout of 200 ms aborts the request and records `lastError` as a timeout, and the earlier status is kept (REQ-F-019).
- A GTest asserts that the production constants are 10 s for the lookup and 5 s for the search.

### REQ-F-047: Body caps [X]
**Statement:** If the body of an info response is larger than 4 MiB (4 194 304 bytes), or the body of a search response is larger than 2 MiB (2 097 152 bytes), then the AUR client shall abort the read, shall reject the response, and shall keep the stored status.
**Acceptance criteria:**
- A loopback server with an info body of exactly 4 MiB is accepted, and one with 4 MiB plus one byte is rejected, both with `Content-Length` and with chunked transfer encoding.
- A loopback server with a search body of 2 MiB plus one byte is rejected with an error that names the size limit.

### REQ-F-048: Strict JSON validation [X]
**Statement:** If a response is not a JSON object, if its `type` is neither `search` nor `multiinfo` and it is not `error`, or if a field has a type other than the one of OQ-A1, then the AUR client shall reject the response, shall keep the stored status, and shall record a parse error.
**Acceptance criteria:**
- A table-driven GTest with fixtures for a top-level array, an unknown `type`, a `resultcount` given as a string, and a `Version` given as a number each yields a rejected response and an unchanged stored status.

### REQ-F-049: AUR error responses are surfaced [E]
**Statement:** When the AUR answers with `type` equal to `error`, the client shall return an error whose text is the AUR `error` message.
**Acceptance criteria:**
- A GTest with the fixture `{"version":5,"type":"error","resultcount":0,"results":[],"error":"Incorrect API version"}` yields an error whose text contains "Incorrect API version".

### REQ-F-050: Dropped records are counted [E]
**Statement:** When a record of a valid response lacks `Name` or `Version`, the client shall drop that record, shall count it, and shall report the count with the result.
**Acceptance criteria:**
- A GTest with three records of which one lacks `Version` returns two records and a dropped count of 1.

### REQ-F-051: Rate limits back off and are reported [E]
**Statement:** When the AUR answers HTTP 429 or 503, the client shall stop sending AUR requests until the retry time, shall report the source as rate-limited with that retry time, and shall use the `Retry-After` value when the response carries one, and the default back-off of OQ-A6 otherwise.
**Acceptance criteria:**
- A loopback server that answers 429 with `Retry-After: 120` makes the next search return the rate-limited state with a retry time 120 s after the answer, and the next search sends no request before that time (injected clock).
- A loopback server that answers 503 without `Retry-After` yields the back-off of OQ-A6 and no further request during it.

### REQ-F-052: AUR text is plain text [U]
**Statement:** Every AUR string (names, descriptions, maintainer, licences, URLs, dependencies and extras) shall be displayed as plain text. It shall never be rendered as rich text, and no link inside it shall be activated by the GUI.
**Acceptance criteria:**
- A grep of `apps/packages/qml` for `textFormat: Text.RichText` and `TextEdit.RichText` near AUR fields returns no match.
- A runtime acceptance run with a fixture description `<b>bold</b> <a href="x">link</a>` shows the literal markup text in both styles.

## Non-functional requirements

### REQ-NF-001: Result model build time [U]
**Statement:** The GUI shall build the Explore result model for 250 rows from a `Search` reply in at most 50 ms of median wall time on the developer host.
**Acceptance criteria:**
- A ctest builds a 250-row model from a fixture reply five times and fails when the median exceeds 50 ms. A threshold is relaxed only with a recorded reason (decision log).

### REQ-NF-002: Outbound request budget [S]
**Statement:** While the rolling 24-hour count of outbound AUR requests is at the budget of 1000 requests, `holonight-packaged` shall refuse further searches with the rate-limited state, and it shall send no further AUR request until the count falls below the budget. A periodic check's lookup batch shall count its requests toward the budget.
**Acceptance criteria:**
- A GTest with an injected clock issues 1000 searches, then a 1001st search receives the rate-limited state and no request is sent.
- A GTest with 4000 foreign package names and the batching of REQ-F-023 counts 27 requests for one check.

### REQ-NF-003: Store size bound [U]
**Statement:** The file `aur-status.json` shall stay below 512 KiB when it holds 1000 foreign packages at the stored field limits: the link templates are stored once per file, the maintainer is cut to 64 bytes (the AUR user-name limit) and `lastError` to 160 bytes.
**Acceptance criteria:**
- A GTest writes 1000 entries with a 200-byte maintainer and a 200-byte error text, and asserts that they are cut to the limits and that the file size is below 524 288 bytes.

### REQ-NF-004: Removed
Withdrawn on 2026-12-04 with the search cache (REQ-F-028). The ID is not reused.

### REQ-NF-005: Lookup parse time [U]
**Statement:** The client shall parse an info response of 4 MiB in at most 200 ms of median wall time on the developer host.
**Acceptance criteria:**
- A ctest parses a 4 MiB fixture five times and fails when the median exceeds 200 ms. A threshold is relaxed only with a recorded reason (decision log).

## Constraints

### REQ-C-001: Dependencies [U]
**Statement:** The feature shall use C++23 and Qt 6.11. It shall use `Qt6::Network`, which is already a required component, and it shall add no new Qt component and no external dependency. Version comparison shall use the libalpm function `alpm_pkg_vercmp` in the layer that already links libalpm.
**Acceptance criteria:**
- The CMake diff adds no `find_package` component and no link target except those already present.

### REQ-C-002: The advisor stays pure [U]
**Statement:** `src/advisor` shall remain a static library free of Qt, libalpm and file-system headers. The AUR client, the classification and the store shall live outside `src/advisor`, in the layers that `AGENTS.md` assigns to `holonight-packaged` and to the application and backend libraries.
**Acceptance criteria:**
- The policy fixtures of `task layering-check` pass with the feature included.
- A grep of `src/advisor` for `QNetwork`, `QFile`, `QSettings`, `QJsonDocument` and `alpm` returns no match.

### REQ-C-003: Helper and shell are not changed [U]
**Statement:** `apps/helper`, `src/transaction` and the top-bar shell shall not change for this feature, and they shall make no AUR or network access. `ExternalUpdates` shall have no consumer in the shell.
**Acceptance criteria:**
- A diff of `apps/helper` and `src/transaction` against the base commit is empty; the shell lives outside this repository and receives no change in this feature.
- A grep of those paths for `QNetwork`, `aur.archlinux.org` and `ExternalUpdates` returns no match.

### REQ-C-004: D-Bus contract changes only as decided [U]
**Statement:** The D-Bus API of `holonight-packaged` shall change only by the interface `org.holonight.Packages1.Sources` (its methods and the signal `SourcesChanged`), by the property `ExternalUpdates` on `org.holonight.Packages1.Updates`, and by the protocol version of OQ-A2. Every added name shall be recorded in the design with its introspection text.
**Acceptance criteria:**
- The diff of the introspection XML of `holonight-packaged` matches the design record exactly.
- A D-Bus test asserts that no method, property or signal exists outside the design record.

### REQ-C-005: Graceful degradation with an older holonight-packaged [S]
**Statement:** While the running `holonight-packaged` does not provide `org.holonight.Packages1.Sources`, the GUI shall show only the `repositories` source, shall show the Updates page as before, and shall show no error for the missing interface.
**Acceptance criteria:**
- A runtime acceptance run with a fake service that lacks the `Sources` interface shows one selector segment, the repository results, and no error text, in both styles.
- A GTest with the same fake service asserts that the Updates page reads `Count` and no `ExternalUpdates` value, and the page shows no external group.

### REQ-C-006: Persistent storage of this feature [U]
**Statement:** This feature adds one persistent file, `aur-status.json`, and one setting, the `[aur]` key of `packages.toml`. No search result shall be persisted (REQ-F-028). The 5a and 5b SPECs shall not be edited.
**Acceptance criteria:**
- A diff of `docs/sdd/deterministic-advisor/` and `docs/sdd/arch-news-matching/` against the base commit is empty.
- A test that runs the full feature in a temporary directory lists exactly `aur-status.json` as new in the state directory.

### REQ-C-007: No live network in tests [U]
**Statement:** The tests of this feature shall use only the loopback override (REQ-F-045), `file://` fixtures, and injected sources. They shall never reach `aur.archlinux.org`.
**Acceptance criteria:**
- A grep of the test sources for `aur.archlinux.org` returns matches only in fixture data and in the test of REQ-F-044 that records the request without sending it.
- The `task check` run is made without network access and passes.

### REQ-C-008: Formatting and static analysis [U]
**Statement:** The C++ changes of this feature shall pass the pinned formatter check and clang-tidy with warnings as errors, and the layering check.
**Acceptance criteria:**
- `task format-check`, `task tidy` and `task layering-check` pass with no diagnostics.

### REQ-C-009: UI changes pass policy, runtime and QML checks [U]
**Statement:** Every UI change of this feature shall pass the QML lint, the policy fixtures, the existing QML tests, and the dual-style runtime acceptance in the Holonight style and in Fusion. The compiled acceptance module shall stay under `tests/runtime`, and its data source shall be `MockPackageSource` with the real presentation and filter models. No test shall automate pointer or focus input.
**Acceptance criteria:**
- `task qml-lint` and the QML policy fixtures pass, and the runtime acceptance of REQ-F-034 to REQ-F-043 passes in both styles.
- A grep of `tests/runtime` for `QTest::mouseClick`, `QTest::keyClick` and `forceActiveFocus` in the new tests returns no match.

### REQ-C-010: Integration acceptance [E]
**Statement:** When the feature is prepared for release, `task check` and `task check:integration` shall pass on the change commit.
**Acceptance criteria:**
- `task check` and `task check:integration` are green on the change commit, and their logs are in the ignored build directory.

### REQ-C-011: Manual release gate on a real host [E]
**Statement:** When the feature is prepared for release, a manual gate shall run the installed copies on a real host with an isolated `HOME` and `XDG` directories, against the live `aur.archlinux.org`, and shall record the result next to the earlier release gates in the user documentation.
**Acceptance criteria:**
- The gate records that the detected AUR updates equal the output of `yay -Qua` (or `paru -Qua`), except for development packages (REQ-F-015) and listed split-package differences.
- The gate records one live search with its query and result count.
- No VM gate is required, because no privileged component changes.

### REQ-C-012: User documentation states the disclosure and the limits [U]
**Statement:** The user documentation shall state that the names of foreign packages are sent to `aur.archlinux.org` by default, how to disable AUR support with `[aur] enabled = false`, that AUR packages are not reviewed by Arch Linux, that the application does not install AUR packages, and that AUR data can be stale after a failed lookup.
**Acceptance criteria:**
- A grep of the user documentation for each of the five statements returns a match, and the opt-out snippet `enabled = false` appears in the `[aur]` section.

### REQ-C-013: Focused test coverage [U]
**Statement:** Each requirement of this SPEC shall have a focused test that exercises the behaviour it states.
**Acceptance criteria:**
- Each requirement of this SPEC has a focused test in the change, and the test name is recorded in the Design document's traceability table.

## Acceptance set

The acceptance set is deterministic. It uses no live network in any test.

1. **Source seam (REQ-F-001, REQ-F-003 to REQ-F-009).** The D-Bus tests of `Sources` run with the production sources and the fake second source. The fake source produces three selector entries, and the GUI code changes nothing for it.
2. **Updates (REQ-F-010 to REQ-F-013).** Count stays repository-only. `ExternalUpdates` and its signal are checked over D-Bus. The Updates group is checked in both styles.
3. **Classification (REQ-F-014 to REQ-F-021).** Table-driven tests cover the VCS suffixes, newer, equal, older and not-found cases, epoch and pkgrel through `alpm_pkg_vercmp`, the stale marker, and the store.
4. **Lookup timing (REQ-F-022 to REQ-F-024).** The loopback server counts requests for periodic checks and `CheckNow`. A stalled or failing lookup leaves the repository result unchanged within the bound of REQ-F-024.
5. **Search (REQ-F-025 to REQ-F-028).** QML tests cover the minimum length and debounce. D-Bus tests cover spacing, superseding and the absence of a cache. A runtime run covers the per-source result set kept by the GUI.
6. **Opt-out and Installed (REQ-F-029 to REQ-F-033).** A disabled run records zero requests. Labels and the details panel are checked in both styles.
7. **Explore (REQ-F-034 to REQ-F-043).** Runtime acceptance in both styles covers the selector, the table, the cap, the facts, the links, the trust notice, the state texts and the Installed marker.
8. **Hardening (REQ-F-044 to REQ-F-052).** Loopback fixtures cover success, malformed, oversized, 429, foreign-host redirect, stalled and disabled responses.
9. **Integration and release (REQ-C-010, REQ-C-011).** `task check` and `task check:integration` pass. The manual gate runs against the live AUR on a real host.

## Risks

- **R-A1 Default-on name disclosure.** With AUR support enabled by default, the names of foreign packages are sent to `aur.archlinux.org` on each check. Users who object must opt out (REQ-F-029, REQ-F-030), and REQ-C-012 requires the user documentation to say so. The default is a decision of the Stage 0 grill, and it can be reversed before release.
- **R-A2 AUR rate limits and outages.** The AUR limits request volume, and it can be unavailable. The batching (REQ-F-023), the spacing (REQ-F-027), the daily budget (REQ-NF-002), the back-off (REQ-F-051) and the stale marking (REQ-F-019) limit the effect. A rate-limited or failed AUR still shows its last known status, marked stale.
- **R-A3 Abstraction shaped by one source.** The first remote source is the AUR. A design that assumes "remote means network search with spacing" would fail for a local search source such as Flatpak. The `remote` flag is a capability (REQ-F-008), and the fake source tests prove the seam (REQ-F-003, REQ-F-034).
- **R-A4 D-Bus contract permanence.** The `Sources` interface, the `ExternalUpdates` property and the record shapes become a contract that later sources and older GUIs read. The introspection text is recorded in the design (REQ-C-004), and the protocol version of OQ-A2 signals the change.
- **R-A5 Extras as an untyped grab bag.** `extras` as a list of display key-value pairs can grow into a place where logic hides. REQ-F-007 forbids logic on extras. Each new key needs a review against that rule.
- **R-A6 AUR content is not reviewed.** AUR packages are build recipes written by users. The application does not install or build them, and it shows the trust notice (REQ-F-039), but a user who builds one by hand takes the risk. The notice and the non-goal of REQ-F-040 state this.
- **R-A7 Classification differs from the AUR helper.** `yay -Qua` and `paru -Qua` apply their own rules to VCS packages and to split packages. The release gate (REQ-C-011) records the differences, and development packages are never compared (REQ-F-015), a documented simplification.
- **R-A8 Result cap hides matches.** The 250-row cap (REQ-F-036) can hide a package that is ranked low by popularity. The "refine your search" text tells the user that results are incomplete.

## Open questions

These do not change any requirement. Design must settle them and record the answer in its own document.

- **OQ-A1 Exact D-Bus signatures and record struct.** The method and signal signatures, the type of the record and of the extras, the list of extra keys for AUR, and the field types of REQ-F-048. Design records them in the introspection text (REQ-C-004). The extras element type should be a typed struct with key, label and value, not an untyped variant map.
- **OQ-A2 Protocol version and older services.** Whether the `Sources` interface is announced by a protocol version property or only by the presence of the interface. REQ-C-005 requires graceful degradation in both cases. Design decides which mechanism the GUI uses.
- **OQ-A3 Shared HTTP hardening.** Whether the redirect, timeout, body-cap and override code of the Arch News fetcher (`docs/sdd/arch-news-matching/SPEC.md`, REQ-F-043 to REQ-F-049) is extracted into a shared helper, or copied. The extraction must not change the news SPEC's requirements, and the news SPEC is not edited (REQ-C-006).
- **OQ-A4 Override variable name.** The name of the test-only variable for the AUR RPC base URL (REQ-F-045), and whether release builds compile it out or only restrict its values.
- **OQ-A5 Installed marker for search results.** How the GUI obtains the local foreign package names for the Installed marker of REQ-F-043 (the local package list it already reads, or a field of the `Search` reply). The rule of REQ-F-043 does not depend on the answer.
- **OQ-A6 Back-off without Retry-After.** Resolved 2026-12-04: `Retry-After` is honoured when present; otherwise the back-off is 15 minutes (REQ-F-051).
- **OQ-A7 Search cache lifetime.** Resolved 2026-12-04: no search cache (REQ-F-028).
- **OQ-A8 Daily request budget.** Resolved 2026-12-04: 1000 outbound AUR requests in a rolling 24 hours (REQ-NF-002). The margin below the AUR limit of about 4000 per IP is deliberate: several machines on one LAN share a public IP.
- **OQ-A9 Development names in lookups.** Resolved 2026-12-04: development packages are sent in the lookup, get their metadata and the `AUR` label, and are never compared or counted (REQ-F-015).
- **OQ-A10 Layer of classification and client.** Which library holds the classification (it needs `alpm_pkg_vercmp`) and the AUR client, within the layers that `AGENTS.md` assigns (REQ-C-002). Design records the dependency direction.
- **OQ-A11 Status text of the Installed page.** The exact wording of the status texts of REQ-F-033 and the stale marker.

## Decision log

- **2026-12-04, Stage 0 grill.** Decisions taken with the user:
  - All AUR traffic goes through `holonight-packaged`. The GUI does no network access. Search and Details use delayed D-Bus replies, and the service loop never blocks (REQ-F-001, REQ-F-002).
  - A generic source abstraction with one port and one real source, `AurSource`. Compiled in, no plugin loading. Flatpak and AppImage are not implemented and have no stubs (REQ-F-003, REQ-C-003).
  - The interface `org.holonight.Packages1.Sources` with `ListSources`, `Search`, `Details` and `SourcesChanged` (REQ-F-004 to REQ-F-006, REQ-F-009).
  - Typed common fields for logic; extras for display only (REQ-F-007).
  - `repositories` is the local source; other sources are remote through a capability flag (REQ-F-008).
  - `Count` and "Update system…" stay repositories-only. `ExternalUpdates` is `a{su}` and informational. The Updates page shows one informational group per external source with no apply action (REQ-F-010 to REQ-F-012).
  - The pre-update advisor ignores external updates and may add one note (REQ-F-013).
  - Classification after an exact-name info lookup: AurUpdate, UpToDate, InstalledNewer, Development, NotFound. Lookup failures keep the previous status, marked stale (REQ-F-014 to REQ-F-019).
  - The store `aur-status.json` next to `update-snapshot.json`, with maintainer, orphan, out-of-date flag, last lookup time and last error. Removed packages are dropped on the next successful check, and a vanished package becomes NotFound (REQ-F-020, REQ-F-021).
  - Lookups run with each periodic check and `CheckNow`, and their failure never changes `Count` or delays the repository result (REQ-F-022, REQ-F-024).
  - `[aur] enabled`, default true, read through `holonight-config`. Disabled means no request, an unavailable source with the reason, and kept data (REQ-F-029 to REQ-F-031).
  - Installed label `AUR` or `Foreign`, with no new filter and no change to `SourceType` (REQ-F-032). Details read the cache only (REQ-F-033).
  - Explore: segmented selector from the source list, one table with common columns, popularity sort, a cap of 250 rows, the extras facts list, the two link buttons, the persistent trust notice, no install action, and the five states (REQ-F-034 to REQ-F-043).
  - Hardening: HTTPS to `aur.archlinux.org` only, test-only loopback override, 10 s and 5 s timeouts, 4 MiB and 2 MiB caps, strict JSON, `error` surfaced, dropped records counted, 429 and 503 back-off, plain text only (REQ-F-044 to REQ-F-052).
  - Verification: GTest with the loopback server, D-Bus tests with the fake source, dual-style runtime acceptance, no live network in CI, and a manual release gate on a real host. No VM gate (REQ-C-010, REQ-C-011).
- **2026-12-04, interpretations to confirm.**
  - (Superseded by the user review below) Development names excluded from info lookups.
  - A rolling daily budget of 1000 requests (REQ-NF-002, OQ-A8); a 60-second search cache (superseded by the user review below).
  - The back-off default of 15 minutes (OQ-A6).
  - The GUI debounce is about 400 ms, and the service spacing is 1 s (REQ-F-026, REQ-F-027).
  - Extras are a list of typed key, label and value entries, not an untyped variant map (OQ-A1).
  - The `aur-status.json` fields are as listed in REQ-F-020. The field names are settled by Design.
- 2026-12-04, orchestrator review: links became a typed common field built by the source, and the Updates group note comes from the source descriptor, so the GUI stays free of AUR-specific code (REQ-F-012, REQ-F-038). Fixed the `1.0rc1` vercmp example and made the REQ-F-003 check feasible.
- **2026-12-04, user review of the interpretations.** The daily budget of 1000 is accepted, for a safe margin when several machines share one public IP. The 15-minute back-off without `Retry-After` is accepted. The performance targets REQ-NF-001 and REQ-NF-005 are enforced as ctest gates; a relaxation needs a recorded, meaningful reason.
- **2026-12-04, user review, continued.** Development packages are looked up and get metadata, the `AUR` label and links, and are never compared or counted (REQ-F-015): excluding them would hide orphaned, out-of-date and deleted VCS packages for a negligible privacy and request saving. The service search cache is dropped (REQ-F-028, REQ-NF-004 withdrawn): debounce, spacing and the daily budget already bound the rate, and the GUI keeps the last result set per source for the selector round trip.
- **2026-12-05, design review amendments (accepted by the user).** From DESIGN.md section 14: the status file stores link templates once and cuts maintainer to 64 bytes and `lastError` to 160 (REQ-NF-003); the PKGBUILD link uses `PackageBase` (REQ-F-038); an `ExternalUpdates` change emits `PropertiesChanged` on `Updates` and `StatusChanged` on `UpdateCheck` (REQ-F-011); the record `status` is `available` or `unavailable` with a typed `rank` (glossary); a `CheckNow` that starts no check (joined or in the cooldown) runs no lookup, as for news (REQ-F-022); the `file://` override reads fixture files (REQ-F-045); bus-level spacing allows 50 ms of jitter (REQ-F-027); the advisor criterion, `canInstall`, the stale marker and the shell check are reworded (REQ-F-013, REQ-F-004, REQ-F-019, REQ-C-003).
- **2026-12-05, user decisions on the design review.** (A) `holonight-packaged` is D-Bus-activated, not started at login; opening Explore activates it through `ListSources`, so the AUR source does not depend on another client (REQ-F-053). Activation starts the service's normal schedule, as when the shell starts it. (B) Offline re-evaluation after local package changes is required, not optional, so that an AUR package updated with a helper stops counting at once instead of after up to six hours (REQ-F-054).
