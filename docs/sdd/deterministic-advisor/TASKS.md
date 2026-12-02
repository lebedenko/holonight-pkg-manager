# SDD Tasks — deterministic-advisor

- [x] T-001: Spike S-1 (DESIGN 11.1): record the libalpm hook, scriptlet, pacnew and pacsave event and log stream in userns fixtures; add PackageSpec install-script support (AlpmSession::setLogHandler moved to T-005: the spike drives libalpm directly); write SPIKES.md and decide the REQ-F-030 form
  - REQs: REQ-F-029, REQ-F-030
  - Check: docs/sdd/deterministic-advisor/SPIKES.md records, for the failing post hook and the failing pre_install scriptlet, an ALPM_LOG_ERROR between the matching start and done events, and states whether REQ-F-030 holds as specified or which fallback (a), (b) or (c) of DESIGN 11.1 applies.

- [x] T-002: Spike S-2 (DESIGN 11.2): measure alpm_pkg_get_files for 300 packages, the depends pin scan and the process map scan on the developer host with a throwaway program, and record the results in SPIKES.md
  - REQs: REQ-NF-001, REQ-NF-003
  - Check: SPIKES.md records measured times for the file-list reads (target 300 ms), the pin scan (target 100 ms) and the map scan (target 250 ms), and names the fallback applied for any target that is exceeded.

- [x] T-003: Domain ExecutionFacts and ExecutionResult::facts in src/domain/include/holonight_packages_domain/execution_facts.h and transaction_result.h, with empty() and operator==
  - REQs: REQ-F-028
  - Check: the GTest execution_facts_test in test_holonight_packages_checks passes its cases for empty() (true only with no list entry and commit_started false) and for operator== over every field.

- [x] T-004: ExecutionFactsRecorder bracketing state machine in src/transaction/src/execution_facts_recorder.{h,cpp}, free of libalpm, with hook and package-operation brackets (needs T-001)
  - REQs: REQ-F-030
  - Check: the GTest execution_facts_recorder_test in test_holonight_transaction passes the cases where an error outside every bracket records no failure, a hook that finishes without error records none, and an error between a hook start and its done records that hook as failed.

- [x] T-005: Event adapter and log-handler wiring: feed ExecutionFactsRecorder from the existing event callback and AlpmSession::setLogHandler, append the .pacnew and .pacsave suffixes, resolve hook file paths from AlpmSession::hookDirs (needs T-004)
  - REQs: REQ-F-029, REQ-F-030
  - Check: execution_facts_test in test_holonight_transaction passes its case where a fixture upgrade with a modified backup file records exactly one .pacnew path equal to the fixture file, and its case where a fixture removal records one .pacsave path.

- [x] T-006: ExecutionDriver and UpgradeDriver set ExecutionResult::facts and commit_started immediately before alpm_trans_commit, derive HookFailed from the facts, and remove the two logMentions("command failed") calls (needs T-005)
  - REQs: REQ-F-028, REQ-F-030
  - Check: a fixture upgrade whose commit fails records commit_started true, a cancel that wins before alpm_trans_commit leaves it false, and grep -rn "command failed" src/transaction apps/helper returns no match.

- [x] T-007: userns execution facts tests in tests/transaction/userns_facts_test.cpp: a failing hook and a failing scriptlet of a fixture package, the engine-level regression of S-1 (the raw-libalpm spike test is not kept, layering C-005), and the directory snapshot of the scratch and state directories (needs T-006)
  - REQs: REQ-F-030, REQ-F-033
  - Check: test_holonight_transaction_userns passes its userns_facts_test cases (or skips them only where user namespaces are unavailable), and its snapshot case finds no file that holds a recorded .pacnew path or hook name.

- [x] T-008: Wire types in src/helper_protocol/HelperProtocol.{h,cpp}: HookFailureWire, ScriptletFailureWire, ExecutionFactsWire, their QDBusArgument operators and metatypes, registered in registerHelperWireTypes()
  - REQs: REQ-F-031
  - Check: wire_types_test in test_holonight_package_helper round-trips an ExecutionFactsWire with every list populated and decodes it to a value equal to the input.

- [x] T-009: Helper signal and service: add the ExecutionFacts signal to apps/helper/dbus/org.holonight.PackageHelper1.xml (added lines only), kProtocolVersion = 3, toWire(), HelperService::execute sends the signal before the reply only for Succeeded or non-empty facts, the helper README contract item, and the ordering cases of helper_dbus_test (needs T-006, T-008)
  - REQs: REQ-F-028, REQ-F-031
  - Check: git diff of the introspection XML against the base commit shows only added lines, and helper_dbus_test passes its cases that the ExecutionFacts signal precedes the Execute reply and is not sent for a NotAuthorized result.

- [x] T-010: GUI decoder: decodeExecutionFacts in apps/packages/app/HelperWire, the DBusTransactionService subscription with facts_by_plan_ and the one-turn wait, facts attached to ExecutionResult, and TransactionFlow::facts() (needs T-009)
  - REQs: REQ-F-031, REQ-F-032
  - Check: a wire round-trip test decodes an Execute reply with no ExecutionFacts signal into empty facts with no error, and decodeExecutionFacts returns nullopt for an unknown version.

- [x] T-011: Real-bus contract test: tests/helper_client dbus_transaction_service_test and helper_contract_test, with FakeHelperObject emitting ExecutionFacts and protocol_v3_signals.txt updated, then task check:integration (needs T-010)
  - REQs: REQ-C-010, REQ-F-028
  - Check: task check:integration is green with the userns tests run and not skipped (run once in T-043 over the whole change), and helper_contract_test shows the facts arriving before the Execute reply.

- [x] T-012: Domain port LocalPackageFactsSource in src/domain/include/holonight_packages_domain/local_package_facts.h and AlpmLocalPackageFactsSource in src/backends, with pinners and a fresh libalpm handle per call
  - REQs: REQ-F-020
  - Check: alpm_local_package_facts_source_test in test_holonight_packages returns the file list of the fixture local database and not the fixture .files list in a fixture where the two differ.

- [x] T-013: Advisor static library skeleton in src/advisor: CMakeLists.txt (STATIC, links nothing), level.h, report.h, change.h, host_facts.h, baseline.h, execution_facts.h and the advisor.h declarations, with levelName and the CTest advisor_links_no_qt
  - REQs: REQ-F-001, REQ-F-003, REQ-C-001
  - Check: CTest advisor_links_no_qt passes with ldd showing no libQt6 or libalpm, and a GTest asserts the seven level names in the order None to Manual intervention required.

- [x] T-014: advise() engine in src/advisor/src/advise.cpp and rules.{h,cpp}: the kRules table with stubs, the ExtraRule seam, a per-rule exception guard, ChangeIndex stub, and the four change kinds with local-database-only matching (needs T-013)
  - REQs: REQ-F-001, REQ-F-002, REQ-F-008, REQ-F-020, REQ-F-036
  - Check: engine_aggregation_test in test_holonight_packages_advisor passes its cases for an ExtraRule finding at Manual intervention required with its evidence rows kept, for a throwing rule that leaves the other findings in place and adds a coverage note naming it, and for an Install of a package absent from host.packages that yields no G1 or L1 finding.

- [x] T-015: Aggregation and wording in src/advisor/src/report_builder.cpp: overall level, info severity, tasks outside the level, coverage propagation, Expected: and Detected: title prefixes and the headline (needs T-014)
  - REQs: REQ-F-003, REQ-F-004, REQ-F-005, REQ-F-006, REQ-F-007
  - Check: engine_aggregation_test passes the four zero-finding headline combinations with the exact strings "No action needed" and "No action detected", the info-only case, the two-pacnew-tasks case with overall None, and the title prefix cases.

- [x] T-016: Rules K1 and K2 in src/advisor/src/rule_k1.cpp and rule_k2.cpp, identifying the kernel package by usr/lib/modules/<rel>/pkgbase (needs T-015)
  - REQs: REQ-F-009, REQ-F-010
  - Check: GTests pass: upgrading or removing linux with running kernel linux yields one Reboot recommended K1 finding with the running and new versions as evidence, vim yields no K1 finding, and linux-lts yields one info K2 finding with overall level None.

- [x] T-017: Rule U1 before the transaction in src/advisor/src/rule_u1.cpp and shippedUnits() in unit_files.h (.service units in system and user unit directories, templates queried as x@*.service) (needs T-015)
  - REQs: REQ-F-019
  - Check: GTests pass: a fake port reporting example.service active for a package that ships usr/lib/systemd/system/example.service yields a Restart affected services finding naming it, and the same unit reported inactive yields none.

- [x] T-018: Rule G1 loaded-module detection in src/advisor/src/rule_g1.cpp: module names from usr/lib/modules .ko files and DKMS trees, membership in loaded_modules, and the exclusion of in-tree kernel packages (needs T-015, T-016)
  - REQs: REQ-F-011, REQ-F-012, REQ-F-014
  - Check: GTests pass: nvidia-open with its module in loaded_modules is recognised as a loaded-module package, a usr/src/example-1.0/dkms.conf tree with its module loaded is recognised, and a linux upgrade with amdgpu loaded yields exactly one finding, the K1 finding.

- [x] T-019: Rule G1 lock groups in rule_g1.cpp: exact = pins resolved through changed packages and provides, the Reboot strongly recommended finding with per-module evidence, and the version row omitted when module_versions has no entry (needs T-018)
  - REQs: REQ-F-013, REQ-F-038
  - Check: GTests pass: nvidia-open depending on nvidia-utils=620.73.04 with nvidia-utils changed yields a Reboot strongly recommended finding naming both packages, a dependency written as >=620 adds no lock-group member, and a missing version entry omits the version row without an error.

- [x] T-020: Rules B1 and NoSafeRestart in rule_b1.cpp and rule_no_safe_restart.cpp, each with its documented KNOWN FRAGILITY list (needs T-015)
  - REQs: REQ-F-015, REQ-F-016, REQ-C-006
  - Check: GTests pass: changes of intel-ucode, amd-ucode, linux-firmware-amdgpu, dbus-broker and dbus each yield a Reboot recommended finding, while vim, intel-ucode-extra and dbus-broker-units yield none.

- [x] T-021: ChangeIndex in src/advisor/src/change_index.{h,cpp} with the set-based owner_of_path_id table built once per report, and the L1 Restart application finding in rule_l1.cpp (needs T-015)
  - REQs: REQ-F-017, REQ-NF-003
  - Check: GTests pass: a current-user process mapping usr/lib/libfoo.so.1 of a changed package yields a Restart application finding naming its pid and name, a process mapping no changed file yields none, and the L1 intersection on a fixture of developer-host process and map counts completes within 1000 ms.

- [x] T-022: Rule L1 escalation in rule_l1.cpp with the named constants kLogOutMinimumProcesses, kLogOutShareNumerator and kLogOutShareDenominator (needs T-021)
  - REQs: REQ-F-018
  - Check: GTests pass at the boundaries: 9 of 10 inspected processes affected yields Log out and back in, 8 of 10 yields Restart application, one of fifty yields Restart application, and every inspected process of a ten-process fixture affected yields Log out and back in.

- [x] T-023: Post rules P1 and P2 in rule_p1.cpp and rule_p2.cpp: pacnew and pacsave paths as copyable tasks, failed hooks and scriptlets as Manual intervention required findings, and the initramfs sentence chosen by hook classification (needs T-015)
  - REQs: REQ-F-021, REQ-F-022, REQ-F-023
  - Check: GTests pass: two pacnew paths yield two copyable tasks and no leveled finding, a failed hook yields a Manual intervention required finding naming it, and its explanation contains "do not reboot until fixed" only for an InitramfsOrBootloader hook.

- [x] T-024: Post rules P3, P4, P5 and the Post phase of U1 in rule_p3.cpp, rule_p4.cpp, rule_p5.cpp and rule_u1.cpp (needs T-017, T-015)
  - REQs: REQ-F-024, REQ-F-025, REQ-F-026, REQ-F-027
  - Check: GTests pass: a baseline with a.service failed and a post state adding b.service yields one Restart affected services finding naming b.service and listing a.service as pre-existing, a (deleted) map of a changed file yields a Restart application finding naming the process, a missing running-kernel module directory yields Reboot recommended, and a fake port reporting example.service active after the transaction yields a "Detected:" finding.

- [x] T-025: Platform skeleton in src/platform: FactRoots with no default values, FactCollector, CollectContext, HostFactsCollector with collection order, coverage notes on failure and no throw, and the STATIC library with no Qt target (needs T-013)
  - REQs: REQ-F-034, REQ-F-036, REQ-C-004
  - Check: a GTest in test_holonight_packages_platform passes the case where the second of three fake collectors fails, records a coverage note, and lets the third run, and grep of the FactRoots header finds no default member initialiser.

- [x] T-026: LocalPackagesCollector and KernelCollector in src/platform/src/local_packages_collector.cpp and kernel_collector.cpp (needs T-012, T-025)
  - REQs: REQ-F-009, REQ-F-020, REQ-F-026
  - Check: kernel_collector_test with a modulesRoot fixture whose release directory holds pkgbase "linux" resolves the running package to linux, and the same fixture with that directory removed reports module_dir_present false.

- [x] T-027: ModulesCollector, DkmsCollector and dkms_conf.cpp in src/platform: /proc/modules, /sys/module version files, srcRoot dkms.conf parsing with DEST_MODULE_NAME precedence, and the coverage note for an unreadable module tree (needs T-025)
  - REQs: REQ-F-011, REQ-F-012, REQ-F-038, REQ-F-039
  - Check: modules_collector_test and dkms_conf_test pass: a procRoot modules file lists the loaded names, a missing version file leaves no version and no error, an unreadable sys/module adds a coverage note naming the module versions, and a dkms.conf with DEST_MODULE_NAME yields that name.

- [x] T-028: ProcessCollector in src/platform/src/process_collector.cpp: current-uid filter, interned ProcessTable paths, deleted-only mode, the not_inspected count, and stop-token cancellation (needs T-025)
  - REQs: REQ-F-017, REQ-F-025, REQ-F-037
  - Check: process_collector_test with a procRoot fixture passes: a process owned by another uid is neither inspected nor named, a missing maps file plus a vanishing directory yield a coverage note reporting two processes not inspected, and a (deleted) map is listed in the deleted ids.

- [x] T-029: SystemdPort interface (src/platform/include/holonight_packages_platform/systemd_port.h) and SystemdCollector: unit patterns from shippedUnits(), both scopes, failed units for Baseline and PostReport, and coverage notes for no system bus, no user bus and no systemd (needs T-017, T-025)
  - REQs: REQ-F-019, REQ-F-040, REQ-F-041
  - Check: systemd_collector_test with a fake port passes: both scopes are queried, a system manager without a bus yields a "no system bus" coverage note while an active user unit is still reported, and an absent port yields a systemd coverage note and no unit finding.

- [x] T-030: hook_classifier in src/platform (parseHookFile, classifyHook, a read-only production reader that accepts only absolute .hook paths) with the documented Exec-word list (needs T-025)
  - REQs: REQ-F-023, REQ-C-006
  - Check: hook_classifier_test classifies the real 90-mkinitcpio-install.hook text as InitramfsOrBootloader, a generic hook as Generic, and an unreadable file as nullopt.

- [x] T-031: makeSystemCollector and SystemCollectorConfig in host_facts_collector.h, with the full-collection fixture test over the four injectable roots (needs T-026, T-027, T-028, T-029)
  - REQs: REQ-F-034
  - Check: host_facts_collector_test with all four roots under a temporary directory produces the expected HostFacts, and grep of src/platform for helper client calls and privilege escalation returns no match.

- [x] T-032: advisor_inputs in src/application: changesFromPlan, changesFromResult, toAdvisorFacts, toAdvisorPackage and the exhaustive DependencyOp conversion (needs T-012, T-014)
  - REQs: REQ-F-002
  - Check: advisor_inputs_test in test_holonight_packages_checks passes its cases mapping an upgrade plan to Upgrade, Install and Replace changes with replaced_by set, and converting every DependencyOp value.

- [x] T-033: AdvisorPort and AdvisorService in src/application: pre-report with abandonment by generation counters, baseline capture (failed units, deleted-only processes, old file lists), post-report, and no persistence (needs T-031, T-032, T-014)
  - REQs: REQ-F-035, REQ-F-042, REQ-F-044, REQ-C-003
  - Check: advisor_service_test in test_holonight_packages_checks passes its cases where a pre-report abandoned before delivery is not delivered, the captured baseline equals the fixture failed units, process set and old file lists, and no RecordingCollector call runs on the main thread, and advisor_no_persistence_test leaves the temporary directory unchanged.

- [x] T-034: Policy rules A-101 to A-109 in scripts/check-layering.py with fixtures in tests/policy/test_layering_policy.py, the Y-004 apps/helper/dbus clause replaced by an added-lines check, and the signal set {Progress, ExecutionFacts} in scripts/check-helper-artifacts.py (needs T-009, T-025)
  - REQs: REQ-F-001, REQ-F-013, REQ-F-028, REQ-F-030, REQ-F-031, REQ-F-034, REQ-F-052, REQ-C-001, REQ-C-002, REQ-C-006
  - Check: task layering-check passes, and each rule A-101 to A-109 has a fixture case in tests/policy/test_layering_policy.py that fails on a planted violation.

- [x] T-035: DBusSystemdPort and QtConcurrentWorkRunner in apps/packages/app: read-only ListUnitsByPatterns on the worker with per-call connections, NoBus and NotRunning error mapping, and done delivered on the owner thread (needs T-029, T-033)
  - REQs: REQ-C-002, REQ-F-035, REQ-F-040, REQ-F-041
  - Check: the DBusSystemdPort tests on a private test bus pass, mapping a missing bus socket to NoBus and ServiceUnknown to NotRunning, and the QtConcurrentWorkRunner test shows done delivered on the owner thread.

- [x] T-036: AdvisorReportView, AdvisorFindingModel, AdvisorTaskModel and AdvisorController in apps/packages/app: planPreviewed, apply, transactionCommitted, transactionEnded, copyText, the in-memory last report and statusKind (needs T-033, T-035)
  - REQs: REQ-F-043, REQ-F-044, REQ-F-045, REQ-F-048, REQ-F-051, REQ-F-052
  - Check: test_holonight_packages_transactions (advisor_controller_test.cpp) passes its AdvisorController cases: a blocked fake pre-report reads Analysing and then Ready, a zero-finding full-coverage pre-report has cardVisible false, a pre-report arriving after apply is discarded, and copyText puts its text on the clipboard.

- [x] T-037: TransactionController hookup and composition: advisor property and setAdvisor, confirm() waiting for the baseline (500 ms deadline) before flow confirm, PackagesApplication wiring with the production roots and uname, and the apps/packages CMake changes (needs T-036)
  - REQs: REQ-F-042, REQ-F-044, REQ-F-046, REQ-F-047, REQ-F-048
  - Check: test_holonight_packages_transactions passes its cases where the baseline is captured before flow confirm, a baseline arriving after the deadline is dropped, and transactionCommitted fires for Succeeded and for Failed with commit_started but not for NotAuthorized.

- [x] T-038: AdvisorCard composite in qml/advisor (AdvisorCard, AdvisorFindingList, AdvisorFindingRow, AdvisorTaskRow): collapsed headline, reason line and "+N more", expanded findings grouped by level, copy action, muted coverage notes, the two-kind control set, no colour literals and qualified QtQuick.Controls imports (needs T-036)
  - REQs: REQ-F-050, REQ-F-051, REQ-F-052, REQ-F-053, REQ-F-054, REQ-F-055
  - Check: QML tests in test_holonight_packages_advisor_ui pass for the "+2 more" text of a three-finding fixture, for the clipboard content of the copy action, and for a control enumeration with no reboot, logout, service, merge or transaction control.

- [x] T-039: Placement and entry points: AdvisorCard above the first action on UpgradePreviewPage and TransactionConfirmPage, below the failure text on TransactionResultPage, the lastUpdateReportButton in UpdatesView.qml, and the AdvisorReportDialog popup (needs T-038, T-037)
  - REQs: REQ-F-047, REQ-F-048, REQ-F-049
  - Check: a QML test loads each of the three pages and finds one AdvisorCard instance above the first action, and activating the "Last update report" button opens AdvisorReportDialog with the last report.

- [x] T-040: Runtime acceptance for the pre-report card in tests/runtime/test_advisor_card.cpp with MockPackageSource and a blocked fake advisor (needs T-039)
  - REQs: REQ-F-042, REQ-F-043, REQ-F-044, REQ-F-045, REQ-C-008
  - Check: runtime_controls_Holonight and runtime_controls_Fusion both pass the cases for Analysing with a blocked fake advisor, Apply reaching the fake helper client at once, the hidden zero-finding full-coverage card, and the visible "No action detected" card for one coverage note.

- [x] T-041: Runtime acceptance for the post-report card and failure paths in tests/runtime/test_advisor_card.cpp: blocked post-report, "No action needed", the card below the failure text for a failed commit, no card for NotAuthorized, the Last update report, the muted coverage note, and Apply enabled at Manual intervention required (needs T-040)
  - REQs: REQ-F-036, REQ-F-046, REQ-F-047, REQ-F-048, REQ-F-053, REQ-F-054, REQ-C-008
  - Check: runtime_controls_Holonight and runtime_controls_Fusion both pass the result-page cases, and the Apply control stays enabled in the fixture with a Manual intervention required report.

- [x] T-042: Benchmarks and live host check: test_holonight_advisor_bench (Release, not a CTest gate) run by task bench:advisor for the pre-report, the baseline and event latency, plus a synthetic nvidia-open upgrade computed against the real /proc and /sys without execution (needs T-037)
  - REQs: REQ-NF-001, REQ-NF-002, REQ-NF-004, REQ-F-013
  - Check: task bench:advisor records median-of-five times of at most 1000 ms for the full -Syu pre-report and at most 200 ms for the baseline, a largest event delay below 50 ms, and a live check that yields Reboot strongly recommended citing /sys/module/nvidia/version with the value the file holds at the time.

- [x] T-043: Quality and boundary gates: task format-check, task tidy and task qml-lint, greps for host-root literals (REQ-C-004) and pointer or focus automation (REQ-C-005), and the apps/packaged diff against the base commit (needs T-040, T-041, T-034)
  - REQs: REQ-C-004, REQ-C-005, REQ-C-007, REQ-C-008, REQ-C-009, REQ-F-055
  - Check: task format-check, task tidy and task qml-lint report no diagnostics, the two greps return no match, and git diff of apps/packaged against the base commit is empty.

- [x] T-044: User documentation and traceability review: document the advisor card and the Last update report in the user docs (the DESIGN section 15 SPEC fixes are already applied), and check the test names of DESIGN 12.3 against the test list (needs T-043)
  - REQs: REQ-C-012
  - Check: every test name listed in DESIGN section 12.3 is found by grep under tests/, and the user documentation contains the text "Last update report".

- [x] T-045: Manual VM release gate (last task): in VM hn-transactions-sdd restored from snapshot upgrade-gates-ready-2026-11-27, run a real -Syu whose plan includes linux, an active unit's package and a modified backup file, and record the run in apps/helper/README.md (needs T-044)
  - REQs: REQ-C-011, REQ-F-021, REQ-F-027
  - Check: the VM pre-report shows K1 and U1, the post-report shows P5, U1 or P3 and a P1 path, and apps/helper/README.md has an entry that names the snapshot, the date, the packages and the observed findings.
