# Arch News matching (Phase 5b) — SPEC (HoloNight Packages)

Status: Draft, 2026-12-03. Requirements are written in EARS. This SPEC states what the Arch News matching must do and how each requirement is verified. It extends the deterministic advisor of Phase 5a (`docs/sdd/deterministic-advisor/SPEC.md`) and does not change its requirements. It does not fix classes, file layouts, wire field names or the internal structure of the fetcher. Open items that Design must settle are listed under "Open questions" and do not change any requirement.

Template labels: **[U]** Ubiquitous, **[E]** Event-driven, **[S]** State-driven, **[O]** Optional feature, **[X]** Unwanted behaviour (the "If…, then…" template). Requirement IDs: `REQ-F` functional, `REQ-NF` non-functional, `REQ-C` constraints.

## Overview

Arch Linux publishes news on the Arch News feed. Some news items say that a package update needs manual intervention, and the user should read them before the update. Phase 5a reports what a transaction means for the running system. It does not read the news.

Phase 5b adds one input to the 5a advisor. The session service `holonight-packaged` fetches the Arch News RSS feed together with each periodic update check and each `CheckNow` call, and keeps the items in a local cache file. The GUI reads that cache, and a deterministic rule matches news titles against the packages of the transaction. A matching item appears as a finding in the advisor card of 5a. The matcher is title-only and uses no language model. It never blocks a transaction.

The feature has four parts:

- The fetcher in `holonight-packaged`: the conditional HTTPS request, the bounded and safe parse, and the cache merge and atomic write.
- The cache file `arch-news.json` next to `update-snapshot.json`, which the GUI reads and never writes.
- The matching rule, an `ExtraRule` plugged into `advise()` (REQ-F-008 of 5a) in the pure advisor `src/advisor`. It receives the already-loaded items and install dates as input.
- The presentation: news findings, their coverage notes, and the link to the article, in the `AdvisorCard` of 5a.

## Scope

In scope:

- The periodic and on-demand fetch of the Arch News feed by `holonight-packaged`, with its timeout, size cap, conditional GET and failure handling.
- The `arch-news.json` cache: location, merge by guid, pruning, metadata, atomic write and write-on-change.
- The enable setting for Arch News fetching, its default, and its effect on requests and on the report.
- The title-only matcher: tokenizer, package name comparison, install-date and 30-day windows.
- The severity and level rule for matched items, in the pre-report and the post-report.
- The news findings and their coverage notes in the advisor report and the `AdvisorCard`.
- Runtime, GTest and integration acceptance of the above, and the user documentation that states the limits.

## Non-goals

- Scraping `archlinux.org/news` HTML, and any backfill of history older than the first run of the service.
- Body or description matching. Item bodies are not stored and not rendered.
- An alias table. Matching by `provides` names.
- Desktop notifications for news.
- Security advisories from `security.archlinux.org`.
- AUR packages and foreign packages.
- Any language model. Summaries and evidence-linked prose belong to Phase 6.
- Blocking, delaying, gating or acknowledging a transaction on a news result.
- Any network access by the GUI or by the privileged helper `holonight-package-helper`.

## Glossary

- **Arch News feed**: the RSS 2.0 document at the fixed URL `https://archlinux.org/feeds/news/`. It holds the latest 10 items.
- **News item**: one `<item>` of the feed. It is stored as guid, title, link and publication date (UTC) only.
- **Cache**: the file `arch-news.json`, next to `update-snapshot.json`. It holds the accumulated news items and the feed metadata.
- **guid**: the `<guid>` text of a news item. It is the key of the merge.
- **Feed metadata**: `checkedAt` (the time of the last successful check, a 200 or a 304 response), `fetchedAt` (the time of the last successful 200 response), `etag`, `lastModified` (the validators of the last 200 response), and `lastError` (the text of the last failure, or absent).
- **Conditional GET**: an HTTP GET with `If-None-Match` (the stored etag) and `If-Modified-Since` (the stored lastModified). A `304 Not Modified` answer confirms the cache.
- **Fetch**: one request to the feed, made as part of one periodic update check or one `CheckNow` call.
- **Title token**: a word of a news title produced by the tokenizer of REQ-F-021.
- **Package name**: the name of a package of the transaction's changes (5a glossary, Change). For a `replace` change, the installed name and the replacing name are both package names of the transaction.
- **Install date**: the install date that the local package database holds for an installed package, read before the transaction starts.
- **Fresh install**: a package of the transaction that is not installed when the transaction starts.
- **Match**: a news item whose title contains a title token equal to a package name, and whose publication date passes the window of the package (REQ-F-024 or REQ-F-025).
- **News finding**: a finding of the Arch News rule for one news item. It names the matched packages.
- **Manual-intervention title**: a title that contains the phrase "manual intervention", compared case-insensitively.
- **Stale cache**: a cache whose `checkedAt` is more than 24 hours before the time of the report.
- **Override variable**: the environment variable that may replace the feed URL for tests (REQ-F-049, OQ-N5).
- **Pre-report, post-report**: as in 5a. The Arch News rule runs in both.

## Requirements

### 1. Fetching

### REQ-F-001: Fetch with every update check and every CheckNow [E]
**Statement:** When `holonight-packaged` runs a periodic update check or handles a `CheckNow` call, and Arch News fetching is enabled (REQ-F-017), the service shall fetch the Arch News feed at `https://archlinux.org/feeds/news/` as part of that check.
**Acceptance criteria:**
- A test with a loopback feed server (QTcpServer, the override of REQ-F-049) runs one periodic check and one `CheckNow` call and records exactly one news request for each.

### REQ-F-002: Conditional GET [U]
**Statement:** The fetcher shall send `If-None-Match` with the stored `etag` and `If-Modified-Since` with the stored `lastModified` whenever those values are stored.
**Acceptance criteria:**
- A test whose first fetch answers 200 with an `ETag` and a `Last-Modified` header records, on the second fetch, the request headers `If-None-Match` and `If-Modified-Since` with those exact values.
- A test whose cache has no validators sends neither header.

### REQ-F-003: A 304 response updates only checkedAt [E]
**Statement:** When the feed server answers `304 Not Modified`, the fetcher shall set `checkedAt` to the current time, clear `lastError`, and leave the stored items, `fetchedAt`, `etag` and `lastModified` unchanged.
**Acceptance criteria:**
- A test with a loopback server that answers 304 and an injected clock compares the cache before and after the fetch: the items, `fetchedAt`, `etag` and `lastModified` are equal, and `checkedAt` equals the injected clock.

### REQ-F-004: A 200 response updates the cache [E]
**Statement:** When the feed server answers `200 OK` with a feed that parses (REQ-F-042 to REQ-F-044 define the failures), the fetcher shall merge the items (REQ-F-011), store the new `etag` and `lastModified` headers, set `fetchedAt` and `checkedAt` to the current time, and clear `lastError`.
**Acceptance criteria:**
- A test serves a 200 with an `ETag`, a `Last-Modified` header and one item. The cache then holds that item, the two validators, a `fetchedAt` and a `checkedAt` equal to the injected clock, and no `lastError`.
- A test that first stores a `lastError` and then receives a valid 200 shows the `lastError` key absent afterwards.

### REQ-F-005: A failed fetch keeps the old items [X]
**Statement:** If the fetch fails for any reason (network error, timeout, a status other than 200 or 304, a response body rejected by REQ-F-042 to REQ-F-044, or a redirect rejected by REQ-F-048), then the fetcher shall keep every stored item, shall store `lastError` with the reason, and shall leave `checkedAt`, `fetchedAt` and the validators unchanged.
**Acceptance criteria:**
- A test that serves 503 after a successful fetch keeps the earlier items unchanged, sets `lastError` to a text that contains "503", and keeps the earlier `checkedAt` and `fetchedAt`.
- A test with a connection refused on a loopback port does the same and sets `lastError` to a text that names the network error.

### REQ-F-006: The update check result never depends on news [U]
**Statement:** The update check result shall be published without waiting for the Arch News fetch to finish, and a fetch failure shall not change the update check result or its status.
**Acceptance criteria:**
- A test with a loopback server that accepts the connection and never answers: the update check result signal is emitted in under 500 ms, and the result equals the result of the same check with Arch News fetching disabled.
- A test in which the news request fails with a 500 status: the update check result equals the result without the failure.

### REQ-F-007: Request timeout of 15 seconds [X]
**Statement:** If a news request has not completed 15 seconds after it started, then the fetcher shall abort the request, shall record `lastError` as a timeout, and shall keep the stored items (REQ-F-005). The timeout is injectable for tests; the production value is 15 s.
**Acceptance criteria:**
- A test with a loopback server that stalls and an injected timeout of 200 ms: the request is aborted, `lastError` contains "timeout", and the stored items are unchanged.
- A GTest asserts that the production timeout constant equals 15 s.

### REQ-F-008: The GUI never fetches the feed [U]
**Statement:** The GUI (`holonight-packages`) shall perform no network access for Arch News. It shall read the cache file and the setting only.
**Acceptance criteria:**
- A grep of `apps/packages` and `src/application` for the Arch News fetcher, its URL and any network manager used for news returns no match.
- The runtime acceptance of REQ-F-035 shows the news findings of a fixture cache with no feed server and no override variable set.

### 2. Cache

### REQ-F-009: Cache location [U]
**Statement:** The fetcher shall store the cache in the file `arch-news.json` in the same directory as `update-snapshot.json`.
**Acceptance criteria:**
- A test with a temporary state directory performs one successful fetch and lists `arch-news.json` in the directory that holds `update-snapshot.json`, and in no other directory.

### REQ-F-010: Atomic write [U]
**Statement:** The fetcher shall write the cache with the same atomic approach as the snapshot store: it writes a temporary file in the same directory and then renames it over `arch-news.json`.
**Acceptance criteria:**
- A test with an injected failure after the temporary file is written leaves the previous `arch-news.json` byte-identical and parseable, and no partial file remains under the cache name.

### REQ-F-011: Merge by guid [E]
**Statement:** When a feed parses, the fetcher shall merge its items into the stored items by guid. A new guid is added. A guid already stored is updated with the title, link and publication date of the feed. A stored item whose guid is absent from the feed is kept.
**Acceptance criteria:**
- A test that fetches feed one with items A and B, and then feed two with items B (new title) and C, stores A, B (new title) and C, three items in all.

### REQ-F-012: Pruning after one year [E]
**Statement:** When a merge runs, the fetcher shall remove every stored item whose publication date is more than 365 days before the current time.
**Acceptance criteria:**
- A test with an injected clock keeps an item published 364 days before the fetch and removes an item published 366 days before it. An item published exactly 365 days before is kept (the boundary of OQ-N11).

### REQ-F-013: Stored item fields only [U]
**Statement:** Each stored item shall hold its guid, title, link and publication date in UTC, and no other field. The item body or description of the feed shall not be stored.
**Acceptance criteria:**
- A fixture feed whose item description holds the marker text "BODY-MARKER-7431" produces a cache in which the string "BODY-MARKER-7431" does not occur and whose item keys are exactly guid, title, link and pubDate (UTC ISO 8601).

### REQ-F-014: Stored metadata fields [U]
**Statement:** The cache shall hold the feed metadata `checkedAt`, `fetchedAt`, `etag`, `lastModified` and `lastError`, and shall store `lastError` only while the last fetch failed.
**Acceptance criteria:**
- A test that reads the cache after a successful fetch finds `checkedAt` and `fetchedAt`, and finds `etag` and `lastModified` when the server sent them, and finds no `lastError`.
- A test after a failed fetch finds `lastError` and the previous `checkedAt` and `fetchedAt`.

### REQ-F-015: One write per successful check, failures write only on change [E]
**Statement:** When a check succeeds (a 200 or a 304), the fetcher shall write the cache once, to renew `checkedAt` and any changed items or validators. A failure (REQ-F-005) shall write the cache only when the text of `lastError` changes.
**Acceptance criteria:**
- A test that fetches the same 200 feed twice with an advancing injected clock records two writes, identical items and validators, and a later `checkedAt` after the second fetch.
- A test with two consecutive 503 responses records one write for the first failure and no write for the second.

### REQ-F-016: A corrupt cache is treated as missing [X]
**Statement:** If `arch-news.json` exists but cannot be read or does not hold a valid cache document, then the fetcher shall treat the cache as empty for the merge, and the next successful fetch shall replace the file.
**Acceptance criteria:**
- A test that writes `{ not json` to the cache file, then performs a successful fetch, finds a valid cache with the fetched items and the corrupt content gone.
- The GUI's report for the same corrupt file carries the "missing" coverage note of REQ-F-039.

### 3. Setting

### REQ-F-017: Enabled by default [S]
**Statement:** While no user choice for Arch News fetching is stored, Arch News fetching shall be enabled.
**Acceptance criteria:**
- A test with an empty settings store and the loopback override performs a periodic check and records one news request.

### REQ-F-018: Disabled means no request [E]
**Statement:** When the user disables Arch News fetching, `holonight-packaged` shall make no request to `archlinux.org`, including on `CheckNow`.
**Acceptance criteria:**
- A test with the setting disabled runs a periodic check and a `CheckNow` call against the loopback override and records zero news requests.

### REQ-F-019: Disabling keeps the cache [E]
**Statement:** When the user disables Arch News fetching, the fetcher shall leave `arch-news.json` in place, and the GUI shall report the disabled state of REQ-F-040.
**Acceptance criteria:**
- A test disables the setting after a successful fetch and asserts that the cache file still exists with its items unchanged.

### 4. Matching

### REQ-F-020: Title-only matching [U]
**Statement:** The matcher shall compare only the title of each news item with the package names of the transaction. It shall not use the item's link, guid, publication text or any body text.
**Acceptance criteria:**
- A GTest with a news item whose title is "Unrelated maintenance notice" and whose link contains "glibc" produces no news finding for a change of `glibc`.
- A GTest with a news item whose title contains "glibc" produces a news finding for a change of `glibc`.

### REQ-F-021: Tokenizer [U]
**Statement:** The matcher shall split a title into tokens at every whitespace character and every punctuation character other than `-`, `+`, `.` and `_`. It shall then remove leading and trailing `-`, `.` and `_` from each token (a `+` is kept, so `libc++` stays whole), convert each token to lower case, and drop every empty token.
**Acceptance criteria:**
- A table-driven GTest asserts these token lists exactly:
  - "linux-firmware >= 20250508.788aadc8-2 requires manual intervention" gives `linux-firmware`, `20250508.788aadc8-2`, `requires`, `manual`, `intervention`.
  - "Manual intervention for pacman 7.0.0 and local repositories required" gives `manual`, `intervention`, `for`, `pacman`, `7.0.0`, `and`, `local`, `repositories`, `required`.
  - "glibc 2.41 corrupting Discord installation" gives `glibc`, `2.41`, `corrupting`, `discord`, `installation`.
  - "Valkey to replace Redis in the [extra] Repository" gives `valkey`, `to`, `replace`, `redis`, `in`, `the`, `extra`, `repository`.
  - "(linux-lts)." gives `linux-lts`.
  - "_foo_ - bar" gives `foo`, `bar`.
  - "linux-firmware-amdgpu" gives one token, `linux-firmware-amdgpu`.
  - "libc++ update" gives `libc++`, `update`.

### REQ-F-022: Whole-token, case-insensitive comparison [U]
**Statement:** A title token shall match a package name only when the two are equal ignoring case. Prefix, substring, alias and `provides` matching shall not be applied.
**Acceptance criteria:**
- A GTest with a change of `linux-firmware` matches the title "Linux-Firmware update" and does not match "linux-firmware-amdgpu update".
- A GTest with a change of `pacman` whose `provides` lists `pacman-contrib` does not match the title "pacman-contrib update".
- A GTest with a change of `valkey` only (no `redis` change in the transaction) and the title "Valkey to replace Redis" yields one finding that names `valkey` and does not name `redis`.

### REQ-F-023: Version strings are not parsed [U]
**Statement:** The matcher shall not parse version strings. A version token shall be compared only as a text token and shall never cause a version comparison.
**Acceptance criteria:**
- A GTest with a change of `pacman` at new version `7.0.1` and the title "Manual intervention for pacman 7.0.0 and local repositories required" produces a news finding for `pacman`, and the finding does not depend on the version of the change.

### REQ-F-024: Install-date window for installed packages [E]
**Statement:** When a package of the transaction is installed before the transaction starts, a news item matches that package only if its publication date is strictly after the local install date of that package.
**Acceptance criteria:**
- A GTest with an installed package whose install date is T: an item published at T minus 1 s does not match; an item published at T plus 1 s matches; an item published at T exactly does not match.

### REQ-F-025: Thirty-day window for fresh installs [S]
**Statement:** While a package of the transaction is not installed when the transaction starts, a news item matches that package only if its publication date is within the 30 days before the current time.
**Acceptance criteria:**
- A GTest with a fresh install and the current time N: an item published at N minus 30 days exactly matches; an item published at N minus 30 days minus 1 s does not match.

### REQ-F-026: The matcher reads no clock [U]
**Statement:** The matcher shall take the current time as an input and shall not read the system clock.
**Acceptance criteria:**
- A grep of `src/advisor` for clock calls (`std::chrono::system_clock`, `std::chrono::steady_clock`, `QDateTime::currentDateTime`) returns no match.
- Every GTest of the matcher passes a fixed current time.

### REQ-F-027: Replacing package counts as a package of the transaction [U]
**Statement:** For a `replace` change, both the installed package name and the replacing package name shall count as package names of the transaction. The installed name uses the window of REQ-F-024; the replacing name, which is not installed, uses the window of REQ-F-025.
**Acceptance criteria:**
- A GTest with a `replace` change of `redis` by `valkey` and the title "Valkey to replace Redis in the [extra] Repository" with publication date 10 days before the current time and an install date of `redis` 1 year before it yields one news finding that names both `redis` and `valkey`.

### REQ-F-028: One finding per news item [U]
**Statement:** The matcher shall produce at most one news finding for each news item. The finding shall name every package whose window the item passes.
**Acceptance criteria:**
- A GTest with an item titled "glibc 2.41 corrupting pacman installation" and changes of `glibc` and `pacman` yields one news finding whose evidence names both packages.
- A GTest with an item that passes the window of `glibc` but not of `pacman` yields one finding that names only `glibc`.

### REQ-F-029: Post-report uses the install dates of the baseline [E]
**Statement:** When the post-report is built, the matcher shall use the install dates recorded in the baseline captured at Apply, before the transaction started, and shall not use install dates read after the transaction.
**Acceptance criteria:**
- A GTest with the baseline install date of `pacman` at T0, an item published at T0 plus 1 h, and a post-state install date of `pacman` at T0 plus 2 h yields the news finding in the post-report (Info, REQ-F-032). Without the baseline, the same item would not match.
- A GTest with a fresh install (absent in the baseline) uses the window of REQ-F-025 with the current time of the post-report.

### 5. Rule and severity

### REQ-F-030: Manual-intervention title in the pre-report is an action [E]
**Statement:** When a news finding is produced in a pre-report and its matched title is a manual-intervention title, the finding shall have severity Action and level Manual intervention required.
**Acceptance criteria:**
- A GTest with the title "linux-firmware >= 20250508.788aadc8-2 requires manual intervention" and a change of `linux-firmware` yields a finding with severity Action and level Manual intervention required, and the overall level of the report is Manual intervention required with the headline "Manual intervention required".
- A GTest with the title "Manual intervention for pacman 7.0.0 and local repositories required" and a change of `pacman` yields the same finding level.

### REQ-F-031: Other titles in the pre-report are information [E]
**Statement:** When a news finding is produced in a pre-report and its title is not a manual-intervention title, the finding shall have severity Info and shall not raise the overall level.
**Acceptance criteria:**
- A GTest with the title "glibc 2.41 corrupting Discord installation" and a change of `glibc` yields one finding with severity Info, and the overall level is None.
- A GTest with the title "Valkey to replace Redis in the [extra] Repository" and a change of `redis` yields the same.

### REQ-F-032: The post-report shows news as information only [E]
**Statement:** When a news finding is produced in a post-report, its severity shall be Info, whatever its title, and it shall not raise the overall level.
**Acceptance criteria:**
- A GTest with the manual-intervention title of REQ-F-030 in a post-report yields a finding with severity Info and an overall level of None.

### REQ-F-033: Advisory only [U]
**Statement:** The Arch News rule shall never block, delay or change a transaction, and shall never require an acknowledgment from the user.
**Acceptance criteria:**
- A runtime acceptance run with a fixture cache holding a manual-intervention item and a pre-report that matches it leaves the Apply action enabled and sends the transaction request to the fake helper client without a confirmation step.

### REQ-F-034: Plugged in through the 5a rule seam [U]
**Statement:** The Arch News rule shall be supplied to `advise()` as an `ExtraRule` (5a REQ-F-008), and the rule table of 5a shall not change.
**Acceptance criteria:**
- A GTest runs `advise()` without the news rule and with the 5a fixtures, and the report equals the report of 5a's golden fixture. The same test with the news rule adds only news findings.
- A diff of the rule table of `src/advisor` against the base commit shows no change.

### 6. Reporting and presentation

### REQ-F-035: News finding content [E]
**Statement:** When a news finding is shown, the advisor card shall show its title (the news title with the phase prefix of 5a REQ-F-007), its publication date in the user's local time zone, and the names of the matched packages.
**Acceptance criteria:**
- A runtime acceptance run with a fixture cache and a fixture pre-report shows, in both styles, the text of the title, the date in the expected local format, and the package names.

### REQ-F-036: Open the article in the browser [E]
**Statement:** When the user activates the link of a news finding, the GUI shall open the stored link in the default browser, and shall make no network request itself.
**Acceptance criteria:**
- A QML or GTest run with a fake desktop opener records one call whose argument equals the stored link, and no network manager is constructed.
- A runtime acceptance run shows the link control in both styles.

### REQ-F-037: Only https links are offered [X]
**Statement:** If a stored link is not an `https` URL, then the card shall show the news title and the date without a link control.
**Acceptance criteria:**
- A fixture cache with a `javascript:` link and a fixture cache with a `file:` link each yield a finding with no link control in a runtime acceptance run.

### 7. Coverage notes

Coverage notes follow 5a REQ-F-006: each note is copied to the report's coverage, and a report with a note is partial. The source of each news note is `news`. The wording is a draft and is settled under OQ-N3.

### REQ-F-038: Stale cache note [S]
**Statement:** While the cache's `checkedAt` is more than 24 hours before the time of the report, the report shall carry a coverage note that states the age of the cache in hours and says that news matching may be incomplete.
**Acceptance criteria:**
- A GTest with `checkedAt` at 24 h exactly has no stale note, and with `checkedAt` at 24 h plus 1 s has a note that contains the hours value "24".
- The note is absent when the cache is fresh.

### REQ-F-039: Missing cache note [S]
**Statement:** While no cache file exists, the report shall carry a coverage note that says Arch News has not been checked yet, and the matcher shall produce no news finding.
**Acceptance criteria:**
- A GTest with no cache file yields exactly one news coverage note, the report is partial, and it contains no news finding.

### REQ-F-040: Disabled note [S]
**Statement:** While Arch News fetching is disabled, the report shall carry the coverage note "Arch News checking is disabled", the matcher shall produce no news finding, and the stale and missing notes shall not be added.
**Acceptance criteria:**
- A GTest with the setting disabled and a cache holding a matching item yields the single note "Arch News checking is disabled" and no news finding.

### REQ-F-041: Last-error note [S]
**Statement:** While the cache's `lastError` is present, the report shall carry a coverage note that names the failure stored in `lastError`.
**Acceptance criteria:**
- A GTest for each stored failure class (timeout, HTTP 503, network error, response larger than 1 MiB, malformed feed) yields a note that contains the stored failure text.

### 8. Security and robustness

### REQ-F-042: Feed parse failure keeps the old items [X]
**Statement:** If the feed is not well-formed XML, or contains no item, or an item lacks a guid, a title, a link or a valid publication date, then the fetcher shall keep the stored items, shall store `lastError` naming the parse failure, and shall make no change to the merged items.
**Acceptance criteria:**
- Four fixtures (malformed XML, an empty channel, an item without `<guid>`, an item with an unparsable `pubDate`) each leave the previous cache items byte-identical and set `lastError`.
- A captured real Arch News RSS fixture parses into the expected items (guid, title, link, UTC date).

### REQ-F-043: Oversized response keeps the old items [X]
**Statement:** If the response body is larger than 1 MiB (1 048 576 bytes), then the fetcher shall abort the read, shall store `lastError` naming the size limit, and shall keep the stored items.
**Acceptance criteria:**
- A loopback server with a body of exactly 1 MiB is accepted; one with 1 MiB plus one byte is rejected, both with a `Content-Length` header and with chunked transfer encoding.

### REQ-F-044: An empty 200 body keeps the old items [X]
**Statement:** If the response is a 200 whose body is empty, then the fetcher shall treat it as an empty feed, keep the stored items, and store `lastError` (REQ-F-042).
**Acceptance criteria:**
- A loopback server answering 200 with an empty body leaves the stored items unchanged and sets `lastError`.

### REQ-F-045: External entities are not resolved [U]
**Statement:** The parser shall not resolve external entities, and it shall not open any file or URL named in the document.
**Acceptance criteria:**
- A fixture feed whose DOCTYPE declares an external entity for a marker file under the temporary directory yields no title that contains the marker file's content, and the marker file is never opened (asserted through an access hook or a read-only permission check).

### REQ-F-046: Parser uses QXmlStreamReader [U]
**Statement:** The parser shall use `QXmlStreamReader`, and it shall read only the elements of the item (guid, title, link, pubDate) and the channel that are needed for them.
**Acceptance criteria:**
- A grep of the fetcher sources for `QDomDocument` and `QXmlSimpleReader` returns no match.
- The captured fixture of REQ-F-042 parses without error.

### REQ-F-047: HTTPS only, fixed URL [U]
**Statement:** The production fetcher shall request only `https://archlinux.org/feeds/news/`, and shall follow a redirect only to an `https` URL.
**Acceptance criteria:**
- A GTest with the override variable unset records the request URL, which equals the fixed URL.
- A loopback server that redirects with a 302 to an `http://` URL causes no second request and sets `lastError` to a redirect failure.

### REQ-F-048: Redirect rejection [X]
**Statement:** If the feed server redirects to a URL that is not `https`, then the fetcher shall abort the fetch and record `lastError` as a rejected redirect.
**Acceptance criteria:**
- The test of REQ-F-047 asserts the `lastError` text names a rejected redirect.

### REQ-F-049: Test-only override of the feed URL [O]
**Statement:** Where the override variable (OQ-N5) is set, the fetcher shall use its value as the feed URL. It shall accept only a `file://` URL or an `http://` URL whose host is `127.0.0.1` or `localhost`. Any other value shall be rejected with a `lastError` and no request.
**Acceptance criteria:**
- A GTest with the variable set to `https://example.invalid/feeds/news/` makes no request and sets `lastError` to a rejected override.
- A GTest with the variable set to a `file://` fixture path reads the fixture and stores its items.

### REQ-F-050: Request carries no identifying data [U]
**Statement:** The news request shall carry only the fixed URL, a generic User-Agent, and the conditional headers of REQ-F-002. It shall not carry the installed package list, package versions, host identifiers or cookies.
**Acceptance criteria:**
- A loopback server records the request headers of a fetch, and the test asserts that the only headers are `User-Agent` (generic) and the conditional headers of REQ-F-002, with no value naming a package or a host identifier.

### 9. Non-functional requirements

### REQ-NF-001: Cache read and match time [U]
**Statement:** The GUI shall read the cache and run the Arch News rule on a cache of 100 items in at most 1 ms of median wall time, excluding the advisor's other rules.
**Acceptance criteria:**
- A benchmark (not a ctest gate) on the developer host with a 100-item fixture and a change set of a full `-Syu` preview records a median of five runs of at most 1 ms for the read and the rule; the result is recorded in the change's verification notes.

### REQ-NF-002: Cache write time [U]
**Statement:** When the fetcher writes the cache, the write shall take at most 5 ms of median wall time for 100 items.
**Acceptance criteria:**
- A benchmark (not a ctest gate) on the developer host writes a 100-item cache and records a median of five runs of at most 5 ms in the change's verification notes.

### REQ-NF-003: Cache size bound [U]
**Statement:** The cache file shall stay below 64 KiB when it holds 100 items of up to 300 bytes each.
**Acceptance criteria:**
- A GTest writes a 100-item fixture with titles and links of 300 bytes in total each and asserts the file size is below 65 536 bytes.

### REQ-NF-004: At most one request per check [E]
**Statement:** When a periodic check or a `CheckNow` call runs, the fetcher shall make at most one request to the feed, and it shall not retry within the same check.
**Acceptance criteria:**
- A loopback server that answers 503 records one request for one periodic check and one request for one `CheckNow` call.

### REQ-NF-005: The service stays responsive during a fetch [U]
**Statement:** While a news request is in progress, `holonight-packaged` shall answer D-Bus calls, and the fetch shall run off the main thread.
**Acceptance criteria:**
- A test with a stalled loopback server issues a D-Bus call to a property of `holonight-packaged` during the fetch and receives the reply before the stalled fetch ends, within a bound of 1 s.

### 10. Constraints

### REQ-C-001: Dependencies [U]
**Statement:** The feature shall use C++23 and Qt 6.11. It shall use `Qt6::Network`, which is already a required component, and it shall add no new Qt component or external dependency. `QXmlStreamReader` is part of `Qt6::Core`.
**Acceptance criteria:**
- The CMake diff of the change adds no `find_package` component and no link target other than those already present; the existing `Qt6::Network` link covers the fetcher.

### REQ-C-002: The advisor stays pure [U]
**Statement:** `src/advisor` shall remain a static library free of Qt, libalpm and file-system headers. The Arch News rule shall receive the loaded news items, the install dates and the current time as inputs.
**Acceptance criteria:**
- The policy fixtures of `task layering-check` pass with the news rule included.
- The CMake link check shows that the advisor library links no Qt or libalpm target.

### REQ-C-003: File and network access outside the advisor [U]
**Statement:** The cache file reads and writes, the fetch and the setting read shall live outside `src/advisor`, in the layer that `AGENTS.md` assigns to `holonight-packaged` and to the persistence and application libraries.
**Acceptance criteria:**
- A grep of `src/advisor` for `QNetwork`, `QFile`, `QSettings` and `QXmlStreamReader` returns no match.

### REQ-C-004: The helper is not involved [U]
**Statement:** `holonight-package-helper`, `apps/helper` and `src/transaction` shall not change for this feature and shall perform no news access.
**Acceptance criteria:**
- A diff of `apps/helper` and `src/transaction` against the base commit is empty.
- A grep of those paths for `QNetwork` and `arch-news` returns no match.

### REQ-C-005: Persistent storage of this feature [U]
**Statement:** This feature adds one persistent file, `arch-news.json`, and one setting (OQ-N1). It supersedes 5a REQ-C-003 for the news input only: the advisor and the collectors of 5a still write nothing. The 5a SPEC itself is not edited.
**Acceptance criteria:**
- A diff of `docs/sdd/deterministic-advisor/` against the base commit is empty.
- A test that builds a pre-report and a post-report in a temporary directory shows that the advisor writes no file.

### REQ-C-006: The D-Bus API of holonight-packaged changes only as decided [U]
**Statement:** The D-Bus API of `holonight-packaged` shall change only where OQ-N1 and OQ-N2 decide it. Any added method, property or signal shall be recorded in the design with its introspection text.
**Acceptance criteria:**
- The diff of the introspection XML of `holonight-packaged` matches the design record exactly.

### REQ-C-007: No live network in tests [U]
**Statement:** The tests of this feature shall use only the loopback override (REQ-F-049) and file:// fixtures. They shall never reach `archlinux.org`.
**Acceptance criteria:**
- Every news test sets the override variable to a loopback or `file://` source, or constructs the fetcher with an injected source; a grep of the test sources finds no test that leaves both unset while performing a fetch, other than the REQ-F-047 URL test, which records the request without sending it.
- A grep of the test sources for `archlinux.org` returns matches only in fixture data and in the test that asserts REQ-F-047.

### REQ-C-008: Layering and ownership [U]
**Statement:** The feature shall keep the ownership and dependency direction of `AGENTS.md`. The GUI reads the cache; `holonight-packaged` fetches and writes it; the advisor matches it.
**Acceptance criteria:**
- `task layering-check` passes.

### REQ-C-009: Clean formatting and static analysis [U]
**Statement:** The C++ changes of this feature shall pass the pinned formatter check and clang-tidy with warnings as errors.
**Acceptance criteria:**
- `task format-check` and `task tidy` pass with no diagnostics.

### REQ-C-010: UI changes pass policy, runtime and QML checks [U]
**Statement:** Every UI change of this feature shall pass the policy fixtures, the dual-style runtime acceptance in the default Holonight style and in Fusion, and the existing QML tests.
**Acceptance criteria:**
- `task qml-lint` and the QML policy fixtures pass; the runtime acceptance of REQ-F-035 to REQ-F-037 passes in both styles.

### REQ-C-011: Integration and release gate [E]
**Statement:** When the feature is prepared for release, `task check:integration` shall pass, and a manual VM run shall upgrade a package with a fixture news cache and record the result.
**Acceptance criteria:**
- `task check:integration` is green on the change commit.
- The VM run, in VM hn-transactions-sdd from the snapshot `upgrade-gates-ready-2026-11-27`, runs a `-Syu` with a fixture cache that holds one manual-intervention item for a package of the plan. The pre-report shows the finding at Manual intervention required and the post-report shows it at Info. The entry in `apps/helper/README.md` names the snapshot, the date, the package and the observed findings.

### REQ-C-012: User documentation states the limits [U]
**Statement:** The user documentation shall state that matching uses the title only, that silence is not the same as "no news", that history starts at the first run of the service and is kept for one year, and that the feature makes a request to archlinux.org that can be disabled.
**Acceptance criteria:**
- A grep of the user documentation for each of the four statements returns a match.

### REQ-C-013: Focused test coverage [U]
**Statement:** Each requirement of this SPEC shall have a focused test that exercises the behaviour it states.
**Acceptance criteria:**
- Each requirement of this SPEC has a focused test in the change, and the test's name is recorded in the Design document's traceability table.

## Acceptance set

The acceptance set is deterministic. It uses no live network in any test.

1. **Parser (REQ-F-042 to REQ-F-046).** The captured Arch News RSS fixture parses into the expected items. Malformed XML, an empty feed, missing fields and an oversized body each yield an error and keep the old cache. External entities are not resolved.
2. **Cache (REQ-F-004, REQ-F-009 to REQ-F-016).** Merge by guid, pruning after 365 days, atomic write, and a 304 that renews only `checkedAt`. These run against a local QTcpServer and against a file:// source.
3. **Matcher (REQ-F-020 to REQ-F-029).** Table-driven tokenizer tests with the four example titles, punctuation and case. Window boundary tests at 1 s before and after the install date, and at 30 days for a fresh install.
4. **Rule and coverage (REQ-F-030 to REQ-F-032, REQ-F-038 to REQ-F-041).** A manual-intervention title gives Action and Manual intervention required, which raises the headline. Any other title gives Info. Coverage notes for stale, missing, disabled and `lastError` cases.
5. **UI (REQ-F-035 to REQ-F-037, REQ-F-033).** Runtime acceptance with `MockPackageSource` and a fixture cache shows the finding with its title, date and link in both the Holonight style and Fusion.
6. **Integration (REQ-C-011).** `task check:integration` passes. The VM release gate runs an upgrade with a fixture news cache.

## Risks

- **R-N1 Title-only misses.** An item that names a group, or names a package only in its body, is not matched. Silence is not "no news". REQ-C-012 requires the user documentation to say so.
- **R-N2 History only since the first run.** The feed holds 10 items. A fresh install sees at most 10 items, and older news cannot be matched.
- **R-N3 New outbound request.** The service now contacts archlinux.org on each check. The setting of REQ-F-017 to REQ-F-019 disables it, and the user documentation states the request (REQ-C-012).
- **R-N4 One-year retention.** Items older than a year are pruned (REQ-F-012), so they cannot match even when the package is still installed.
- **R-N5 Install date moves on upgrade.** The local install date of an upgraded package is the date of its last upgrade. A news item published before that upgrade, about the earlier version, does not match. The window of REQ-F-024 is correct for the rule as decided, but it can miss news that a user would expect.
- **R-N6 Stale note on a quiet feed (resolved).** A `304` renews `checkedAt` (REQ-F-003), and the stale note of REQ-F-038 measures `checkedAt`, so a quiet but healthy feed shows no stale note. The cost is one small write per successful check (REQ-F-015).
- **R-N7 Entity expansion.** The 1 MiB cap bounds the raw response only. Expanded internal entities are not capped by REQ-F-043. The parser shall not resolve external entities (REQ-F-045); the expanded size is an open point (OQ-N13).
- **R-N8 Override in production.** The test override (REQ-F-049) is read from the environment. Its value is limited to `file://` and loopback, but the variable must not be a way to redirect production traffic (OQ-N5).
- **R-N9 Feed unavailable for a long time.** The cache keeps its items and the notes of REQ-F-041 and REQ-F-038 show the problem. The card does not hide it.

## Open questions

These do not change any requirement. Design must settle them and record the answer in its own document.

- **OQ-N1 Setting storage and how packaged reads it.** Where the enable setting is stored (a `holonight-packaged` settings file, the existing user configuration, or another store), and how `holonight-packaged` reads it. The GUI also needs the disabled state for REQ-F-040. It can read the same store or the cache may record the setting. This decision may add a D-Bus property (REQ-C-006).
- **OQ-N2 GUI reads the cache per report or on a change signal.** Leaning: the GUI reads `arch-news.json` at each report (REQ-F-008). The alternative is a D-Bus change signal from `holonight-packaged` after each fetch that changes the cache.
- **OQ-N3 Exact coverage-note wording.** Draft texts: stale, "Arch News matching may be incomplete: the news cache is N hours old."; missing, "Arch News has not been checked yet."; disabled, "Arch News checking is disabled" (fixed by REQ-F-040); failure, "Arch News could not be refreshed: <lastError>."
- **OQ-N4 Staleness and the 304 rule.** Resolved 2026-12-03: `checkedAt` is updated on every 200 and 304 (REQ-F-003, REQ-F-004, REQ-F-015) and the stale note measures it (REQ-F-038).
- **OQ-N5 Override variable name and release builds.** The name of the test override variable (REQ-F-049), and whether release builds of `holonight-packaged` compile it out or only restrict it.
- **OQ-N6 Trailing `+` and `libc++`.** Resolved 2026-12-03: `+` is never stripped (REQ-F-021).
- **OQ-N7 Install dates in the pre-report and the baseline.** The local package source of 5a (`LocalPackageFactsSource`) does not yet return install dates. Design adds the field to the local read and to the baseline (REQ-F-029) and records where the change falls in the layering.
- **OQ-N8 Phase prefix of news findings.** REQ-F-035 uses the 5a prefixes "Expected:" and "Detected:". Decide whether a post-report news finding reads "Detected:" (an observation of a news item that matched, which is not an observation of the system) or a neutral prefix.
- **OQ-N9 Time zone of the displayed date.** REQ-F-035 uses the user's local time zone. Confirm that this is preferred to UTC on the card.
- **OQ-N10 Coverage note when the cache is corrupt.** REQ-F-016 treats a corrupt file as missing. Confirm whether the report should say so with a distinct note.
- **OQ-N11 "One year".** REQ-F-012 uses 365 days. Confirm, or use a calendar year.
- **OQ-N12 VM gate and live fetch.** Whether the VM gate of REQ-C-011 disables live fetching, so that the fixture cache is not overwritten by a real feed fetch during the run.
- **OQ-N13 Expanded entity size.** Whether the parser limits the expanded text size of the document, in addition to the 1 MiB raw cap of REQ-F-043.

## Decision log

- **2026-12-03, first draft.** Decisions encoded as given by the feature brief:
  - Phase 5b extends the 5a advisor through the `ExtraRule` seam (REQ-F-034). The 5a SPEC is not edited (REQ-C-005).
  - `holonight-packaged` fetches the feed with each periodic check and each `CheckNow` (REQ-F-001). The GUI reads the cache only (REQ-F-008). The privileged helper is not involved (REQ-C-004).
  - Conditional GET with ETag and If-Modified-Since (REQ-F-002). A 304 keeps the items (REQ-F-003).
  - A news fetch failure never fails or delays the update check result (REQ-F-005, REQ-F-006).
  - HTTPS only with a fixed URL. The override is for tests only (REQ-F-047, REQ-F-049).
  - 15 s timeout (REQ-F-007). 1 MiB response cap (REQ-F-043). QXmlStreamReader, and no external entities (REQ-F-045, REQ-F-046).
  - Cache file `arch-news.json` next to `update-snapshot.json`, written atomically (REQ-F-009, REQ-F-010).
  - Accumulation with merge by guid and pruning after one year (REQ-F-011, REQ-F-012). Body and description not stored (REQ-F-013).
  - Metadata `checkedAt`, `fetchedAt`, `etag`, `lastModified`, `lastError`. On a parse or network error, the old items are kept and `lastError` is recorded (REQ-F-004, REQ-F-005, REQ-F-042).
  - Size estimate as rationale: about 10 to 20 items per year at about 300 bytes each gives about 6 KB at one year, and about 30 KB for a pathological 100 items. A read takes under 1 ms and a write takes 1 to 5 ms, once per successful check (REQ-F-015, REQ-NF-001 to REQ-NF-003). No index, pagination or binary format is needed.
  - Context: the feed holds the latest 10 items, so history accumulates from the first run, and a fresh install sees at most 10 items (R-N2).
  - Enabled by default. Disabled means no request (REQ-F-017, REQ-F-018).
  - Title-only matching, with the tokenizer of REQ-F-021. No body, alias or `provides` matching (REQ-F-020, REQ-F-022). Versions are not parsed (REQ-F-023).
  - Window: strictly after the local install date for installed packages, and the last 30 days for fresh installs (REQ-F-024, REQ-F-025).
  - Severity: a manual-intervention title in the pre-report is Action and Manual intervention required. Any other title is Info (REQ-F-030, REQ-F-031). The post-report is Info only (REQ-F-032).
  - Advisory only, never blocking (REQ-F-033). This is a deliberate departure from the roadmap's "explicit blocking warning" in `docs/ideas/01-high-level-project-idea.md` (line 266). The departure reads that warning as "most prominent finding" on the advisor card.
  - Coverage notes for stale, missing, disabled and `lastError` (REQ-F-038 to REQ-F-041).
  - News findings use the 5a card and show the title, date and link (REQ-F-035 to REQ-F-037).
- **2026-12-03, review.** `checkedAt` added and renewed on every 200 and 304; the stale note measures it (OQ-N4). `+` is kept in tokens and tokens are lower-cased (OQ-N6). Timeout injectable for tests; no network-namespace runs; timing requirements are recorded benchmarks, not ctest gates.
- **2026-12-03, design review.** REQ-NF-005 loosened from 50 ms to "before the stalled fetch ends, within 1 s" (a ctest timing bound must not be flaky). Accepted with DESIGN.md: disabling is a `packages.toml` edit, no settings UI in this change (G-1); the news link button is a third control kind on the 5a card, the 5a control test is updated and the 5a SPEC is not edited (G-2); the cache stays next to `update-snapshot.json` in the cache directory, so cleaning it loses history and the next fetch restores the 10 feed items (R-3, documented); the Unicode punctuation splits (D-13), the install-dates-unavailable note (D-8) and the first-failure write (G-4) are accepted.
- **2026-12-03, first-draft interpretations, to confirm.**
  - Replacing package names count as package names of the transaction (REQ-F-027). The replacing name uses the 30-day window.
  - One finding per news item, listing every matched package (REQ-F-028).
  - The post-report uses the install dates captured in the baseline at Apply (REQ-F-029). Without this, an upgrade would move the install date past the news item and the post-report reminder would never fire, which contradicts "the same match yields an Info reminder".
  - A disabled setting keeps the cache file (REQ-F-019). The disabled state suppresses the stale and missing notes (REQ-F-040).
  - A corrupt cache is treated as missing, and the next successful fetch replaces it (REQ-F-016).
  - Requests carry no identifying data (REQ-F-050).
  - The override accepts only `file://` and loopback `http://` (REQ-F-049).
  - The matcher reads no clock and takes the current time as an input (REQ-F-026).
