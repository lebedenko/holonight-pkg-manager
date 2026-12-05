# SDD Tasks — external-sources-aur

Derived from `SPEC.md` (requirements) and `DESIGN.md` (sections 3.2, 11, 15 and 16). The groups follow the DESIGN section 15 steps T-A01 to T-A13 in order, with the Release group last; providers come before consumers, so the domain and protocol contracts precede the service, and the service precedes the QML. T-A01 lands as its own commit, and only when the user asks for one. T-A13 may run beside T-A12. Stage 4 reports progress per group, not per task.

## Group A — HTTP extraction (DESIGN T-A01)

- [x] T-001: Move `atomic_file` to `holonight_packages_atomic_file` and rebuild `ArchNewsFetcher` on the new `holonight_packages_http_fetch` (`HardenedHttpGet`, `resolveUrlOverride`, `classifyReply`, `sanitizeDetail`); `arch_news_reply.h` stays as the news-only status mapping on top of `classifyReply`, so the news tests need no edit
  - REQs: REQ-C-001, REQ-C-013
  - Check: `task test` passes every existing case of `test_holonight_packages_news` with `tests/news/` unchanged (`git diff --stat -- tests/news` is empty), and `src/backends/src/arch_news_fetcher.cpp` contains no `QNetworkAccessManager`.

- [x] T-002: `tests/aur/hardened_http_get_test.cpp` for the body cap, the overall deadline and the redirect callback
  - REQs: REQ-F-046, REQ-F-047
  - Check: `task test` passes `HardenedHttpGetTest.*` in `test_holonight_packages_aur`, including the exact-maximum and maximum-plus-one bodies with `Content-Length` and chunked encoding, and a stalled server aborting at the injected timeout.

## Group B — Domain types and classification (DESIGN T-A02)

- [x] T-003: `external_source.h` types (`SourceDescriptor`, `ExternalRecord`, `RecordLink`, `RecordExtra`, `SourceError`, `sortRecordsByRank()`) and the `ForeignPackageSource` and `AurStatusStore` ports, with the limit constants of `aur_status.h`
  - REQs: REQ-F-004, REQ-F-005, REQ-F-006, REQ-F-007, REQ-F-036, REQ-NF-003, REQ-C-006
  - Check: `ExternalSourceTest.*` in `tests/domain/external_source_test.cpp` passes in `test_holonight_packages_checks`, including a case that orders by rank descending then name ascending, and `grep -nE '#\s*include\s*[<"](Q|alpm)'` over the new domain files returns no match (existing domain headers mention "libalpm" in comments, so a bare word grep is not a criterion).

- [x] T-004: `classify()`, `isDevelopmentName()` and the `VersionCompare` seam of `aur_status.h`
  - REQs: REQ-F-014, REQ-F-015, REQ-F-016, REQ-F-017, REQ-F-018
  - Check: `AurClassifyTest.EveryDevelopmentSuffixIsDevelopmentAndNeverCounted`, `AurClassifyTest.NewerAurVersionIsAnUpdateAndCounted`, `AurClassifyTest.EqualNewerInstalledAndAbsentGiveUpToDateInstalledNewerNotFound` and `AurClassifyTest.SplitPackageMatchesByNameNotByPackageBase` pass in `test_holonight_packages_checks` with a fake comparator.

- [x] T-005: `applyLookup()`, `reclassify()` and `externalUpdateCounts()` (stale rules, vanished packages, no-request reclassification, counts)
  - REQs: REQ-F-011, REQ-F-016, REQ-F-019, REQ-F-021, REQ-F-054
  - Check: `AurClassifyTest.A503KeepsThePreviousClassificationAndSetsTheStaleText` (the `lastError` contains "503"), `AurClassifyTest.AFirstFailureLeavesAnUnknownEntry`, `AurClassifyTest.AVanishedPackageBecomesNotFound`, `AurClassifyTest.ReclassifyReturnsNulloptWhenNothingChanged` and `AurClassifyTest.ExternalUpdateCountsOmitZeroAndUnknown` pass in `test_holonight_packages_checks`.

## Group C — Backends: version comparison and foreign packages (DESIGN T-A03)

- [x] T-006: `alpmVersionCompare` as the single new `alpm_pkg_vercmp` call site, and the rule F-007 exclusion in `scripts/check-layering.py` with its fixture
  - REQs: REQ-F-018, REQ-C-001
  - Check: `AlpmVersionCompareTest.EpochPkgrelAndPrereleasePairs` passes in `test_holonight_packages`, `task layering-check` passes, and `grep -rln "alpm_pkg_vercmp" src apps` lists only `src/backends/src/pending_update_computation.cpp`, `src/transaction/src/version_policy.cpp` and `src/backends/src/alpm_version_compare.cpp`.

- [x] T-007: `AlpmForeignPackageSource` (fresh local handle, sorted and unique, sync-held packages excluded)
  - REQs: REQ-F-021, REQ-F-032
  - Check: the cases of `tests/backends/alpm_foreign_package_source_test.cpp` pass in `test_holonight_packages`, and a case shows a package held by a registered sync database is absent from the list.

## Group D — Persistence (DESIGN T-A04)

- [x] T-008: `kAurStatusFileName`, `JsonAurStatusStore` codec (schema version 1, compact sorted output, strict load) and the atomic save with the `beforeRename` hook, in target `holonight_packages_aur_status_store`
  - REQs: REQ-F-020, REQ-NF-003, REQ-C-006
  - Check: `AurStatusStoreTest.FailureBeforeRenameLeavesThePreviousFileByteIdentical` and `AurStatusStoreTest.ThousandEntriesWith200ByteTextsAreUnder512KiB` pass in `test_holonight_packages_checks`, and a corrupt file loads as `Invalid`.

## Group E — Application: port, scheduler and limiter (DESIGN T-A05)

- [x] T-009: `RemotePackageSource` port with `InteractivePolicy`, and `SourceCallScheduler` (spacing, superseding, no spacing for a local source)
  - REQs: REQ-F-003, REQ-F-008, REQ-F-027
  - Check: `SourceSchedulerTest.TheSecondStartIsAtLeastOneSecondAfterTheFirst`, `SourceSchedulerTest.ABAndCLeaveOnlyCAndSupersedeTheOthers` and `SourceSchedulerTest.ALocalSourceIsNeverSpaced` pass in `test_holonight_packages_checks`, and `grep -rn QNetwork src/application` returns no match.

- [x] T-010: `RequestLimiter` (rolling 24 h budget of 1000, 15-minute default back-off, `Retry-After` clamp)
  - REQs: REQ-NF-002, REQ-F-051
  - Check: `RequestLimiterTest.TheThousandAndFirstRequestIsRefusedWithARetryTime` and `RequestLimiterTest.BackoffAndRetryAfterClamp` pass in `test_holonight_packages_checks`.

## Group F — AUR client (DESIGN T-A06)

- [x] T-011: `parseAurResponse` for `search` and `multiinfo` (strict types, `error` surfaced, dropped-record count)
  - REQs: REQ-F-048, REQ-F-049, REQ-F-050
  - Check: `AurParserTest.RejectsEveryMalformedShapeAndKeepsTheStatus`, `AurParserTest.ErrorResponseSurfacesTheAurMessage` and `AurParserTest.DropsRecordsWithoutVersionAndCountsThem` pass in `test_holonight_packages_aur`.

- [x] T-012: Parser performance gate and the generated 4 MiB lookup fixture
  - REQs: REQ-NF-005
  - Check: `ctest` passes `AurParserPerfTest.Parse4MiBMedianUnder200ms` (median of five parses at or below 200 ms).

- [x] T-013: `AurClient` request URL, `https` and `aur.archlinux.org` redirect rule, the test-only override (`resolveUrlOverride` reuse), `file://` fixtures and the `received_at_ms` field of `LoopbackFeedServer`
  - REQs: REQ-F-044, REQ-F-045, REQ-C-007
  - Check: `AurOverrideTest.TheProductionUrlIsRejectedWithoutARequest`, `AurOverrideTest.ALoopbackUrlReadsTheFixtureServer`, `AurOverrideTest.AFileUrlReadsTheFixtureFiles`, `AurClientTest.TheProductionRequestIsHttpsToTheAurHost` and `AurClientTest.ARedirectToAForeignHostIsRejectedWithoutASecondRequest` pass in `test_holonight_packages_aur`.

- [x] T-014: Client timeouts (10 s info, 5 s search), body caps (4 MiB and 2 MiB) and the 429 and 503 back-off with `Retry-After` and the 15-minute default
  - REQs: REQ-F-046, REQ-F-047, REQ-F-051
  - Check: `AurClientTest.AStalledServerAbortsAtTheInjectedTimeoutAndKeepsTheStatus`, `AurClientTest.ProductionTimeoutsAre10And5Seconds`, `AurClientTest.InfoBodyOf4MiBIsAcceptedAndPlusOneRejectedWithLengthAndChunked`, `AurClientTest.SearchBodyPlusOneByteIsRejectedNamingTheLimit`, `AurClientTest.A429WithRetryAfter120BacksOffAndSendsNothingMore` and `AurClientTest.A503WithoutRetryAfterBacksOffFor15Minutes` pass in `test_holonight_packages_aur`.

## Group G — Lookup runner and AUR source (DESIGN T-A07)

- [x] T-015: `AurLookupRunner` batching (150 names, under 8 KiB), development names sent in lookups, the real version comparison, and budget counting of lookup requests
  - REQs: REQ-F-015, REQ-F-018, REQ-F-023, REQ-NF-002
  - Check: `AurLookupTest.FourHundredNamesMakeBatchesOf150150And100UnderEightKiB`, `AurLookupTest.OneHundredFiftyNamesMakeOneRequest`, `AurLookupTest.DevelopmentNamesAreSentAndKeepTheirMetadata`, `AurLookupTest.ClassificationUsesTheRealComparison` and `AurLookupTest.FourThousandNamesMake27Requests` pass in `test_holonight_packages_aur`.

- [x] T-016: Lookup merge into `aur-status.json`: stale marking, first-failure unknown, the one-file footprint, removed and vanished packages
  - REQs: REQ-F-019, REQ-F-020, REQ-F-021
  - Check: `AurLookupTest.A503AfterASuccessKeepsTheUpdateMarksItStaleAndNames503`, `AurLookupTest.AFirstFailureIsUnknownAndHasNoCount`, `AurLookupTest.OneLookupCreatesOnlyAurStatusJsonNextToTheSnapshot`, `AurLookupTest.AnUninstalledPackageIsDroppedOnASuccessfulLookup` and `AurLookupTest.APackageDroppedByTheAurBecomesNotFound` pass in `test_holonight_packages_aur`.

- [x] T-017: `AurSource : RemotePackageSource` descriptor (trust, `remote` true, `canInstall` false, trust notice, updates note, install note), the link templates, and the `AurEngine` on its worker thread
  - REQs: REQ-F-003, REQ-F-004, REQ-F-008, REQ-F-038, REQ-F-039, REQ-F-040
  - Check: `AurSourceTest.DescriptorCarriesTheNoticesAndNoInstall` passes in `test_holonight_packages_aur`, and `grep -rn "public RemotePackageSource" src apps` lists only the `aur_source` header.

- [x] T-018: `AurSource` search and details mapping to common fields and display extras, with no cache written
  - REQs: REQ-F-005, REQ-F-006, REQ-F-007, REQ-F-028
  - Check: `AurSourceTest.ASearchWritesNoFile` and `AurSourceTest.DetailsCarryCommonFieldsAndExtras` pass in `test_holonight_packages_aur`, and `grep -rln '"Maintainer"' src apps` lists only `aur_source.cpp` (the extras builder) and `aur_rpc_parser.cpp` (the JSON key of OQ-A1).

## Group H — Sources wire protocol (DESIGN T-A08)

- [x] T-019: `holonight_packages_sources_protocol` (wire structs, `qDBusRegisterMetaType`, `toWire`/`fromWire`, error-name mapping) and the two D-Bus XML files (`org.holonight.Packages1.Sources.xml` new, the extended `StatusChanged` comment of `org.holonight.Packages1.Updates.xml`; its `ExternalUpdates` property line lands with T-026, because `PackagedDbusTest.IntrospectionMatchesCheckedInContract` compares the file with the live adaptor)
  - REQs: REQ-C-004, REQ-F-004, REQ-F-005, REQ-F-011
  - Check: `SourcesProtocolTest.RoundTripsDescriptorsAndRecords` and `SourcesProtocolTest.WrongFieldCountDecodesToBadResponse` pass in `test_holonight_packages`, `xmllint --noout` passes on both XML files, and `grep -c "<method name=" apps/packaged/dbus/org.holonight.Packages1.Sources.xml` prints 3.

## Group I — Service in holonight-packaged (DESIGN T-A09)

- [x] T-020: `packaged_config::aurEnabled()` (default true, `[aur] enabled`) and `SourceSettings` re-reading on each watcher event
  - REQs: REQ-F-029
  - Check: `PackagedConfigTest.AurEnabledDefaultsToTrueAndReadsFalse` passes in `test_holonight_packages`.

- [x] T-021: `SourceRegistry`, `SourcesService` (`ListSources`, `Search`, `Details` errors, the local `repositories` entry, `SourcesChanged` once on a toggle)
  - REQs: REQ-F-003, REQ-F-004, REQ-F-005, REQ-F-006, REQ-F-008, REQ-F-009, REQ-F-030
  - Check: `PackagedSourcesDbusTest.ListSourcesReturnsRepositoriesAndAurWithTrustAndNoInstall`, `PackagedSourcesDbusTest.ListSourcesWithTheFakeSourceReturnsThreeInOrder`, `PackagedSourcesDbusTest.UnknownSourceErrorNamesTheIdentifier`, `PackagedSourcesDbusTest.DetailsForASourceWithoutDetailsErrorsAndMakesNoRequest`, `PackagedSourcesDbusTest.RemoteIsFalseForRepositoriesAndTrueForAur` and `SourceSettingsTest.TogglingEnabledEmitsExactlyOneSourcesChanged` pass in `test_holonight_packages`.

- [x] T-022: `SourcesAdaptor` with delayed replies, the `ProtocolVersion` property, the `SourcesChanged` payload and the introspection check
  - REQs: REQ-F-002, REQ-F-009, REQ-C-004
  - Check: `SourcesServiceTest.SearchReturnsWithoutAReplyAndRepliesFromTheCompletion`, `PackagedSourcesDbusTest.UpdatesPropertyIsReadWithinASecondDuringAStalledSearch`, `PackagedSourcesDbusTest.SourcesChangedPayloadEqualsTheNextListSources` and `PackagedSourcesDbusTest.IntrospectionMatchesTheCheckedInContractMembersAndTypes` pass.

- [x] T-023: `AurService` on its worker thread: one lookup per `checkStarted` (periodic and `CheckNow`), and isolation of the repository result
  - REQs: REQ-F-001, REQ-F-022, REQ-F-024
  - Check: `PackagedAurTest.OnePeriodicCheckAndOneCheckNowEachMakeOneInfoRequestWithTheForeignNames`, `PackagedAurTest.AStalledAurDoesNotDelayTheCheckResultBeyond500ms` and `PackagedAurTest.A500FromTheAurLeavesCountAndStatusEqualToDisabled` pass in `test_holonight_packages`.

- [x] T-024: Disabled behaviour (no request on check, `CheckNow`, search or details; the status file untouched) and the one-file footprint of the full feature
  - REQs: REQ-F-029, REQ-F-030, REQ-F-031, REQ-C-006
  - Check: `PackagedAurTest.DisabledMakesNoRequestOnCheckCheckNowSearchOrDetails`, `PackagedAurTest.ADisabledCheckLeavesTheStatusFileByteIdentical`, `PackagedAurTest.AnEmptyConfigurationMakesOneLookup` and `PackagedAurTest.TheFullFeatureAddsExactlyAurStatusJsonToTheStateDirectory` pass in `test_holonight_packages`.

- [x] T-025: Interactive `Search` through `SourceCallScheduler`: at least two characters, one-second spacing, superseded calls, no search cache, and the rate-limited reply
  - REQs: REQ-F-025, REQ-F-027, REQ-F-028, REQ-F-051
  - Check: `PackagedSourcesDbusTest.SpacingAndSupersedingOverTheBus`, `PackagedSourcesDbusTest.TheSameSearchTwiceMakesTwoRequests` and `SourcesServiceTest.ShortQueryMakesNoRequest` pass in `test_holonight_packages`.

- [x] T-026: `ExternalUpdates` property (in `org.holonight.Packages1.Updates.xml` and the adaptor) with its change signals (`UpdateStatusService::setExternalUpdates`, `UpdatesAdaptor`), `Count` untouched, and the advisor receiving no external input
  - REQs: REQ-F-010, REQ-F-011, REQ-F-013
  - Check: `PackagedExternalUpdatesTest.CountIgnoresAnAurUpdate`, `PackagedExternalUpdatesTest.OneAurUpdateReadsAsAurOneAndEmitsStatusChangedOnce`, `PackagedExternalUpdatesTest.NoAurUpdateReadsAnEmptyMap` and `AdvisorServiceTest.ReportsAreEqualWithAndWithoutExternalUpdates` pass in `test_holonight_packages`, and `git diff --stat -- src/advisor` is empty.

- [x] T-027: Wiring of `main.cpp`, CMake links and the install line of `holonight-packaged`, with `apps/helper`, `src/transaction` and `src/helper_protocol` unchanged
  - REQs: REQ-C-001, REQ-C-003, REQ-C-006
  - Check: `task build` succeeds, `git diff -- apps/helper src/transaction src/helper_protocol` is empty, and `git diff -- apps/packaged/CMakeLists.txt` adds no `find_package` line.

## Group J — GUI data layer (DESIGN T-A10)

- [x] T-028: `SourcesClient` port and `DBusSourcesClient` (owner tracking, one `ListSources` with auto-start when Explore opens, degradation to repositories only)
  - REQs: REQ-F-001, REQ-F-053, REQ-C-005
  - Check: `DBusSourcesClientTest.OpeningExploreActivatesOnceAndOtherCallsDoNot` and `DBusSourcesClientTest.AnAbsentInterfaceDegradesSilentlyToRepositories` pass in `test_holonight_packages`.

- [x] T-029: `SourceListModel` (synthesised `repositories` entry) and `ExploreSourcesController` (query rules, per-source result set kept while Explore is open, the five states)
  - REQs: REQ-F-025, REQ-F-028, REQ-F-034, REQ-F-041, REQ-F-042
  - Check: `ExploreSourcesTest.OneCharacterIsTooShortWithNoSearchCall`, `ExploreSourcesTest.SwitchingBackShowsTheLastResultsWithoutACall`, `ExploreSourcesTest.PopulatingFromTheListSourcesFixtureMakesNoRequest` and the cases of `source_list_model_test.cpp` pass in `test_holonight_packages`.

- [x] T-030: `RemoteResultsModel` (common columns, popularity order, 250-row cap text, markers from common fields and `foreignNames()`) and its build-time gate
  - REQs: REQ-F-007, REQ-F-035, REQ-F-036, REQ-F-043, REQ-NF-001
  - Check: `RemoteResultsTest.FourHundredRecordsGive250RowsInPopularityOrderAndTheCapText`, `RemoteResultsTest.FortyRecordsGiveFortyRowsAndNoCapText`, `RemoteResultsTest.ExtrasSayingOutdatedSetNoMarker` and `ctest` case `RemoteResultsPerfTest.Build250RowsMedianUnder50ms` pass.

- [x] T-031: `AurStatusReader` (const store), `ForeignStatusPresenter` (status texts, stale marker, links with `https` check) and the `OriginLabelRole`/`ForeignStatusRole` roles of `InstalledPackagesModel`
  - REQs: REQ-F-032, REQ-F-033, REQ-F-038
  - Check: `ForeignStatusTest.TheLabelIsAurForFourClassificationsAndForeignOtherwise`, `ForeignStatusTest.OpeningDetailsMakesNoRequest` and `InstalledPackagesModelTest.SourceLabelRoleIsUnchanged` pass in `test_holonight_packages`.

- [x] T-032: `ExternalUpdatesModel` and `UpdateStatusClient` reading `ExternalUpdates` with an empty-map default, no apply action, no offer for `InstalledNewer`
  - REQs: REQ-F-010, REQ-F-012, REQ-F-017, REQ-C-005
  - Check: `ExternalUpdatesModelTest.TheUpgradeRequestCarriesNoExternalNames`, `ExternalUpdatesModelTest.InstalledNewerOffersNoItem` and `ExternalUpdatesModelTest.AnOlderServiceHasNoExternalValueAndNoGroup` pass in `test_holonight_packages`.

- [x] T-033: `LinkOpener` (opens only `https` URLs, no network manager) and the `PackagesApplication` wiring of the new GUI sources
  - REQs: REQ-F-001, REQ-F-038
  - Check: `LinkOpenerTest.OpensOnlyHttpsAndMakesNoRequest` and `ExploreSourcesTest.TheTwoLinksReachTheOpenerWithTheAurUrls` pass in `test_holonight_packages`.

## Group K — QML and runtime acceptance (DESIGN T-A11)

- [x] T-034: `ExploreSourceSelector.qml` (segments from the source list, default `repositories`, disabled segment with the reason as tooltip, "AUR is disabled" text)
  - REQs: REQ-F-031, REQ-F-034
  - Check: `RuntimeExploreSources.SelectorShowsThreeSegmentsInOrderAndDefaultsToRepositories`, `RuntimeExploreSources.AnUnavailableSegmentIsDisabledWithItsReasonAsTooltip` and `RuntimeExploreSources.ADisabledSourceShowsItsReason` pass in both `runtime_controls_Holonight` and `runtime_controls_Fusion`.

- [x] T-035: Explore query debounce (about 400 ms) and the two-character rule in `ExploreView.qml`
  - REQs: REQ-F-025, REQ-F-026
  - Check: `ExploreSourcesViewTest.FiveChangesWithin300msMakeOneSearchWithTheFinalQuery`, `ExploreSourcesViewTest.OneChangeMakesOneSearchAfter500ms` and `RuntimeExploreSources.QueryTooShortState` pass in both styles.

- [x] T-036: `ExploreRemoteTable.qml` and `ExploreRemoteRow.qml` (trust badges, markers, generic icon, cap text, plain text only)
  - REQs: REQ-F-035, REQ-F-043, REQ-F-052
  - Check: `RuntimeExploreSources.MarkersAndTrustBadgesComeFromCommonFields`, `RuntimeExploreSources.TheInstalledMarkerIsOnTheMatchingRowOnly` and `RuntimeExploreSources.MarkupInADescriptionIsShownLiterally` pass in both styles.

- [x] T-037: `ExploreRemoteDetails.qml` (facts list, one button per link, install note in place of an install action)
  - REQs: REQ-F-037, REQ-F-038, REQ-F-040
  - Check: `RuntimeExploreSources.DetailsShowEveryFactOfTheAurFixture`, `RuntimeExploreSources.BothLinkButtonsAreShown` and `RuntimeExploreSources.NoInstallActionAndTheInstallNoteIsShown` pass in both styles.

- [x] T-038: `ExploreRemoteStates.qml` (loading, error with retry, rate-limited with time, too short, no matches) and the persistent trust notice, plus the failed-activation case
  - REQs: REQ-F-039, REQ-F-041, REQ-F-053
  - Check: `RuntimeExploreSources.TheTrustNoticeComesFromTheDescriptorAndStaysWhileScrolling`, `RuntimeExploreSources.EachStateShowsOnlyItsOwnText`, `RuntimeExploreSources.RetryMakesOneNewSearchCall` and `RuntimeExploreSources.AFailedActivationShowsRepositoriesOnly` pass in both styles.

- [x] T-039: `ExternalUpdateGroups.qml` (count, descriptor note, no button) and `ForeignStatusSection.qml` with `PackageOriginBadge`, `PackageTableRow` and detail optional properties
  - REQs: REQ-F-012, REQ-F-031, REQ-F-032, REQ-F-033
  - Check: `RuntimeUpdatesExternal.GroupShowsTheCountAndTheDescriptorNote`, `RuntimeUpdatesExternal.GroupHasNoButton`, `RuntimeInstalledAur.ForeignDetailsShowEveryStatusTextMaintainerLinksAndStale` and `RuntimeInstalledAur.DisabledShowsAurIsDisabled` pass in both styles.

- [x] T-040: Generic-source and regression acceptance: a fake source with its own notice, note and links; the one-segment older-service case; repositories mode unchanged; no pointer or focus input in `tests/runtime`
  - REQs: REQ-F-007, REQ-F-042, REQ-C-005, REQ-C-009
  - Check: `RuntimeExploreSources.AFakeSourceCarriesItsOwnNoticeNoteAndLinks`, `RuntimeExploreSources.AnOlderServiceShowsOneSegmentAndNoError` and `RuntimeExploreSources.RepositoriesModeShowsNoNoticeAndNoAurText` pass in both styles, the existing `ExploreStartup` and `explore_view_test` cases pass with no diff, and `grep -rn "QTest::mouseClick\|QTest::keyClick\|forceActiveFocus" tests/runtime` returns no match in the new files.

## Group L — Policy and user documentation (DESIGN T-A12)

- [x] T-041: Layering rules S-001 to S-009 and their fixtures in `tests/policy/test_layering_policy.py`, and the ctest `aur_not_in_gui`
  - REQs: REQ-F-001, REQ-F-003, REQ-F-007, REQ-F-032, REQ-F-040, REQ-F-052, REQ-C-002, REQ-C-003, REQ-C-007, REQ-C-008
  - Check: the fixtures in `tests/policy/test_layering_policy.py` pass, `task layering-check` passes, and `ctest -R aur_not_in_gui` passes.

- [x] T-042: User documentation in the README (AUR section with the default disclosure, `[aur] enabled = false` in its `[aur]` section, not reviewed, no install, stale data after a failed lookup) and the ctest `aur_documentation_statements`
  - REQs: REQ-C-012, REQ-F-029
  - Check: `ctest -R aur_documentation_statements` passes (the five statements and the snippet in `tests/policy/test_aur_docs.py`), and `grep -n "enabled = false" README.md` returns a match inside the `[aur]` section.

- [x] T-043: Traceability check and the `AGENTS.md` structure sentence for the new targets
  - REQs: REQ-C-013
  - Check: every suite named in DESIGN section 11.4 is found by `grep -rl "<Suite>" tests/` for each suite name, and `grep -n "holonight_packages_aur" AGENTS.md` returns a match.

## Group M — Offline re-evaluation (DESIGN T-A13)

- [x] T-044: `onLocalPackagesChanged` wiring of `reclassify()` in `AurService`, with no request to the AUR and the `ExternalUpdates` update
  - REQs: REQ-F-011, REQ-F-054
  - Check: `AurReevaluateTest.ALocalUpgradeClearsTheUpdateWithoutARequest` passes in `test_holonight_packages_aur` (zero loopback requests, `ExternalUpdates` an empty map).

- [x] T-045: Writes only on a changed entry, and no action while AUR is disabled
  - REQs: REQ-F-031, REQ-F-054
  - Check: `AurReevaluateTest.AnUnchangedSetWritesNothing` (byte-identical file, unchanged modification time) and `AurReevaluateTest.DisabledDoesNothing` pass in `test_holonight_packages_aur`.

## Group N — Release (DESIGN section 16)

- [x] T-046: Pinned formatter, clang-tidy, QML lint and layering gates over the whole change
  - REQs: REQ-C-008, REQ-C-009
  - Check: `task format-check`, `task tidy`, `task qml-lint` and `task layering-check` each exit 0 with no diagnostics.

- [x] T-047: Container acceptance and integration acceptance on the change commit, offline
  - REQs: REQ-C-010, REQ-C-007
  - Check: `task check` and `task check:integration` exit 0 without network access, and their logs are in the ignored build directory.

- [x] T-048: Manual release gate on a real host against the live `aur.archlinux.org`, recorded in `apps/packages/README.md` (not `apps/helper/README.md`, which REQ-C-003 keeps unchanged) with the date, commit and differences
  - REQs: REQ-C-011, REQ-F-015
  - Check: the record shows that the detected AUR updates equal the `yay -Qua` (or `paru -Qua`) output apart from development packages and listed split-package cases, and one live search with its query and result count (DESIGN 11.5 steps 1 to 6).
