# SDD Tasks — aur-build-workflow

TASKS.md checkboxes are the source of truth for progress.
Pause for review at each group boundary (Groups A to H).

## Group A — Helper provider

Group A is the only change to the privileged helper. It must build, pass its fixture-root tests and be publishable before any GUI task references it (DESIGN 14, A1 to A4).

- [x] T-001: Transaction request types, the three new codes and option validation
  - REQs: REQ-F-047, REQ-C-002
  - Files: `src/domain/include/holonight_packages_domain/transaction_request.h` (`PlanOption`, `LocalPackage`, `LocalInstall`, `PlanAction::InstallLocal`, `validateLocalRequest`; `InstallReason` reused from `package.h`), `transaction_error.h`, `src/domain/src/transaction_{request,error}.cpp`, `PlanService::prepare` and `HelperService` (option values), `history_tag.cpp` (verb `install`), GUI `TransactionMessages` (three texts)
  - Check: `ValidateRequestTest.ValidateRequestAcceptsReasonDependencyOnlyForInstall`, `ValidateRequestTest.UnknownOptionKeyIsRefusedEvenBesideTheReason` and the `ValidateLocalRequestTest` cases pass in `test_holonight_packages_checks`, and the code count is 32 in `TransactionErrorTest` and `WireTypesTest`.

- [x] T-002: `LocalFileWire`, the polkit action `install-local` and helper identity groundwork
  - REQs: REQ-F-055, REQ-F-066, REQ-C-004
  - Files: `src/helper_protocol/HelperProtocol.{h,cpp}`, `apps/helper/data/org.holonight.packages.policy`, `apps/helper/HelperIdentity.h`, the `AuthorizationActions` header of `apps/helper`, `scripts/check-helper-artifacts.py` (rules A-005, A-006), `tests/policy/test_helper_artifacts.py`
  - Check: the mutation cases `install-local-cached`, `install-local-action-removed`, `install-local-action-in-service` and `install-local-action-in-identity` fire in `tests/policy/test_helper_artifacts.py` (36 cases pass), `scripts/check-helper-artifacts.py` exits 0, and `WireTypesTest.LocalFileWireHasTheSignatureOfTheInterfaceXmlAndKeepsItsDescriptor` passes in `test_holonight_package_helper` (the bus round trip is in T-008).

- [x] T-003: `StagingRoots` for root-owned local staging directories
  - REQs: REQ-F-049, REQ-C-008
  - Files: `apps/helper/StagingRoots.{h,cpp}`, `tests/helper/staging_roots_test.cpp`
  - Check: `StagingRootsTest.CreatesRootsOwnedAndModeZero700`, `StagingRootsTest.RemoveAllTouchesOnlyLocalEntriesAndNeverFollowsASymlink` pass in `test_holonight_package_helper` on a temporary directory.

- [x] T-004: `FdStager` and the `LocalPackageStager` port
  - REQs: REQ-F-049, REQ-C-008
  - Files: `apps/helper/FdStager.{h,cpp}`, `src/application/include/holonight_packages_application/local_package_stager.h`, `tests/helper/fd_stager_test.cpp`
  - Check: `FdStagerTest.TheCopyIsRootOwnedAndTheInstallEqualsTheCopy`, `FdStagerTest.ASourceChangedAfterTheCopyDoesNotChangeTheStagedCopy` and `FdStagerTest.APipeDescriptorIsPackageFileInvalid` pass in `test_holonight_package_helper`.

- [x] T-005: Local package identity and digest check with libalpm, rule B-006
  - REQs: REQ-F-050, REQ-F-051, REQ-F-056
  - Files: `src/transaction/src/local_package.{h,cpp}`, `scripts/check-layering.py` (rule B-006), `tests/policy/test_layering_policy.py` (B-006 fixture), `tests/transaction/local_package_test.cpp`
  - Check: `LocalPackageTest.ADifferentPkgverIsRefused`, `LocalPackageTest.ASwappedValidPackageIsRefused`, `LocalPackageTest.AMatchingPkginfoLoadsTheUnsignedStagedCopy` and `LocalPackageTest.AnArchiveThatIsNotAPackageIsPackageFileInvalid` pass in `test_holonight_transaction` (the staged preview is checked in T-006), and the B-006 fixtures pass.

- [x] T-006: Local install driver: reason `dependency` through `ALLDEPS`, unsigned local packages, history tag and error mapping
  - REQs: REQ-F-047, REQ-F-056, REQ-C-008
  - Files: `src/transaction/src/local_install_driver.cpp`, `alpm_transaction_engine.cpp`, `execution_driver.cpp`, `error_mapping.cpp`, `history_tag.cpp`, `plan_resolver.cpp`, `tests/transaction/local_install_test.cpp`
  - Check: `LocalInstallTest.TheDependencyOptionRecordsReasonDependency`, `LocalInstallTest.AnUnsignedLocalPackageInstalls`, `LocalInstallTest.AnUnsignedRepositoryPackageIsStillInsecureSigLevel`, `LocalInstallTest.UpdateOverAnInstalledVersionReplacesIt`, `LocalInstallTest.SplitPackagesInstallTogetherAndAMissingDependencyIsNamed`, `LocalInstallTest.AStagedFileChangedAfterThePreviewIsDigestMismatchAndInstallsNothing` and `LocalInstallTest.AProtectedNameIsRefused` pass on a fixture root in `test_holonight_transaction`. (The local path lives in `plan_resolver.cpp`; no separate `local_install_driver.cpp` was needed.)

- [x] T-007: `PlanService::prepareLocal`, `StoredPlan::local`, digest binding at Execute, polkit denial and journal lines
  - REQs: REQ-F-051, REQ-F-055, REQ-NF-005
  - Files: `src/application/include/holonight_packages_application/plan_service.h`, `plan_store.h`, their sources, `tests/application/local_plan_service_test.cpp` (the stored request carries `local`; the staging root is the parent of the staged files, so `StoredPlan` gained no field)
  - Check: `LocalPlanServiceTest.*` (9 cases, among them `ASecondExecuteIsPlanNotFoundAndTheJournalHoldsTheBuildId`, `ADeniedAuthorizationInstallsNothingAndKeepsTheStagedCopy`, `AThirdPendingLocalPlanIsBusy` and `OneJournalLinePerRequestAndOutcome`) pass in `test_holonight_packages_checks`; the digest re-check at Execute is `LocalInstallTest.AStagedFileChangedAfterThePreviewIsDigestMismatchAndInstallsNothing` (T-006).

- [x] T-008: Helper D-Bus method `PrepareLocalPlan`, option `install_reason`, protocol version 4 and the helper artifact check
  - REQs: REQ-F-048, REQ-F-058, REQ-F-066, REQ-C-002, REQ-C-003, REQ-C-004
  - Files: `apps/helper/dbus/org.holonight.PackageHelper1.xml`, `apps/helper/HelperAdaptor.{h,cpp}`, `HelperService.{h,cpp}`, `HelperIdentity.h` (version 4), `main.cpp` (`StagingRoots`, `FdStager`, journal), `README.md`, `scripts/check-helper-artifacts.py` (rule A-001 expects `PrepareLocalPlan` with its exact inputs), `tests/helper/helper_local_dbus_test.cpp`, `tests/helper/helper_dbus_test.cpp`, `tests/helper/helper_upgrade_dbus_test.cpp`, `tests/policy/test_helper_artifacts.py`
  - Check: `HelperLocalDbusTest.*` (6 cases with real descriptor passing, among them `AStringPathIsRefusedByTheBusLayerAndNothingIsRead`, `ALockedDatabaseAnswersBusy` and `TheInstallReasonOptionReachesTheEngineAndAnUnknownOptionIsStillRefused`), `HelperBusTest.ProtocolVersionIsFour`, `HelperBusTest.TheIntrospectionListsTheLocalMethodWithADescriptorAndNoPath`, `HelperBusTest.TheIntrospectionAnswersWithTheMembersOfTheInstalledXml` and `HelperUpgradeBusTest.TheXmlDeclaresTheFiveMethodsAndTheTenMinuteTimeout` pass in `test_holonight_package_helper`; `python3 scripts/check-helper-artifacts.py` exits 0 and the fixtures `local-files-as-strings` and `local-method-removed` fire (38 cases pass).

- [x] T-009: Group A gate: helper wording rule and the publishable helper
  - REQs: REQ-C-002, REQ-C-009
  - Files: no production code. The planned `HelperWordingTest` was not added: layering rules H-006 and S-008 already refuse the word in `apps/helper`, `src/transaction` and `src/helper_protocol` (code and comments), so `task layering-check` is the wording gate.
  - Check: `task format-check`, `task tidy`, `task layering-check` (153 cases), `python3 scripts/check-helper-artifacts.py` (38 fixture cases) and `ctest` (1789 tests) exit 0, and `git status -- apps/helper src/transaction src/helper_protocol` lists only files named in T-001 to T-008. The tidy gate also needed clang-tidy 23 fixes in files already committed: `apps/packaged/main.cpp`, `tests/application/source_call_scheduler_test.cpp`, `tests/aur/aur_client_test.cpp`, `tests/helper_client/dbus_systemd_port_test.cpp`, `tests/packaged/packaged_aur_test.cpp`, `tests/packaged/packaged_sources_dbus_test.cpp`, `tests/runtime/test_explore_sources.cpp`.

## Group B — Pure build library

Pure Qt-free and libalpm-free logic in `holonight_packages_build`, plus the two backends adapters (DESIGN 14, B1 and B2). Group B can run beside Group A.

- [ ] T-010: Build domain types, ports, limits, the package-name rule and the target skeleton
  - REQs: REQ-F-004, REQ-F-063, REQ-C-001
  - Files: `src/domain/include/holonight_packages_domain/build_types.h`, `build_ports.h`, `src/domain/src/build_types.cpp`, `src/build/include/holonight_packages_build/build_limits.h`, `src/build/CMakeLists.txt`
  - Check: `BuildTypesTest.PackageNamePatternTable` passes (`../x`, `a;b`, `-x`, a name with a space and an empty name are refused, `tool-git` accepted), `BuildTypesTest.StateNamesRoundTrip` passes in `test_holonight_packages_checks`, and `grep -rn "find_package" src/build/CMakeLists.txt` finds nothing.

- [ ] T-011: `.SRCINFO` parser and host dependency selection
  - REQs: REQ-F-007, REQ-F-015
  - Files: `src/build/include/holonight_packages_build/srcinfo.h`, `src/build/src/srcinfo.cpp`, `tests/build/srcinfo_test.cpp`, `tests/fixtures/builds/*.SRCINFO`
  - Check: `SrcinfoTest.OnlyHostAndCommonArchEntriesAreReturned`, `SrcinfoTest.TheSameNameInTwoKindsGivesBothKinds`, `SrcinfoTest.AKeyWithoutAValueIsInvalid` and `SrcinfoTest.NoPkgnameSectionIsInvalid` pass in `test_holonight_packages_checks`.

- [ ] T-012: Dependency parsing and classification, build-only names and the toolchain plan
  - REQs: REQ-F-008, REQ-F-009, REQ-F-010, REQ-F-012, REQ-F-024
  - Files: `src/build/include/holonight_packages_build/dependency_planning.h`, `toolchain.h`, their sources, `tests/build/dependency_planning_test.cpp`, `tests/build/toolchain_test.cpp`
  - Check: `DependencyPlanningTest.FourClassesAndAProvidesOnlyEntryIsSatisfied`, `DependencyPlanningTest.NoSecondAurLookupIsMade`, `DependencyPlanningTest.OnlyMakeAndCheckDependenciesAreBuildOnly`, `ToolchainTest.ExactlyTheMissingMemberIsOffered` (group and meta-package forms) and `ToolchainTest.AToolchainInstalledMakesNoOffer` pass in `test_holonight_packages_checks`.

- [ ] T-013: Review listing: file order, binary entries, `ls-tree` and raw diff parsers
  - REQs: REQ-F-019, REQ-F-020
  - Files: `src/build/include/holonight_packages_build/review_listing.h`, `src/review_listing.cpp`, `tests/build/review_listing_test.cpp`
  - Check: `ReviewListingTest.InstallPkgbuildSrcinfoThenPathOrder`, `ReviewListingTest.BinaryEntryHasSizeAndSha256AndNoText` and `ReviewListingTest.RawDiffKeepsOnlyTheChangedEntries` pass in `test_holonight_packages_checks`.

- [ ] T-014: Git command builders with the hardened option set
  - REQs: REQ-F-002, REQ-F-003, REQ-F-018, REQ-NF-007
  - Files: `src/build/include/holonight_packages_build/git_commands.h`, `src/git_commands.cpp`, `tests/build/git_commands_test.cpp`
  - Check: `GitCommandsTest.ProductionBaseAndNameGiveTheAurUrl`, `GitCommandsTest.TheLowSpeedOptionsAreInTheCloneCommand` and `GitCommandsTest.FileProtocolIsAddedOnlyForAFileBase` pass in `test_holonight_packages_checks`.

- [ ] T-015: Sandbox command builders: unit properties, `makepkg` configuration, probe command and `systemd-run` failure parsing
  - REQs: REQ-F-026, REQ-F-027, REQ-F-028, REQ-F-029
  - Files: `src/build/include/holonight_packages_build/sandbox_command.h`, `src/sandbox_command.cpp`, `tests/build/sandbox_command_test.cpp`
  - Check: `SandboxCommandTest.EveryNamedPropertyHasAValue` (including `PrivatePIDs=yes`), `SandboxCommandTest.MakepkgHasNoSyncdepsOrInstallOptions`, `SandboxCommandTest.UserConfAndEnvironmentCannotMoveTheOutputs`, `SandboxCommandTest.GnupghomeIsBelowTheBox` and `SandboxCommandTest.UnknownAssignmentMapsToPropertyRejected` pass in `test_holonight_packages_checks`.

- [ ] T-016: Build state machine
  - REQs: REQ-F-063
  - Files: `src/build/include/holonight_packages_build/build_state_machine.h`, `src/build_state_machine.cpp`, `tests/build/build_state_machine_test.cpp`
  - Check: `BuildStateMachineTest.EveryAllowedAndEveryRefusedPair` passes in `test_holonight_packages_checks`, with the rows of DESIGN 4.2 as the allowed set.

- [ ] T-017: Log line splitter, sanitizer and bounded `LogBuffer`
  - REQs: REQ-F-035, REQ-F-061, REQ-NF-003
  - Files: `src/build/include/holonight_packages_build/log_buffer.h`, `src/log_buffer.cpp`, `tests/build/log_buffer_test.cpp`
  - Check: `LogBufferTest.AHundredThousandLinesKeepTheBoundAndCountTheDrops`, `LogBufferTest.TenMibOfOutputKeepsFiveThousandLinesAndOneMiBAndCuts64KiBTo4KiB` and `LogBufferTest.ControlCharactersAndEscapesBecomeSpaces` pass in `test_holonight_packages_checks`.

- [ ] T-018: Reason table with the codes and the display texts
  - REQs: REQ-F-005, REQ-F-013, REQ-F-015, REQ-F-016, REQ-F-032
  - Files: `src/build/include/holonight_packages_build/build_reasons.h`, `src/build_reasons.cpp`, `tests/build/build_reasons_test.cpp`
  - Check: `BuildReasonsTest.EveryReasonHasACodeAndAText` and `BuildReasonsTest.TheSpecTextsAreExact` pass in `test_holonight_packages_checks` (for example "AUR is disabled", "architecture not supported by this package", "not found in the AUR, or removed", "not enough disk space for the build").

- [ ] T-019: `AlpmDependencyOracle` (satisfiers, sync repository, group and meta-package members)
  - REQs: REQ-F-008, REQ-F-014, REQ-F-024
  - Files: `src/backends/include/holonight_packages_backends/alpm_dependency_oracle.h`, `src/backends/src/alpm_dependency_oracle.cpp`, `tests/backends/alpm_dependency_oracle_test.cpp`
  - Check: `AlpmDependencyOracleTest.InstalledProvidesSatisfiesAndSyncHolderGivesItsRepository` and `AlpmDependencyOracleTest.BaseDevelGroupAndMetaPackageGiveTheirMembers` pass in `test_holonight_packages`.

- [ ] T-020: `AlpmInstallStateSource` and `AlpmBuiltPackageReader` (no signature check, rule B-006 applies)
  - REQs: REQ-F-012, REQ-F-039, REQ-F-042
  - Files: `src/backends/include/holonight_packages_backends/alpm_install_state_source.h`, `alpm_built_package_reader.h`, their sources, `tests/backends/alpm_install_state_source_test.cpp`, `tests/backends/alpm_built_package_reader_test.cpp`
  - Check: `AlpmInstallStateSourceTest.ReasonRequiredByAndSiblingsAreRead` and `AlpmBuiltPackageReaderTest.ReadsPkginfoWithoutASignatureCheck` pass in `test_holonight_packages`.

## Group C — Stores

JSON records, artifacts and retention under the state and cache directories (DESIGN 14, C). They need only the Group B types.

- [ ] T-021: `JsonBuildStore`: build records, approval records, state layout and atomic writes
  - REQs: REQ-F-017, REQ-F-021, REQ-F-063, REQ-NF-006, REQ-C-006
  - Files: `src/persistence/include/holonight_packages_persistence/state_locations.h`, `json_build_store.h`, `src/state_locations.cpp`, `src/json_build_store.cpp`, `tests/persistence/json_build_store_test.cpp`
  - Check: `JsonBuildStoreTest.DirectoriesAre0700AndFilesAre0600`, `JsonBuildStoreTest.FailedApprovalWriteLeavesThePreviousFileByteIdentical` and `JsonBuildStoreTest.ApproveWritesOnlyTheApprovalFile` pass in `test_holonight_packages_checks`.

- [ ] T-022: Retention: the 10 newest kept logs and 50 MiB total, record pruning and the approval limit
  - REQs: REQ-F-036, REQ-NF-004
  - Files: `src/persistence/src/json_build_store.cpp` (prune), `tests/persistence/json_build_store_test.cpp`
  - Check: `JsonBuildStoreTest.TwelveBuildsLeaveTenLogsAndTheOldestAreGone`, `JsonBuildStoreTest.EveryLogNameHoldsTheBuildId` and `JsonBuildStoreTest.LogsTotalAtMost50MiBAfterTwelveBuilds` pass in `test_holonight_packages_checks`.

- [ ] T-023: `ArtifactStore`: move-in, SHA-256, 5 GiB total, 16 files, expiry sweep, discard and read-only descriptors
  - REQs: REQ-F-039, REQ-F-043, REQ-F-059, REQ-NF-004
  - Files: `src/persistence/include/holonight_packages_persistence/artifact_store.h`, `src/artifact_store.cpp`, `tests/persistence/artifact_store_test.cpp`
  - Check: `ArtifactStoreTest.AnArtifactSurvivesARestart`, `ArtifactStoreTest.SevenDaysAndOneSecondRemovesFileAndRecord`, `ArtifactStoreTest.TheTotalOver5GibIsRefused` and `ArtifactStoreTest.DiscardDeletesTheFilesAndTheRecord` pass in `test_holonight_packages_checks`.

## Group D — Runner and engine

The first code that spawns processes. It is tested through the fake process runner and fake unit manager before Group E exposes it on the bus (DESIGN 14, D).

- [ ] T-024: `ProcessRunner` port, `QtProcessRunner`, the fake process runner, rules B-002 and B-003
  - REQs: REQ-F-001, REQ-C-001, REQ-C-007
  - Files: `src/build/include/holonight_packages_build/process_runner.h`, `src/build_runner/include/holonight_packages_build_runner/qt_process_runner.h`, `src/build_runner/src/qt_process_runner.cpp`, `src/build_runner/CMakeLists.txt`, `tests/support/fake_process_runner.h`, `tests/builds/qt_process_runner_test.cpp`, `scripts/check-layering.py` (B-002, B-003), `tests/policy/test_layering_policy.py`
  - Check: `QtProcessRunnerTest.KillSendsTermThenKillAndClearsTheEnvironment` passes in `test_holonight_packages_builds`, and the B-002 and B-003 fixtures pass in `tests/policy/test_layering_policy.py`.

- [ ] T-025: `GitRunner` on `file://` fixture repositories
  - REQs: REQ-F-002, REQ-F-016, REQ-F-017, REQ-F-020, REQ-NF-007
  - Files: `src/build_runner/include/holonight_packages_build_runner/git_runner.h`, `src/build_runner/src/git_runner.cpp`, `tests/support/git_fixture.h`, `tests/builds/git_runner_test.cpp`
  - Check: `GitRunnerTest.ClonePinsTheHeadOfAFileFixture`, `GitRunnerTest.TheFirstPinSurvivesAMovingHead`, `GitRunnerTest.AMissingFileRepositoryFailsTheClone`, `GitRunnerTest.AStalledCloneAbortsAfterTheInjectedTimeout` and `GitRunnerTest.TheDiffHoldsTheChangedPkgbuildLines` pass in `test_holonight_packages_builds`.

- [ ] T-026: `SandboxRunner`, `SandboxProbe`, the `UserUnitManager` port and its fake
  - REQs: REQ-F-026, REQ-F-029
  - Files: `src/build_runner/include/holonight_packages_build_runner/sandbox_runner.h`, `sandbox_probe.h`, their sources, `src/build/include/holonight_packages_build/build_ports.h` (`UserUnitManager`), `tests/support/fake_user_unit_manager.h`, `tests/builds/sandbox_probe_test.cpp`
  - Check: `SandboxProbeTest.ARejectedProtectHomeRefusesAndNamesIt`, `SandboxProbeTest.NoNamespacesRefusesWithZeroStarts` and `SandboxProbeTest.AFailedCgroupLimitNamesTheProperty` and `SandboxProbeTest.AVisibleSessionProcessListNamesPrivatePids` (probe code 19) pass in `test_holonight_packages_builds`.

- [ ] T-027: `BuildEngine` plan, part 1: name, AUR switch, lookup, clone, pin, `.SRCINFO`, architecture and repository refusals, intent checks
  - REQs: REQ-F-002, REQ-F-003, REQ-F-004, REQ-F-005, REQ-F-013, REQ-F-014, REQ-F-015, REQ-F-016, REQ-F-052
  - Files: `src/build_runner/include/holonight_packages_build_runner/build_engine.h`, `src/build_runner/src/build_engine.cpp` (plan steps 1 to 4 of DESIGN 5.5), `tests/builds/build_engine_plan_test.cpp`
  - Check: `BuildEnginePlanTest.InvalidNamesAreRefusedBeforeAnyClone`, `BuildEnginePlanTest.DisabledRefusesWithTheTextAndNoRequest`, `BuildEnginePlanTest.DisabledLeavesAurStatusByteIdentical`, `BuildEnginePlanTest.ASyncPackageIsRefusedNamingTheRepository`, `BuildEnginePlanTest.AarchOnlyOnX86IsRefused`, `BuildEnginePlanTest.MissingSrcinfoIsRefusedWithZeroHelperCalls`, `BuildEnginePlanTest.AMissingRepositoryLeavesNoWorkDirectory` and `BuildEnginePlanTest.AForeignInstalledPackageOffersUpdate` pass in `test_holonight_packages_builds`.

- [ ] T-028: `BuildEngine` plan, part 2: dependency classes, unsatisfied refusal, toolchain and busy refusals, review record, approval and rebuild diff
  - REQs: REQ-F-009, REQ-F-010, REQ-F-019, REQ-F-021, REQ-F-033, REQ-F-053, REQ-F-063
  - Files: `src/build_runner/src/build_engine.cpp` (plan steps 5 to 9 and `approve`), `tests/builds/build_engine_plan_test.cpp`
  - Check: `BuildEnginePlanTest.AurOnlyDependencyIsRefusedWithZeroHelperCallsAndUnitStarts`, `BuildEnginePlanTest.TwoUnsatisfiedNamesAreBothReturned`, `BuildEnginePlanTest.ClosingTheReviewWritesNoApproval`, `BuildEnginePlanTest.ApproveWritesOneRecord`, `BuildEnginePlanTest.ARebuildShowsTheNewCommitDiffAndStartsOnlyAfterApproval` and `BuildEnginePlanTest.AWaitingArtifactBlocksOnlyItsOwnPkgbase` pass in `test_holonight_packages_builds`.

- [ ] T-029: `BuildEngine` start: approval gate, work-tree check, dependency check, export, `makepkg.conf`, unit start and build-only record
  - REQs: REQ-F-001, REQ-F-011, REQ-F-012, REQ-F-018, REQ-F-023, REQ-F-026, REQ-F-027, REQ-F-028, REQ-C-006
  - Files: `src/build_runner/src/build_engine.cpp` (start), `scripts/check-layering.py` (B-008 rule), `tests/builds/build_engine_build_test.cpp`
  - Check: `BuildEngineBuildTest.StartWithoutAnApprovalIsRefused`, `BuildEngineBuildTest.AnEditedPkgbuildIsRefusedWithZeroUnitStarts`, `BuildEngineBuildTest.AMovedHeadIsRefused`, `BuildEngineBuildTest.AnUntouchedTreeStarts`, `BuildEngineBuildTest.TwoInstalledBuildOnlyPackagesAreRecorded`, `BuildEngineBuildTest.AFullBuildSpawnsOnlyGitMakepkgAndSystemdRun` and the B-008 fixture pass.

- [ ] T-030: `BuildEngine` completion: log to file and buffer, exit mapping, download failure, output checks and the ready state
  - REQs: REQ-F-017, REQ-F-035, REQ-F-039, REQ-F-040, REQ-NF-004
  - Files: `src/build_runner/src/build_engine.cpp` (steps 4 and 5 of DESIGN 5.5), `tests/builds/build_engine_build_test.cpp`
  - Check: `BuildEngineBuildTest.AnArchMismatchFailsWithNoArtifact`, `BuildEngineBuildTest.AMatchingPackageIsReadyWithTheHash`, `BuildEngineBuildTest.TheDebugPackageIsAllowedAndNotPreselected`, `BuildEngineBuildTest.AGitPackageWithANewPkgverIsAccepted`, `BuildEngineBuildTest.ANonVcsVersionMismatchFails`, `BuildEngineBuildTest.ADownloadErrorKeepsTheApprovalFileByteIdentical` and `BuildEngineBuildTest.NoWorkDirectoryRemainsAfterABuild` pass in `test_holonight_packages_builds`.

- [ ] T-031: `BuildEngine` limits and cancel: timeout, free space at start and during the build, log size, cancel
  - REQs: REQ-F-031, REQ-F-032, REQ-F-034, REQ-F-045
  - Files: `src/build_runner/src/build_engine.cpp` (timer, byte counter, `cancel`), `tests/builds/build_engine_lifecycle_test.cpp`
  - Check: `BuildEngineLifecycleTest.ATimeoutOf200MsFailsWithTimedOutAndStopsTheUnit`, `BuildEngineLifecycleTest.TheProductionTimeoutIsTwoHours`, `BuildEngineLifecycleTest.OneGibFreeRefusesTheStart`, `BuildEngineLifecycleTest.ANoSpaceLineFailsWithDiskSpace`, `BuildEngineLifecycleTest.FiftyOneMibOfLogFailsWithLogTooLarge` and `BuildEngineLifecycleTest.CancelStopsTheUnitOnceAndRemovesTheWorkDirectory` pass in `test_holonight_packages_builds`.

- [ ] T-032: `BuildEngine` recovery after a restart and the one-hour review idle timeout
  - REQs: REQ-F-046, REQ-F-063
  - Files: `src/build_runner/src/build_engine.cpp` (`recover`, idle timer), `tests/builds/build_engine_lifecycle_test.cpp`
  - Check: `BuildEngineLifecycleTest.ARestartFailsABuildingRecordStopsTheUnitAndOffersCleanup`, `BuildEngineLifecycleTest.RestartCancelsPlanningAndReviewingRecordsAndRemovesTheirDirectories` and `BuildEngineLifecycleTest.AReviewWithNoCallForAnHourIsCancelled` pass in `test_holonight_packages_builds`.

- [ ] T-033: `AurService::lookupInfo` on the AUR thread, and the real user-manager tests
  - REQs: REQ-F-010, REQ-F-016, REQ-F-026, REQ-F-030
  - Files: `apps/packaged` AUR service class (`lookupInfo`, sharing the 4a `RequestLimiter`), `tests/builds/real_unit_test.cpp`
  - Check: `PackagedAurTest.LookupInfoAnswersOnTheCallersLoopAndSharesTheLimiter` passes in `test_holonight_packages`, and `RealUnitTest.ShowReportsTheSameValues` and `RealUnitTest.ThePkgbuildCannotReadTheHomeCanary` pass or print a skip reason, and fail when `HOLONIGHT_REQUIRE_USERNS=1` is set and the user manager is missing.

## Group E — Service and protocol

The `org.holonight.Packages1.Builds` interface of `holonight-packaged` and its wiring (DESIGN 14, E). It depends on the Group D engine.

- [ ] T-034: `holonight_packages_builds_protocol`: wire structs, converters, registration and error mapping
  - REQs: REQ-F-063, REQ-F-065, REQ-C-003
  - Files: `src/builds_protocol/CMakeLists.txt`, `src/builds_protocol/BuildsProtocol.{h,cpp}`, `tests/packaged/builds_wire_test.cpp`
  - Check: `BuildsWireTest.SummaryRoundTripsEveryStateName` and `BuildsWireTest.WrongFieldCountDecodesToBadResponse` pass in `test_holonight_packages`.

- [ ] T-035: `org.holonight.Packages1.Builds.xml` and the `BuildsAdaptor` skeleton with the delayed-reply contract
  - REQs: REQ-F-062, REQ-F-065, REQ-C-003
  - Files: `apps/packaged/dbus/org.holonight.Packages1.Builds.xml`, `apps/packaged/BuildsAdaptor.{h,cpp}`, `apps/packaged/BuildsIntrospection.h.in`, `apps/packaged/CMakeLists.txt` (introspection generation)
  - Check: `PackagedBuildsDbusTest.TheIntrospectionEqualsTheRecordedFile`, `PackagedBuildsDbusTest.NoMemberOutsideTheRecordExists` and `BuildsAdaptorTest.DelayedReplyIsSentFromTheCompletion` pass in `test_holonight_packages`.

- [ ] T-036: `BuildsService` core and `BuildHost`: validation, refusals, the single-build rule and Plan, Approve, Start, Cancel, List and Status
  - REQs: REQ-F-003, REQ-F-033, REQ-F-062, REQ-F-063
  - Files: `apps/packaged/BuildsService.{h,cpp}`, `apps/packaged/BuildHost.{h,cpp}` (thread `build`, engine moved to it), `tests/packaged/builds_service_test.cpp`, `tests/packaged/packaged_builds_dbus_test.cpp`
  - Check: `PackagedBuildsDbusTest.AUrlInsteadOfANameIsRefusedWithZeroClones`, `PackagedBuildsDbusTest.ASecondBuildIsRefusedAndTheFirstIsUnchanged`, `PackagedBuildsDbusTest.AWaitingArtifactBlocksOnlyItsOwnPkgbase`, `PackagedBuildsDbusTest.ListAnswersWithinASecondDuringAStalledClone` and `BuildsServiceTest.PlanRepliesFromTheCompletion` pass in `test_holonight_packages`.

- [ ] T-037: Artifact, install and cleanup methods: `GetArtifacts`, `BeginInstall` descriptors, `EndInstall`, `Discard`, `GetCleanup` and `DismissCleanup`
  - REQs: REQ-F-025, REQ-F-044, REQ-F-048, REQ-F-059
  - Files: `apps/packaged/BuildsService.cpp` (artifact and cleanup parts), `apps/packaged/BuildsAdaptor.cpp`
  - Check: `PackagedBuildsDbusTest.DiscardDeletesFileAndRecordAndKeepsTheLog`, `PackagedBuildsDbusTest.BeginInstallReturnsDescriptorsAndNoPath`, `BuildsServiceTest.ExplicitPackagesAndTheToolchainAreNeverInTheCleanupSet` and `BuildsServiceTest.OnlyTheUnrequiredBuildOnlyPackageIsOffered` pass in `test_holonight_packages`.

- [ ] T-038: Log streaming: `StateChanged`, targeted `LogLine` with the token bucket, `Attach` and `Detach`, and disconnect handling
  - REQs: REQ-F-035, REQ-F-037, REQ-F-038, REQ-F-063
  - Files: `apps/packaged/BuildsAdaptor.cpp`, `apps/packaged/BuildsService.cpp`, `tests/packaged/packaged_builds_dbus_test.cpp`
  - Check: `PackagedBuildsDbusTest.OneSignalPerDeliveredLine`, `PackagedBuildsDbusTest.AttachAfterFiftyLinesGetsThemInOrder`, `PackagedBuildsDbusTest.ADisconnectKeepsTheBuildAndStoresTheArtifact` and `PackagedBuildsDbusTest.AGapIsRefilledByAttachAfterSeq` pass in `test_holonight_packages`.

- [ ] T-039: `BuildJournal`, `DBusUserUnitManager` (`StopUnit` and `GetUnit` on the session bus) and rule B-009
  - REQs: REQ-F-001, REQ-F-064
  - Files: `apps/packaged/BuildJournal.{h,cpp}`, `apps/packaged/DBusUserUnitManager.{h,cpp}`, `scripts/check-layering.py` (B-009), `tests/policy/test_layering_policy.py`
  - Check: `BuildEngineLifecycleTest.OneJournalLinePerStateChangeWithIdAndReason` passes in `test_holonight_packages_builds`, the B-009 fixture passes, and a grep of `apps/packaged` for `systemctl` in a process invocation returns no match.

- [ ] T-040: Service wiring: `BuildWiring`, recovery at start, `build_unavailable`, `main.cpp`, CMake and install lines, `Count` untouched and the one-directory footprint
  - REQs: REQ-F-046, REQ-F-060, REQ-C-001, REQ-C-006
  - Files: `apps/packaged/BuildWiring.{h,cpp}`, `apps/packaged/main.cpp`, `apps/packaged/PackagedConfig.{h,cpp}`, `apps/packaged/CMakeLists.txt`
  - Check: `PackagedBuildsDbusTest.CountAndTheUpgradeIgnoreAReadyArtifactAndAnAurUpdate`, `PackagedBuildsDbusTest.AFullRunInATempHomeCreatesOnlyTheFourKindsOfEntries` and `BuildEngineLifecycleTest.ARestartFailsABuildingRecord...` (through `BuildHost::recover`) pass, and `task build` exits 0.

- [ ] T-041: AUR descriptor texts, `can_install` true while enabled, and the `Sources.xml` comment
  - REQs: REQ-F-022, REQ-C-003
  - Files: `src/backends/src/aur_source.cpp`, `src/backends/include/holonight_packages_backends/aur_source.h`, `apps/packaged/dbus/org.holonight.Packages1.Sources.xml` (comment), the Phase 4a tests that compare the old texts
  - Check: `AurSourceTest.TheNoticeStatesTheFourFacts` and `AurSourceTest.DescriptorCarriesCanInstallTrueWhileEnabled` pass in `test_holonight_packages_aur`, and `PackagedSourcesDbusTest.ListSourcesReturnsRepositoriesAndAurWithTrustAndNoInstall` is updated in this change and passes.

## Group F — GUI data layer

Application-side state machine, the D-Bus client, the helper plan path and the models, with no QML (DESIGN 14, F). It consumes the Group A wire and the Group E service through ports and fakes.

- [ ] T-042: `BuildPipelinePort`, the fake client, and `BuildFlow` part 1: toolchain offer, trust notice, plan, review and approval
  - REQs: REQ-F-021, REQ-F-022, REQ-F-024
  - Files: `src/domain/include/holonight_packages_domain/build_pipeline.h`, `tests/support/fake_builds_client.h`, `src/application/include/holonight_packages_application/build_flow.h`, `src/application/src/build_flow.cpp`, `tests/application/build_flow_test.cpp`
  - Check: `BuildFlowTest.ToolchainOfferComesBeforeTheNotice`, `BuildFlowTest.NoticeComesBeforePlanAndReview` and `BuildFlowTest.ClosingTheReviewCallsCancelAndApprovesNothing` pass in `test_holonight_packages_checks`.

- [ ] T-043: `BuildFlow` part 2: plan (a) after approval, start, ready, staging, plan (b) outcomes, cleanup, reattach and the older helper
  - REQs: REQ-F-011, REQ-F-038, REQ-F-041, REQ-F-044, REQ-F-054, REQ-F-057, REQ-F-058, REQ-F-067, REQ-C-005, REQ-NF-002
  - Files: `src/application/src/build_flow.cpp`, `tests/application/build_flow_test.cpp`
  - Check: `BuildFlowTest.PlanAIsOfferedOnlyAfterApproval`, `BuildFlowTest.AFailedPlanADoesNotStartTheUnit`, `BuildFlowTest.NoPlanAWhenEverythingIsInstalled`, `BuildFlowTest.CancellingTheSelectionMakesZeroHelperCalls`, `BuildFlowTest.NoRemoveCallBeforeTheConfirmation`, `BuildFlowTest.BusyKeepsTheArtifactAndSendsNoSecondExecute`, `BuildFlowTest.AnOlderHelperRecordsZeroPlanBCalls`, `BuildFlowTest.AnOlderHelperKeepsPlanAAndRepositoryInstallsWorking`, `BuildFlowTest.PlanBHoldsOnlyTheSelectedFiles` and `BuildFlowTest.ATimeoutIsUnknownNotFailed` pass in `test_holonight_packages_checks`.

- [ ] T-044: `DBusBuildsClient` with asynchronous calls, the three timeout classes and owner tracking; rules B-001 and B-004 and the GUI link ctest
  - REQs: REQ-F-006, REQ-F-065, REQ-F-068, REQ-NF-001, REQ-NF-002
  - Files: `apps/packages/app/DBusBuildsClient.{h,cpp}`, `apps/packages/app/CMakeLists.txt`, `scripts/check-layering.py` (B-001, B-004), `tests/apps/dbus_builds_client_test.cpp`, `tests/policy/test_layering_policy.py`
  - Check: `DBusBuildsClientTest.ASilentServiceKeepsTheLoopWithin100Ms`, `DBusBuildsClientTest.TheThreeTimeoutClassesHaveTheirValues`, `DBusBuildsClientTest.ASlowInstallReplyIsNotATimeout` pass in `test_holonight_packages`, and `ctest -R build_runner_not_in_gui` passes.

- [ ] T-045: `DBusTransactionService` `PrepareLocalPlan` and the `install_reason` option, `TransactionController::requestPlan`, rules U-001, T-001 and B-005
  - REQs: REQ-F-047, REQ-F-048, REQ-C-005
  - Files: `apps/packages/app/DBusTransactionService.{h,cpp}`, `apps/packages/app/HelperWire.{h,cpp}`, `apps/packages/app/TransactionController.{h,cpp}`, `scripts/check-layering.py` (U-001, T-001 amended; B-005), `tests/policy/test_layering_policy.py`, `tests/apps/dbus_transaction_service_test.cpp`
  - Check: `DBusTransactionServiceTest.PlanASendsTheOption`, `DBusTransactionServiceTest.PlanBSendsDescriptorsAndNoPath` and `DBusTransactionServiceTest.OlderHelperPlanAHasNoOption` pass in `test_holonight_packages`, and `task layering-check` passes with the amended U-001 and T-001 rules.

- [ ] T-046: Models: `ReviewFileModel`, `BuildLogModel` (gap refill and dropped marker) and `BuildOutputModel` (selection)
  - REQs: REQ-F-019, REQ-F-035, REQ-F-038, REQ-F-041, REQ-F-061, REQ-NF-003
  - Files: `apps/packages/app/ReviewFileModel.{h,cpp}`, `apps/packages/app/BuildLogModel.{h,cpp}`, `apps/packages/app/BuildOutputModel.{h,cpp}`, `apps/packages/app/CMakeLists.txt`, `tests/apps/review_file_model_test.cpp`, `tests/apps/build_log_model_test.cpp`, `tests/apps/build_output_model_test.cpp`
  - Check: `ReviewFileModelTest.KeepsServiceOrder`, `BuildLogModelTest.GapIsRefilledByAttachAfterSeq`, `BuildLogModelTest.DroppedLinesGiveTheEarlierLinesText` and `BuildOutputModelTest.SplitPackageOutputsPreselectOnlyTheRequestedOne` pass in `test_holonight_packages`.

- [ ] T-047: `BuildsController`, the update and rebuild intents, the helper-version gate, the indicator state, `ExternalUpdatesModel` action role and `PackagesApplication` wiring
  - REQs: REQ-F-042, REQ-F-052, REQ-F-053, REQ-F-060, REQ-F-067
  - Files: `apps/packages/app/BuildsController.{h,cpp}`, `apps/packages/app/ExternalUpdatesModel.{h,cpp}`, `apps/packages/app/PackagesApplication.{h,cpp}`, `apps/packages/app/CMakeLists.txt`, `tests/apps/builds_controller_test.cpp`, `tests/apps/external_updates_model_test.cpp`
  - Check: `BuildsControllerTest.InstalledSiblingsArePreCheckedAndSentInOnePlan`, `BuildsControllerTest.UpdateAndRebuildIntentsFollowTheAurStatus`, `BuildsControllerTest.AnOlderHelperDisablesTheInstallControl` and `ExternalUpdatesModelTest.InstalledNewerAndAnUpdateActionAreAbsent` pass in `test_holonight_packages`.

## Group G — QML and runtime acceptance

The presentation in `qml/builds` and the actions on the Explore, Installed and Updates pages (DESIGN 14, G). Every UI task runs the dual-style runtime tests with `MockPackageSource` and no pointer or focus input.

- [ ] T-048: `qml/builds` container, the toolchain offer and the trust notice pages; rule B-007
  - REQs: REQ-F-022, REQ-F-024, REQ-F-061, REQ-C-010
  - Files: `qml/builds/BuildDialog.qml`, `qml/builds/BuildToolchainPage.qml`, `qml/builds/BuildNoticePage.qml`, `scripts/check-layering.py` (B-007, S-007 path), `tests/runtime/runtime_builds.h`, `tests/runtime/test_builds_flow.cpp`
  - Check: `RuntimeBuildsFlow.TheToolchainOfferNamesGitInBothStyles` and `RuntimeBuildsFlow.TheNoticeShowsBeforeTheReviewAndInTheConfirmation` pass in `runtime_controls_Holonight` and `runtime_controls_Fusion`, and the B-007 fixture passes.

- [ ] T-049: Review pages: file list in service order, diff first for updates, the on-demand full text, plain text for binary and markup
  - REQs: REQ-F-019, REQ-F-020, REQ-F-061
  - Files: `qml/builds/BuildReviewPage.qml`, `qml/builds/ReviewFileList.qml`, `qml/builds/ReviewTextView.qml`, `tests/runtime/test_builds_review.cpp`
  - Check: `RuntimeBuildsReview.TheFirstEntriesAndTheBinaryLineShowInBothStyles`, `RuntimeBuildsReview.MarkupIsShownLiterally` and `RuntimeBuildsReview.ADiffReviewShowsTheChangedFileFirst` pass in both styles.

- [ ] T-050: Progress and log pages: the bounded log view, reattach with earlier lines, scroll behaviour and the cancel action
  - REQs: REQ-F-035, REQ-F-038, REQ-F-045
  - Files: `qml/builds/BuildProgressPage.qml`, `qml/builds/BuildLogView.qml`, `tests/runtime/test_builds_flow.cpp`
  - Check: `RuntimeBuildsFlow.TheEarlierLinesShowAboveTheLiveLines` and `RuntimeBuildsFlow.TheLogKeepsItsScrollPositionUnlessAtTheEnd` pass in both styles.

- [ ] T-051: Ready, confirmation and result pages: selection, file list with versions and notice, not-authorized, busy and helper-too-old texts
  - REQs: REQ-F-041, REQ-F-054, REQ-F-057, REQ-F-058, REQ-F-067
  - Files: `qml/builds/BuildReadyPage.qml`, `qml/builds/BuildOutputRow.qml`, `qml/builds/BuildResultPage.qml`, `tests/runtime/test_builds_flow.cpp`
  - Check: `RuntimeBuildsFlow.ASplitPackageListsBothWithTheRequestedOnePreselected`, `RuntimeBuildsFlow.TheConfirmationShowsFilesVersionAndNotice`, `RuntimeBuildsFlow.NotAuthorizedKeepsTheArtifactAndOffersRetry` and `RuntimeBuildsFlow.AnOlderHelperDisablesInstallWithTheText` pass in both styles.

- [ ] T-052: Cleanup offer, planning and refusal page, `BuildIndicator` and the `WorkspaceWindow` wiring
  - REQs: REQ-F-033, REQ-F-044, REQ-F-045, REQ-F-046
  - Files: `qml/builds/BuildCleanupPage.qml`, `qml/builds/BuildPlanningPage.qml`, `qml/builds/BuildIndicator.qml`, `qml/workspace/WorkspaceWindow.qml`, `tests/runtime/test_builds_flow.cpp`
  - Check: `RuntimeBuildsFlow.TheCleanupOfferShowsAfterACancel`, `RuntimeBuildsFlow.TheFailedStateAndTheOfferShowAfterARestart` and `RuntimeBuildsFlow.ARefusalShowsItsReasonAndTheDependencyList` pass in both styles.

- [ ] T-053: Build actions on the Explore, Installed and Updates pages, and the S-006 amendment
  - REQs: REQ-F-052, REQ-F-053
  - Files: `qml/explore/ExploreRemoteDetails.qml`, `qml/updates/ExternalUpdateGroups.qml`, `qml/packages/ForeignStatusSection.qml`, `scripts/check-layering.py` (S-006 amended), `tests/runtime/test_builds_actions.cpp`, the Phase 4a `RuntimeExploreSources.NoInstallActionAndTheInstallNoteIsShown` expectations
  - Check: `RuntimeBuildsActions.UpdateShowsForAurUpdateOnlyInBothStyles`, `RuntimeBuildsActions.RebuildShowsForDevelopmentOnly` pass in both styles, the updated 4a test passes, and the S-006 fixture passes.

- [ ] T-054: QML lint, policy fixtures and the dual-style runtime gate for the build UI, with no pointer or focus input
  - REQs: REQ-C-008, REQ-C-010
  - Files: `tests/runtime/runtime_builds.h`, `tests/runtime/test_builds_*.cpp`, `tests/policy`
  - Check: `task qml-lint` exits 0, `grep -rn "QTest::mouseClick\|QTest::keyClick\|forceActiveFocus" tests/runtime` finds no match in the new files, and the `RuntimeBuilds*` suites pass in `runtime_controls_Holonight` and `runtime_controls_Fusion`.

## Group H — Policy, documentation and release

Last group: the remaining policy fixtures, traceability, documentation and the gates (DESIGN 14, H). The final three tasks are the user and README documentation, `task check` with `task check:integration`, and the VM gate.

- [ ] T-055: Policy fixture completeness for rules B-001 to B-009, rule C-001 and the helper wording
  - REQs: REQ-F-068, REQ-C-001
  - Files: `scripts/check-layering.py`, `tests/policy/test_layering_policy.py`, `tests/policy/test_build_policy.py`
  - Check: `python3 -m unittest tests/policy/test_layering_policy.py` passes with a fixture for each of B-001 to B-009, `BuildPolicyTest.NoNewFindPackageComponentAndNoLibgit2` passes, and `task layering-check` exits 0.

- [ ] T-056: Traceability test and the format, tidy and layering gate over the whole change
  - REQs: REQ-C-009, REQ-C-011
  - Files: the `BuildPolicyTest.EveryRequirementHasATestInTheDesign` case (parses DESIGN 10.4 against the SPEC IDs), `tests/policy/test_build_policy.py`
  - Check: `BuildPolicyTest.EveryRequirementHasATestInTheDesign` passes, and `task format-check`, `task tidy` and `task layering-check` each exit 0 with no diagnostics.

- [ ] T-057: User and README documentation: `apps/packages/README.md`, `apps/helper/README.md`, the user guide, and the process-boundary paragraph of the component `AGENTS.md`
  - REQs: REQ-C-012, REQ-F-022, REQ-F-029, REQ-F-044
  - Files: `apps/packages/README.md`, `apps/helper/README.md`, `README.md`, `AGENTS.md` (this repository; the umbrella `AGENTS.md` is changed from an umbrella-root session), `tests/policy/test_build_docs.py`
  - Check: `python3 -m unittest tests/policy/test_build_docs.py` passes, and it finds the new method name, the polkit action `org.holonight.packages.install-local`, the words "no network access" in `apps/helper/README.md`, the trust notice text and the words "review" and "cleanup" in the user guide, and plan (a), the cleanup and the toolchain plan in `AGENTS.md`.

- [ ] T-058: `task check` and `task check:integration` on the change commit
  - REQs: REQ-C-013, REQ-C-007
  - Files: build logs under the ignored build directory only
  - Check: `task check` and `task check:integration` exit 0 offline on the change commit, and their logs are in the ignored build directory.

- [ ] T-059: VM gate on an installed hardened unit, with dated results recorded in both READMEs
  - REQs: REQ-C-013, REQ-F-026, REQ-F-030, REQ-F-047
  - Files: `apps/packages/README.md`, `apps/helper/README.md`; a live helper install only through `./scripts/install.sh holonight-pkg-manager` from the umbrella checkout (AGENTS.md)
  - Check: both READMEs hold one dated result line for each step (install, update, `-git` rebuild, split output, cancel, cleanup, `$HOME` canary with the canary result, and the final OQ-B4 values), and `systemctl --user show` of the built unit shows the values of REQ-F-026.
