# SDD Tasks — aur-bulk-update (Phase 4c)

TASKS.md checkboxes are the source of truth for progress.
Sources: `SPEC.md` (REQ IDs), `DESIGN.md` (sections 3.2, 5, 10.4 and 14). Tasks follow the implementation groups of DESIGN 14.
Pause for review at each group boundary (Groups A to H).

## Group A — Helper provider

Group A is the only change to the privileged helper. It must build, pass its fixture-root tests and be publishable before any GUI task references it (DESIGN 14, A). No task in this group adds the word `aur` to helper, transaction or protocol code (H-006, S-008).

- [x] T-001: Names of the packages that cause a refused local preview
  - REQs: REQ-F-041, REQ-C-003
  - Files: `src/transaction/src/plan_resolver.cpp` (`InstallLocal` rule of DESIGN 5.2: `mapInstallUnsatisfied`, `ALPM_ERR_CONFLICTING_DEPS`, conflict question), `tests/transaction/local_install_test.cpp`
  - Check: In `test_holonight_transaction`, `LocalInstallTest.AConflictingFileIsRefusedAndNamed` and new `LocalInstallTest` cases show that an unmet dependency returns the request package that has it (never the dependency name), two conflicting request packages both appear in `names`, a conflict with an installed package returns only request candidates, the local database is unchanged after each refusal, and no name outside the request appears. The added lines contain no `aur` (H-006, S-008).

- [x] T-002: Protocol version 5, the rejection journal line and the helper identity
  - REQs: REQ-F-041, REQ-C-003, REQ-C-004
  - Files: `apps/helper/HelperIdentity.h` (`kProtocolVersion` becomes 5), `apps/helper/dbus/org.holonight.PackageHelper1.xml` (one comment line, no member), `src/transaction/src/plan_resolver.cpp` (journal line `local plan ... refused: <package> needs <dependency>`), `scripts/check-helper-artifacts.py`, `tests/policy/test_helper_artifacts.py`, `apps/helper/README.md` (version 5 note)
  - Check: `HelperArtifactsTest.TheVersionIs5AndTheXmlOnlyGainsAComment` passes in `test_holonight_package_helper`, `python3 scripts/check-helper-artifacts.py` and `python3 -m unittest tests/policy/test_helper_artifacts.py` exit 0, and a helper test that captures the journal finds the dependency name there and not in the reply. The added lines contain no `aur` (H-006, S-008).

- [x] T-003: Helper tests follow the names rule and the version 5 bus contract
  - REQs: REQ-F-041, REQ-C-004
  - Files: `tests/helper/helper_local_dbus_test.cpp`, `tests/helper/helper_dbus_test.cpp`, `tests/helper/local_plan_service_test.cpp`, and the 4b cases that assert a dependency name in a single-file local refusal (`tests/transaction/local_install_test.cpp`, `tests/helper/helper_bus_test` file that asserts the protocol version 4 moves to 5 in the same change)
  - Check: `HelperLocalDbusTest.TheRefusalNamesTheRequestPackage` passes in `test_holonight_package_helper` (a two-file request with a conflicting file is refused, the error names that file's package, and the local database is unchanged), `HelperDbusTest.TheXmlEqualsTheRecord` passes, and the updated 4b single-file assertions pass with the package name in place of the dependency name. The added lines contain no `aur` (H-006, S-008).

- [x] T-004: Several local files in one transaction, install reasons kept
  - REQs: REQ-F-038, REQ-F-039, REQ-C-002
  - Files: `tests/transaction/local_install_test.cpp`, `tests/helper/helper_local_dbus_test.cpp` (fixture tests only; production code already accepts N files, DESIGN F-1, and changes only if a test exposes a gap)
  - Check: `LocalInstallTest.ThreeStagedFilesInstallInOneTransaction` and `LocalInstallTest.InstallReasonsAreUnchanged` pass in `test_holonight_transaction` on a fixture root under a temporary directory, the local database holds all three new versions after one execute, and a split package with one installed output and one absent output stages only the installed file (the output selection is a service rule: verified in group D, T-026). The added lines contain no `aur` (H-006, S-008).

- [x] T-005: Group A gate: helper publishable
  - REQs: REQ-C-002, REQ-C-003, REQ-C-007
  - Files: no new production code; `git status -- apps/helper src/transaction src/helper_protocol` lists only files named in T-001 to T-004
  - Check: `task format-check`, `task tidy`, `task layering-check` and `python3 scripts/check-helper-artifacts.py` exit 0, `ctest` for the helper and transaction suites passes, `grep -rn "QNetwork\|aur.archlinux.org" apps/helper src/transaction src/helper_protocol` finds no match, and the added lines of those three trees contain no `aur` (H-006, S-008).

## Group B — Pure types and rules

Qt-free and libalpm-free logic in `holonight_packages_build`, and the batch domain types (DESIGN 14, B). Group B can run beside Group A.

- [x] T-006: Batch domain types and ports
  - REQs: REQ-NF-002, REQ-F-037
  - Files: `src/domain/include/holonight_packages_domain/batch_types.h`, `src/domain/src/batch_types.cpp`, `src/domain/include/holonight_packages_domain/batch_ports.h` (`BatchStore`, `CandidateSource`, `AurStatusPort`), `src/domain/include/holonight_packages_domain/build_types.h` (`BuildRecord::batch`, `BuildSummary::batch`)
  - Check: a case in `test_holonight_packages_checks` round-trips every `BatchState` and `MemberState` wire name of DESIGN 4.1, refuses an unknown name, and finds an empty `batch` in a default `BuildRecord` and `BuildSummary`. The added lines contain no `aur` in the domain code that is shared with the helper (none is expected).

- [x] T-007: Batch reason codes, display texts and limits
  - REQs: REQ-F-010, REQ-F-022, REQ-F-031, REQ-F-035, REQ-F-036, REQ-F-045
  - Files: `src/build/include/holonight_packages_build/build_reasons.h`, `src/build/src/build_reasons.cpp` (rows of DESIGN 8, appended after the 4b ordinals), `src/build/include/holonight_packages_build/build_limits.h` (`members_max` 16, `files_max` 16, review idle timeout 1 hour injectable), `tests/build/build_reasons_test.cpp`
  - Check: `BuildReasonsTest.EveryReasonHasACodeAndAText` passes with the new rows, `BuildReasonsTest.TheSpecTextsAreExact` checks the verbatim texts "skipped by the user", "batch cancelled", "review timed out" and "a batch update is running", and a case compares the 4b ordinal list to show that the existing ordinals did not move.

- [x] T-008: Build candidates and the selection limit
  - REQs: REQ-F-002, REQ-F-005, REQ-F-006, REQ-F-007, REQ-F-045
  - Files: `src/build/include/holonight_packages_build/batch_rules.h`, `src/build/src/batch_rules.cpp` (`buildCandidates`, `selectionLimit`), `tests/build/batch_rules_test.cpp`
  - Check: `BatchRulesTest.ASplitPkgbaseIsOneRowWithItsInstalledNames`, `BatchRulesTest.ADevelopmentPackageHasNoRow` and `BatchRulesTest.SeventeenFilesExceedTheLimit` pass in `test_holonight_packages_checks`, a pkgbase with a ready-to-install artifact yields a disabled row with reason `artifact_waiting`, and a pkgbase that is not installed yields no row.

- [x] T-009: The batch-member dependency rule
  - REQs: REQ-F-010, REQ-F-011
  - Files: `src/build/src/batch_rules.cpp` (`memberDependencyRefusal`, libalpm comparison injected through `VersionCompare`), `tests/build/batch_rules_test.cpp`
  - Check: `BatchRulesTest.FooNeedingBarGe2WithInstalledBar1IsDropped` and `BatchRulesTest.FooNeedingBarGe1IsNotDropped` pass in `test_holonight_packages_checks`, the refusal reason argument reads "bar >= 2" for the example, and a member with one unsatisfied entry that names no batch member keeps the ordinary `unsatisfied_dependencies` result.

- [x] T-010: Batch and member state machines
  - REQs: REQ-NF-002, REQ-F-021, REQ-F-037
  - Files: `src/build/include/holonight_packages_build/batch_state_machine.h`, `src/build/src/batch_state_machine.cpp`, `tests/build/batch_state_machine_test.cpp`
  - Check: `BatchStateMachineTest.*` passes in `test_holonight_packages_checks`: every allowed row of the batch and member tables of DESIGN 4.2 is allowed, every other pair is refused, and the running states (`created`, `planning`, `reviewing`, `awaiting_dependencies`, `building`, `installing`) are the ones that hold the build slot.

## Group C — Stores

JSON records, the batch record and retention under the state directory (DESIGN 14, C). They need only the Group B types.

- [x] T-011: `JsonBatchStore`: layout, modes, atomic writes and invalid files
  - REQs: REQ-C-009, REQ-NF-002
  - Files: `src/persistence/include/holonight_packages_persistence/json_batch_store.h`, `src/persistence/src/json_batch_store.cpp`, `tests/persistence/json_batch_store_test.cpp`
  - Check: `JsonBatchStoreTest.*` passes in `test_holonight_packages_checks`: the `batches` directory is 0700 and each file 0600, a failed write leaves the previous file byte-identical, an id that does not match `[0-9a-f]{32}` is refused, and a file over 64 KiB, of a wrong type, with more than 16 members or with an unknown member state is skipped and reported in the journal. `loadBatches()` returns the oldest first.

- [x] T-012: Batch retention
  - REQs: REQ-F-043, REQ-C-009
  - Files: `src/persistence/src/json_batch_store.cpp` (`prune`), `tests/persistence/json_batch_store_test.cpp`
  - Check: a `JsonBatchStoreTest` case shows that after twelve ended batches the 10 newest remain, and that a batch not in state `ended` and an ended batch whose `build_only` is not dismissed are never pruned, and that the cleanup offer survives a reopen of the store.

- [x] T-013: Build store support for batch members
  - REQs: REQ-F-032, REQ-C-009
  - Files: `src/persistence/src/json_build_store.cpp` (additive `"batch"` key, prune predicate), `src/persistence/include/holonight_packages_persistence/state_locations.h`, `src/persistence/src/state_locations.cpp` (`batchesDir()`), `tests/persistence/json_build_store_test.cpp`
  - Check: a build record with `"batch"` round-trips, the log of a failed member of a batch that is not `ended` survives twelve later builds, a reader without the key ignores it with schema version 1, and `JsonBuildStoreTest.TwelveBuildsLeaveTenLogsAndTheOldestAreGone` and `StateLocationsTest.StateDirFollowsXdgThenHome` still pass.

## Group D — Runner and engine

`BuildEngine` changes come first (D1, T-014 to T-016), then `BatchEngine` (D2, T-017 to T-026). The whole 4b `test_holonight_packages_builds` set must stay green after each D1 task (DESIGN 15).

- [x] T-014: Batch tag on `BuildEngine::plan`
  - REQs: REQ-F-008, REQ-F-031
  - Files: `src/build_runner/include/holonight_packages_build_runner/build_engine.h`, `src/build_runner/src/build_engine.cpp` (`plan(pkgname, intent, reply, std::optional<BatchTag>)`, `planRefusal`), `tests/builds/build_engine_plan_test.cpp`
  - Check: new `build_engine_plan_test.cpp` cases show that a tagged plan writes `record.batch`, runs while another member of the same batch is `reviewing` (the busy refusal is skipped only for that batch), and leaves the idle timer unarmed; an untagged plan during a review is still refused busy; and a tagged plan still refuses on probe, toolchain, store size, sync repository, foreign package and waiting artifact.

- [x] T-015: Parked members and approval of a parked member
  - REQs: REQ-F-016, REQ-F-017
  - Files: `src/build_runner/src/build_engine.cpp` (parked set, `activeFor` looks in `parked_`, `adopt`), `tests/builds/build_engine_plan_test.cpp`
  - Check: a case in `build_engine_plan_test.cpp` shows that a tagged member reaching `reviewing` moves to the parked set with its clone at `C/builds/<id>/repo`, that `reviewPlan`, `reviewFiles` and `reviewText` answer for it, that `approve` writes one approval file with the pkgbase and the full commit, and that no timer is armed for it. `BuildEnginePlanTest.ApproveWritesOneRecord` stays unchanged and green.

- [x] T-016: Cancel with a reason and the cleanup filter as a function
  - REQs: REQ-F-035, REQ-F-036, REQ-F-043, REQ-F-044
  - Files: `src/build_runner/src/build_engine.cpp` (`cancel(build, reason)` for active and parked members, `cleanupOf(names)`), `tests/builds/build_engine_lifecycle_test.cpp`
  - Check: `BuildEngineLifecycleTest.CancelStopsTheUnitOnceAndRemovesTheWorkDirectory` still passes with the default reason, a new case cancels a parked member with reason `skipped_by_user` (record `cancelled`, work directory removed, no unit stop), and `cleanupOf` returns only names still installed with reason dependency, required by no installed package and not in the toolchain.

- [x] T-017: `BatchEngine` begin, the fake ports and the batch rig
  - REQs: REQ-F-005, REQ-F-007, REQ-F-013, REQ-F-031, REQ-F-045
  - Files: `src/build_runner/include/holonight_packages_build_runner/batch_engine.h`, `src/build_runner/src/batch_engine.cpp` (`candidates`, `begin`), `tests/support/fake_batch_ports.h` (`FakeCandidateSource`, `FakeBatchStore`), `tests/builds/batch_engine_rig.h`, `tests/builds/batch_engine_plan_test.cpp`
  - Check: the begin cases of `BatchEnginePlanTest.*` in `batch_engine_plan_test.cpp` refuse a non-candidate and a disabled row with zero clones, refuse 17 package files with `batch_too_large` and write no record, refuse a single build in `planning` with `busy` and a second batch with `batch_running`, and write state `created` with members `queued` in the given order and the missing toolchain names in the reply.

- [x] T-018: `BatchEngine` plan loop and refusals
  - REQs: REQ-F-008, REQ-F-009, REQ-F-012
  - Files: `src/build_runner/src/batch_engine.cpp` (`plan`), `tests/builds/batch_engine_plan_test.cpp`
  - Check: `BatchEnginePlanTest.FourMembersFailingFourChecksYieldFourReasonsAndNoReview`, `BatchEnginePlanTest.APassingBatchHasNoRefusal` and `BatchEnginePlanTest.OneRefusedMemberLeavesTwoForReview` pass in `test_holonight_packages_builds`, a member whose `.SRCINFO` lists no installed name is refused with `no_installed_output`, and a batch with every member refused ends with `nothing_to_do` and starts no unit.

- [x] T-019: Batch-dependency refusal inside the plan loop
  - REQs: REQ-F-010, REQ-F-011
  - Files: `src/build_runner/src/batch_engine.cpp`, `tests/builds/batch_engine_plan_test.cpp`
  - Check: `BatchEnginePlanTest.TheReasonNamesTheOtherPackageAndVersion` and `BatchEnginePlanTest.AMemberNeedingABatchOnlyVersionIsDroppedWithZeroStarts` pass in `test_holonight_packages_builds`, the dropped member's reason argument is "bar >= 2" for the example, and `bar` reaches the review.

- [x] T-020: Review decisions and `continueReview`
  - REQs: REQ-F-018, REQ-F-019, REQ-F-021, REQ-F-024
  - Files: `src/build_runner/src/batch_engine.cpp` (`decide`, `continueReview`), `tests/builds/batch_engine_review_test.cpp`
  - Check: `BatchEngineReviewTest.TwoMembersNeedingLibfooYieldOneName` passes, a drop writes no approval file and keeps an existing one, a review read on a member restarts the idle timer, `undecided_members` is returned while a member is pending, `continueReview` with no approved member ends the batch with `no_approved_members` and zero helper calls, and the clone of a dropped member is removed at Continue.

- [x] T-021: `startBuilds` and the nothing-missing path
  - REQs: REQ-F-027, REQ-F-028
  - Files: `src/build_runner/src/batch_engine.cpp` (`startBuilds`, union of build-only names), `tests/builds/batch_engine_build_test.cpp`
  - Check: `BatchEngineBuildTest.NothingMissingStartsTheFirstBuildWithZeroPlanACalls`, `BatchEngineBuildTest.TwoBuildOnlyPackagesAreRecordedUnderTheBatch` and `BatchEngineBuildTest.AnEarlierInstalledPackageIsNotRecorded` pass, and a dependency that is still missing at `startBuilds` leaves the batch in `awaiting_dependencies` with no unit start.

- [x] T-022: The sequential build loop
  - REQs: REQ-F-029, REQ-F-030, REQ-F-032, REQ-NF-004
  - Files: `src/build_runner/src/batch_engine.cpp` (`startNext`, `onBuildChanged`, single-shot continuation), the fake `systemd-run` support of 4b with its `unit_delay_ms` knob (`tests/support/fake_process_runner.h` or the fake unit script), `tests/builds/batch_engine_build_test.cpp`
  - Check: `BatchEngineBuildTest.ThreeUnitsStartInChecklistOrderWithoutOverlap`, `BatchEngineBuildTest.ABuildOf200MsNeverOverlapsTheNext`, `BatchEngineBuildTest.NoHelperCallBetweenTheFirstAndTheLastBuildStart`, `BatchEngineBuildTest.FreeSpaceFallingTo1GiBRefusesTheSecondMember`, `BatchEngineBuildTest.EveryBuildHasTheSameUnitProperties`, `BatchEngineBuildTest.AFailedMiddleBuildDropsOnlyItsMemberAndKeepsItsLog`, `BatchEngineBuildTest.ARefusedStartDropsTheMemberAndStartsTheNext` and `BatchEngineBuildTest.ASecondMemberOverTheStoreLimitIsDroppedAndTheThirdBuilds` pass in `test_holonight_packages_builds`.

- [x] T-023: End-of-build-phase signal, skip and cancel during the build
  - REQs: REQ-F-034, REQ-F-035, REQ-F-036
  - Files: `src/build_runner/src/batch_engine.cpp` (`skip`, `cancel` in `building`, one `BatchChanged` leaving `building` when the loop ends), `tests/builds/batch_engine_lifecycle_test.cpp`, `tests/builds/batch_engine_build_test.cpp`
  - Check: `BatchEngineBuildTest.OneBuildPhaseEndWithTheCountsTwoAndOne`, `BatchEngineLifecycleTest.SkipStopsOnceRemovesTheWorkDirAndStartsTheNext` and `BatchEngineLifecycleTest.CancelDuringTheSecondOfThreeOffersOnlyTheFirst` pass in `test_holonight_packages_builds`, and a cancel also publishes exactly one change that leaves `building`.

- [x] T-024: End of batch, toolchain failure and the review idle timer
  - REQs: REQ-F-014, REQ-F-022, REQ-F-026
  - Files: `src/build_runner/src/batch_engine.cpp` (`end`, idle timer), `tests/builds/batch_engine_lifecycle_test.cpp`
  - Check: `BatchEngineLifecycleTest.AFailedToolchainKeepsItsPackagesAndStartsNoUnit`, `BatchEngineLifecycleTest.A200MsTimeoutEndsTheBatchAndKeepsTheApproval`, `BatchEngineLifecycleTest.AnActionEvery100MsKeepsTheBatch` and `BatchEngineLifecycleTest.TheProductionTimeoutIsOneHour` pass, and `end` for a dependency reason records the build-only names before it writes `ended`.

- [x] T-025: Restart recovery, persist-before-step and the journal lines
  - REQs: REQ-F-037, REQ-NF-002, REQ-NF-003
  - Files: `src/build_runner/src/batch_engine.cpp` (`recover` after `BuildEngine::recover`, write before each step), `tests/builds/batch_engine_lifecycle_test.cpp`
  - Check: `BatchEngineLifecycleTest.ARestartDuringTheSecondOfThreeEndsTheBatchAndStartsNothing`, `BatchEngineLifecycleTest.TheArtifactOfTheFirstMemberKeepsItsHash`, `BatchEngineLifecycleTest.AKillAfterEachStepRestartsWithTheWrittenState` and `BatchEngineLifecycleTest.OneJournalLinePerMemberChangeWithBatchIdAndReason` pass, and zero unit starts happen after the restart.

- [x] T-026: Install, cleanup and the end of group D
  - REQs: REQ-F-038, REQ-F-039, REQ-F-042, REQ-F-043, REQ-F-044, REQ-C-009
  - Files: `src/build_runner/src/batch_engine.cpp` (`beginInstall`, `endInstall`, `discard`, `cleanup`, `dismissCleanup`), `tests/builds/batch_engine_install_test.cpp`, `tests/builds/batch_engine_build_test.cpp` (full-run case)
  - Check: `BatchEngineInstallTest.OnlyInstalledOutputsAreSelected`, `BatchEngineInstallTest.ADeniedInstallKeepsEveryArtifactAndEndsTheBatch`, `BatchEngineInstallTest.AFailedInstallStillOffersTheCleanup`, `BatchEngineInstallTest.OnlyTheUnrequiredBuildOnlyPackageIsOffered`, `BatchEngineInstallTest.ToolchainAndPreinstalledPackagesAreNeverOffered` and `BatchEngineInstallTest.APlanAPackageIsOffered` pass, `BatchEngineBuildTest.AFullRunInATempHomeCreatesOnlyBatchApprovalLogAndArtifactEntries` lists only the four kinds of entries, and the whole `test_holonight_packages_builds` set is green (group D gate).

## Group E — Service and protocol

The `org.holonight.Packages1.Batches` interface of `holonight-packaged`, its protocol and its wiring (DESIGN 14, E). It depends on the Group D engine.

- [x] T-027: `BatchesProtocol`: wire structs, converters and the protocol version
  - REQs: REQ-C-004
  - Files: `src/builds_protocol/BatchesProtocol.{h,cpp}`, `src/builds_protocol/CMakeLists.txt`, `tests/packaged/batches_wire_test.cpp`
  - Check: `BatchesWireTest.*` in `test_holonight_packages` round-trips the candidate, member, batch, missing and file tuples of DESIGN 5.1, a wrong field count decodes to a bad response, and `kBatchesProtocolVersion` equals 1.

- [x] T-028: `Batches.xml`, the introspection template and the adaptor skeleton
  - REQs: REQ-C-004, REQ-C-005
  - Files: `apps/packaged/dbus/org.holonight.Packages1.Batches.xml` (DESIGN 5.1 verbatim), `apps/packaged/BatchesIntrospection.h.in`, `apps/packaged/BatchesAdaptor.{h,cpp}`, `apps/packaged/CMakeLists.txt`, `tests/packaged/packaged_batches_dbus_test.cpp`, `tests/packaged/packaged_batches_rig.h`
  - Check: `PackagedBatchesDbusTest.TheIntrospectionEqualsTheRecordedFile` and `PackagedBatchesDbusTest.NoMemberOutsideTheRecordExists` pass in `test_holonight_packages`, and no test of the file sends an auto-start call (a grep for `StartServiceByName` in the new test sources finds no match).

- [x] T-029: `BatchesService`: list, get, candidates and the refusals of begin
  - REQs: REQ-F-002, REQ-F-005, REQ-F-006, REQ-F-007, REQ-F-045
  - Files: `apps/packaged/BatchesService.{h,cpp}`, `tests/packaged/batches_service_test.cpp`, `tests/packaged/packaged_batches_dbus_test.cpp`
  - Check: `PackagedBatchesDbusTest.ADevelopmentPackageIsNotACandidate`, `PackagedBatchesDbusTest.ANonCandidateIsRefused`, `PackagedBatchesDbusTest.AWaitingArtifactDisablesItsRowAndIsNotBuilt` and `PackagedBatchesDbusTest.ABatchOfSeventeenFilesIsTooLarge` pass in `test_holonight_packages` (the last one writes no batch record), and `BatchesServiceTest` shows that an invalid id answers `InvalidArgument` and that `List` answers from the snapshot.

- [x] T-030: Single-build gate, batch gate in `BuildsService` and `BuildHost::callBatch`
  - REQs: REQ-F-031, REQ-F-033
  - Files: `apps/packaged/BuildsService.{h,cpp}` (`batchOf`, list filter, `batch_running` on `Plan`, `batch_member` refusals), `apps/packaged/BuildHost.{h,cpp}` (`callBatch`, batch snapshot, `state_changed` forwarded to the batch engine first), `tests/packaged/builds_service_test.cpp`, `tests/packaged/packaged_builds_dbus_test.cpp`
  - Check: `PackagedBatchesDbusTest.ASingleBuildDuringABatchIsRefused` receives "a batch update is running" with the batch state unchanged, `PackagedBatchesDbusTest.ABatchDuringASingleBuildIsRefused` receives "another build is running", `Approve`, `Start`, `BeginInstall`, `EndInstall` and `Discard` on a member of an open batch answer `batch_member`, and the 4b `PackagedBuildsDbusTest` set stays green.

- [x] T-031: `Begin`, `Plan`, `Decide`, `Continue`, `StartBuilds` and `End` over the bus
  - REQs: REQ-F-009, REQ-F-012, REQ-F-017, REQ-F-018, REQ-F-019, REQ-F-020, REQ-F-021
  - Files: `apps/packaged/BatchesService.{h,cpp}` (routing of these methods), `apps/packaged/BatchesAdaptor.cpp`, `tests/packaged/packaged_batches_dbus_test.cpp`
  - Check: `PackagedBatchesDbusTest.ApproveWritesTheFileBeforeTheSecondReview`, `PackagedBatchesDbusTest.DropWritesNoApprovalAndLeavesOneMember`, `PackagedBatchesDbusTest.DropAfterApproveKeepsTheApprovalFile`, `PackagedBatchesDbusTest.ContinueStartsPlanAForApprovedMembersOnly`, `PackagedBatchesDbusTest.DroppingEveryMemberEndsTheBatchWithZeroHelperCalls`, `PackagedBatchesDbusTest.TwoRefusedMembersEndTheBatchWithZeroHelperCallsAndUnitStarts` and `PackagedBatchesDbusTest.TheRefusedMemberAndItsReasonAreInTheStatus` pass, and `Continue` with an undecided member answers `undecided_members`.

- [x] T-032: `Skip`, `Cancel`, `BeginInstall`, `EndInstall`, `Discard` and the cleanup methods over the bus
  - REQs: REQ-F-035, REQ-F-036, REQ-F-038, REQ-F-042, REQ-F-043
  - Files: `apps/packaged/BatchesService.{h,cpp}`, `apps/packaged/BatchesAdaptor.cpp`, `tests/packaged/packaged_batches_dbus_test.cpp`, `tests/packaged/batches_service_test.cpp`
  - Check: `PackagedBatchesDbusTest.TheSkippedMemberCarriesItsReason` and `PackagedBatchesDbusTest.OneBeginInstallReturnsThreeDescriptors` pass with no path in any reply, `BeginInstall` of more than 16 files answers `batch_too_large`, `GetCleanup` returns only the cleanup set and `DismissCleanup` clears it, and `EndInstall` with `not_authorized` ends the batch and keeps every artifact.

- [x] T-033: `BatchChanged` signal, reattach and the journal field
  - REQs: REQ-F-033, REQ-NF-003, REQ-NF-005
  - Files: `apps/packaged/BatchesAdaptor.{h,cpp}` (signal within one second of each change), `apps/packaged/BuildJournal.{h,cpp}` (`batch` field), `tests/packaged/packaged_batches_dbus_test.cpp`
  - Check: `PackagedBatchesDbusTest.ADisconnectKeepsTheBatchRunning`, `PackagedBatchesDbusTest.AReattachGetsMemberStatesAndBufferedLines` and `PackagedBatchesDbusTest.TheSignalArrivesWithinOneSecondOfAStateChange` pass in `test_holonight_packages`, and a journal capture holds the batch id and the reason code on each line with no PKGBUILD text.

- [x] T-034: Wiring: candidates, batch store, recovery at start and the missing-host answer
  - REQs: REQ-F-034, REQ-F-037, REQ-C-001, REQ-C-005, REQ-C-009
  - Files: `apps/packaged/AurStatusCandidates.{h,cpp}`, `apps/packaged/BuildWiring.{h,cpp}` (`wireBuilds` builds the batch objects), `apps/packaged/CMakeLists.txt`, `tests/packaged/packaged_batches_dbus_test.cpp`
  - Check: `task build` exits 0 with no new `find_package` component, a D-Bus test without a host answers `build_unavailable` for every batch method, `task layering-check` passes with rule C-007 unchanged, and a restart through the host ends a recorded batch before any request is served.

## Group F — GUI data layer

Application-side state machine, the D-Bus client, the helper plan path and the models, with no QML (DESIGN 14, F). It consumes group A through the helper version and group E through ports and fakes.

- [x] T-035: `BatchPipelinePort`, the fake client and `HelperPlans::lastFailure()`
  - REQs: REQ-C-002, REQ-F-041, REQ-F-042
  - Files: `src/domain/include/holonight_packages_domain/batch_pipeline.h`, `src/application/include/holonight_packages_application/build_flow.h` (`HelperPlans::lastFailure()`), `src/application/src/transaction_flow.*`, `apps/packages/app/TransactionController.{h,cpp}`, `tests/support/fake_batches_client.h`
  - Check: a case in the application or GUI helper-client suite shows that `lastFailure()` holds the failure of the last plan inside its `done` callback and is empty after a success, and the fake `BatchPipelinePort` answers scripted replies without running any callback inside the call.

- [x] T-036: `BatchFlow` part 1: toolchain offer, notice, review, decisions and summary
  - REQs: REQ-F-013, REQ-F-014, REQ-F-015, REQ-F-016, REQ-F-019, REQ-F-020, REQ-F-023
  - Files: `src/application/include/holonight_packages_application/batch_flow.h`, `src/application/src/batch_flow.cpp`, `tests/application/batch_flow_test.cpp`
  - Check: `BatchFlowTest.OneToolchainOfferBeforeTheFirstReview`, `BatchFlowTest.ADeniedToolchainPlanEndsTheBatchWithZeroReviews`, `BatchFlowTest.TwoMembersAndMissingGitRecordOneToolchainPlan` and `BatchFlowTest.OneDropMakesTheNextCounterOneOfTwo` pass in `test_holonight_packages_checks`, and a Back move shows the earlier member with its present state while the trust notice comes before the first review.

- [x] T-037: `BatchFlow` part 2: plan (a), build progress, skip, cancel and reattach
  - REQs: REQ-F-024, REQ-F-025, REQ-F-026, REQ-F-027, REQ-F-033, REQ-F-035, REQ-F-036
  - Files: `src/application/src/batch_flow.cpp`, `tests/application/batch_flow_test.cpp`
  - Check: `BatchFlowTest.NoPlanABeforeTheLastApproval`, `BatchFlowTest.ADeniedPlanAEndsTheBatchAndKeepsApprovals` and `BatchFlowTest.AFailedPlanAEndsTheBatchTheSame` pass, a batch with nothing missing makes no plan (a) call, reattach takes the open batch and attaches to `current` from sequence 0, and the cancel request is sent only after the page's own confirmation.

- [x] T-038: `BatchFlow` part 3: install, rejection, outcomes and cleanup
  - REQs: REQ-F-038, REQ-F-041, REQ-F-042, REQ-F-043
  - Files: `src/application/src/batch_flow.cpp`, `tests/application/batch_flow_test.cpp`
  - Check: `BatchFlowTest.OneInstallPlanWithThreeFiles` shows one `PrepareLocalPlan` with the batch id as `build_id` and the pkgnames as `selected`, `BatchFlowTest.NoRemoveCallBeforeTheConfirmation` passes, a rejection that names member pkgnames sends `EndInstall("refused")`, returns to `built` and flags those members, a helper below version 5 disables the install with "Update the package helper to install batches", and each helper outcome maps to its `EndInstall` value as DESIGN 5.4 lists.

- [x] T-039: `DBusBatchesClient`: asynchronous calls, timeouts and owner tracking
  - REQs: NF-001, REQ-C-005, REQ-F-033
  - Files: `apps/packages/app/DBusBatchesClient.{h,cpp}`, `apps/packages/app/CMakeLists.txt`, `tests/apps/dbus_batches_client_test.cpp`
  - Check: `DBusBatchesClientTest.ASilentServiceKeepsTheLoopWithin100Ms` passes in `test_holonight_packages`, the timeouts equal DESIGN 5.1 (status 10 s, begin 120 s, call 30 s, cancel 60 s), only `ListCandidates` may auto-start the service, a `ProtocolVersion` other than 1 makes the batch unavailable, and `ctest -R build_runner_not_in_gui` still passes.

- [x] T-040: Checklist, member and controller models
  - REQs: REQ-F-002, REQ-F-003, REQ-F-004, REQ-F-006, REQ-F-045
  - Files: `apps/packages/app/BatchChecklistModel.{h,cpp}`, `apps/packages/app/BatchMemberModel.{h,cpp}`, `apps/packages/app/BatchController.{h,cpp}`, `apps/packages/app/CMakeLists.txt`, `tests/apps/batch_checklist_model_test.cpp`, `tests/apps/batch_member_model_test.cpp`, `tests/apps/batch_controller_test.cpp`
  - Check: `BatchChecklistModelTest.AllRowsAreCheckedAndTheCountFollows`, `BatchChecklistModelTest.TwoPkgbasesAndThreeFilesAreCounted` and `BatchChecklistModelTest.StartIsDisabledAboveTheLimit` pass in `test_holonight_packages`, a disabled row with the waiting-artifact reason is not counted as checked, and no model or controller property carries a size or byte count.

- [x] T-041: The "Update all AUR packages" action in the presentation model
  - REQs: REQ-F-001
  - Files: `apps/packages/app/ExternalUpdatesModel.{h,cpp}`, `apps/packages/app/PackagesApplication.{h,cpp}` (batch controller created and fed the AUR status), `tests/apps/external_updates_model_test.cpp`
  - Check: `ExternalUpdatesModelTest.TheBulkActionShowsForTwoAurUpdatesAndNotForZero` passes in `test_holonight_packages` (two `AurUpdate` rows show the action, zero rows do not), and `ExternalUpdatesModelTest.InstalledNewerAndAnUpdateActionAreAbsent` from 4b still passes.

## Group G — QML and runtime acceptance

The presentation in `qml/builds` and the group and indicator entries (DESIGN 14, G). Every UI task runs the dual-style runtime tests with `MockPackageSource` and no pointer or focus input.

- [x] T-042: Batch dialog, checklist page, toolchain offer and the row list
  - REQs: REQ-F-002, REQ-F-003, REQ-F-004, REQ-F-013, REQ-F-045, REQ-C-008
  - Files: `qml/builds/BatchDialog.qml`, `qml/builds/BatchChecklistPage.qml`, `qml/builds/BatchMemberRow.qml`, `tests/runtime/runtime_batches.h`, `tests/runtime/test_batch_checklist.cpp`
  - Check: `RuntimeBatchChecklist.TheSplitRowListsBothNames`, `RuntimeBatchChecklist.TheCountChangesWithAnUncheck` and `RuntimeBatchChecklist.TheToolchainOfferShowsOnceInBothStyles` pass in `runtime_controls_Holonight` and `runtime_controls_Fusion`, and the Start control shows the limit text and is disabled above 16 package files.

- [x] T-043: The group button, the workspace and the batch indicator
  - REQs: REQ-F-001, REQ-F-033, REQ-C-008
  - Files: `qml/updates/ExternalUpdateGroups.qml`, `qml/workspace/WorkspaceWindow.qml`, `qml/builds/BuildIndicator.qml`, `tests/runtime/test_batch_checklist.cpp`
  - Check: `RuntimeBatchChecklist.TheActionShowsOnlyWithUpdatesInBothStyles` passes (two `AurUpdate` rows show the action, zero rows do not), and a fixture batch in `building` shows the indicator in both styles.

- [x] T-044: Preparing, review and summary pages
  - REQs: REQ-F-015, REQ-F-016, REQ-F-019, REQ-F-020, REQ-F-023, REQ-C-008
  - Files: `qml/builds/BatchPreparingPage.qml`, `qml/builds/BatchReviewPage.qml` (reuses `ReviewFileList.qml` and `ReviewTextView.qml`), `qml/builds/BatchSummaryPage.qml`, `tests/runtime/test_batch_review.cpp`
  - Check: `RuntimeBatchReview.TheCounterRunsOneOfThreeToThreeOfThree`, `RuntimeBatchReview.BackShowsTheApprovedFirstMember`, `RuntimeBatchReview.TheSummaryListsApprovedDroppedAndRefusedWithReasons` and `RuntimeBatchReview.TheNoticeShowsBeforeTheFirstReview` pass in both styles.

- [x] T-045: Dependency confirmation, progress page, skip and cancel controls
  - REQs: REQ-F-025, REQ-F-033, REQ-F-035, REQ-F-036, REQ-C-008
  - Files: `qml/builds/BatchProgressPage.qml` (reuses `BuildLogView.qml`), the plan (a) confirmation of the batch (per-dependency member list through `PlanPresentation`), `tests/runtime/test_batch_progress.cpp`, `tests/runtime/test_batch_install.cpp` (plan (a) case)
  - Check: `RuntimeBatchInstall.PlanAShowsLibfooWithBothMembers` passes, `RuntimeBatchProgress.TheReattachedBatchShowsProgressAndLog` and `RuntimeBatchProgress.TheCancelControlAndTheCancelledReasonShow` pass in both styles, and the skip control shows the reason "skipped by the user".

- [x] T-046: Install confirmation, rejection handling and result page
  - REQs: REQ-F-040, REQ-F-041, REQ-F-042, REQ-F-043, REQ-C-008
  - Files: `qml/builds/BatchInstallPage.qml`, `qml/builds/BatchResultPage.qml`, `tests/runtime/test_batch_install.cpp`
  - Check: `RuntimeBatchInstall.ThreeRowsShowOldToNewVersionsAndTheNotice` and `RuntimeBatchInstall.TheNamedPackageIsUncheckedAndTheInstallProceeds` pass in both styles, and the cleanup offer appears on the result page with no remove call before its confirmation.

- [x] T-047: Runtime and QML gate for the batch UI
  - REQs: REQ-C-006, REQ-C-008
  - Files: `tests/runtime/test_batch_*.cpp`, `tests/runtime/runtime_batches.h`, `tests/runtime/CMakeLists.txt` if a source is added
  - Check: `task qml-lint` exits 0, every `RuntimeBatch*` suite passes in `runtime_controls_Holonight` and `runtime_controls_Fusion`, `grep -rn "QTest::mouseClick\|QTest::keyClick\|forceActiveFocus" tests/runtime` finds no match in the batch files, and the 4b `RuntimeBuilds*` suites stay green.

## Group H — Policy, documentation and release

Last group: policy rules, traceability, documentation and the gates (DESIGN 14, H). The last task is the VM gate, which runs only from the umbrella root.

- [x] T-048: Policy rules B-010 to B-013, the B-008 extension and fixtures
  - REQs: REQ-C-001, REQ-C-002, REQ-C-005, REQ-C-006, REQ-F-004, REQ-F-007, REQ-F-016, REQ-F-023, REQ-NF-001
  - Files: `scripts/check-layering.py`, `tests/policy/test_layering_policy.py`, `tests/policy/test_build_policy.py` (`BatchPolicyTest` cases)
  - Check: `python3 -m unittest tests/policy/test_layering_policy.py` passes with a fixture for each of B-010 to B-013 and for the extended B-008, `BatchPolicyTest.NoSizeEstimateInTheBatchGui`, `BatchPolicyTest.MembersComeOnlyFromTheCandidateList`, `BatchPolicyTest.NoSkipControlInTheBatchReview`, `BatchPolicyTest.NoNoticeTextInTheBatchQml` and `BatchPolicyTest.NoBlockingBatchCallInTheGui` pass, and `task layering-check` exits 0.

- [x] T-049: Traceability test for every requirement
  - REQs: REQ-C-010
  - Files: `tests/policy/test_build_policy.py` (`BuildPolicyTest.EveryBatchRequirementHasATestInTheDesign`), `docs/sdd/aur-bulk-update/DESIGN.md` section 10.4 only if a row is missing (updated in the same commit, DESIGN 15)
  - Check: `BuildPolicyTest.EveryBatchRequirementHasATestInTheDesign` passes: it parses DESIGN 10.4 against the SPEC IDs, and every REQ-F-001 to REQ-F-045, REQ-NF-001 to REQ-NF-005 and REQ-C-001 to REQ-C-011 has a row that names a test.

- [x] T-050: User and README documentation, and the component AGENTS paragraph
  - REQs: REQ-C-010, REQ-F-035, REQ-F-036, REQ-F-045
  - Files: `apps/packages/README.md` ("Update all AUR packages", checklist, review, skip and cancel controls, refusal reasons), `apps/helper/README.md` (protocol version 5, several local files, the names of a refusal, "no network access"), `README.md` (batch section and state location), `AGENTS.md` (this repository's process-boundary paragraph; the umbrella `AGENTS.md` note is left to an umbrella-root session), `tests/policy/test_batch_docs.py`
  - Check: `python3 -m unittest tests/policy/test_batch_docs.py` passes: `apps/packages/README.md` contains "Update all AUR packages", the skip and cancel control names and the batch refusal texts of DESIGN 8, `apps/helper/README.md` contains version 5 and "no network access", and `AGENTS.md` names the batch plans.

- [x] T-051: Format, tidy, layering and QML gate over the whole change
  - REQs: REQ-C-007
  - Files: no new files
  - Check: `task format-check`, `task tidy` and `task layering-check` exit 0 with no diagnostic, `task qml-lint` exits 0, and the QML policy fixtures pass.

- [x] T-052: `task check` and `task check:integration` on the final change commit
  - REQs: REQ-C-007, REQ-C-010
  - Files: build logs under the ignored build directory only
  - Check: `task check` and `task check:integration` exit 0 offline (`--network=none`) on the final change commit, the 4b and 4c suites pass, no test reaches `aur.archlinux.org`, and the logs are in the ignored build directory.

- [ ] T-053: VM gate for the batch (run from the umbrella root only)
  - REQs: REQ-C-011
  - Files: `apps/packages/README.md`, `apps/helper/README.md` (dated result line for each step of the Acceptance summary); the live helper install only through `./scripts/install.sh holonight-pkg-manager` from the umbrella checkout (AGENTS.md)
  - Check: this task starts only from an umbrella-root session after aur-build-workflow T-059 is recorded as passed (it is open in that file now). Run 1 selects three installed AUR packages named by the umbrella plan (a plain update, a split package, one forced to fail by stopping its unit): two install in one transaction with one polkit prompt, the failed one is reported with its reason, and the cleanup removes only build-only dependencies. Run 2 cancels a new batch in the middle, and the install step offers only the built member. Both runs are recorded with dates in both READMEs.

## Coverage

Every REQ-F, REQ-NF and REQ-C ID of SPEC.md appears in at least one task's REQs line.

| REQ | Tasks |
|---|---|
| REQ-F-001 | T-041, T-043 |
| REQ-F-002 | T-008, T-029, T-040, T-042 |
| REQ-F-003 | T-040, T-042 |
| REQ-F-004 | T-040, T-042, T-048 |
| REQ-F-005 | T-008, T-017, T-029 |
| REQ-F-006 | T-008, T-029, T-040 |
| REQ-F-007 | T-008, T-017, T-029, T-048 |
| REQ-F-008 | T-014, T-018 |
| REQ-F-009 | T-018, T-031 |
| REQ-F-010 | T-007, T-009, T-019 |
| REQ-F-011 | T-009, T-019 |
| REQ-F-012 | T-018, T-031 |
| REQ-F-013 | T-017, T-036, T-042 |
| REQ-F-014 | T-024, T-036 |
| REQ-F-015 | T-036, T-044 |
| REQ-F-016 | T-015, T-044, T-048 |
| REQ-F-017 | T-015, T-031 |
| REQ-F-018 | T-020, T-031 |
| REQ-F-019 | T-020, T-031, T-036 |
| REQ-F-020 | T-031, T-036, T-044 |
| REQ-F-021 | T-010, T-020, T-031 |
| REQ-F-022 | T-007, T-024 |
| REQ-F-023 | T-036, T-044, T-048 |
| REQ-F-024 | T-020, T-037 |
| REQ-F-025 | T-037, T-045 |
| REQ-F-026 | T-024, T-037 |
| REQ-F-027 | T-021, T-037 |
| REQ-F-028 | T-021 |
| REQ-F-029 | T-022 |
| REQ-F-030 | T-022 |
| REQ-F-031 | T-007, T-014, T-017, T-030 |
| REQ-F-032 | T-013, T-022 |
| REQ-F-033 | T-030, T-033, T-037, T-039, T-043, T-045 |
| REQ-F-034 | T-023, T-034 |
| REQ-F-035 | T-007, T-016, T-023, T-032, T-037, T-045, T-050 |
| REQ-F-036 | T-007, T-016, T-023, T-032, T-037, T-045, T-050 |
| REQ-F-037 | T-006, T-010, T-025, T-034 |
| REQ-F-038 | T-004, T-026, T-032, T-035, T-038 |
| REQ-F-039 | T-004, T-026 |
| REQ-F-040 | T-046 |
| REQ-F-041 | T-001, T-002, T-003, T-035, T-038, T-046 |
| REQ-F-042 | T-026, T-032, T-035, T-038, T-046 |
| REQ-F-043 | T-012, T-016, T-026, T-032, T-038, T-046 |
| REQ-F-044 | T-016, T-026 |
| REQ-F-045 | T-007, T-008, T-017, T-029, T-040, T-042, T-050 |
| REQ-NF-001 | T-039, T-048 |
| REQ-NF-002 | T-006, T-010, T-011, T-025 |
| REQ-NF-003 | T-025, T-033 |
| REQ-NF-004 | T-022 |
| REQ-NF-005 | T-033 |
| REQ-C-001 | T-034, T-048 |
| REQ-C-002 | T-004, T-005, T-035, T-048 |
| REQ-C-003 | T-001, T-002, T-005 |
| REQ-C-004 | T-002, T-003, T-027, T-028 |
| REQ-C-005 | T-028, T-034, T-039, T-048 |
| REQ-C-006 | T-047, T-048 |
| REQ-C-007 | T-005, T-051, T-052 |
| REQ-C-008 | T-042, T-043, T-044, T-045, T-046, T-047 |
| REQ-C-009 | T-011, T-012, T-013, T-026, T-034 |
| REQ-C-010 | T-049, T-050, T-052 |
| REQ-C-011 | T-053 |

Task count: 53 (A: T-001 to T-005; B: T-006 to T-010; C: T-011 to T-013; D: T-014 to T-026; E: T-027 to T-034; F: T-035 to T-041; G: T-042 to T-047; H: T-048 to T-053).
