# SDD Tasks — install-provider-choice

TASKS.md checkboxes are the source of truth for progress.
Sources: `SPEC.md` (REQ IDs), `DESIGN.md` (sections 3, 5, 6, 7, 8, 9, 10, 11 and 17). Tasks follow the implementation groups A to F of DESIGN 17, plus the umbrella-only live gate in Group G.
Pause for review at each group boundary (Groups A to G).

## Group A — Domain and transaction core

Providers come before consumers: the domain types, the transaction core and its fixtures land before any helper, GUI or QML task refers to them (DESIGN 17, A). Gate: `test_holonight_transaction` and the domain tests.

- [x] T-001: Providers option type and the request-side validation rules (a) to (d)
  - REQs: REQ-F-001, REQ-F-006
  - Check: In `tests/domain/transaction_request_test.cpp`, new cases `TransactionRequestTest.ProvidersIsRefusedForRemove`, `...ProvidersMustBeAMap`, `...ProvidersOver32EntriesIsRefused` (33 entries) and `...ProvidersEmptyOrInvalidNameIsRefused` return `InvalidArgument`, while `...ProvidersWithInstallReasonIsAccepted` (install, `install_reason` = dependency) and 32 valid entries are accepted; `PlanOption::map` is set only for an `a{ss}` value.

- [x] T-002: Two-provider and nested fixture worlds, and the local database checksum
  - REQs: REQ-NF-004
  - Check: `tests/transaction/provider_fixtures.h` builds the two-provider world (`okular` needs `qt6-multimedia-backend`, provided by ffmpeg then gstreamer) and the nested world (`tool` needs `editor`, provided by `nano` and `vi`; `nano` needs `pager`, provided by `less` and `most`), and `FixtureRoot::localDbDigest()` in `tests/support/fixture_root.cpp` is equal before and after a no-op prepare and differs after an install, in `test_holonight_transaction` case `ProviderFixtureTest.LocalDbDigestIsStableAndChangesOnInstall`, which runs only on a temporary fixture root with `file://` repositories.

- [x] T-003: Question policy answers, index selection and de-duplication
  - REQs: REQ-F-002, REQ-F-003, REQ-F-005
  - Check: `tests/transaction/question_policy_test.cpp` cases `QuestionPolicyTest.AnsweredSubjectUsesTheIndexOfTheValue` (gstreamer gives index 1), `...UnansweredSubjectRecordsOneProviderDecisionInLibalpmOrder` (decision subject `qt6-multimedia-backend`, candidates ffmpeg then gstreamer), `...IdenticalDecisionIsRecordedOnce` and `...SecondSubjectIsANewDecision` pass in `test_holonight_transaction`.

- [x] T-004: Resolver wiring of the answers for one round and for nested rounds
  - REQs: REQ-F-002, REQ-F-003, REQ-F-005
  - Check: `tests/transaction/plan_resolver_test.cpp` cases `PlanResolverTest.TwoProvidersWithoutAnswerNeedsADecision` (one `Provider` choice, no plan id, `localDbDigest()` unchanged), `...AnsweredGstreamerInstallsOnlyGstreamer` and `...FirstCandidateIsFfmpeg` pass, and `...NestedWorldNeedsThreeRounds` returns `NeedsDecision` for the first subject, then for the second with one answer, then a plan with both answers.

- [x] T-005: Rules (e) and (f) in `Resolution::prepare` and the stage-two refusal order
  - REQs: REQ-F-006
  - Check: `plan_resolver_test.cpp` cases `...AnswerNotAmongCandidatesIsInvalidArgument` (a real package that does not provide the subject, and a name in no repository), `...AnswerForAQuestionThatWasNotAskedIsInvalidArgument` (rule (f)) each return `InvalidArgument` with no plan id and an unchanged `localDbDigest()`, and `transaction_error_test` `stageTwoRefusalOrder()` lists `InvalidArgument` at the head of `kStageTwo`.

- [x] T-006: Execute re-resolves with the stored answers
  - REQs: REQ-F-004
  - Check: `tests/transaction/execution_test.cpp` case `ExecutionTest.SecondCandidatePreparedIsInstalledByExecute` installs gstreamer and matches the preview, and `CandidateChangeTest.ChangedCandidateSetReturnsPlanChanged` (addition, removal of either provider, vanished question) returns `PlanChanged` with `localDbDigest()` unchanged. `SamePlanTest.InstallProviderMembershipMattersButCandidateOrderAndTotalsDoNot` covers reordering and volatile totals.

- [x] T-007: A provider dependency is an ordinary dependency row, and the resolver is deterministic
  - REQs: REQ-F-007, REQ-NF-001
  - Check: `plan_resolver_test.cpp` case `PlanResolverTest.ProviderRowIsAnOrdinaryDependencyRow` finds gstreamer with `ChangeKind::Dependency` and the usual fields, `wire_types_test.cpp` lists it under `dependencies`, and `PlanResolverTest.SameRequestGivesEqualPreviewAndCandidateOrder` compares two runs for equality.

- [x] T-008: Download total and installed-size change for install and remove plans
  - REQs: REQ-F-008, REQ-F-009
  - Check: `plan_resolver_test.cpp` cases `PlanResolverTest.InstallTotalsSumTheTargetAndTheDependency` (target 1000 bytes, dependency 500 bytes gives `installed_size_change` 1500), `...RemovalTotalIsNegative` (300 bytes gives -300), `...RemainingDownloadsAreSummed` (100 and 250 give `download_bytes` 350) and `...CachedPackagesDownloadNothing` (0) pass, and `ResolvedPlan::totals` is set for install and remove.

- [x] T-009: Totals for local plans
  - REQs: REQ-F-010, REQ-F-008
  - Check: `tests/transaction/local_install_test.cpp` case `LocalInstallTest.UpgradeTotalIsNewMinusOld` (installed 400 bytes replaced by a built file of 700 bytes gives 300) and `LocalInstallTest.OneBuiltPackageGivesItsInstalledSize` (2048 bytes gives `size_change_bytes` 2048 and `download_bytes` 0) pass in `test_holonight_transaction`.

- [x] T-010: Group A gate: transaction library is still Qt-free
  - REQs: REQ-NF-005
  - Check: `task test` runs `test_holonight_transaction` and the domain tests with exit 0, and the link list of `holonight_packages_transaction` in the build (`ninja -t commands` or the link file of the target) contains no Qt or polkit library.

## Group B — Helper: plan totals, providers option and protocol version 6

The helper is the only privileged side and is publishable before any GUI task references `providers` or `GetPlanTotals` (DESIGN 17, B). The preview types and `tests/helper_client/protocol_v1_signatures.txt` do not change (REQ-F-009).

- [x] T-011: `PlanService::planTotals` answers the owner only, without touching expiry or Busy
  - REQs: REQ-F-027, REQ-F-008
  - Check: `tests/application/plan_service_test.cpp` cases `PlanServiceTest.UnknownForeignAndExpiredPlansAnswerLikeExecute` (`PlanNotFound` for unknown, `PlanNotFound` for foreign and equal to the unknown reply, `PlanExpired` for expired), `...ExpiredTotalsLeaveCleanupToExecute`, `PlanStoreTest.LookupReportsExpiryWithoutDiscarding`, `...RepeatedTotalsDoNotExtendExpiry` (calls until one second before expiry, then `Execute` still expires at the original time), `...TotalsDoNotChangePlanCountOrBusy` and `...TotalsAnswerWhileAnotherPlanExecutes` pass in `test_holonight_package_helper`.

- [x] T-012: The `providers` option over the bus, the remove refusal and the long-name round trip
  - REQs: REQ-F-001, REQ-F-006, REQ-F-012
  - Check: `tests/helper/helper_dbus_test.cpp` cases `HelperDbusTest.InstallWithProvidersAndInstallReasonReturnsAPlan` (not `InvalidArgument`), `HelperDbusTest.RemoveWithProvidersIsInvalidArgument` (with `localDbDigest()` unchanged), and `HelperDbusTest.ProvidersMapWith255CharacterNamesArrivesIntact` pass in `test_holonight_package_helper`.

- [x] T-013: `GetPlanTotals` in the interface XML, the adaptor and the helper service, and protocol version 6
  - REQs: REQ-F-008, REQ-F-009, REQ-F-011, REQ-F-012
  - Check: `tests/helper/helper_dbus_test.cpp` cases `HelperDbusTest.ProtocolVersionIsSix`, `HelperDbusTest.GetPlanTotalsReplyKeepsANegativeChangeAndADownloadAbove4GiB` (values round-trip exactly) and `HelperDbusTest.TheXmlEqualsTheRecord` pass, and `git diff -- apps/helper/dbus/org.holonight.PackageHelper1.xml` shows only a new method, the version 6 comment and the `providers` comment, with the `PreparePlan` and `PrepareLocalPlan` out types unchanged.

- [x] T-014: Artifact check method set and the unchanged signatures file
  - REQs: REQ-F-009, REQ-F-011, REQ-NF-003
  - Check: `python3 scripts/check-helper-artifacts.py` and `python3 -m unittest tests/policy/test_helper_artifacts.py` exit 0 with `GetPlanTotals` in the expected method set and a single `s` input, `git diff -- tests/helper_client/protocol_v1_signatures.txt` is empty, and `git diff -- '*.policy'` (the polkit policy file) is empty.

- [x] T-015: Helper README section for version 6
  - REQs: REQ-NF-008
  - Check: `apps/helper/README.md` has a version 6 section that names the option `providers` (`a{ss}`, install only), rules (a) to (f), the answers stored with the plan and `PlanChanged`, and the method `GetPlanTotals` with its owner-only rule and the `PlanNotFound` and `PlanExpired` codes, and the wording matches the XML comment of T-013 (`grep -c "providers" apps/helper/README.md` and `grep -c "GetPlanTotals" apps/helper/README.md` are both at least 2).

- [x] T-016: Group B gate: helper publishable and tests use fixture roots only
  - REQs: REQ-NF-004, REQ-NF-002, REQ-NF-003
  - Check: `task test` runs `test_holonight_package_helper` with exit 0, `task format-check`, `task tidy` and `task layering-check` exit 0, and `grep -rnE "QNetwork|aur.archlinux.org" apps/helper src/transaction src/helper_protocol` and `grep -rnE "QTest::mouse|QTest::keyClick|setFocus" tests/helper tests/transaction` find no match.

## Group C — GUI client: wire, D-Bus service and fake helper

The GUI client sends `providers` only for a single install and reads the version before it sends it (DESIGN 17, C). Nothing here changes a package; every change still goes through `Execute` (REQ-NF-002).

- [x] T-017: Decoding the `GetPlanTotals` reply and the version-skew classification
  - REQs: REQ-F-012, REQ-F-026
  - Check: `tests/apps/helper_wire_test.cpp` cases `HelperWireTest.TotalsReplyRoundTripsANegativeChangeAndLargeDownload`, `...UnknownMethodErrorIsRejected` (a v5 helper) and `...StatusCodeIsRefusedAndMalformedReplyIsNoReply` pass in `test_holonight_packages_app` (`decodeTotalsReply`).

- [x] T-018: D-Bus service: `providers` marshalled as `a{ss}` and the `GetPlanTotals` call to the plan owner
  - REQs: REQ-F-001, REQ-F-011, REQ-F-026
  - Check: `tests/helper_client/dbus_transaction_service_test.cpp` case `DBusTransactionServiceTest.ProvidersArriveAsAnAOfSS` asserts the signature on the wire only for an install with a non-empty map, `...TotalsComeFromTheHelperForThePlanId` decodes the scripted reply for the sent plan id, `...TotalsOfAMissingHelperAreHelperUnavailable` shows the call does not activate a helper (the message sets `setAutoStartService(false)`; Qt does not expose that flag on the received side), and `...AVersionFiveHelperAnswersTotalsWithAnError` reads 5 from `tests/helper_client/fake_helper_object.h`, whose `GetPlanTotals` handler may be absent so that the call answers an unknown-method error.

- [x] T-019: Transaction service port: `planTotals` with a default and the fake service
  - REQs: REQ-F-023, REQ-F-026
  - Check: `tests/domain/transaction_service_test.cpp` case `TransactionServicePort.DefaultPlanTotalsIsHelperUnavailable` passes, and the existing fakes still compile without overriding `planTotals`; `FakeTransactionService` records every `PreparePlan` request including `providers`, and holds `planTotals` until it is released by the test.

## Group D — Flow, controller, messages and explore lookup

The flow owns the state machine, the round counter and the totals request; the controller and the messages only present it (DESIGN 17, D). Other flows keep their refusal (REQ-C-001).

- [x] T-020: `ChoosingProvider` entry: only for a single install, only with a version 6 helper, with the round limit before the probe
  - REQs: REQ-F-013, REQ-F-026, REQ-C-001
  - Check: `tests/application/transaction_flow_provider_test.cpp` cases `...AllProviderChoicesWithVersionSixEnterChoosingProvider` (state `ChoosingProvider`), `...MixedChoiceIsRefused` (conflict plus provider, refused, no page), `...VersionFiveIsRefused` (probe answers 5, state `Refused`), and `...BuildBatchAndUpgradeFlowsNeverEnterChoosingProvider`; `TransactionControllerPreview.StateEnumMirrorsTwelveStatesAndSixPages` replaces the 11-state and 5-page assertion.

- [x] T-021: Continue, round accumulation, the eight-round limit, and Cancel
  - REQs: REQ-F-016, REQ-F-017, REQ-F-018, REQ-F-019, REQ-F-020
  - Check: `transaction_flow_provider_test.cpp` cases `...NestedRequestsCarryZeroOneAndTwoEntries` (same target and action `install` in each), `...AlternativeSkipsTheSpeculativePager`, `...BusyAndContinueShareTheLimitAndDismissResetsIt`, `...EighthPreviewCanBeConfirmedButExpiryCannotStartANinthPreparation`, `...ANinthRoundIsNeverSent` (exactly eight `PreparePlan` calls, then `Refused`, no `Execute`), `...CancelSendsNothing` (zero requests) and `...ExecuteOnlyAfterConfirmWithTheLastPlanId` pass.

- [x] T-022: One totals request after `Previewed`, generation-checked
  - REQs: REQ-F-023, REQ-F-026
  - Check: `transaction_flow_provider_test.cpp` cases `...TotalsAreRequestedOnceForInstallRemoveAndLocal` (one `planTotals` call each), `...TotalsAreNeverRequestedForAnUpgrade`, `...LateTotalsAfterConfirmOrNewRequestAreDropped` and `...TotalsErrorLeavesTotalsEmpty` pass, and the `Previewed` state and its Confirm are unchanged by the reply.

- [x] T-023: Refusal forms, clauses, generic text, data size formatting and the unchanged upgrade texts
  - REQs: REQ-F-021, REQ-F-022, REQ-F-023
  - Check: `tests/apps/transaction_messages_test.cpp` cases `TransactionMessages.ConflictFormIsExact` ("pipewire-jack conflicts with installed jack2. Use pacman for it. Nothing was changed."), `...ReplacementProviderAndMixedFormsAreExact`, `...EveryFormHasItsPlaceholders` and `...DataSizeTextIsTheSystemFormatting` (1048576 equals `QLocale::system().formattedDataSize`), and the existing upgrade cases of `transaction_controller_test.cpp` pass unchanged.

- [x] T-024: `ExploreModel::findPackage` and its wiring into the controller
  - REQs: REQ-F-015
  - Check: `tests/apps/explore_model_test.cpp` cases `ExploreModelTest.FindPackageReturnsTheIndexedPackage`, `...UnknownNameAndLoadingIndexReturnNothing` pass, and `PackagesApplication.cpp` calls `setCandidateLookup` after both `explore_model_` and `transaction_controller_` exist (`grep -n "setCandidateLookup" apps/packages/app/PackagesApplication.cpp` finds one line).

- [x] T-025: Choice groups in helper order, first candidate preselected, metadata without waiting, and `continueProviders`
  - REQs: REQ-F-014, REQ-F-015, REQ-F-016, REQ-F-019, REQ-F-020
  - Check: `tests/transactions/transaction_controller_test.cpp` cases `TransactionControllerTest.FirstGroupInHelperOrderWithFirstPreselected`, `...CandidateMetadataOnlyWhereTheCatalogListsIt` (lookup knows ffmpeg only; empty lookup gives names only), `...ContinueProvidersSendsTheAccumulatedMap` and `...CancelOnFirstPageRecordsNoRequest` pass.

- [x] T-026: Refusal text from `message()` for a conflict, a replacement, a mixed reply and a version 5 provider reply
  - REQs: REQ-F-021, REQ-F-013
  - Check: `transaction_controller_test.cpp` cases `TransactionControllerTest.ConflictRefusalNamesBothPackages`, `...ReplacementRefusalUsesTheReplacementForm`, `...MixedProviderAndConflictShowsTheMixedFormAndNoPage` and `...VersionFiveProviderShowsTheProviderFormNotAPage` assert the exact texts of DESIGN 8, and `...MixedChoiceIsRefused` in the flow test is consistent with them.

- [x] T-027: AUR build, batch and upgrade flows refuse a provider-only `NeedsDecision` and send no `providers`
  - REQs: REQ-C-001
  - Check: `tests/application/build_flow_test.cpp` and `tests/application/batch_flow_test.cpp` cases `...ProviderOnlyNeedsDecisionIsRefusedWithoutProviders` end plan (a) as `DependenciesFailed` with no request whose `providers` is non-empty; `TransactionControllerTest.PlanRequestsRefuseAProviderQuestionWithoutAPage` shows that the real `requestPlan` path (every plan of a build or batch: toolchain, plan (a), plan (b), cleanup) is refused with the provider text, no probe and no `providers`; `TransactionFlowProviderTest.BuildBatchAndUpgradeFlowsNeverEnterChoosingProvider` covers `requestPlan`, `requestUpgrade` and a remove.

- [x] T-028: Totals properties: the download and disk-usage lines, zero rules and the pending state
  - REQs: REQ-F-023, REQ-F-024, REQ-F-025
  - Check: `transaction_controller_test.cpp` cases `TransactionControllerTest.TotalsLinesShowDownloadAndSignedDiskUsage` (1048576 and 2048 give "Download: " and "Disk usage: +"; -2048 for a removal gives "Disk usage: \u2212"), `...ZeroDownloadForInstallSaysNothingToDownload`, `...ZeroChangeHasNoSign`, and `...PlanNotFoundBusErrorAndRejectedOmitBothLines` pass, and a reply after dismiss is ignored.

## Group E — QML and runtime acceptance

The QML follows `docs/design/theme-usage.md`: qualified `Controls` imports, theme tokens and no fixed hue (DESIGN 9, REQ-NF-006). No automation of pointer or focus input.

- [x] T-029: Choice page, the `Choice` case of the dialog and the Continue button
  - REQs: REQ-F-013, REQ-F-014, REQ-NF-006
  - Check: `qml/transactions/TransactionProviderChoicePage.qml` exists, `TransactionDialog.qml` has `case TransactionController.Choice`, `TransactionActionRow.qml` has `transactionContinueButton`, `task qml-lint` exits 0, and the cases `RuntimeTransactionDialogs.SequentialChoicePagesPreselectFirstCandidate` and `RuntimeTransactionDialogs.CancelChoiceDismissesWithoutAHelperCall` in `tests/runtime/test_transaction_dialogs.cpp` pass in both runtime styles.

- [x] T-030: Download and disk-usage lines on the confirmation page
  - REQs: REQ-F-023, REQ-F-024, REQ-F-025, REQ-NF-006
  - Check: `TransactionConfirmPage.qml` has `transactionDownload` and `transactionDiskUsage` labels, hidden when empty, and `RuntimeTransactionDialogs.ConfirmShowsBothTotalsLines` (test runtime, both styles) finds both objects with the texts of DESIGN 8 and no line while the reply is pending; `task qml-lint` exits 0.

- [x] T-031: Group E gate: existing runtime acceptance and QML tests in both styles
  - REQs: REQ-NF-006, REQ-NF-007, REQ-F-014, REQ-F-023
  - Check: `task test` runs the runtime acceptance (`MockPackageSource`) and the QML tests with exit 0 and no new failure in their output, and `task qml-lint` exits 0.

## Group F — Docs, amendments and gates

Documentation follows behaviour and is updated with the code it describes (DESIGN 11). The historical SDDs are not rewritten, only amended by a note (REQ-C-002).

- [x] T-032: User documentation of the app: choice page, refusal forms and totals lines
  - REQs: REQ-NF-008
  - Check: `apps/packages/README.md` "How a change runs" names the provider choice page, the four refusal forms, and the download and disk-usage lines (`grep -c "choice page\|Disk usage\|Download" apps/packages/README.md` is at least 3), and its wording matches the strings of T-023 and T-028.

- [x] T-033: Amendment notes in the two SPECs and the AGENTS.md sentence
  - REQs: REQ-C-002, REQ-C-001
  - Check: `docs/sdd/package-helper-transactions/SPEC.md` has a note citing this SPEC for REQ-F-002, REQ-F-016, REQ-F-024, REQ-F-043 and REQ-F-053; `docs/sdd/gui-package-transactions/SPEC.md` has a note for REQ-F-003, REQ-F-007, REQ-F-023, REQ-F-048 and REQ-C-002 (each cited ID exists in its file: `grep -c "REQ-F-053" docs/sdd/package-helper-transactions/SPEC.md` is at least 1), and `AGENTS.md` names the `providers` option of a single install in the "install and remove one package at a time" sentence.

- [x] T-034: Group F gate: format, tidy, QML lint and the test suites
  - REQs: REQ-NF-007, REQ-NF-002, REQ-NF-003, REQ-NF-005
  - Check: `task format-check`, `task tidy`, `task qml-lint` and `task test` exit 0 on the final tree, `git diff --stat -- apps/packages/app/*.cpp` shows no added libalpm include (`grep -rn "alpm" apps/packages` finds none in the added lines), and `git diff -- apps/helper/*.policy` is empty.

- [x] T-035: Group F gate: container acceptance and the installation integration check
  - REQs: REQ-NF-007
  - Check: `task check` and `task check:integration` exit 0 with fresh build and prefix directories separate from `build/dev` and `build/release`.

## Group G — Live gate (umbrella session only)

This group is verified from the umbrella session, not from this checkout (DESIGN 17, F; REQ-C-003). The repository records no result for it.

- [ ] T-036: Live gate (umbrella session only): install `okular` on an installer-deployed helper with real polkit
  - REQs: REQ-C-003
  - Check: The umbrella session records, from `./scripts/install.sh holonight-pkg-manager` followed by the real Explore install of `okular`, that the provider choice page appears, that choosing `qt6-multimedia-gstreamer` installs that package and not ffmpeg, and that the download and disk-usage lines match the installed result; if the installer refuses deployment, the blocker is reported and the task stays open.
