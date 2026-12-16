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

- [x] T-010: Build domain types, ports, limits, the package-name rule and the target skeleton
  - REQs: REQ-F-004, REQ-F-063, REQ-C-001
  - Files: `src/domain/include/holonight_packages_domain/build_types.h`, `build_ports.h`, `src/domain/src/build_types.cpp`, `src/build/include/holonight_packages_build/build_limits.h`, `src/build/CMakeLists.txt`
  - Check: `BuildTypesTest.PackageNamePatternTable` passes (`../x`, `a;b`, `-x`, a name with a space and an empty name are refused, `tool-git` accepted), `BuildTypesTest.StateNamesRoundTrip` passes in `test_holonight_packages_checks`, and `grep -rn "find_package" src/build/CMakeLists.txt` finds nothing.
  - Done: also `build_ports.cpp` (port destructors), `isValidBuildRef`, `isValidCommitId`, name tables for every enum; the ports `BuildStore`, `UserUnitManager` and `BuildJournal` named in DESIGN 3.2 are added with their consumers (groups C and D). Tests: `BuildTypesTest.*` (4).

- [x] T-011: `.SRCINFO` parser and host dependency selection
  - REQs: REQ-F-007, REQ-F-015
  - Files: `src/build/include/holonight_packages_build/srcinfo.h`, `src/build/src/srcinfo.cpp`, `tests/build/srcinfo_test.cpp`, `tests/fixtures/builds/*.SRCINFO`
  - Check: `SrcinfoTest.OnlyHostAndCommonArchEntriesAreReturned`, `SrcinfoTest.TheSameNameInTwoKindsGivesBothKinds`, `SrcinfoTest.AKeyWithoutAValueIsInvalid` and `SrcinfoTest.NoPkgnameSectionIsInvalid` pass in `test_holonight_packages_checks`.
  - Done: fixtures are inline in the test (no `tests/fixtures/builds` files yet). Also `supportsArchitecture()`, `Srcinfo::fullVersion()`, `packageValues()`. Tests: `SrcinfoTest.*` (5).

- [x] T-012: Dependency parsing and classification, build-only names and the toolchain plan
  - REQs: REQ-F-008, REQ-F-009, REQ-F-010, REQ-F-012, REQ-F-024
  - Files: `src/build/include/holonight_packages_build/dependency_planning.h`, `toolchain.h`, their sources, `tests/build/dependency_planning_test.cpp`, `tests/build/toolchain_test.cpp`
  - Check: `DependencyPlanningTest.FourClassesAndAProvidesOnlyEntryIsSatisfied`, `DependencyPlanningTest.NoSecondAurLookupIsMade`, `DependencyPlanningTest.OnlyMakeAndCheckDependenciesAreBuildOnly`, `ToolchainTest.ExactlyTheMissingMemberIsOffered` (group and meta-package forms) and `ToolchainTest.AToolchainInstalledMakesNoOffer` pass in `test_holonight_packages_checks`.
  - Done: the AUR batch is split into `namesNeedingAurLookup()` (asked once) and `planDependencies(entries, self, oracle, aurNames)`; `selfNames()` gives the Self class. Fake: `tests/support/fake_dependency_oracle.h`. Tests: `DependencyPlanningTest.*` (5), `ToolchainTest.*` (3, including `AnUnknownBaseDevelIsOfferedByName`).

- [x] T-013: Review listing: file order, binary entries, `ls-tree` and raw diff parsers
  - REQs: REQ-F-019, REQ-F-020
  - Files: `src/build/include/holonight_packages_build/review_listing.h`, `src/review_listing.cpp`, `tests/build/review_listing_test.cpp`
  - Check: `ReviewListingTest.InstallPkgbuildSrcinfoThenPathOrder`, `ReviewListingTest.BinaryEntryHasSizeAndSha256AndNoText` and `ReviewListingTest.RawDiffKeepsOnlyTheChangedEntries` pass in `test_holonight_packages_checks`.
  - Done: the diff command needs `--no-abbrev` (git abbreviates raw object ids otherwise; verified 2026-12-06); `isRegularBlob()` marks symbolic links and submodules as Other. Tests: `ReviewListingTest.*` (3).

- [x] T-014: Git command builders with the hardened option set
  - REQs: REQ-F-002, REQ-F-003, REQ-F-018, REQ-NF-007
  - Files: `src/build/include/holonight_packages_build/git_commands.h`, `src/git_commands.cpp`, `tests/build/git_commands_test.cpp`
  - Check: `GitCommandsTest.ProductionBaseAndNameGiveTheAurUrl`, `GitCommandsTest.TheLowSpeedOptionsAreInTheCloneCommand` and `GitCommandsTest.FileProtocolIsAddedOnlyForAFileBase` pass in `test_holonight_packages_checks`.
  - Done: `http://127.0.0.1` is allowed only with a port or path directly after the address. Tests: `GitCommandsTest.*` (4).

- [x] T-015: Sandbox command builders: unit properties, `makepkg` configuration, probe command and `systemd-run` failure parsing
  - REQs: REQ-F-026, REQ-F-027, REQ-F-028, REQ-F-029
  - Files: `src/build/include/holonight_packages_build/sandbox_command.h`, `src/sandbox_command.cpp`, `tests/build/sandbox_command_test.cpp`
  - Check: `SandboxCommandTest.EveryNamedPropertyHasAValue` (including `PrivatePIDs=yes`), `SandboxCommandTest.MakepkgHasNoSyncdepsOrInstallOptions`, `SandboxCommandTest.UserConfAndEnvironmentCannotMoveTheOutputs`, `SandboxCommandTest.GnupghomeIsBelowTheBox` and `SandboxCommandTest.UnknownAssignmentMapsToPropertyRejected` pass in `test_holonight_packages_checks`.
  - Done: `probeExitFailure()` maps the probe codes; `parseSystemdRunFailure()` matches its phrases only at a line start, because makepkg output shares the stream. `MemoryMax` is written in bytes (8589934592). Tests: `SandboxCommandTest.*` (6).

- [x] T-016: Build state machine
  - REQs: REQ-F-063
  - Files: `src/build/include/holonight_packages_build/build_state_machine.h`, `src/build_state_machine.cpp`, `tests/build/build_state_machine_test.cpp`
  - Check: `BuildStateMachineTest.EveryAllowedAndEveryRefusedPair` passes in `test_holonight_packages_checks`, with the rows of DESIGN 4.2 as the allowed set.
  - Done: `transition()` also sets `ended_at` once (Ready or final) and `last_activity_at`. Tests: `BuildStateMachineTest.*` (2).

- [x] T-017: Log line splitter, sanitizer and bounded `LogBuffer`
  - REQs: REQ-F-035, REQ-F-061, REQ-NF-003
  - Files: `src/build/include/holonight_packages_build/log_buffer.h`, `src/log_buffer.cpp`, `tests/build/log_buffer_test.cpp`
  - Check: `LogBufferTest.AHundredThousandLinesKeepTheBoundAndCountTheDrops`, `LogBufferTest.TenMibOfOutputKeepsFiveThousandLinesAndOneMiBAndCuts64KiBTo4KiB` and `LogBufferTest.ControlCharactersAndEscapesBecomeSpaces` pass in `test_holonight_packages_checks`.
  - Done: C1 control characters and OSC/CSI escapes are removed too. Tests: `LogBufferTest.*` (4).

- [x] T-018: Reason table with the codes and the display texts
  - REQs: REQ-F-005, REQ-F-013, REQ-F-015, REQ-F-016, REQ-F-032
  - Files: `src/build/include/holonight_packages_build/build_reasons.h`, `src/build_reasons.cpp`, `tests/build/build_reasons_test.cpp`
  - Check: `BuildReasonsTest.EveryReasonHasACodeAndAText` and `BuildReasonsTest.TheSpecTextsAreExact` pass in `test_holonight_packages_checks` (for example "AUR is disabled", "architecture not supported by this package", "not found in the AUR, or removed", "not enough disk space for the build").
  - Done: texts follow DESIGN 8 (capital first letter); the test compares the SPEC phrases ignoring the case of the first letter. Tests: `BuildReasonsTest.*` (3).

- [x] T-019: `AlpmDependencyOracle` (satisfiers, sync repository, group and meta-package members)
  - REQs: REQ-F-008, REQ-F-014, REQ-F-024
  - Files: `src/backends/include/holonight_packages_backends/alpm_dependency_oracle.h`, `src/backends/src/alpm_dependency_oracle.cpp`, `tests/backends/alpm_dependency_oracle_test.cpp`
  - Check: `AlpmDependencyOracleTest.InstalledProvidesSatisfiesAndSyncHolderGivesItsRepository` and `AlpmDependencyOracleTest.BaseDevelGroupAndMetaPackageGiveTheirMembers` pass in `test_holonight_packages`.
  - Done: tests run in the new executable `test_holonight_build_backends` (it links the fixture-world support library, which `test_holonight_packages` does not). `refresh()` renews the local database handle. Tests: `AlpmDependencyOracleTest.*` (2).

- [x] T-020: `AlpmInstallStateSource` and `AlpmBuiltPackageReader` (no signature check, rule B-006 applies)
  - REQs: REQ-F-012, REQ-F-039, REQ-F-042
  - Files: `src/backends/include/holonight_packages_backends/alpm_install_state_source.h`, `alpm_built_package_reader.h`, their sources, `tests/backends/alpm_install_state_source_test.cpp`, `tests/backends/alpm_built_package_reader_test.cpp`
  - Check: `AlpmInstallStateSourceTest.ReasonRequiredByAndSiblingsAreRead` and `AlpmBuiltPackageReaderTest.ReadsPkginfoWithoutASignatureCheck` pass in `test_holonight_packages`.
  - Done: `AlpmBuiltPackageReader(root, dbpath)` opens a read-only handle over the configured database (no scratch directory); the fixture `PackageSpec::base` now also reaches the local `%BASE%`. Tests in `test_holonight_build_backends`: `AlpmInstallStateSourceTest.*`, `AlpmBuiltPackageReaderTest.*`.

## Group C — Stores

JSON records, artifacts and retention under the state and cache directories (DESIGN 14, C). They need only the Group B types.

- [x] T-021: `JsonBuildStore`: build records, approval records, state layout and atomic writes
  - REQs: REQ-F-017, REQ-F-021, REQ-F-063, REQ-NF-006, REQ-C-006
  - Files: `src/persistence/include/holonight_packages_persistence/state_locations.h`, `json_build_store.h`, `src/state_locations.cpp`, `src/json_build_store.cpp`, `tests/persistence/json_build_store_test.cpp`
  - Check: `JsonBuildStoreTest.DirectoriesAre0700AndFilesAre0600`, `JsonBuildStoreTest.FailedApprovalWriteLeavesThePreviousFileByteIdentical` and `JsonBuildStoreTest.ApproveWritesOnlyTheApprovalFile` pass in `test_holonight_packages_checks`.
  - Done: new STATIC target `holonight_packages_build_store` (domain, snapshot store for `EnvLookup`, Qt Core; atomic file private). The `BuildStore` port is in `build_ports.h`; `createLog()` makes the 0600 log file. `ensurePrivateDirectory()` refuses a link or a directory of another user and restricts an existing one to 0700. Retention numbers are `BuildStoreLimits` (the engine maps `BuildLimits` onto it, so the store does not link the build library). Tests: `JsonBuildStoreTest.*` (6 for T-021), `StateLocationsTest.StateDirFollowsXdgThenHome`.

- [x] T-022: Retention: the 10 newest kept logs and 50 MiB total, record pruning and the approval limit
  - REQs: REQ-F-036, REQ-NF-004
  - Files: `src/persistence/src/json_build_store.cpp` (prune), `tests/persistence/json_build_store_test.cpp`
  - Check: `JsonBuildStoreTest.TwelveBuildsLeaveTenLogsAndTheOldestAreGone`, `JsonBuildStoreTest.EveryLogNameHoldsTheBuildId` and `JsonBuildStoreTest.LogsTotalAtMost50MiBAfterTwelveBuilds` pass in `test_holonight_packages_checks`.
  - Done: logs of active builds are never deleted; records are kept for every non-final build plus the 10 newest final ones; a log without a record ranks oldest. Extra test: `JsonBuildStoreTest.PruningNeverTouchesARunningReadyOrInstallingBuild`.

- [x] T-023: `ArtifactStore`: move-in, SHA-256, 5 GiB total, 16 files, expiry sweep, discard and read-only descriptors
  - REQs: REQ-F-039, REQ-F-043, REQ-F-059, REQ-NF-004
  - Files: `src/persistence/include/holonight_packages_persistence/artifact_store.h`, `src/artifact_store.cpp`, `tests/persistence/artifact_store_test.cpp`
  - Check: `ArtifactStoreTest.AnArtifactSurvivesARestart`, `ArtifactStoreTest.SevenDaysAndOneSecondRemovesFileAndRecord`, `ArtifactStoreTest.TheTotalOver5GibIsRefused` and `ArtifactStoreTest.DiscardDeletesTheFilesAndTheRecord` pass in `test_holonight_packages_checks`.
  - Done: `moveIn()` refuses (before moving anything) a link or special file, more than 16 files, a duplicate name and a total over 5 GiB (`MoveInError`); it hashes through the opened descriptor and sets 0600. `commit()` writes `artifact.json`; `sweep(now, keep)` also removes a directory without a record unless its build is in `keep`; `open()` returns a move-only `ReadOnlyFile`. Extra tests: `ArtifactStoreTest.ASweepRemovesADirectoryWithoutARecordUnlessItIsKept`, `.LinksSpecialFilesAndTooManyFilesAreRefused`, `.TheReaderRejectsSeparatorsDuplicatesAndSizeChanges`, `.OpenGivesAReadOnlyDescriptorOfAKeptFile`.

## Group D — Runner and engine

The first code that spawns processes. It is tested through the fake process runner and fake unit manager before Group E exposes it on the bus (DESIGN 14, D).

- [x] T-024: `ProcessRunner` port, `QtProcessRunner`, the fake process runner, rules B-002 and B-003
  - REQs: REQ-F-001, REQ-C-001, REQ-C-007
  - Files: `src/build/include/holonight_packages_build/process_runner.h`, `src/build_runner/include/holonight_packages_build_runner/qt_process_runner.h`, `src/build_runner/src/qt_process_runner.cpp`, `src/build_runner/CMakeLists.txt`, `tests/support/fake_process_runner.h`, `tests/builds/qt_process_runner_test.cpp`, `scripts/check-layering.py` (B-002, B-003), `tests/policy/test_layering_policy.py`
  - Check: `QtProcessRunnerTest.KillSendsTermThenKillAndClearsTheEnvironment` passes in `test_holonight_packages_builds`, and the B-002 and B-003 fixtures pass in `tests/policy/test_layering_policy.py`.
  - Done: `ProcessSpec`/`ProcessResult`/`RunOptions` and the `ProcessRunner` port (`run` blocking, `start` asynchronous, thread-safe `interrupt()` that only sets a flag, never kills a PID) are in `src/build`. `QtProcessRunner` starts every process with an empty environment and stdin from the null device; a stop is TERM, a 5 s grace, then KILL. B-002 matches `QProcess`, `popen`, `exec*`, `fork`, `posix_spawn` and a `system(` call with an argument (deviation: not `QLocale::system()` or prose), outside `qt_process_runner.cpp`. B-003 matches the quoted program names. Tests: `QtProcessRunnerTest.*` (2).

- [x] T-025: `GitRunner` on `file://` fixture repositories
  - REQs: REQ-F-002, REQ-F-016, REQ-F-017, REQ-F-020, REQ-NF-007
  - Files: `src/build_runner/include/holonight_packages_build_runner/git_runner.h`, `src/build_runner/src/git_runner.cpp`, `tests/support/git_fixture.h`, `tests/builds/git_runner_test.cpp`
  - Check: `GitRunnerTest.ClonePinsTheHeadOfAFileFixture`, `GitRunnerTest.TheFirstPinSurvivesAMovingHead`, `GitRunnerTest.AMissingFileRepositoryFailsTheClone`, `GitRunnerTest.AStalledCloneAbortsAfterTheInjectedTimeout` and `GitRunnerTest.TheDiffHoldsTheChangedPkgbuildLines` pass in `test_holonight_packages_builds`.
  - Done: `GitRunner` runs `git_commands` with the injected timeout and caps: `clone` (the "not found" phrases give `NotFound`), `pin`, `hasCommit`, `listTree`, `readBlob`, `hashBlob`, `rawDiff`, `fileDiff`, `exportTree`, `treeMatches` (HEAD equals the commit and the porcelain status is empty). `GitFixture` commits real `file://` repositories with a fixed environment. Tests: `GitRunnerTest.*` (6, also `TheExportedTreeMatchesUntilItIsEdited`).

- [x] T-026: `SandboxRunner`, `SandboxProbe`, the `UserUnitManager` port and its fake
  - REQs: REQ-F-026, REQ-F-029
  - Files: `src/build_runner/include/holonight_packages_build_runner/sandbox_runner.h`, `sandbox_probe.h`, their sources, `src/build/include/holonight_packages_build/build_ports.h` (`UserUnitManager`), `tests/support/fake_user_unit_manager.h`, `tests/builds/sandbox_probe_test.cpp`
  - Check: `SandboxProbeTest.ARejectedProtectHomeRefusesAndNamesIt`, `SandboxProbeTest.NoNamespacesRefusesWithZeroStarts` and `SandboxProbeTest.AFailedCgroupLimitNamesTheProperty` and `SandboxProbeTest.AVisibleSessionProcessListNamesPrivatePids` (probe code 19) pass in `test_holonight_packages_builds`.
  - Done: Deviation: the `UserUnitManager` port is in the domain `build_ports.h` (with the other ports), not in `src/build`. `SandboxRunner` names the unit `holonight-build-<id>` and starts it with merged channels; the `systemd-run` client gets `SandboxClient::environment` (PATH, XDG_RUNTIME_DIR, DBUS_SESSION_BUS_ADDRESS), the unit only the `env -i` allow-list. `SandboxProbe` caches its result for `probe_cache`, stops a probe that timed out, and checks a host `/tmp` marker for PrivateTmp. Tests: `SandboxProbeTest.*` (5).

- [x] T-027: `BuildEngine` plan, part 1: name, AUR switch, lookup, clone, pin, `.SRCINFO`, architecture and repository refusals, intent checks
  - REQs: REQ-F-002, REQ-F-003, REQ-F-004, REQ-F-005, REQ-F-013, REQ-F-014, REQ-F-015, REQ-F-016, REQ-F-052
  - Files: `src/build_runner/include/holonight_packages_build_runner/build_engine.h`, `src/build_runner/src/build_engine.cpp` (plan steps 1 to 4 of DESIGN 5.5), `tests/builds/build_engine_plan_test.cpp`
  - Check: `BuildEnginePlanTest.InvalidNamesAreRefusedBeforeAnyClone`, `BuildEnginePlanTest.DisabledRefusesWithTheTextAndNoRequest`, `BuildEnginePlanTest.DisabledLeavesAurStatusByteIdentical`, `BuildEnginePlanTest.ASyncPackageIsRefusedNamingTheRepository`, `BuildEnginePlanTest.AarchOnlyOnX86IsRefused`, `BuildEnginePlanTest.MissingSrcinfoIsRefusedWithZeroHelperCalls`, `BuildEnginePlanTest.AMissingRepositoryLeavesNoWorkDirectory` and `BuildEnginePlanTest.AForeignInstalledPackageOffersUpdate` pass in `test_holonight_packages_builds`.
  - Done: `BuildEngine` (`src/build_runner`) runs on the build thread: the git steps are synchronous there, the two AUR questions and the unit are asynchronous. The refusal order is name, AUR switch, busy, probe, toolchain, artifact store, sync repository, intent, AUR lookup, waiting artifact; then the `planning` record is written and every later refusal fails it and removes the work directory. An unreachable AUR during the name lookup answers `clone_failed` (DESIGN 8 has no own code). `BuildLimits::build_timeout` and `review_idle_timeout` are now milliseconds, so tests inject 200 ms. Tests: 8 named plus `BuildEnginePlanTest.ReviewListsInstallFilesFirstAndHashesBinaries`.

- [x] T-028: `BuildEngine` plan, part 2: dependency classes, unsatisfied refusal, toolchain and busy refusals, review record, approval and rebuild diff
  - REQs: REQ-F-009, REQ-F-010, REQ-F-019, REQ-F-021, REQ-F-033, REQ-F-053, REQ-F-063
  - Files: `src/build_runner/src/build_engine.cpp` (plan steps 5 to 9 and `approve`), `tests/builds/build_engine_plan_test.cpp`
  - Check: `BuildEnginePlanTest.AurOnlyDependencyIsRefusedWithZeroHelperCallsAndUnitStarts`, `BuildEnginePlanTest.TwoUnsatisfiedNamesAreBothReturned`, `BuildEnginePlanTest.ClosingTheReviewWritesNoApproval`, `BuildEnginePlanTest.ApproveWritesOneRecord`, `BuildEnginePlanTest.ARebuildShowsTheNewCommitDiffAndStartsOnlyAfterApproval` and `BuildEnginePlanTest.AWaitingArtifactBlocksOnlyItsOwnPkgbase` pass in `test_holonight_packages_builds`.
  - Done: One AUR batch for the names no database satisfies, then `planDependencies`; `missing_official` is plan (a). The baseline is the newest approval of the pkgbase (`Diff` when the clone has it, else `FullBaselineMissing`). `reviewFiles` is built lazily and cached; `reviewText` returns valid UTF-8 (`QString::fromUtf8`). `approve` is idempotent and writes one approval file. Tests: the 6 named.

- [x] T-029: `BuildEngine` start: approval gate, work-tree check, dependency check, export, `makepkg.conf`, unit start and build-only record
  - REQs: REQ-F-001, REQ-F-011, REQ-F-012, REQ-F-018, REQ-F-023, REQ-F-026, REQ-F-027, REQ-F-028, REQ-C-006
  - Files: `src/build_runner/src/build_engine.cpp` (start), `scripts/check-layering.py` (B-008 rule), `tests/builds/build_engine_build_test.cpp`
  - Check: `BuildEngineBuildTest.StartWithoutAnApprovalIsRefused`, `BuildEngineBuildTest.AnEditedPkgbuildIsRefusedWithZeroUnitStarts`, `BuildEngineBuildTest.AMovedHeadIsRefused`, `BuildEngineBuildTest.AnUntouchedTreeStarts`, `BuildEngineBuildTest.TwoInstalledBuildOnlyPackagesAreRecorded`, `BuildEngineBuildTest.AFullBuildSpawnsOnlyGitMakepkgAndSystemdRun` and the B-008 fixture pass.
  - Done: `start` checks, in order: the approval of exactly the pinned commit, free space, the artifact store, the official dependencies after `oracle->refresh()` (`DependencyOracle::refresh()` is new, a no-op by default), records the installed build-only names, makes the box directories 0700, exports, runs `treeMatches`, writes `makepkg.conf` 0600, creates the log, writes `building`, starts the unit and the timer. A refused start leaves the build `reviewing`. Deviation: a unit that fails to start after `start` has replied (the client could not run) fails the build with `sandbox_unavailable`; it does not return to `reviewing`. B-008 (`skip_review`/`skipReview`, `bypassReview`, `noReview`, `--skip-review`, `HOLONIGHT_*REVIEW*`, case-insensitive for the words) covers `apps`, `src`, `qml` with 4 fixtures. Tests: the 6 named.

- [x] T-030: `BuildEngine` completion: log to file and buffer, exit mapping, download failure, output checks and the ready state
  - REQs: REQ-F-017, REQ-F-035, REQ-F-039, REQ-F-040, REQ-NF-004
  - Files: `src/build_runner/src/build_engine.cpp` (steps 4 and 5 of DESIGN 5.5), `tests/builds/build_engine_build_test.cpp`
  - Check: `BuildEngineBuildTest.AnArchMismatchFailsWithNoArtifact`, `BuildEngineBuildTest.AMatchingPackageIsReadyWithTheHash`, `BuildEngineBuildTest.TheDebugPackageIsAllowedAndNotPreselected`, `BuildEngineBuildTest.AGitPackageWithANewPkgverIsAccepted`, `BuildEngineBuildTest.ANonVcsVersionMismatchFails`, `BuildEngineBuildTest.ADownloadErrorKeepsTheApprovalFileByteIdentical` and `BuildEngineBuildTest.NoWorkDirectoryRemainsAfterABuild` pass in `test_holonight_packages_builds`.
  - Done: Output: line splitter, `sanitizeLogLine`, the log file (byte count), the `LogBuffer`, the `log_line` hook; `failureLineReason()` (new in `build_reasons`) maps "No space left on device" and "Failure while downloading". A failed unit maps to the engine's stop reason, else `parseSystemdRunFailure` on the output head, else the line reason, else `build_failed`. On exit 0 the files of `pkgdest` are moved in, read and checked (base, name or `<pkgbase>-debug`, arch: `any` only when listed, version: only `pkgver` may differ in a development rebuild). Deviation: the files are hashed synchronously in `ArtifactStore::moveIn`, not in 4 MiB steps. Tests: the 7 named.

- [x] T-031: `BuildEngine` limits and cancel: timeout, free space at start and during the build, log size, cancel
  - REQs: REQ-F-031, REQ-F-032, REQ-F-034, REQ-F-045
  - Files: `src/build_runner/src/build_engine.cpp` (timer, byte counter, `cancel`), `tests/builds/build_engine_lifecycle_test.cpp`
  - Check: `BuildEngineLifecycleTest.ATimeoutOf200MsFailsWithTimedOutAndStopsTheUnit`, `BuildEngineLifecycleTest.TheProductionTimeoutIsTwoHours`, `BuildEngineLifecycleTest.OneGibFreeRefusesTheStart`, `BuildEngineLifecycleTest.ANoSpaceLineFailsWithDiskSpace`, `BuildEngineLifecycleTest.FiftyOneMibOfLogFailsWithLogTooLarge` and `BuildEngineLifecycleTest.CancelStopsTheUnitOnceAndRemovesTheWorkDirectory` pass in `test_holonight_packages_builds`.
  - Done: The timer and the log byte counter stop the unit once through `stopUnit`; the unit's finish then fails the build with that reason. `cancel` persists `cancelled` first, then stops the unit and terminates the client once; a late finished event finds no active build. Tests: the 6 named.

- [x] T-032: `BuildEngine` recovery after a restart and the one-hour review idle timeout
  - REQs: REQ-F-046, REQ-F-063
  - Files: `src/build_runner/src/build_engine.cpp` (`recover`, idle timer), `tests/builds/build_engine_lifecycle_test.cpp`
  - Check: `BuildEngineLifecycleTest.ARestartFailsABuildingRecordStopsTheUnitAndOffersCleanup`, `BuildEngineLifecycleTest.RestartCancelsPlanningAndReviewingRecordsAndRemovesTheirDirectories` and `BuildEngineLifecycleTest.AReviewWithNoCallForAnHourIsCancelled` pass in `test_holonight_packages_builds`.
  - Done: `recover()` fails a `building` record with `service_restarted` (stopping its unit if it exists, keeping `build_only` for the cleanup offer), cancels `planning` and `reviewing`, returns `installing` to `ready`, removes work directories of those records and of no record (only names that are build ids), sweeps artifacts and prunes. The idle timer is re-armed by every review call. Tests: the 3 named.

- [x] T-033: `AurService::lookupInfo` on the AUR thread, and the real user-manager tests
  - REQs: REQ-F-010, REQ-F-016, REQ-F-026, REQ-F-030
  - Files: `apps/packaged` AUR service class (`lookupInfo`, sharing the 4a `RequestLimiter`), `tests/builds/real_unit_test.cpp`
  - Check: `PackagedAurTest.LookupInfoAnswersOnTheCallersLoopAndSharesTheLimiter` passes in `test_holonight_packages`, and `RealUnitTest.ShowReportsTheSameValues` and `RealUnitTest.ThePkgbuildCannotReadTheHomeCanary` pass or print a skip reason, and fail when `HOLONIGHT_REQUIRE_USERNS=1` is set and the user manager is missing.
  - Done: `AurService` implements `AurInfoPort::lookup` (the DESIGN's `lookupInfo`) through the new `AurEngine::lookupInfo` on the `aur` thread: batched `multiinfo` through the shared `AurClient` and `RequestLimiter`; the answer is queued to a relay object on the caller's thread. `real_unit_test.cpp` drives the real `systemd-run` with `sandboxProperties()` and compares `systemctl --user show`; the canary is a temporary file in the real home. Finding: under `PrivatePIDs=yes` the unit's main process is PID 1 and ignores SIGTERM without a handler, so a stop waits `TimeoutStopSec` (30 s) before SIGKILL; makepkg traps TERM, and group E's `DBusUserUnitManager` keeps the planned `KillUnit` fallback. Tests: `PackagedAurTest.LookupInfoAnswersOnTheCallersLoopAndSharesTheLimiter`, `RealUnitTest.*` (2; pass on this host, fail with `HOLONIGHT_REQUIRE_USERNS=1` when the manager is missing, skip otherwise).

## Group E — Service and protocol

The `org.holonight.Packages1.Builds` interface of `holonight-packaged` and its wiring (DESIGN 14, E). It depends on the Group D engine.

- [x] T-034: `holonight_packages_builds_protocol`: wire structs, converters, registration and error mapping
  - REQs: REQ-F-063, REQ-F-065, REQ-C-003
  - Files: `src/builds_protocol/CMakeLists.txt`, `src/builds_protocol/BuildsProtocol.{h,cpp}`, `tests/packaged/builds_wire_test.cpp`
  - Check: `BuildsWireTest.SummaryRoundTripsEveryStateName` and `BuildsWireTest.WrongFieldCountDecodesToBadResponse` pass in `test_holonight_packages`.
  - Done: `BuildsProtocol.{h,cpp}` (namespace `builds_wire`): one wire struct per XML tuple (`(ss)`, `(ssssssssbxx)`, `(sssss)`, `(ssssbbt)`, `(ssstss)`, `(ts)`, `(sssssh)`), registration, encoders for every reply and signal, and decoders returning `"malformed reply: <what>"` (BadResponse). An unknown reason code decodes as `build_failed` with the service's text. New domain structs in `build_types.h`: `BuildResult`, `BuildSummary`, `BuildOutput`, `ReviewFileInfo`, `BuildLogLine` (the engine's reply types alias them). Tests: `BuildsWireTest.*` (5).

- [x] T-035: `org.holonight.Packages1.Builds.xml` and the `BuildsAdaptor` skeleton with the delayed-reply contract
  - REQs: REQ-F-062, REQ-F-065, REQ-C-003
  - Files: `apps/packaged/dbus/org.holonight.Packages1.Builds.xml`, `apps/packaged/BuildsAdaptor.{h,cpp}`, `apps/packaged/BuildsIntrospection.h.in`, `apps/packaged/CMakeLists.txt` (introspection generation)
  - Check: `PackagedBuildsDbusTest.TheIntrospectionEqualsTheRecordedFile`, `PackagedBuildsDbusTest.NoMemberOutsideTheRecordExists` and `BuildsAdaptorTest.DelayedReplyIsSentFromTheCompletion` pass in `test_holonight_packages`.
  - Done: The XML is DESIGN 5.1 verbatim; `BuildsIntrospection.h.in` is generated like the Sources one, and the XML is installed under `dbus-1/interfaces` (checked by `check_install.cmake`). Every method is a delayed-reply slot; `InvalidArgument` is the only D-Bus error. Tests: `PackagedBuildsDbusTest.TheIntrospectionEqualsTheRecordedFile`, `PackagedBuildsDbusTest.NoMemberOutsideTheRecordExists`, `BuildsAdaptorTest.DelayedReplyIsSentFromTheCompletion`.

- [x] T-036: `BuildsService` core and `BuildHost`: validation, refusals, the single-build rule and Plan, Approve, Start, Cancel, List and Status
  - REQs: REQ-F-003, REQ-F-033, REQ-F-062, REQ-F-063
  - Files: `apps/packaged/BuildsService.{h,cpp}`, `apps/packaged/BuildHost.{h,cpp}` (thread `build`, engine moved to it), `tests/packaged/builds_service_test.cpp`, `tests/packaged/packaged_builds_dbus_test.cpp`
  - Check: `PackagedBuildsDbusTest.AUrlInsteadOfANameIsRefusedWithZeroClones`, `PackagedBuildsDbusTest.ASecondBuildIsRefusedAndTheFirstIsUnchanged`, `PackagedBuildsDbusTest.AWaitingArtifactBlocksOnlyItsOwnPkgbase`, `PackagedBuildsDbusTest.ListAnswersWithinASecondDuringAStalledClone` and `BuildsServiceTest.PlanRepliesFromTheCompletion` pass in `test_holonight_packages`.
  - Done: `BuildHost` owns the `build` thread; the engine is created on the main thread and only used on the build thread (its timers are made there). Engine hooks update a snapshot under a mutex, so `ListBuilds`, `Attach` and `GetArtifacts` answer without the build thread; `StateChanged` is sent only when state or reason changes (an approval re-persists the record). Deviation: the engine got an engine-level interrupt flag checked between plan steps, and a `Cancel` during planning that the interrupted plan already ended is reported as success. Tests: `PackagedBuildsDbusTest.AUrlInsteadOfANameIsRefusedWithZeroClones`, `ASecondBuildIsRefusedAndTheFirstIsUnchanged`, `AWaitingArtifactBlocksOnlyItsOwnPkgbase`, `ListAnswersWithinASecondDuringAStalledClone`, `BuildsServiceTest.PlanRepliesFromTheCompletion`.

- [x] T-037: Artifact, install and cleanup methods: `GetArtifacts`, `BeginInstall` descriptors, `EndInstall`, `Discard`, `GetCleanup` and `DismissCleanup`
  - REQs: REQ-F-025, REQ-F-044, REQ-F-048, REQ-F-059
  - Files: `apps/packaged/BuildsService.cpp` (artifact and cleanup parts), `apps/packaged/BuildsAdaptor.cpp`
  - Check: `PackagedBuildsDbusTest.DiscardDeletesFileAndRecordAndKeepsTheLog`, `PackagedBuildsDbusTest.BeginInstallReturnsDescriptorsAndNoPath`, `BuildsServiceTest.ExplicitPackagesAndTheToolchainAreNeverInTheCleanupSet` and `BuildsServiceTest.OnlyTheUnrequiredBuildOnlyPackageIsOffered` pass in `test_holonight_packages`.
  - Done: Engine: `beginInstall` (descriptor checked against the recorded SHA-256 with the new `fileSha256`, which reads with `pread`), `endInstall`, `discard`, `cleanup`, `dismissCleanup` and `sweepArtifacts` (expired ready builds become cancelled/expired; an installing build's artifact is never swept). The host sweeps every 6 h. Tests: `PackagedBuildsDbusTest.DiscardDeletesFileAndRecordAndKeepsTheLog`, `BeginInstallReturnsDescriptorsAndNoPath`, `BuildsServiceTest.ExplicitPackagesAndTheToolchainAreNeverInTheCleanupSet`, `OnlyTheUnrequiredBuildOnlyPackageIsOffered`. Existing engine tests that stored a `ready` or `installing` record without files now use `BuildEngineRig::keepWithArtifact`.

- [x] T-038: Log streaming: `StateChanged`, targeted `LogLine` with the token bucket, `Attach` and `Detach`, and disconnect handling
  - REQs: REQ-F-035, REQ-F-037, REQ-F-038, REQ-F-063
  - Files: `apps/packaged/BuildsAdaptor.cpp`, `apps/packaged/BuildsService.cpp`, `tests/packaged/packaged_builds_dbus_test.cpp`
  - Check: `PackagedBuildsDbusTest.OneSignalPerDeliveredLine`, `PackagedBuildsDbusTest.AttachAfterFiftyLinesGetsThemInOrder`, `PackagedBuildsDbusTest.ADisconnectKeepsTheBuildAndStoresTheArtifact` and `PackagedBuildsDbusTest.AGapIsRefilledByAttachAfterSeq` pass in `test_holonight_packages`.
  - Done: `LogLine` is a targeted signal to each attached unique name; `LogTokenBucket` (2000/s, burst 2000) drops signals, never lines. A `QDBusServiceWatcher` forgets clients that leave. `Attach` on an ended build reads the tail of the kept log. Tests: `PackagedBuildsDbusTest.OneSignalPerDeliveredLine`, `AttachAfterFiftyLinesGetsThemInOrder`, `ADisconnectKeepsTheBuildAndStoresTheArtifact`, `AGapIsRefilledByAttachAfterSeq`, `LogTokenBucketTest.AdmitsTheBurstThenTheRate`.

- [x] T-039: `BuildJournal`, `DBusUserUnitManager` (`StopUnit` and `GetUnit` on the session bus) and rule B-009
  - REQs: REQ-F-001, REQ-F-064
  - Files: `apps/packaged/BuildJournal.{h,cpp}`, `apps/packaged/DBusUserUnitManager.{h,cpp}`, `scripts/check-layering.py` (B-009), `tests/policy/test_layering_policy.py`
  - Check: `BuildEngineLifecycleTest.OneJournalLinePerStateChangeWithIdAndReason` passes in `test_holonight_packages_builds`, the B-009 fixture passes, and a grep of `apps/packaged` for `systemctl` in a process invocation returns no match.
  - Done: `BuildJournal` is a domain port (`buildJournalLine`); the engine writes one entry per state change and per refusal, and `QtBuildJournal` logs it with `qInfo`. `DBusUserUnitManager` uses `GetUnit` plus `ActiveState`, `StopUnit(..., "replace")`, and after 40 s `KillUnit(all, SIGKILL)`. Rule B-009 (no `pkgver`, `source=`, `md5sums` or `sha256sums` in a log call in build code) with 3 fixtures. `systemctl` appears in `apps/packaged` only in a comment. Test: `BuildEngineLifecycleTest.OneJournalLinePerStateChangeWithIdAndReason`.

- [x] T-040: Service wiring: `BuildWiring`, recovery at start, `build_unavailable`, `main.cpp`, CMake and install lines, `Count` untouched and the one-directory footprint
  - REQs: REQ-F-046, REQ-F-060, REQ-C-001, REQ-C-006
  - Files: `apps/packaged/BuildWiring.{h,cpp}`, `apps/packaged/main.cpp`, `apps/packaged/PackagedConfig.{h,cpp}`, `apps/packaged/CMakeLists.txt`
  - Check: `PackagedBuildsDbusTest.CountAndTheUpgradeIgnoreAReadyArtifactAndAnAurUpdate`, `PackagedBuildsDbusTest.AFullRunInATempHomeCreatesOnlyTheFourKindsOfEntries` and `BuildEngineLifecycleTest.ARestartFailsABuildingRecord...` (through `BuildHost::recover`) pass, and `task build` exits 0.
  - Done: `BuildWiring.{h,cpp}`: `BuildsInterface` (host, service, adaptor on the `UpdateStatusService` object, recovery before serving, the 6 h sweep) and `wireBuilds`. Deviation: the three libalpm adapters are constructed in `main.cpp` and passed in as `BuildAdapters`, because rule C-001 keeps libalpm and dbpath names in the composition roots. No cache directory, no state directory or a rejected AUR override gives the interface without a host (`build_unavailable`). `PackagedConfig` needed no change (no new key). Tests: `PackagedBuildsDbusTest.CountAndTheUpgradeIgnoreAReadyArtifactAndAnAurUpdate`, `AFullRunInATempHomeCreatesOnlyTheFourKindsOfEntries`, `ARestartFailsABuildingRecordThroughTheHost`, `WithoutAHostEveryCallIsUnavailable`.

- [x] T-041: AUR descriptor texts, `can_install` true while enabled, and the `Sources.xml` comment
  - REQs: REQ-F-022, REQ-C-003
  - Files: `src/backends/src/aur_source.cpp`, `src/backends/include/holonight_packages_backends/aur_source.h`, `apps/packaged/dbus/org.holonight.Packages1.Sources.xml` (comment), the Phase 4a tests that compare the old texts
  - Check: `AurSourceTest.TheNoticeStatesTheFourFacts` and `AurSourceTest.DescriptorCarriesCanInstallTrueWhileEnabled` pass in `test_holonight_packages_aur`, and `PackagedSourcesDbusTest.ListSourcesReturnsRepositoriesAndAurWithTrustAndNoInstall` is updated in this change and passes.
  - Done: The texts of DESIGN 8 are in `aur_source.h`; `can_install` equals `available`. The `Sources.xml` comment states it. The GUI tests that show AUR texts use their own fixture descriptors and are unchanged. Tests: `AurSourceTest.TheNoticeStatesTheFourFacts`, `AurSourceTest.DescriptorCarriesCanInstallTrueWhileEnabled` (renamed from `DescriptorCarriesTheNoticesAndNoInstall`), `PackagedSourcesDbusTest.ListSourcesReturnsRepositoriesAndAurWithTrustAndNoInstall` (now expects `can_install` true for the AUR).

## Group F — GUI data layer

Application-side state machine, the D-Bus client, the helper plan path and the models, with no QML (DESIGN 14, F). It consumes the Group A wire and the Group E service through ports and fakes.

- [x] T-042: `BuildPipelinePort`, the fake client, and `BuildFlow` part 1: toolchain offer, trust notice, plan, review and approval
  - REQs: REQ-F-021, REQ-F-022, REQ-F-024
  - Files: `src/domain/include/holonight_packages_domain/build_pipeline.h`, `tests/support/fake_builds_client.h`, `src/application/include/holonight_packages_application/build_flow.h`, `src/application/src/build_flow.cpp`, `tests/application/build_flow_test.cpp`
  - Check: `BuildFlowTest.ToolchainOfferComesBeforeTheNotice`, `BuildFlowTest.NoticeComesBeforePlanAndReview` and `BuildFlowTest.ClosingTheReviewCallsCancelAndApprovesNothing` pass in `test_holonight_packages_checks`.
  - Done: `build_pipeline.h` holds the reply types (the `builds_wire` data structs are now aliases of them), `InstallOutcome`, `PipelineFailure` and the port; `FileDescriptor` (`file_descriptor.h`) is a move-only owned descriptor that `LocalPackage::descriptor` shares. `BuildFlow` takes a `HelperPlans` port (the helper side, implemented by `TransactionController`) and the trust-notice provider; every callback is guarded by a generation. The toolchain plan is an explicit install. Tests: the 3 named plus `ADismissedToolchainOfferEndsTheFlow`, `ARefusalShowsTheServiceText`.

- [x] T-043: `BuildFlow` part 2: plan (a) after approval, start, ready, staging, plan (b) outcomes, cleanup, reattach and the older helper
  - REQs: REQ-F-011, REQ-F-038, REQ-F-041, REQ-F-044, REQ-F-054, REQ-F-057, REQ-F-058, REQ-F-067, REQ-C-005, REQ-NF-002
  - Files: `src/application/src/build_flow.cpp`, `tests/application/build_flow_test.cpp`
  - Check: `BuildFlowTest.PlanAIsOfferedOnlyAfterApproval`, `BuildFlowTest.AFailedPlanADoesNotStartTheUnit`, `BuildFlowTest.NoPlanAWhenEverythingIsInstalled`, `BuildFlowTest.CancellingTheSelectionMakesZeroHelperCalls`, `BuildFlowTest.NoRemoveCallBeforeTheConfirmation`, `BuildFlowTest.BusyKeepsTheArtifactAndSendsNoSecondExecute`, `BuildFlowTest.AnOlderHelperRecordsZeroPlanBCalls`, `BuildFlowTest.AnOlderHelperKeepsPlanAAndRepositoryInstallsWorking`, `BuildFlowTest.PlanBHoldsOnlyTheSelectedFiles` and `BuildFlowTest.ATimeoutIsUnknownNotFailed` pass in `test_holonight_packages_checks`.
  - Done: Plan (a) starts only from the `Approve` reply; an older helper gets the explicit plan and the notice. A helper end maps to `EndInstall` (`busy`, `not_authorized` keep the artifact and return to Ready; no retry). `reattach` adopts a planning, reviewing, building, ready or installing build (`resume`). Tests: the 10 named plus `NotAuthorizedKeepsTheArtifact`, `AnUpdatePreselectsTheInstalledSiblings`, `ReattachTakesOverABuildingBuildAndFillsTheLog`.

- [x] T-044: `DBusBuildsClient` with asynchronous calls, the three timeout classes and owner tracking; rules B-001 and B-004 and the GUI link ctest
  - REQs: REQ-F-006, REQ-F-065, REQ-F-068, REQ-NF-001, REQ-NF-002
  - Files: `apps/packages/app/DBusBuildsClient.{h,cpp}`, `apps/packages/app/CMakeLists.txt`, `scripts/check-layering.py` (B-001, B-004), `tests/apps/dbus_builds_client_test.cpp`, `tests/policy/test_layering_policy.py`
  - Check: `DBusBuildsClientTest.ASilentServiceKeepsTheLoopWithin100Ms`, `DBusBuildsClientTest.TheThreeTimeoutClassesHaveTheirValues`, `DBusBuildsClientTest.ASlowInstallReplyIsNotATimeout` pass in `test_holonight_packages`, and `ctest -R build_runner_not_in_gui` passes.
  - Done: `DBusBuildsClient` follows the owner with `GetAll` (only `ProtocolVersion` 1 makes builds available), subscribes to `StateChanged` and `LogLine`, and refuses calls without the interface; auto start only for `CheckToolchain` while no owner exists. Timeouts: status 10 s, plan 120 s, review 30 s, start 120 s, cancel 60 s; the install call is the helper's one-hour `Execute`. BeginInstall descriptors are duplicated (`F_DUPFD_CLOEXEC`) into owned `FileDescriptor`s. B-001 (no process, network, git, makepkg or systemd-run in the GUI side) and B-004 (no build library in the GUI CMake) with fixtures; ctest `build_runner_not_in_gui`. The Builds test fixture moved to `tests/packaged/packaged_builds_rig.h`; the rig got a `before_register` hook so interfaces exist before the name is owned, as in `main.cpp`. Finding: that order exposed a bug of group E: `BuildsAdaptor` bound its `QDBusServiceWatcher` to the connection before registration, so a departed client was never noticed; it now binds with the first attached client. The test sender never sends an auto-start message, because the rig's `--session` bus would activate an installed `holonight-packaged`. `ASlowInstallReplyIsNotATimeout` uses a 1 s stalled `Plan` against a 300 ms status class (scaled from the 30 s of REQ-NF-002) and checks the `Execute` timeout value. Tests: the 3 named plus `OnlyTheActivatingCallStartsTheService`, `AServiceWithoutBuildsIsUnavailable`, `AReadyBuildHandsOutOwnedDescriptors`.

- [x] T-045: `DBusTransactionService` `PrepareLocalPlan` and the `install_reason` option, `TransactionController::requestPlan`, rules U-001, T-001 and B-005
  - REQs: REQ-F-047, REQ-F-048, REQ-C-005
  - Files: `apps/packages/app/DBusTransactionService.{h,cpp}`, `apps/packages/app/HelperWire.{h,cpp}`, `apps/packages/app/TransactionController.{h,cpp}`, `scripts/check-layering.py` (U-001, T-001 amended; B-005), `tests/policy/test_layering_policy.py`, `tests/apps/dbus_transaction_service_test.cpp`
  - Check: `DBusTransactionServiceTest.PlanASendsTheOption`, `DBusTransactionServiceTest.PlanBSendsDescriptorsAndNoPath` and `DBusTransactionServiceTest.OlderHelperPlanAHasNoOption` pass in `test_holonight_packages`, and `task layering-check` passes with the amended U-001 and T-001 rules.
  - Done: `InstallLocal` sends `PrepareLocalPlan(build, a(sssssh), selected, {})` with a 120 s timeout (`prepare_local_ms`); a request without a valid descriptor is not sent. `reason == Dependency` adds `install_reason=dependency` to an install only. `HelperWire` decodes the `install_local` preview. `TransactionFlow::requestPlan` accepts several names for build plans (the public `request` stays one name). `TransactionController` implements `HelperPlans`: a purpose title, the trust notice on the plan (b) confirmation, and the end reported when the dialog closes, with the last result (a polkit denial keeps the confirmation and ends as `NotAuthorized`); `probeForBuild` probes with auto start. U-001 and T-001 amended, B-005 added (code lines only), with fixtures. The tests live in `tests/helper_client/dbus_transaction_service_test.cpp` (`test_holonight_packages_helper_client`). Tests: the 3 named plus `ALocalRequestWithoutADescriptorIsNotSent`, `TransactionFlowPrepare.ABuildPlanMayNameSeveralPackagesButKeepsItsShape`.

- [x] T-046: Models: `ReviewFileModel`, `BuildLogModel` (gap refill and dropped marker) and `BuildOutputModel` (selection)
  - REQs: REQ-F-019, REQ-F-035, REQ-F-038, REQ-F-041, REQ-F-061, REQ-NF-003
  - Files: `apps/packages/app/ReviewFileModel.{h,cpp}`, `apps/packages/app/BuildLogModel.{h,cpp}`, `apps/packages/app/BuildOutputModel.{h,cpp}`, `apps/packages/app/CMakeLists.txt`, `tests/apps/review_file_model_test.cpp`, `tests/apps/build_log_model_test.cpp`, `tests/apps/build_output_model_test.cpp`
  - Check: `ReviewFileModelTest.KeepsServiceOrder`, `BuildLogModelTest.GapIsRefilledByAttachAfterSeq`, `BuildLogModelTest.DroppedLinesGiveTheEarlierLinesText` and `BuildOutputModelTest.SplitPackageOutputsPreselectOnlyTheRequestedOne` pass in `test_holonight_packages`.
  - Done: `ReviewFileModel` keeps the service order; `BuildLogModel` applies lines by sequence number, reports one gap per refill, refills from `Attach`, and bounds itself to 5 000 lines and 1 MiB with the "N earlier lines are not shown" text; `BuildOutputModel` shows the flow's selection and asks the flow on a toggle. Tests: the 4 named plus `ReviewFileModelTest.MarkupInAPathStaysText`, `BuildLogModelTest.TheMirrorIsBoundedByLinesAndBytes`, `BuildOutputModelTest.ToggleAsksTheFlowAndDoesNotChangeTheRow`.

- [x] T-047: `BuildsController`, the update and rebuild intents, the helper-version gate, the indicator state, `ExternalUpdatesModel` action role and `PackagesApplication` wiring
  - REQs: REQ-F-042, REQ-F-052, REQ-F-053, REQ-F-060, REQ-F-067
  - Files: `apps/packages/app/BuildsController.{h,cpp}`, `apps/packages/app/ExternalUpdatesModel.{h,cpp}`, `apps/packages/app/PackagesApplication.{h,cpp}`, `apps/packages/app/CMakeLists.txt`, `tests/apps/builds_controller_test.cpp`, `tests/apps/external_updates_model_test.cpp`
  - Check: `BuildsControllerTest.InstalledSiblingsArePreCheckedAndSentInOnePlan`, `BuildsControllerTest.UpdateAndRebuildIntentsFollowTheAurStatus`, `BuildsControllerTest.AnOlderHelperDisablesTheInstallControl` and `ExternalUpdatesModelTest.InstalledNewerAndAnUpdateActionAreAbsent` pass in `test_holonight_packages`.
  - Done: `BuildsController` (QML type) owns the flow and the three models, gives state names and texts, takes update and rebuild only as `actionFor` (the `aur-status.json` classification) offers them, probes the helper when a build becomes active, and computes the install control live from the helper version. `ExternalUpdatesModel` has an `action` role and item key (`update` when the source can install); the 4a assertion of no action role is updated. `PackagesApplication` creates the client and the controller and feeds them the AUR notice and status; the QML receives the controller in group G. Tests: the 4 named plus `ANewerHelperFoundLaterEnablesTheInstallControl`, `ABuildPlanEndsWhenItsDialogClosesWithItsLastResult`.

## Group G — QML and runtime acceptance

The presentation in `qml/builds` and the actions on the Explore, Installed and Updates pages (DESIGN 14, G). Every UI task runs the dual-style runtime tests with `MockPackageSource` and no pointer or focus input.

- [x] T-048: `qml/builds` container, the toolchain offer and the trust notice pages; rule B-007
  - REQs: REQ-F-022, REQ-F-024, REQ-F-061, REQ-C-010
  - Files: `qml/builds/BuildDialog.qml`, `qml/builds/BuildToolchainPage.qml`, `qml/builds/BuildNoticePage.qml`, `scripts/check-layering.py` (B-007, S-007 path), `tests/runtime/runtime_builds.h`, `tests/runtime/test_builds_flow.cpp`
  - Check: `RuntimeBuildsFlow.TheToolchainOfferNamesGitInBothStyles` and `RuntimeBuildsFlow.TheNoticeShowsBeforeTheReviewAndInTheConfirmation` pass in `runtime_controls_Holonight` and `runtime_controls_Fusion`, and the B-007 fixture passes.
  - Done: `BuildDialog` (one modal popup like `TransactionDialog`; its page follows `BuildsController.state`; Escape or Hide only hides it during a run, and a state that needs an answer shows it again), the toolchain page (service names, Install build tools…, Cancel) and the notice page (the descriptor's text, Continue to the review). B-007 bans rich and styled text in `qml/builds`, and S-007 includes the folder; fixtures `b007-rich-text-in-builds`, `b007-styled-text-in-review`, `legit-plain-text-in-builds`. `runtime_builds.h` puts the workspace over `FakeBuildsClient` and the real `TransactionController` with a fake helper, on the 4a fixture. The source-based test main registers the four build types.

- [x] T-049: Review pages: file list in service order, diff first for updates, the on-demand full text, plain text for binary and markup
  - REQs: REQ-F-019, REQ-F-020, REQ-F-061
  - Files: `qml/builds/BuildReviewPage.qml`, `qml/builds/ReviewFileList.qml`, `qml/builds/ReviewTextView.qml`, `tests/runtime/test_builds_review.cpp`
  - Check: `RuntimeBuildsReview.TheFirstEntriesAndTheBinaryLineShowInBothStyles`, `RuntimeBuildsReview.MarkupIsShownLiterally` and `RuntimeBuildsReview.ADiffReviewShowsTheChangedFileFirst` pass in both styles.
  - Done: `ReviewFileList` shows rows in the service order. A diff review puts the changed rows first (`ReviewFileModel::setFiles(files, changed_first)`, `serviceIndex` role); a binary row shows its size and SHA-256, is disabled, and `showReviewFile` refuses it. `ReviewTextView` is a read-only `TextArea` with `TextEdit.PlainText` and Show full file. The controller opens the first text entry at once (its diff in a diff review) and exposes `reviewIndex`, `reviewDiff` and `showFullText()`.

- [x] T-050: Progress and log pages: the bounded log view, reattach with earlier lines, scroll behaviour and the cancel action
  - REQs: REQ-F-035, REQ-F-038, REQ-F-045
  - Files: `qml/builds/BuildProgressPage.qml`, `qml/builds/BuildLogView.qml`, `tests/runtime/test_builds_flow.cpp`
  - Check: `RuntimeBuildsFlow.TheEarlierLinesShowAboveTheLiveLines` and `RuntimeBuildsFlow.TheLogKeepsItsScrollPositionUnlessAtTheEnd` pass in both styles.
  - Done: `BuildProgressPage` (state text, notice, log, Hide, Cancel build) and `BuildLogView` (the earlier-lines line above a bounded `ListView`; it follows new lines only while at the end).

- [x] T-051: Ready, confirmation and result pages: selection, file list with versions and notice, not-authorized, busy and helper-too-old texts
  - REQs: REQ-F-041, REQ-F-054, REQ-F-057, REQ-F-058, REQ-F-067
  - Files: `qml/builds/BuildReadyPage.qml`, `qml/builds/BuildOutputRow.qml`, `qml/builds/BuildResultPage.qml`, `tests/runtime/test_builds_flow.cpp`
  - Check: `RuntimeBuildsFlow.ASplitPackageListsBothWithTheRequestedOnePreselected`, `RuntimeBuildsFlow.TheConfirmationShowsFilesVersionAndNotice`, `RuntimeBuildsFlow.NotAuthorizedKeepsTheArtifactAndOffersRetry` and `RuntimeBuildsFlow.AnOlderHelperDisablesInstallWithTheText` pass in both styles.
  - Done: `BuildReadyPage` with `BuildOutputRow`: on Ready the preselected selection with Install… and Discard; on ConfirmingInstall the chosen files with version and arch, the trust notice, and Back (no helper call) and Install. The older-helper text is shown once, as the disabled reason. `BuildResultPage` shows the end, the notice and Close.

- [x] T-052: Cleanup offer, planning and refusal page, `BuildIndicator` and the `WorkspaceWindow` wiring
  - REQs: REQ-F-033, REQ-F-044, REQ-F-045, REQ-F-046
  - Files: `qml/builds/BuildCleanupPage.qml`, `qml/builds/BuildPlanningPage.qml`, `qml/builds/BuildIndicator.qml`, `qml/workspace/WorkspaceWindow.qml`, `tests/runtime/test_builds_flow.cpp`
  - Check: `RuntimeBuildsFlow.TheCleanupOfferShowsAfterACancel`, `RuntimeBuildsFlow.TheFailedStateAndTheOfferShowAfterARestart` and `RuntimeBuildsFlow.ARefusalShowsItsReasonAndTheDependencyList` pass in both styles.
  - Done: `BuildPlanningPage` (busy states, the refusal reason and the dependency list with the class of each entry), `BuildCleanupPage` (the end above the offer, using the new `endedText` and `BuildFlow::endedState()`), and `BuildIndicator`, shown through a `Loader` in `WorkspaceWindow` while a build goes on behind a hidden dialog. `WorkspaceWindow` takes `buildsController` (an initial property in `PackagesApplication`) and passes it to the three pages.

- [x] T-053: Build actions on the Explore, Installed and Updates pages, and the S-006 amendment
  - REQs: REQ-F-052, REQ-F-053
  - Files: `qml/explore/ExploreRemoteDetails.qml`, `qml/updates/ExternalUpdateGroups.qml`, `qml/packages/ForeignStatusSection.qml`, `scripts/check-layering.py` (S-006 amended), `tests/runtime/test_builds_actions.cpp`, the Phase 4a `RuntimeExploreSources.NoInstallActionAndTheInstallNoteIsShown` expectations
  - Check: `RuntimeBuildsActions.UpdateShowsForAurUpdateOnlyInBothStyles`, `RuntimeBuildsActions.RebuildShowsForDevelopmentOnly` pass in both styles, the updated 4a test passes, and the S-006 fixture passes.
  - Done: Install… in `ExploreRemoteDetails` (with the new `ExploreSourcesController.canInstall`, builds available, and the record not installed); Update per item in `ExternalUpdateGroups`, created only with a controller (so the 4a `GroupHasNoButton` still holds); Update or Rebuild in `ForeignStatusSection` from `actionFor`, re-read through `aurStatusRevision`. Each is disabled while a build is open and calls only `buildsController.begin`. S-006 now bans only the repository path (`transactionController`, `requestInstall`, `actionKind: "install"`, `showActions: true`), with the fixtures updated and a legitimate build-install fixture. The 4a test keeps its expectations (no controller, a descriptor that cannot install) and has a comment that points to `ExploreOffersInstallWhenTheSourceCanInstall`.

- [x] T-054: QML lint, policy fixtures and the dual-style runtime gate for the build UI, with no pointer or focus input
  - REQs: REQ-C-008, REQ-C-010
  - Files: `tests/runtime/runtime_builds.h`, `tests/runtime/test_builds_*.cpp`, `tests/policy`
  - Check: `task qml-lint` exits 0, `grep -rn "QTest::mouseClick\|QTest::keyClick\|forceActiveFocus" tests/runtime` finds no match in the new files, and the `RuntimeBuilds*` suites pass in `runtime_controls_Holonight` and `runtime_controls_Fusion`.
  - Done: `task qml-lint` reports no warning. The policy fixtures pass (191). The new runtime files use no pointer or focus input. All 17 `RuntimeBuilds*` cases pass in `runtime_controls_Holonight` and `runtime_controls_Fusion`, and the full CTest suite passes (1976/1976).

## Group H — Policy, documentation and release

Last group: the remaining policy fixtures, traceability, documentation and the gates (DESIGN 14, H). The final three tasks are the user and README documentation, `task check` with `task check:integration`, and the VM gate.

- [x] T-055: Policy fixture completeness for rules B-001 to B-009, rule C-001 and the helper wording
  - REQs: REQ-F-068, REQ-C-001
  - Files: `scripts/check-layering.py`, `tests/policy/test_layering_policy.py`, `tests/policy/test_build_policy.py`
  - Check: `python3 -m unittest tests/policy/test_layering_policy.py` passes with a fixture for each of B-001 to B-009, `BuildPolicyTest.NoNewFindPackageComponentAndNoLibgit2` passes, and `task layering-check` exits 0.
  - Done: B-001 to B-009 each have fixtures; added `h006-aur-word-in-helper-comment`, `legit-h006-local-package-wording` and `c001-alpm-in-build-runner`. C-001 now also covers `src/build`, `src/build_runner` and `src/builds_protocol`; the build code has no libalpm name today. New `tests/policy/test_build_policy.py` (ctest `build_policy`, also run by `task layering-check`): `NoNewFindPackageComponentAndNoLibgit2` compares every `find_package`/`pkg_check_modules` entry with the Phase 4a set (identical), and also covers the design's `TheGuiHasNoProcessOrGitCode`, `NoRecursiveAurCallInThePlanner`, `NoNoticeTextInQml`, `NoSudoPkexecInTheBuildCode`, `NoRichTextInBuildQml` and `NoBlockingBuildsCallInTheGui`. It walks the tree instead of calling git, because the container copy has no `.git`. 194 fixture cases pass.

- [x] T-056: Traceability test and the format, tidy and layering gate over the whole change
  - REQs: REQ-C-009, REQ-C-011
  - Files: the `BuildPolicyTest.EveryRequirementHasATestInTheDesign` case (parses DESIGN 10.4 against the SPEC IDs), `tests/policy/test_build_policy.py`
  - Check: `BuildPolicyTest.EveryRequirementHasATestInTheDesign` passes, and `task format-check`, `task tidy` and `task layering-check` each exit 0 with no diagnostics.
  - Done: `EveryRequirementHasATestInTheDesign` parses DESIGN 10.4 and the SPEC headings: every requirement has a row with a test, and every row names a requirement. `task format-check` and `task layering-check` exit 0. Group H changed no C++, so the full `task tidy` run (exit 0) after the last C++ change in group G still applies.

- [x] T-057: User and README documentation: `apps/packages/README.md`, `apps/helper/README.md`, the user guide, and the process-boundary paragraph of the component `AGENTS.md`
  - REQs: REQ-C-012, REQ-F-022, REQ-F-029, REQ-F-044
  - Files: `apps/packages/README.md`, `apps/helper/README.md`, `README.md`, `AGENTS.md` (this repository; the umbrella `AGENTS.md` is changed from an umbrella-root session), `tests/policy/test_build_docs.py`
  - Check: `python3 -m unittest tests/policy/test_build_docs.py` passes, and it finds the new method name, the polkit action `org.holonight.packages.install-local`, the words "no network access" in `apps/helper/README.md`, the trust notice text and the words "review" and "cleanup" in the user guide, and plan (a), the cleanup and the toolchain plan in `AGENTS.md`.
  - Done: README.md: the intro, four new targets in the architecture table, and a "Building AUR packages" section (toolchain, the quoted trust notice, review, plan (a), the sandbox and its limits, install, the 7-day wait, cleanup, refusal and failure reasons, state location). The 4a statement "does not install AUR packages" is replaced, and `test_aur_docs.py` follows. apps/helper/README.md: local plans, `org.holonight.packages.install-local` (`auth_admin`), "no network access". apps/packages/README.md: "How an AUR build runs" (Builds calls and timeouts, the three helper plans and the cleanup, the unit properties). AGENTS.md: the process-boundary paragraph names the toolchain plan, plan (a), plan (b) through `PrepareLocalPlan` and the cleanup. The umbrella AGENTS.md is left to an umbrella-root session. New `tests/policy/test_build_docs.py` (ctest `build_documentation`) reads the notice from `kAurTrustNotice`.

- [x] T-058: `task check` and `task check:integration` on the change commit
  - REQs: REQ-C-013, REQ-C-007
  - Files: build logs under the ignored build directory only
  - Check: `task check` and `task check:integration` exit 0 offline on the change commit, and their logs are in the ignored build directory.
  - Prior evidence: `task check` (2026-12-07) and `task check:integration` (2026-12-08) exit 0 on the working tree before the change commit (the container copies the tree). Both ran offline (`--network=none`); 1978/1978 ctest plus the installed-package tests; tidy, format, layering, qml-lint and import checks are inside both runs. Earlier runs caught two timing bugs, now fixed: `BuildEngine::endActive` now removes the work directory before it persists the end state, and the runtime fixture's `shown()` now waits for list delegates. The other failures were host instability (a compiler crash, processes ignoring SIGKILL) and went away after a reboot. Logs are in build/acceptance-logs/.
  - Result: both pass offline on the final change commit `6539f8c`: `task check` (2026-12-15, on the identical tree before it was committed) and `task check:integration` (2026-12-16), 2010/2010 ctest plus the installed-package, runtime and benchmark suites. The rerun on `6493369` first failed clang-tidy (padding in `BuildFlow`, a missing trailing comma) and then the format check; `6539f8c` fixes both. Logs: build/acceptance-logs/task-check-6493369-3.log and task-check-integration-6539f8c.log.

- [ ] T-059: VM gate on an installed hardened unit, with dated results recorded in both READMEs
  - REQs: REQ-C-013, REQ-F-026, REQ-F-030, REQ-F-047
  - Files: `apps/packages/README.md`, `apps/helper/README.md`; a live helper install only through `./scripts/install.sh holonight-pkg-manager` from the umbrella checkout (AGENTS.md)
  - Check: both READMEs hold one dated result line for each step (install, update, `-git` rebuild, split output, cancel, cleanup, `$HOME` canary with the canary result, and the final OQ-B4 values), and `systemctl --user show` of the built unit shows the values of REQ-F-026.
  - Status: Open: the VM gate and the live install (`./scripts/install.sh holonight-pkg-manager`) must run from an umbrella-root session or by the user; the umbrella AGENTS.md note too.
  - Prior evidence from 2026-12-08/09 in `hn-transactions-sdd`: all eight steps passed and are recorded in both READMEs, after four defects found by the gate were fixed with regression tests (merged-channel read crash, `any` debug output, makepkg's 0111 `pkg` directory blocking work cleanup, systemd expanding the probe script). The run used `81ab989` plus the uncommitted fixes. Release acceptance remains open until both checks in T-058 pass on the final change commit and the VM gate is run as specified in T-059.

## Review follow-up acceptance

- Verify helper disconnect during staging and graceful shutdown cleanup using temporary roots.
- Exercise name contention, write refusal, systemd lookup and stop failures, install ownership, and unknown-outcome recovery on the private-bus and engine fixtures.
- Compare configured repository order and incompatible versions against the helper’s fixture transaction preview.
- Exercise review reattachment, reply ordering, text retry, popup cancellation, retained logs, and the idle gate for explicit install retry.
- Run the focused regressions, QML lint, policy fixtures, runtime acceptance in Holonight and Fusion, and integration acceptance from this checkout.
