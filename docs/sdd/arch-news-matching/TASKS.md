# SDD Tasks — arch-news-matching

Groups map to DESIGN T-N01..T-N11 (section 15); the order is provider-first, and the advisor (T-N05) and install-date plumbing (T-N06) come before the fetcher (T-N04) because they have no network dependency.

- [x] T-001: [T-N01] Domain news types and the first merge rule (`applyFeed` by guid, validators, times, cleared error)
  - REQs: REQ-F-004, REQ-F-011, REQ-F-013, REQ-F-014
  - Check: `task test` passes `NewsMerge.MergeByGuidKeepsAddsAndUpdates` and `NewsMerge.SuccessClearsLastError` in `test_holonight_packages_checks`, and the stored item type has exactly the fields guid, title, link and published.

- [x] T-002: [T-N01] `applyFeed` pruning after 365 days and the 500-item trim
  - REQs: REQ-F-012
  - Check: `task test` passes `NewsMerge.Prunes366DaysKeeps365And364` in `test_holonight_packages_checks`.

- [x] T-003: [T-N01] `applyNotModified`, `applyFailure` and `reconcileEnabled` transitions
  - REQs: REQ-F-003, REQ-F-005, REQ-F-015, REQ-F-019
  - Check: `task test` passes `NewsMerge.NotModifiedRenewsOnlyCheckedAt` and a new case in `tests/domain/arch_news_test.cpp` in which `applyFailure` returns no value for a repeated `lastError` text.

- [x] T-004: [T-N05] Advisor data-model additions and the R-9 initialiser fix-up (`PackageFacts::install_date`, `NewsRef`, `Finding::news`)
  - REQs: REQ-C-002
  - Check: `task build` succeeds with the project warning set, the existing advisor golden test in `tests/advisor/advisor_engine_test.cpp` passes unchanged, and `git diff` of `src/advisor/src/rules.cpp` is empty.

- [x] T-005: [T-N05] Title tokenizer `tokenizeTitle` (REQ-F-021 table, then the Unicode split rows)
  - REQs: REQ-F-020, REQ-F-021
  - Check: `task test` passes `NewsTok.Table` (all eight REQ-F-021 rows) and `NewsTok.UnicodePunctuationSplits` in `test_holonight_packages_advisor`.

- [x] T-006: [T-N05] Matcher: whole-token comparison, install-date and 30-day windows, replace names, one finding per item, fixed `now`
  - REQs: REQ-F-022, REQ-F-023, REQ-F-024, REQ-F-025, REQ-F-026, REQ-F-027, REQ-F-028
  - Check: `task test` passes `NewsMatch.WholeTokenCaseInsensitive`, `NewsMatch.ProvidesAreNotUsed`, `NewsMatch.InstalledWindowIsStrictlyAfterInstallDate`, `NewsMatch.FreshInstallWindowIsThirtyDaysInclusive`, `NewsMatch.ReplaceCountsBothNames`, `NewsMatch.OneFindingNamesEveryPassingPackage` and `NewsMatch.AllCasesUseAFixedNow` in `test_holonight_packages_advisor`.

- [x] T-007: [T-N05] Rule `N1` severity, coverage notes and the `makeArchNewsRule` factory
  - REQs: REQ-F-030, REQ-F-031, REQ-F-032, REQ-F-038, REQ-F-039, REQ-F-040, REQ-F-041
  - Check: `task test` passes `NewsRule.ManualInterventionTitleIsActionAndRaisesHeadline`, `NewsRule.OtherTitlesAreInfoAndLevelNone`, `NewsRule.PostReportIsInfoOnly`, `NewsRule.StaleNoteAfter24HoursPlusOneSecond`, `NewsRule.MissingCacheGivesOneNoteAndNoFinding`, `NewsRule.DisabledGivesTheSingleNote` and `NewsRule.LastErrorNoteForEachFailureClass` in `test_holonight_packages_advisor`.

- [x] T-008: [T-N05] Post-report install dates from the baseline and the unknown-date fallback note
  - REQs: REQ-F-029
  - Check: `task test` passes `NewsMatch.PostUsesBaselineInstallDates` and `NewsMatch.PostFreshInstallUsesThirtyDays` in `test_holonight_packages_advisor`, and a case in the same file shows the "Install dates were unavailable" note for a zero install date.

- [x] T-009: [T-N05] `makeArchNewsRule` as an `ExtraRule` seam of `advise()` and the advisor purity checks
  - REQs: REQ-F-034, REQ-C-002
  - Check: `task test` passes `NewsRule.AdviseWithoutTheRuleEqualsFiveAGolden` and `NewsRule.RuleAddsOnlyNewsFindings`, `task layering-check` passes, and `git diff` of the rule table of `src/advisor` is empty.

- [x] T-010: [T-N06] Install-date plumbing (`LocalPackageFacts::install_date`, `alpm_pkg_get_installdate`, `toAdvisor` copy)
  - REQs: REQ-F-024, REQ-F-029
  - Check: `task test` passes the install-date case of `tests/backends/alpm_local_package_facts_source_test.cpp` in `test_holonight_packages` and the `install_date` copy case of `collectors_test.cpp` in `test_holonight_packages_platform`.

- [x] T-011: [T-N02] Cache file name constant, `writeFileAtomically` helper with the `beforeRename` hook, target `holonight_packages_news_cache`
  - REQs: REQ-F-009, REQ-F-010, REQ-C-001
  - Check: `task test` passes `NewsStore.FailureBeforeRenameLeavesThePreviousFileByteIdentical` and the CMake diff adds no `find_package` component and no link target other than `Qt6::Core` and the existing targets.

- [x] T-012: [T-N02] `JsonNewsCacheStore` codec: four item keys only, metadata round trip, strict load (corrupt is Invalid)
  - REQs: REQ-F-013, REQ-F-014, REQ-F-016
  - Check: `task test` passes `NewsStore.OnlyTheFourItemKeysAreWritten`, `NewsStore.MetadataFieldsRoundTrip` and a corrupt-file case in `tests/persistence/json_news_cache_store_test.cpp` that loads as `Invalid`.

- [x] T-013: [T-N02] Cache size bound and the optional `enabled` key
  - REQs: REQ-NF-003
  - Check: `task test` passes `NewsStore.HundredItemsOf300BytesIsUnder64KiB` and a case in `tests/persistence/json_news_cache_store_test.cpp` that a file without `enabled` loads as enabled.

- [x] T-014: [T-N03] Entity fixtures and parser test skeleton first (R-2): external-entity and entity-expansion fixtures, DOCTYPE rejection, target `holonight_packages_news_fetcher`
  - REQs: REQ-F-045, REQ-F-046
  - Check: `task test` passes `NewsParser.ExternalEntityIsNotResolvedAndFileNotOpened` and `NewsParser.EntityExpansionIsRejected` in `test_holonight_packages_news`, run before any other parser test is added.

- [x] T-015: [T-N03] `parseArchNewsFeed` core: `QXmlStreamReader`, item fields, RFC 2822 date to UTC, description discarded, error vocabulary, caps
  - REQs: REQ-F-013, REQ-F-042, REQ-F-044, REQ-F-046
  - Check: `task test` passes `NewsParser.DescriptionIsNeverStored` and `NewsParser.FourFailureFixturesKeepTheCache` (malformed XML, empty channel, item without guid, unparsable pubDate, each returning an error and no items), and an empty body returns `NotXml`.

- [x] T-016: [T-N03] Captured real Arch News feed fixture (one manual capture, then a parser test)
  - REQs: REQ-F-042, REQ-F-046
  - Check: `task test` passes `NewsParser.RealFeedParses`, and the captured file is in `tests/fixtures/arch-news/real-feed.xml` with no test that contacts `archlinux.org`.

- [x] T-017: [T-N04] `resolveFeedUrl` override rules and the loopback feed server support
  - REQs: REQ-F-047, REQ-F-049, REQ-C-007
  - Check: `task test` passes `NewsOverride.UnsetUsesTheFixedUrl`, `NewsOverride.RemoteHttpsIsRejectedWithoutARequest` and `NewsFetch.FileUrlReadsTheFixture` in `test_holonight_packages_news`.

- [x] T-018: [T-N04] `ArchNewsFetcher` request build and the 200 and 304 paths
  - REQs: REQ-F-002, REQ-F-003, REQ-F-004, REQ-F-050
  - Check: `task test` passes `NewsFetch.SecondFetchSendsStoredValidators`, `NewsFetch.NoValidatorsSendsNoConditionalHeaders`, `NewsFetch.Answer304KeepsItemsAndFetchedAt`, `NewsFetch.Answer200StoresItemsValidatorsAndTimes` and `NewsFetch.RequestHeadersAreOnTheAllowList` against the loopback server.

- [x] T-019: [T-N04] Fetcher deadline, redirect rule and network errors
  - REQs: REQ-F-005, REQ-F-007, REQ-F-047, REQ-F-048
  - Check: `task test` passes `NewsFetch.StalledServerAbortsAtTheInjectedTimeout`, `NewsFetch.ProductionTimeoutIs15Seconds`, `NewsFetch.RedirectToHttpIsRejected` (the text names a rejected redirect) and `NewsFetch.ConnectionRefusedKeepsItems`.

- [x] T-020: [T-N04] Response size cap (Content-Length and chunked) and the empty 200 body
  - REQs: REQ-F-043, REQ-F-044
  - Check: `task test` passes `NewsFetch.OneMiBIsAcceptedAndOneMiBPlusOneIsRejected` for both `Content-Length` and chunked bodies, and `NewsFetch.EmptyBodyKeepsItems`.

- [x] T-021: [T-N04] Save policy: failure keeps items and times, one write per success, write-on-change for failures, corrupt cache replaced
  - REQs: REQ-F-005, REQ-F-014, REQ-F-015, REQ-F-016
  - Check: `task test` passes `NewsFetch.Status503KeepsItemsAndSetsLastError`, `NewsFetch.FailureKeepsPreviousTimes`, `NewsFetch.SameFeedTwiceWritesTwiceWithLaterCheckedAt`, `NewsFetch.TwoConsecutive503WriteOnce` and `NewsFetch.CorruptCacheIsReplacedByTheNextSuccess`.

- [x] T-022: [T-N04] Disabled fetch makes no request and keeps the file; cache location next to the snapshot
  - REQs: REQ-F-009, REQ-F-018, REQ-F-019
  - Check: `task test` passes `NewsFetch.DisablingKeepsTheFileAndItems` (zero requests recorded by the loopback server) and `NewsFetch.CacheIsWrittenNextToTheSnapshotFile`.

- [x] T-023: [T-N07] `buildNewsInput`: absent, invalid, disabled and available states
  - REQs: REQ-F-008, REQ-F-016, REQ-F-019, REQ-F-039
  - Check: `task test` passes `NewsInput.CorruptFileIsMissing` and `NewsInput.DisabledCacheIsDisabledState` in `tests/application/arch_news_input_test.cpp`, and the file has no call to a fetcher or network type.

- [x] T-024: [T-N07] `UpdateCheckService::checkStarted(CheckOrigin)` emitted in `beginCheck()` only
  - REQs: REQ-F-001
  - Check: `task test` passes a new case in the existing `UpdateCheckService` test under `tests/application` that counts one `checkStarted` per started check and none for a joined or cooled-down `CheckNow`.

- [x] T-025: [T-N07] `AdvisorService` news source: the rule is passed to `advise()` in both reports, the baseline carries install dates, and no store means no rule
  - REQs: REQ-F-029, REQ-F-033, REQ-C-005
  - Check: `task test` passes `AdvisorService.BaselineCarriesInstallDates` and `AdvisorService.NewsRuleWritesNothing` in `test_holonight_packages_checks`, and the existing advisor service cases pass with no news source.

- [x] T-026: [T-N08] `PackagedConfig::archNewsEnabled` with default true, bad values and a warning logged once
  - REQs: REQ-F-017, REQ-F-018
  - Check: `task test` passes `PackagedConfig.ArchNewsDefaultsToTrue` and a case in `tests/packaged/packaged_config_test.cpp` that a non-bool `arch_news` value reads as true with one warning.

- [x] T-027: [T-N08] `ArchNewsService` on its own `QThread` and the `main.cpp` wiring (CMake links, `qInfo` outcome log)
  - REQs: REQ-F-001, REQ-F-017
  - Check: `task test` passes `PkgdNews.OnePeriodicCheckAndOneCheckNowEachMakeOneRequest` and `PkgdNews.EmptySettingsFetches` in `test_holonight_packages`.

- [x] T-028: [T-N08] News failures and the disabled setting do not change the update check result; one request per check
  - REQs: REQ-F-006, REQ-F-018, REQ-NF-004
  - Check: `task test` passes `PkgdNews.DisabledMakesNoRequestOnCheckOrCheckNow`, `PkgdNews.StalledNewsServerDoesNotDelayTheCheckResult`, `PkgdNews.FailingNewsDoesNotChangeTheCheckResult` and `PkgdNews.Status503IsOneRequestPerCheck`.

- [x] T-029: [T-N08] D-Bus stays responsive during a stalled fetch; introspection is unchanged
  - REQs: REQ-NF-005, REQ-C-006
  - Check: `task test` passes `PkgdNews.DBusReadIsAnsweredDuringAStalledFetch` (reply within 1 s) and `IntrospectionOfTheCheckInterfaceMatchesTheCheckedInContractAndTypes`, and `git diff` of `apps/packaged/dbus/org.holonight.Packages1.Updates.xml` is empty.

- [x] T-030: [T-N09] `AdvisorReportView` news row keys (date, offerable link) and `isOfferableLink`
  - REQs: REQ-F-035, REQ-F-037
  - Check: `task test` passes `NewsView.RowCarriesTitleDateAndPackages` and `NewsView.JavascriptAndFileLinksAreNotOffered`.

- [x] T-031: [T-N09] `AdvisorController::openNewsLink` with an injectable opener, and the `PackagesApplication` store and clock wiring
  - REQs: REQ-F-036, REQ-F-008
  - Check: `task test` passes `NewsView.OpenNewsLinkCallsTheOpenerOnce`, and a grep of `apps/packages` and `src/application` for `QNetworkAccessManager` and `feeds/news` returns no match.

- [x] T-032: [T-N09] `AdvisorCard.qml` date label and "Open article" button in `findingRow`
  - REQs: REQ-F-035, REQ-F-036, REQ-C-010
  - Check: `task qml-lint` passes and the QML policy fixtures pass with the `Controls.`-qualified button and no colour literal.

- [x] T-033: [T-N09] Update the 5a control-enumeration test (`advisor_ui`) to allow `advisorNewsLink` (G-2), 5a SPEC untouched
  - REQs: REQ-C-005, REQ-F-036
  - Check: the existing `advisor_ui` control-enumeration test passes with `advisorNewsLink` as the only added control kind, and `git diff docs/sdd/deterministic-advisor/` is empty.
  - Done (departure): no `advisor_ui` enumeration test existed (5a covered REQ-F-053 only by the runtime copy check), so the enumeration was added to `RuntimeAdvisorCard.ANewsFindingShowsItsDateAndOpensOnlyItsArticle`: every `QQuickAbstractButton` in the expanded card is `advisorExpandButton`, `advisorCopyButton` or `advisorNewsLink`.

- [x] T-034: [T-N09] Runtime acceptance of the news card in both styles, with `FakeAdvisorPort` and no feed server
  - REQs: REQ-F-008, REQ-F-033, REQ-F-035, REQ-F-036, REQ-F-037, REQ-C-010
  - Check: `task test` passes `RtNews.ShowsTitleDateAndPackages`, `RtNews.LinkControlIsShown`, `RtNews.NonHttpsLinkHasNoButton`, `RtNews.ApplyStaysEnabledAndRequestGoesToTheFakeClient`, `RtNews.ShowsFixtureCacheWithoutAServer` under both `runtime_controls_Holonight` and `runtime_controls_Fusion`.
  - Done as `RuntimeAdvisorCard.ANewsFindingShowsItsDateAndOpensOnlyItsArticle` (date, link shown, opener called once, no service call, Apply enabled) and `RuntimeAdvisorCard.ANewsFindingWithANonHttpsLinkShowsTheDateWithoutTheButton`, both styles. The fixture-cache-to-report path is covered below the GUI by `AdvisorService.TheNewsRuleRunsInThePreAndThePostReport`; view tests are `AdvisorReportView.ANewsFinding*`/`ANonHttpsNewsLinkIsNotOffered` and `AdvisorHookup.OpenNewsLinkHandsOnlyAnHttpsLinkToTheOpener`.

- [x] T-035: [T-N10] Policy rules N-001 to N-004 with fixtures, and the `news_fetcher_not_in_gui` CTest
  - REQs: REQ-F-008, REQ-C-003, REQ-C-004, REQ-C-007, REQ-C-008
  - Check: `task layering-check` passes, each N-001 to N-004 fixture in `tests/policy/test_layering_policy.py` fails on its seeded violation, and `task test` passes `news_fetcher_not_in_gui`.
  - Done: N-001 also scans `CMakeLists.txt` (catches linking `holonight_packages_news_fetcher`); N-004 forbids `archlinux.org/feeds` and `kArchNewsUrl` in tests except inside an `EXPECT_`/`ASSERT_` line (the REQ-F-047 default-URL assertion); item links to `archlinux.org/news/...` stay allowed. `news_fetcher_not_in_gui` checks the linked binaries (Ninja has no `link.txt`): the fetcher's moc class name and the feed URL are absent from `holonight-packages` and present in `holonight-packaged`.

- [x] T-036: [T-N10] Benchmarks for the read and match path and the cache write
  - REQs: REQ-NF-001, REQ-NF-002
  - Check: `task bench:advisor` runs `NewsBench.ReadAndMatch100Items` and `NewsBench.Write100Items` as non-gating benchmarks and prints a median of five runs for each.
  - Recorded 2026-12-03 (Release, developer host, 100 items, 300-package upgrade, median of five, three runs): read 0.22 ms + rule 0.145 ms = 0.36 ms (budget 1 ms); write 0.48 ms for 33,656 bytes including fsync (budget 5 ms). The first measurement was 0.86 ms; callgrind showed the tokenizer comparing the 12 multi-byte separators at every ASCII byte, so ASCII bytes now skip that scan, and the candidate dedupe moved from a linear scan to a hash set.

- [x] T-037: [T-N11] User documentation and the `AGENTS.md` structure sentence
  - REQs: REQ-C-012, REQ-F-017, REQ-F-019
  - Check: a grep of `README.md` and the user documentation for "title", "silence", "one year" and "archlinux.org" each returns a match, and `AGENTS.md` names the `holonight_packages_news_*` targets.

- [x] T-038: [T-N11] `task check:integration` on the change
  - REQs: REQ-C-011
  - Check: `task check:integration` passes with all news tests and the existing installer and runtime tests green.
  - Done 2026-12-03: passed in the container (1508/1508 including the 37 `holonight_packages_news.*` tests, the 8 `PackagedNewsTest` cases, `news_fetcher_not_in_gui` and both `runtime_controls_*` styles; QML import policy, QML type metadata, layering fixtures, installed-package view tests and the history bench green; no compiler warnings).

- [x] T-039: [T-N11] Final verification: formatter, clang-tidy, layering, QML lint, tests, benchmark medians, traceability
  - REQs: REQ-C-001, REQ-C-004, REQ-C-008, REQ-C-009, REQ-C-010, REQ-C-013, REQ-NF-001, REQ-NF-002
  - Check: `task format-check`, `task tidy`, `task layering-check`, `task qml-lint` and `task test` pass with no diagnostics, `git diff --stat apps/helper src/transaction` is empty, every test name in DESIGN section 11.4 exists in the sources, and the five-run medians of T-036 are recorded in the change's verification notes.
  - Done 2026-12-03: format-check, qml-lint, layering-check (124 fixture cases) and the full suite (1508/1508) pass; `git diff --stat` of `apps/helper`, `src/transaction`, `src/helper_protocol`, `apps/packaged/dbus` and `docs/sdd/deterministic-advisor` is empty; all 79 test names of DESIGN 11.4 exist as `TEST(suite, name)` (the table was corrected to the actual suite names). clang-tidy on the changed files reports only `readability-trailing-comma`, the local LLVM 23 baseline category absent from the CI image; `task tidy` itself stops on that category in baseline files too. Medians: T-036.

- [x] T-040: [T-N11] VM release gate (OQ-N12): upgrade in VM hn-transactions-sdd from snapshot `upgrade-gates-ready-2026-11-27` with a `file://` fixture feed (last task)
  - REQs: REQ-C-011
  - Check: the VM run's `-Syu` pre-report shows the fixture manual-intervention finding at Manual intervention required, the post-report shows it at Info, and `apps/helper/README.md` names the snapshot, the date, the package and the observed findings.
  - Done 2026-12-03: passed in `hn-transactions-sdd`; record in `apps/helper/README.md` ("Manual verification of Arch News matching").
