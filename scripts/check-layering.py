#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Layering and safety policy for the online update check (REQ-C-001..C-010) and later SDDs.

Usage: check-layering.py [--root DIR] [--base GIT_REF]

Scans the sources under DIR (default: the repository) and prints one line per violation:

    RULE path:line: offending text

Exits 1 when anything is found. With --base, additionally checks (against that git ref) that the pre-existing D-Bus
`Updates` interface block is byte-identical, that apps/packaged is unchanged (Y-004) and that apps/helper/dbus only
gained lines (A-107).
"""
from __future__ import annotations

import argparse
import re
import subprocess
import sys
from dataclasses import dataclass, field
from pathlib import Path

CARVE_OUT = "tests may run package transactions only against a fixture root under a temporary directory, with file:// fixture repositories, and never automate pointer or focus input"
STALE_CARVE_OUT = "never run package transactions"
SOURCE_SUFFIXES = {".h", ".hpp", ".cpp", ".cc", ".qml", ".py", ".sh"}

# Existing tests that predate the "no pointer/focus automation" rule. The rule guards every other test file.
LEGACY_INPUT_AUTOMATION = {
    "tests/apps/explore_view_test.cpp",
    "tests/apps/installed_packages_view_test.cpp",
}


@dataclass
class Rule:
    rule_id: str
    description: str
    pattern: re.Pattern[str]
    include: tuple[str, ...]  # path prefixes (relative to root) or exact files
    exclude: tuple[str, ...] = field(default_factory=tuple)
    # Only files whose name starts with one of these prefixes (empty: all files under `include`).
    name_prefixes: tuple[str, ...] = field(default_factory=tuple)
    suffixes: tuple[str, ...] = (".h", ".hpp", ".cpp", ".cc", ".qml")


def rx(text: str) -> re.Pattern[str]:
    return re.compile(text)


ALPM_NAMES = rx(r"<alpm\.h>|\balpm_\w+|\bdbpath\b|\bdatabasePath\b|\bdatabase_path\b")
PROCESS_SPAWN = rx(r"\bQProcess\b|\bsystem\s*\(|\bpopen\s*\(|\bexec(?:l|le|lp|v|ve|vp|vpe)\s*\(|\bfork\s*\(|\bposix_spawn")

RULES: list[Rule] = [
    Rule("C-001", "libalpm and dbpath names belong in src/backends and the two composition roots only",
         ALPM_NAMES,
         # aur-build-workflow: the build libraries take libalpm only through ports filled in the composition root.
         include=("src/domain", "src/application", "src/build", "src/build_runner", "src/builds_protocol", "apps", "qml"),
         exclude=("apps/packaged/main.cpp", "apps/packages/app/PackagesApplication.cpp",
                  # The helper's command line and its terminator name the database path (the lock file lives there).
                  "apps/helper/main.cpp", "apps/helper/HelperConfig.cpp", "apps/helper/HelperConfig.h",
                  "apps/helper/HelperTerminator.cpp", "apps/helper/HelperTerminator.h")),
    Rule("C-001", "the snapshot store and cache locations are libalpm-free",
         ALPM_NAMES,
         include=("src/persistence",),
         name_prefixes=("json_update_snapshot_store", "cache_locations")),
    Rule("C-002", "no external process in the checker sources",
         PROCESS_SPAWN,
         include=("src/backends", "src/application"),
         name_prefixes=("alpm_update_checker", "scratch_dir", "pacman_repositories", "alpm_error_mapping",
                        "pending_update_computation", "update_check_")),
    Rule("C-005", "no package transaction API or package-manager commands",
         rx(r"\balpm_trans_\w*|\bpacman\s+-[SUR]\w*"),
         include=("src", "apps", "qml", "tests"),
         exclude=("tests/policy", "src/transaction")),
    Rule("C-007", "no notification or network-state integration",
         rx(r"org\.freedesktop\.Notifications|NetworkManager"),
         include=("src", "apps", "qml"),
         suffixes=(".h", ".hpp", ".cpp", ".cc", ".qml", ".xml")),
    Rule("C-009", "the GUI process neither checks nor schedules: it only calls CheckNow over D-Bus",
         rx(r"\b(?:UpdateChecker|UpdateCheckService|UpdateCheckScheduler|AlpmUpdateChecker)\b"),
         include=("apps/packages",)),
    Rule("C-010", "tests must not automate pointer or touch input",
         rx(r"QTest::(?:mouse\w*|touch\w*)\b"),
         include=("tests",), exclude=("tests/policy",)),
    Rule("C-010", "tests must not automate keyboard input (new files)",
         rx(r"QTest::(?:keyClick|keyClicks|keyPress|keyRelease|sendKeyEvent)\b"),
         include=("tests",), exclude=("tests/policy",)),
    Rule("C-006", "tests may only point repositories at file:// fixtures",
         rx(r"Server\s*=\s*(?!file://)[A-Za-z][A-Za-z0-9+.-]*://"),
         include=("tests",), exclude=("tests/policy",),
         suffixes=(".h", ".hpp", ".cpp", ".cc", ".conf", ".in", ".sh", ".py", ".txt", ".md", ""))
    ,
    Rule("H-001", "domain and application stay free of D-Bus and polkit",
         rx(r"QDBus|<QtDBus|(?i:polkit)"),
         include=("src/domain", "src/application")),
    Rule("H-002", "the transaction library is Qt-free, D-Bus-free and polkit-free",
         rx(r"#\s*include\s*[<\"]Q|QDBus|(?i:polkit)"),
         include=("src/transaction",)),
    Rule("H-003", "no external process in the helper and the transaction library",
         PROCESS_SPAWN,
         include=("apps/helper", "src/transaction")),
    Rule("H-004", "the helper never fetches files by URL",
         rx(r"\balpm_(?:syncdb|fetch_pkgurl)\b"),
         include=("apps/helper", "src/transaction")),
    Rule("H-004", "the fetch callback is installed by the test seam only",
         rx(r"\balpm_option_set_fetchcb\b"),
         include=("apps/helper", "src/transaction"),
         exclude=("src/transaction/include/holonight_packages_transaction/transaction_seams.h",
                  "src/transaction/src/fetch_seam.h")),
    Rule("H-004", "only the system upgrade's sync refreshes databases, into its scratch root (system-upgrade REQ-F-071)",
         rx(r"\balpm_db_update\b"),
         include=("apps/helper", "src/transaction"),
         exclude=("src/transaction/src/sync_refresher.cpp",)),
    Rule("H-005", "no second version comparison in the helper or the domain",
         rx(r"\b(?:compareVersions|versionCompare|vercmp)\b"),
         include=("apps/helper", "src/transaction", "src/domain")),
    Rule("H-006", "the helper exposes no answer, history or standalone refresh method and no AUR/PackageKit/-U",
         rx(r"<method\s+name=\"\w*(?:Answer|History|Refresh|Rescan|Sync)|(?i:packagekit)|\baur\b|\"-U\""),
         include=("apps/helper",),
         suffixes=(".h", ".hpp", ".cpp", ".cc", ".xml", ".in", ".txt")),
    Rule("H-013", "the live sync databases are replaced only by the upgrade driver's promotion (REQ-F-071)",
         rx(r"\b(?:SyncPromotion|promoteSyncDatabases)\b"),
         include=("src", "apps"),
         exclude=("src/transaction/src/promotion.h", "src/transaction/src/promotion.cpp",
                  "src/transaction/src/upgrade_driver.cpp")),
    Rule("H-007", "no caller-supplied path, repository, server or config argument",
         rx(r"(?i)<arg[^>]*name=\"\w*(?:path|repo|server|config)\w*\""),
         include=("apps/helper",),
         suffixes=(".xml",)),
    Rule("H-007", "TransactionConfig is constructed only from the command line",
         rx(r"\bTransactionConfig\b\s*\w*\s*[{(]"),
         include=("apps/helper",),
         exclude=("apps/helper/HelperConfig.cpp", "apps/helper/HelperConfig.h")),
    Rule("H-008", "production code cannot reach test seams",
         rx(r"\b(?:FaultInjector|TransactionSeams)\b"),
         include=("apps/helper/main.cpp", "apps/helper/HelperConfig.cpp", "apps/helper/HelperConfig.h")),
    Rule("H-009", "SigLevel keywords are parsed in one place only",
         rx(r"\"(?:Required|TrustAll|TrustedOnly|Optional|Never)\""),
         include=("apps/helper", "src/transaction")),
    Rule("H-012", "helper and transaction tests may only use file:// repositories",
         rx(r"Server\s*=\s*(?!file://)[A-Za-z][A-Za-z0-9+.-]*://"),
         include=("tests/helper", "tests/transaction"),
         suffixes=(".h", ".hpp", ".cpp", ".cc", ".conf", ".in", ".sh", ".py", ".txt", ".md", "")),
    # install-provider-choice (amended U-001): the read-only GetPlanTotals of ProtocolVersion 6 joins the five.
    Rule("U-001", "the GUI calls only the helper's methods (system-upgrade REQ-C-006, aur-build-workflow, "
         "install-provider-choice)",
         rx(r"\bcall\(QStringLiteral\(\"(?!(?:PreparePlan|PrepareUpgrade|PrepareLocalPlan|Execute|Cancel|GetPlanTotals)\")"),
         include=("apps/packages",)),
    Rule("U-002", "no per-package upgrade, multi-select, standalone refresh, scheduled upgrade or downgrade action",
         rx(r"\b(?:upgradePackage|refreshDatabases|syncDatabases|scheduleUpgrade|downgrade|multiSelect|selectAll)\b"),
         include=("apps/packages", "qml", "src/application")),
    Rule("U-003", "tests drive the view-model, never the focus (system-upgrade REQ-C-004)",
         rx(r"\bforceActiveFocus\s*\(|QTest::(?:mousePress|mouseRelease|mouseMove)\b"),
         include=("tests",), exclude=("tests/policy", *sorted(LEGACY_INPUT_AUTOMATION))),
    Rule("T-001", "the helper's bus names appear only in the GUI adapter and its wire decoding",
         rx(r"org\.holonight\.PackageHelper1"),
         include=("src/domain", "src/application", "apps/packages", "qml"),
         exclude=("apps/packages/app/DBusTransactionService.h", "apps/packages/app/DBusTransactionService.cpp",
                  "apps/packages/app/HelperWire.h", "apps/packages/app/HelperWire.cpp")),
    # aur-build-workflow (amended T-001): the build client names only the Builds interface of the session service.
    Rule("T-001", "DBusBuildsClient uses org.holonight.Packages1.Builds only",
         rx(r"org\.holonight\.(?:PackageHelper1|Packages1\.(?!Builds\b)\w+)"),
         include=("apps/packages/app/DBusBuildsClient.h", "apps/packages/app/DBusBuildsClient.cpp")),
    # aur-bulk-update (amended T-001): the batch client names only the Batches interface of the session service.
    Rule("T-001", "DBusBatchesClient uses org.holonight.Packages1.Batches only",
         rx(r"org\.holonight\.(?:PackageHelper1|Packages1\.(?!Batches\b)\w+)"),
         include=("apps/packages/app/DBusBatchesClient.h", "apps/packages/app/DBusBatchesClient.cpp")),
    # transaction-history: the log adapter and its port stay Qt-free and libalpm-free (REQ-C-001, REQ-F-034).
    Rule("Y-001", "the pacman log adapter is Qt-free and libalpm-free",
         rx(r"#\s*include\s*[<\"](?:Q|alpm)"),
         include=("src/backends/src",),
         name_prefixes=("pacman_log_",)),
    Rule("Y-001", "the pacman log adapter and the history port are Qt-free and libalpm-free",
         rx(r"#\s*include\s*[<\"](?:Q|alpm)"),
         include=("src/backends/include/holonight_packages_backends/pacman_log_history_source.h",
                  "src/domain/include/holonight_packages_domain/history_source.h",
                  "src/domain/src/history_source.cpp")),
    Rule("Y-002", "the History view-model and page reach history through the port only and never the helper",
         rx(r"pacman_log_history_source|DBusTransactionService|HelperWire|TransactionController|"
            r"org\.holonight\.PackageHelper1"),
         include=("apps/packages/app",),
         name_prefixes=("History",)),
    Rule("Y-002", "the History view-model and page reach history through the port only and never the helper",
         rx(r"pacman_log_history_source|DBusTransactionService|HelperWire|TransactionController|"
            r"org\.holonight\.PackageHelper1"),
         include=("qml/history",)),
    Rule("Y-005", "no D-Bus interface gains a history method or property (REQ-F-035)",
         rx(r"History"),
         include=("apps/packaged/dbus", "apps/helper/dbus"),
         suffixes=(".xml",)),
    Rule("H-014", "only the history tag writer writes to the pacman log (transaction-history REQ-F-001)",
         rx(r"\balpm_logaction\b"),
         include=("src", "apps"),
         exclude=("src/transaction/src/history_tag.cpp",)),
    # deterministic-advisor (DESIGN section 14).
    Rule("A-101", "the advisor is pure: no Qt, libalpm, file, thread, stdio or clock access (REQ-F-001)",
         rx(r"#\s*include\s*[<\"](?:Q|alpm|filesystem|fstream|thread|cstdio|sys/|unistd)|::now\s*\("),
         include=("src/advisor",)),
    Rule("A-102", "advisor and collectors send no D-Bus request and never reach the helper (REQ-C-002)",
         rx(r"#\s*include\s*[<\"]Q|QDBus|DBusTransactionService|HelperWire|\bTransactionService\b|"
            r"\bTransactionEngine\b|\bPlanService\b|org\.holonight\.PackageHelper1|\b(?:QProcess|fork|popen)\b"),
         include=("src/advisor", "src/platform")),
    Rule("A-103", "the helper side reports facts only and never links the advisor (REQ-F-028)",
         rx(r"holonight_packages_advisor|holonight_packages_platform"),
         include=("apps/helper", "src/transaction", "src/helper_protocol"),
         suffixes=(".h", ".hpp", ".cpp", ".cc", ".txt")),
    Rule("A-104", "hook and scriptlet failures are bracketed, never matched by message text (REQ-F-030)",
         rx(r"command failed"),
         include=("apps/helper", "src/transaction")),
    Rule("A-105", "the advisor and collectors name no GPU vendor or driver (REQ-F-013)",
         rx(r"(?i)nvidia|nouveau|radeon|amdgpu|\bi915\b"),
         include=("src/advisor", "src/platform")),
    Rule("A-108", "the advisor card paints through roles, never colour literals (REQ-F-052)",
         rx(r"#[0-9a-fA-F]{3,8}\b|Qt\.rgba|Qt\.color"),
         include=("qml/advisor",)),
    Rule("A-109", "advisor and collector tests never use the host's roots (REQ-C-004)",
         rx(r'"/(?:proc|sys)/?"|"/usr/lib/modules/?"|"/usr/src/?"'),
         include=("tests/advisor", "tests/platform", "tests/support/advisor_fixtures.h", "tests/support/proc_tree.h")),
    # arch-news-matching (DESIGN section 11.3).
    Rule("N-001", "only holonight-packaged fetches Arch News: no network or feed code in the GUI side (REQ-F-008)",
         rx(r"QNetwork|news_fetcher\b|\bArchNewsFetcher\b|feeds/news|"
            r"HOLONIGHT_PACKAGED_NEWS_URL"),
         include=("apps/packages", "src/application", "src/advisor", "src/platform", "qml"),
         suffixes=(".h", ".hpp", ".cpp", ".cc", ".qml", ".txt")),
    Rule("N-002", "the news rule reads no settings, files, XML or network (REQ-C-003)",
         rx(r"\bQSettings\b|\bQFile\b|\bQXmlStreamReader\b|QNetwork"),
         include=("src/advisor",)),
    Rule("N-003", "the privileged side has no news or network code (REQ-C-004)",
         rx(r"arch-news|arch_news|QNetwork"),
         include=("apps/helper", "src/transaction", "src/helper_protocol"),
         suffixes=(".h", ".hpp", ".cpp", ".cc", ".txt")),
    # The live endpoint may appear in a test only inside an assertion about the default URL (REQ-F-047); every
    # fetching test points at a loopback server or a file:// fixture.
    Rule("N-004", "tests never point the news fetcher at archlinux.org (REQ-C-007)",
         rx(r"^(?!\s*(?:EXPECT|ASSERT)_\w+\().*(?:archlinux\.org/feeds|\bkArchNewsUrl\b)"),
         include=("tests",), exclude=("tests/policy", "tests/fixtures")),
    # external-sources-aur (DESIGN section 11.3).
    Rule("S-001", "only holonight-packaged contacts the AUR: no network or AUR client in the GUI side (REQ-F-001)",
         rx(r"QNetwork|aur\.archlinux\.org|rpc/v5|\bAurClient\b|\bHardenedHttpGet\b|\bholonight_packages_aur\b|"
            r"HOLONIGHT_PACKAGED_AUR_URL"),
         include=("apps/packages", "src/application", "src/advisor", "src/platform", "qml"),
         suffixes=(".h", ".hpp", ".cpp", ".cc", ".qml", ".txt")),
    Rule("S-002", "sources are compiled in: no plugin loading (REQ-F-003)",
         rx(r"\bQPluginLoader\b|\bdlopen\s*\(|\bQLibrary\b"),
         include=("src", "apps")),
    Rule("S-003", "the AUR source is the only RemotePackageSource implementation (REQ-F-003)",
         rx(r"\b(?:class|struct)\s+\w+(?:\s+final)?\s*:[^;{]*\bRemotePackageSource\b"),
         include=("src", "apps"),
         exclude=("src/backends/include/holonight_packages_backends/aur_source.h", "src/backends/src/aur_source.cpp")),
    # The AUR-only labels and keys of the extras builder. "Maintainer", "Out of date", "Depends" and "Optional
    # dependencies" are also ordinary UI texts, so they are not listed.
    Rule("S-004", "extras are display-only: their labels and keys exist in the AUR extras builder only (REQ-F-007)",
         rx(r'"(?:Votes|Popularity|First submitted|Last modified|Upstream URL|Licences|Make dependencies|Package base|'
            r'votes|popularity|first_submitted|last_modified|upstream_url|makedepends|optdepends|package_base)"'),
         include=("apps/packaged", "src/application", "src/advisor", "apps/packages", "qml")),
    # Tests may name the RPC endpoint only in an assertion about the default URL (REQ-F-044), in the batch-size test
    # that measures the production URL without a request, and in the override test that shows the production URL is
    # refused without a request. Web links (packages/, cgit/) are browser targets handed to a recording opener.
    Rule("S-005", "tests never point the AUR client at aur.archlinux.org (REQ-C-007)",
         rx(r"^(?!\s*(?:EXPECT|ASSERT)_\w+\().*(?:aur\.archlinux\.org/rpc|\bkAurRpcBase\b)"),
         include=("tests",),
         exclude=("tests/policy", "tests/fixtures/aur", "tests/aur/aur_lookup_test.cpp",
                  "tests/aur/aur_override_test.cpp")),
    # Amended by aur-build-workflow (DESIGN 10.3): Install goes through buildsController, never the repository path.
    Rule("S-006", "remote results offer no repository install action (REQ-F-040)",
         rx(r'actionKind:\s*"install"|showActions:\s*true|\btransactionController\b|\brequestInstall\b'),
         include=("qml/explore",),
         name_prefixes=("ExploreRemote",)),
    Rule("S-007", "source texts render as plain text (REQ-F-052)",
         rx(r"\b(?:Text|TextEdit)\.(?:RichText|StyledText)\b"),
         include=("qml/explore", "qml/updates", "qml/packages", "qml/builds")),
    Rule("S-008", "the privileged side has no AUR or network code (REQ-C-003)",
         rx(r"\b(?i:aur)\b|\bAur[A-Z]\w*|\baur_\w+|\bExternalUpdates\b|QNetwork|rpc/v5"),
         include=("apps/helper", "src/transaction", "src/helper_protocol"),
         suffixes=(".h", ".hpp", ".cpp", ".cc", ".xml", ".in", ".txt")),
    Rule("F-007", "the installed-versus-available comparison exists once",
         rx(r"\balpm_pkg_vercmp\b"),
         include=("src", "apps"),
         exclude=("src/backends/src/pending_update_computation.cpp", "src/transaction/src/version_policy.cpp",
                  "src/backends/src/alpm_version_compare.cpp")),
    # aur-build-workflow DESIGN 10.3: a package file is loaded only where its signature level is decided on purpose.
    Rule("B-006", "alpm_pkg_load only in the local-package check, the upgrade driver and the built-package reader",
         rx(r"\balpm_pkg_load\b"),
         include=("src", "apps"),
         exclude=("src/transaction/src/local_package.cpp", "src/transaction/src/upgrade_driver.cpp",
                  "src/backends/src/alpm_built_package_reader.cpp")),
    # aur-build-workflow (DESIGN 10.3). A `system(...)` call with an argument, written as clang-format writes a call;
    # `QLocale::system()`, a declaration `system()` and prose "the system (...)" are not.
    # aur-build-workflow REQ-F-006, REQ-F-068 (DESIGN 10.3): the GUI side runs no git, makepkg, systemd-run or network
    # code. A program name inside a string literal is the giveaway; words that arrive as data are not in the sources.
    Rule("B-001", "the GUI side runs no process, git, makepkg, systemd-run or network code",
         rx(r'\bQProcess\b|QNetwork|"(?:[^"\n]*/)?(?:git|makepkg|systemd-run)"|\bmakepkg\b|\bsystemd-run\b'),
         include=("apps/packages", "src/application", "src/advisor", "src/platform", "qml"),
         suffixes=(".h", ".hpp", ".cpp", ".cc", ".qml", ".js")),
    Rule("B-007", "build and review text renders as plain text (REQ-F-061)",
         rx(r"\b(?:Text|TextEdit)\.(?:RichText|StyledText)\b"),
         include=("qml/builds",)),
    Rule("B-004", "the GUI links none of the build libraries",
         rx(r"\bholonight_packages_build(?:_runner|_store)?\b"),
         include=("apps/packages/CMakeLists.txt", "src/application/CMakeLists.txt"),
         suffixes=(".txt",)),
    Rule("B-005", "PrepareLocalPlan is named only by the helper, its protocol and transaction code, and the GUI adapter",
         rx(r"^(?!\s*\*)(?:(?!//).)*\bPrepareLocalPlan\b"),  # code, not comments
         include=("apps", "src", "qml"),
         exclude=("apps/helper", "src/helper_protocol", "src/transaction",
                  "apps/packages/app/DBusTransactionService.h", "apps/packages/app/DBusTransactionService.cpp",
                  "apps/packages/app/HelperWire.h", "apps/packages/app/HelperWire.cpp")),
    Rule("B-002", "production code starts processes only in the build workflow's QtProcessRunner",
         rx(r"\bQProcess\b|(?<![\w.>:])(?:(?:std)?::)?system\((?!\s*\))|\bpopen\s*\(|"
            r"\bexec(?:l|le|lp|v|ve|vp|vpe)\s*\(|\bfork\s*\(|\bposix_spawn"),
         include=("src", "apps"),
         exclude=("src/build_runner/src/qt_process_runner.cpp",)),
    Rule("B-003", "the build workflow never names an AUR helper or a privilege tool as a program",
         rx(r'"(?:[^"\n]*/)?(?:yay|paru|sudo|pkexec)"'),
         include=("apps/packaged", "src/build", "src/build_runner", "src/backends")),
    # aur-build-workflow REQ-F-023: no setting, variable or option skips the review gate.
    Rule("B-008", "nothing skips the review: no skip, bypass or no-review switch and no HOLONIGHT_*REVIEW* variable",
         rx(r"(?i:\bskip_?review|\bbypass_?review|\bno_?review\b|--skip-review)|\bHOLONIGHT_\w*REVIEW\w*"),
         include=("apps", "src", "qml"),
         suffixes=(".h", ".hpp", ".cpp", ".cc", ".qml", ".js", ".in", ".xml")),
    # aur-build-workflow REQ-F-064: the journal gets ids, names and codes, never recipe text.
    Rule("B-009", "build code writes no journal line from a PKGBUILD variable",
         rx(r"\bq(?:Info|Warning|Debug|Critical)\b[^;]*(?:\bpkgver\b|\bsource=|\bmd5sums\b|\bsha256sums\b)"),
         include=("apps/packaged", "src/build", "src/build_runner")),
    # aur-bulk-update DESIGN 10.3. B-010: the Batches interface name is a string only in its wire header, the adaptor
    # and the introspection; the GUI reaches it through DBusBatchesClient and the wire constant.
    Rule("B-010", "org.holonight.Packages1.Batches is named only by its wire header, adaptor, introspection and client",
         rx(r'"org\.holonight\.Packages1\.Batches"'),
         include=("apps", "src", "qml"),
         exclude=("src/builds_protocol/BatchesProtocol.h", "apps/packaged/BatchesAdaptor.h",
                  "apps/packaged/BatchesAdaptor.cpp", "apps/packaged/BatchesIntrospection.h.in",
                  "apps/packages/app/DBusBatchesClient.h", "apps/packages/app/DBusBatchesClient.cpp"),
         suffixes=(".h", ".hpp", ".cpp", ".cc", ".qml", ".in")),
    # B-011: the batch GUI reads a member's review and log on the Builds interface and changes no build there.
    Rule("B-011", "the batch GUI never approves, starts, installs or discards a member's build on the Builds interface",
         rx(r"\bbuilds_\s*(?:\.|->)\s*(?:approve|start|beginInstall|endInstall|discard|plan|cancel|cleanup|"
            r"dismissCleanup)\s*\(|\bbuildsController\b"),
         include=("src/application", "apps/packages/app", "qml/builds"),
         name_prefixes=("batch_flow", "Batch")),
    # B-012 (REQ-F-004): the batch GUI shows counts, never a size or byte estimate.
    Rule("B-012", "the batch checklist, controller and pages show no size or byte estimate",
         rx(r"\bbytes\b|\b[KMG]iB\b|\bformatSize\b|\bdownloadSize\b"),
         include=("qml/builds", "apps/packages/app"),
         name_prefixes=("Batch",)),
    # B-013 (REQ-C-002, C-001): the batch engine and service change no package themselves.
    Rule("B-013", "BatchEngine and BatchesService call no PreparePlan, PrepareLocalPlan or Execute and name no pacman",
         rx(r"\bPreparePlan\b|\bPrepareLocalPlan\b|\bExecute\b|\bpacman\b|\balpm_\w+"),
         include=("src/build_runner/src/batch_engine.cpp",
                  "src/build_runner/include/holonight_packages_build_runner/batch_engine.h",
                  "apps/packaged/BatchesService.h", "apps/packaged/BatchesService.cpp")),
    # B-008 (extended, REQ-F-016): the batch review has no skip control; "Skip this package" acts on a build only.
    Rule("B-008", "the batch review has no skip, bypass or no-review control",
         rx(r"(?i)\bskip|\bbypass|no.?review"),
         include=("qml/builds/BatchReviewPage.qml",)),
    Rule("B-006", "the unsigned local-package signature level is set only in the local-package check",
         rx(r"\bkLocalPackageSigLevel\b"),
         include=("src", "apps"),
         exclude=("src/transaction/src/local_package.cpp",)),
]


def files_under(root: Path, prefixes: tuple[str, ...], suffixes: tuple[str, ...]):
    for prefix in prefixes:
        base = root / prefix
        if base.is_file():
            yield base
        elif base.is_dir():
            for path in sorted(base.rglob("*")):
                if path.is_file() and (path.suffix in suffixes or (path.suffix == "" and "" in suffixes)):
                    yield path


def excluded(relative: str, exclusions: tuple[str, ...]) -> bool:
    return any(relative == item or relative.startswith(item.rstrip("/") + "/") for item in exclusions)


def scan(root: Path) -> list[str]:
    found: list[str] = []
    for rule in RULES:
        for path in files_under(root, rule.include, rule.suffixes):
            relative = path.relative_to(root).as_posix()
            if excluded(relative, rule.exclude):
                continue
            if rule.rule_id == "C-010" and "keyboard" in rule.description and relative in LEGACY_INPUT_AUTOMATION:
                continue
            if rule.rule_id == "C-010" and "pointer" in rule.description and relative in LEGACY_INPUT_AUTOMATION:
                continue
            if rule.name_prefixes and not path.name.startswith(rule.name_prefixes):
                continue
            try:
                lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
            except OSError:
                continue
            for number, line in enumerate(lines, 1):
                if rule.pattern.search(line):
                    found.append(f"{rule.rule_id} {relative}:{number}: {line.strip()}")
    found.extend(check_carve_out(root))
    found.extend(check_key_material(root))
    found.extend(check_history_sidebar(root))
    found.extend(check_irreducible_lists(root))
    found.extend(check_fact_roots(root))
    return found


def delegate_blocks(text: str, type_name: str) -> list[tuple[int, str]]:
    """The `type_name { ... }` blocks of a QML file, in order, as (line number, block text), by brace matching."""
    blocks: list[tuple[int, str]] = []
    for match in re.finditer(rf"\b{type_name}\s*\{{", text):
        depth = 0
        for index in range(match.end() - 1, len(text)):
            if text[index] == "{":
                depth += 1
            elif text[index] == "}":
                depth -= 1
                if depth == 0:
                    blocks.append((text.count("\n", 0, match.start()) + 1, text[match.start():index + 1]))
                    break
    return blocks


SIDEBAR = "qml/workspace/Sidebar.qml"
FOOTER_ENTRIES = {"sidebarSettingsNav"}


def check_history_sidebar(root: Path) -> list[str]:
    """Y-003: History is an enabled page entry that requests the history page, and the last one (REQ-F-023)."""
    path = root / SIDEBAR
    if not path.exists():
        return []
    entries: list[tuple[int, str, str]] = []
    for line, block in delegate_blocks(path.read_text(encoding="utf-8"), "HnNavigationDelegate"):
        name = re.search(r'objectName:\s*"(\w+)"', block)
        entries.append((line, name.group(1) if name else "", block))
    pages = [entry for entry in entries if entry[1] not in FOOTER_ENTRIES]
    history = [entry for entry in pages if entry[1] == "sidebarHistoryNav"]
    if not history:
        return [f"Y-003 {SIDEBAR}:1: no sidebarHistoryNav page entry"]
    line, _, block = history[0]
    problems: list[str] = []
    if re.search(r"\benabled:\s*false\b", block):
        problems.append(f"Y-003 {SIDEBAR}:{line}: sidebarHistoryNav is disabled")
    if 'pageRequested("history")' not in block:
        problems.append(f"Y-003 {SIDEBAR}:{line}: sidebarHistoryNav does not request the history page")
    if pages[-1][1] != "sidebarHistoryNav":
        problems.append(f"Y-003 {SIDEBAR}:{line}: sidebarHistoryNav is not the last page entry")
    return problems


KEY_FILE_SUFFIXES = {".gpg", ".kbx", ".asc"}
KEY_CONTENT = re.compile(r"BEGIN PGP PRIVATE KEY|private-keys-v1\.d")


def check_key_material(root: Path) -> list[str]:
    """H-011: tests generate their keyring at run time and commit no key material."""
    problems: list[str] = []
    base = root / "tests"
    if not base.is_dir():
        return problems
    for path in sorted(base.rglob("*")):
        if not path.is_file() or "policy" in path.relative_to(base).parts[:1]:
            continue
        relative = path.relative_to(root).as_posix()
        if path.suffix in KEY_FILE_SUFFIXES or "private-keys-v1.d" in path.parts:
            problems.append(f"H-011 {relative}:1: key material file")
            continue
        if path.suffix in SOURCE_SUFFIXES | {".txt", ".md", ".conf", ".in", ""}:
            for number, line in enumerate(path.read_text(encoding="utf-8", errors="replace").splitlines(), 1):
                if KEY_CONTENT.search(line):
                    problems.append(f"H-011 {relative}:{number}: {line.strip()}")
    return problems


# deterministic-advisor REQ-C-006: each irreducible list is defined once, under a comment that marks it.
IRREDUCIBLE_LISTS = ("kMicrocodePackages", "kMessageBusPackages", "kBootExecWords")


def check_irreducible_lists(root: Path) -> list[str]:
    found: list[str] = []
    for name in IRREDUCIBLE_LISTS:
        definitions = []
        for path in files_under(root, ("src/advisor", "src/platform"), (".h", ".cpp")):
            lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
            for number, line in enumerate(lines, 1):
                if re.search(rf"constexpr[^;=]*\b{name}\s*\{{", line):
                    comment = []
                    for above in reversed(lines[: number - 1]):
                        if not above.strip().startswith("//"):
                            break
                        comment.append(above)
                    definitions.append((path.relative_to(root).as_posix(), number, " ".join(comment)))
        if len(definitions) > 1:
            found.extend(f"A-106 {where}:{line}: {name} is defined more than once" for where, line, _ in definitions)
        for where, line, comment in definitions:
            if "deterministic-advisor" not in comment or "KNOWN FRAGILITY" not in comment:
                found.append(f"A-106 {where}:{line}: {name} needs the KNOWN FRAGILITY comment naming deterministic-advisor")
    return found


# deterministic-advisor REQ-C-004: the roots have no defaults, so nothing reads the host by accident.
def check_fact_roots(root: Path) -> list[str]:
    header = root / "src/platform/include/holonight_packages_platform/fact_roots.h"
    if not header.exists():
        return []
    found = []
    for number, line in enumerate(header.read_text(encoding="utf-8").splitlines(), 1):
        if re.search(r"std::filesystem::path\s+\w+\s*(?:=|\{)", line):
            found.append(f"A-109 {header.relative_to(root).as_posix()}:{number}: FactRoots members take no default")
    return found


def check_carve_out(root: Path) -> list[str]:
    problems: list[str] = []
    for name, required in (("AGENTS.md", True), ("CLAUDE.md", False)):
        path = root / name
        if not path.exists():
            # CLAUDE.md is untracked in this repository, so a clean checkout legitimately lacks it.
            if required:
                problems.append(f"C-006 {name}: file is missing")
            continue
        text = path.read_text(encoding="utf-8")
        if STALE_CARVE_OUT in text:
            problems.append(f"C-006 {name}: still contains '{STALE_CARVE_OUT}'")
        count = sum(1 for line in text.splitlines() if CARVE_OUT in line.lower())
        if count != 1:
            problems.append(f"C-006 {name}: expected exactly one line containing '{CARVE_OUT}', found {count}")
    return problems


def git(root: Path, *args: str) -> subprocess.CompletedProcess[str]:
    return subprocess.run(["git", *args], cwd=root, capture_output=True, text=True, check=False)


UPDATES_INTERFACE = re.compile(r'<interface name="org\.holonight\.Packages1\.Updates">.*?</interface>', re.S)


def check_against_base(root: Path, base: str) -> list[str]:
    if git(root, "rev-parse", "--verify", "--quiet", base).returncode != 0:
        print(f"check-layering: base ref '{base}' not found; skipping the base comparison", file=sys.stderr)
        return []
    problems: list[str] = []
    # transaction-history REQ-F-035: holonight-packaged stays untouched.
    frozen = "apps/packaged"
    changed = git(root, "diff", "--name-only", base, "--", frozen).stdout.split()
    changed += git(root, "ls-files", "--others", "--exclude-standard", "--", frozen).stdout.split()
    problems.extend(f"Y-004 {name}: changed against {base}; {frozen} must stay unchanged" for name in changed)
    # deterministic-advisor REQ-F-031: the helper's D-Bus interface may only gain lines.
    diff = git(root, "diff", "-U0", base, "--", "apps/helper/dbus").stdout.splitlines()
    problems.extend(f"A-107 apps/helper/dbus: a line was removed or changed against {base}: {line[1:].strip()}"
                    for line in diff if line.startswith("-") and not line.startswith("---"))
    # external-sources-aur REQ-F-032: the package model and the Installed filter are not touched.
    frozen_files = ("src/domain/include/holonight_packages_domain/package.h",
                    "apps/packages/app/InstalledPackagesFilterModel.h", "apps/packages/app/InstalledPackagesFilterModel.cpp")
    changed = git(root, "diff", "--name-only", base, "--", *frozen_files).stdout.split()
    problems.extend(f"S-009 {name}: changed against {base}; it must stay unchanged" for name in changed)
    xml = "apps/packaged/dbus/org.holonight.Packages1.Updates.xml"
    before = git(root, "show", f"{base}:{xml}")
    if before.returncode == 0 and (root / xml).exists():
        old = UPDATES_INTERFACE.search(before.stdout)
        new = UPDATES_INTERFACE.search((root / xml).read_text(encoding="utf-8"))
        if old is None or new is None or old.group(0) != new.group(0):
            problems.append(f"F-040 {xml}: the existing Updates interface block must stay byte-identical")
    return problems


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[1])
    parser.add_argument("--base", help="git ref to compare the Updates D-Bus block with")
    arguments = parser.parse_args()
    problems = scan(arguments.root)
    if arguments.base:
        problems.extend(check_against_base(arguments.root, arguments.base))
    for problem in problems:
        print(problem)
    if problems:
        print(f"check-layering: {len(problems)} violation(s)", file=sys.stderr)
        return 1
    print("check-layering: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
