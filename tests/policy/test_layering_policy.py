#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Each policy rule must fire on its own, and legitimate code must stay clean.

Fixtures are generated into a temporary tree instead of being checked in, so formatters and linters that glob the
source directories never see the deliberate violations.
"""
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "scripts/check-layering.py"
CARVE_OUT = "tests may run package transactions only against a fixture root under a temporary directory, with file:// fixture repositories, and never automate pointer or focus input"

BASELINE = {
    "AGENTS.md": f"# Rules\n{CARVE_OUT}.\n",
    "CLAUDE.md": f"# Notes\n{CARVE_OUT}.\n",
}

SIDEBAR_OK = """Item {
    ColumnLayout {
        HnNavigationDelegate {
            objectName: "sidebarInstalledNav"
            onClicked: root.pageRequested("installed")
        }
        HnNavigationDelegate {
            objectName: "sidebarHistoryNav"
            onClicked: root.pageRequested("history")
            leadingContent: HnLabel { rawText: "x" }
        }
    }
    HnNavigationDelegate {
        objectName: "sidebarSettingsNav"
        enabled: false
    }
}
"""

# name -> (expected rule id or None, files overlaid on the baseline)
CASES = {
    # Legitimate code that must pass.
    "clean-baseline": (None, {}),
    "legit-backend-uses-alpm": (None, {
        "src/backends/src/alpm_update_checker.cpp": '#include <alpm.h>\nvoid f() { alpm_initialize(nullptr, nullptr, nullptr); }\n',
        "src/backends/src/pending_update_computation.cpp": "int x = alpm_pkg_vercmp(a, b);\n",
    }),
    "legit-composition-roots-name-dbpath": (None, {
        "apps/packaged/main.cpp": 'auto dbpath = parser.value("dbpath");\n',
        "apps/packages/app/PackagesApplication.cpp": ".databasePath = kDefault,\n",
    }),
    "legit-helper-composition-names-dbpath": (None, {
        "apps/helper/HelperConfig.cpp": 'config.transaction.databasePath = parser.value("dbpath");\n',
        "apps/helper/HelperTerminator.cpp": "auto lock = databasePath / \"db.lck\";\n",
    }),
    "c001-dbpath-in-helper-service": ("C-001", {"apps/helper/HelperService.cpp": "std::string databasePath;\n"}),
    "legit-gui-client-names": (None, {
        "apps/packages/app/UpdateCheckClient.h": "class UpdateCheckClient {};\nclass UpdateCheckModel {};\n",
    }),
    "legit-file-server-in-test": (None, {
        "tests/backends/ok_test.cpp": 'const char* conf = "Server = file:///tmp/mirror\\n";\n',
    }),
    "legit-legacy-key-clicks": (None, {
        "tests/apps/explore_view_test.cpp": "QTest::keyClick(&w, Qt::Key_Down);\nQTest::mouseClick(&w, Qt::LeftButton);\n",
    }),
    "legit-missing-claude-md": (None, {"CLAUDE.md": None}),
    # T-001: the helper's bus names belong to the GUI adapter and its wire decoding only.
    "legit-adapter-names-helper": (None, {
        "apps/packages/app/DBusTransactionService.cpp": 'constexpr const char* kName = "org.holonight.PackageHelper1";\n',
        "apps/packages/app/HelperWire.cpp": "// org.holonight.PackageHelper1 wire types\n",
    }),
    "t001-helper-name-in-controller": ("T-001", {
        "apps/packages/app/TransactionController.cpp": 'auto name = "org.holonight.PackageHelper1";\n'}),
    "t001-helper-name-in-qml": ("T-001", {"qml/transactions/Leak.qml": 'Item { property string n: "org.holonight.PackageHelper1" }\n'}),
    # C-001: libalpm and dbpath names outside the backend and composition roots.
    "c001-alpm-header-in-application": ("C-001", {"src/application/src/leak.cpp": "#include <alpm.h>\n"}),
    "c001-alpm-call-in-domain": ("C-001", {"src/domain/src/leak.cpp": "void f() { alpm_release(h); }\n"}),
    "c001-dbpath-in-gui": ("C-001", {"apps/packages/app/Leak.cpp": 'QString dbpath;\n'}),
    "c001-database-path-in-packaged-service": ("C-001", {"apps/packaged/Leak.cpp": "std::string databasePath;\n"}),
    "c001-alpm-in-qml": ("C-001", {"qml/updates/Leak.qml": "Item { property var h: alpm_db_get_name }\n"}),
    "c001-alpm-in-snapshot-store": ("C-001", {
        "src/persistence/src/json_update_snapshot_store.cpp": "#include <alpm.h>\n"}),
    # C-002: no external process in the checker.
    "c002-qprocess": ("C-002", {"src/backends/src/alpm_update_checker.cpp": "QProcess process;\n"}),
    "c002-system": ("C-002", {"src/backends/src/scratch_dir.cpp": 'int r = system("ls");\n'}),
    "c002-popen": ("C-002", {"src/backends/src/pacman_repositories.cpp": 'FILE* f = popen("pacman-conf", "r");\n'}),
    "c002-execv": ("C-002", {"src/backends/src/alpm_error_mapping.cpp": "execvp(path, argv);\n"}),
    "c002-fork": ("C-002", {"src/application/src/update_check_service.cpp": "pid_t p = fork();\n"}),
    "c002-posix-spawn": ("C-002", {"src/backends/src/pending_update_computation.cpp": "posix_spawn(&pid, p, 0, 0, a, e);\n"}),
    # C-005: no transactions.
    "c005-trans": ("C-005", {"src/backends/src/other.cpp": "alpm_trans_init(handle, 0);\n"}),
    "c005-pacman-command": ("C-005", {"tests/backends/cmd_test.cpp": 'run("pacman -Syu");\n'}),
    "legit-transaction-library-uses-trans": (None, {
        "src/transaction/src/alpm_transaction_engine.cpp": "int r = alpm_trans_commit(h, &d);\n",
        "src/transaction/src/version_policy.cpp": "int x = alpm_pkg_vercmp(a, b);\n",
    }),
    # C-006: carve-out line and fixture-only servers.
    "c006-missing-carve-out": ("C-006", {"AGENTS.md": "# Rules\n"}),
    "c006-duplicated-carve-out": ("C-006", {"AGENTS.md": f"{CARVE_OUT}\n{CARVE_OUT}\n"}),
    "c006-stale-carve-out-wording": ("C-006", {"AGENTS.md": f"{CARVE_OUT}\nTests never run package transactions.\n"}),
    "c006-missing-carve-out-in-claude-md": ("C-006", {"CLAUDE.md": "# Notes\n"}),
    "c006-remote-server-in-tests": ("C-006", {"tests/backends/remote_test.cpp": 'conf = "Server = https://mirror.example/$repo/os/$arch";\n'}),
    "c006-ftp-server-in-test-conf": ("C-006", {"tests/fixtures/pacman.conf": "[core]\nServer = ftp://mirror.example/core\n"}),
    # C-007: no notifications, no NetworkManager.
    "c007-notifications": ("C-007", {"apps/packages/app/Notify.cpp": 'auto n = "org.freedesktop.Notifications";\n'}),
    "c007-network-manager": ("C-007", {"apps/packaged/Net.cpp": 'auto n = "org.freedesktop.NetworkManager";\n'}),
    # C-009: only holonight-packaged checks.
    "c009-checker-in-gui": ("C-009", {"apps/packages/app/X.cpp": "AlpmUpdateChecker checker;\n"}),
    "c009-service-in-gui": ("C-009", {"apps/packages/app/X.h": "UpdateCheckService* service;\n"}),
    "c009-scheduler-in-gui": ("C-009", {"apps/packages/app/X.cpp": "UpdateCheckScheduler scheduler;\n"}),
    "c009-port-in-gui": ("C-009", {"apps/packages/app/X.cpp": "std::shared_ptr<UpdateChecker> c;\n"}),
    # C-010: no input automation in new tests.
    "c010-mouse": ("C-010", {"tests/apps/new_view_test.cpp": "QTest::mouseClick(&w, Qt::LeftButton);\n"}),
    "c010-key": ("C-010", {"tests/apps/new_view_test.cpp": "QTest::keyClick(&w, Qt::Key_A);\n"}),
    "c010-touch": ("C-010", {"tests/apps/new_view_test.cpp": "QTest::touchEvent(&w, d);\n"}),
    # H rules: helper and transaction library.
    "legit-helper-clean": (None, {
        "apps/helper/HelperService.cpp": "#include <QDBusConnection>\nvoid f() {}\n",
        "apps/helper/HelperConfig.cpp": "TransactionConfig c{root, db, conf, cache};\n",
        "src/transaction/src/alpm_transaction_engine.cpp": "#include <alpm.h>\nint r = alpm_trans_prepare(h, &d);\n",
        "src/transaction/include/holonight_packages_transaction/transaction_seams.h": "using Fetch = int (*)(); // alpm_option_set_fetchcb\n",
        "src/transaction/src/fetch_seam.h": "alpm_option_set_fetchcb(handle, cb, ctx);\n",
        "tests/transaction/file_server_test.cpp": 'conf = "Server = file:///tmp/fixture\\n";\n',
    }),
    "h001-dbus-in-application": ("H-001", {"src/application/src/leak.cpp": "#include <QDBusMessage>\n"}),
    "h001-polkit-in-domain": ("H-001", {"src/domain/src/leak.cpp": "const char* a = \"org.freedesktop.PolicyKit1\"; // polkit\n"}),
    "h002-qt-include-in-transaction": ("H-002", {"src/transaction/src/x.cpp": "#include <QString>\n"}),
    "h002-dbus-in-transaction": ("H-002", {"src/transaction/src/x.cpp": "void f(QDBusMessage m);\n"}),
    "h003-system-in-helper": ("H-003", {"apps/helper/HelperService.cpp": 'system("pacman");\n'}),
    "h003-fork-in-transaction": ("H-003", {"src/transaction/src/x.cpp": "pid_t p = fork();\n"}),
    "h004-db-update": ("H-004", {"src/transaction/src/x.cpp": "alpm_db_update(h, db, 0);\n"}),
    "h004-fetchcb-in-helper": ("H-004", {"apps/helper/HelperService.cpp": "alpm_option_set_fetchcb(h, cb, 0);\n"}),
    "h004-db-update-in-helper": ("H-004", {"apps/helper/HelperService.cpp": "alpm_db_update(h, db, 0);\n"}),
    "h004-fetch-pkgurl-in-sync-refresher": ("H-004", {
        "src/transaction/src/sync_refresher.cpp": "alpm_fetch_pkgurl(h, urls, &out);\n"}),
    "h004-fetchcb-in-sync-refresher": ("H-004", {
        "src/transaction/src/sync_refresher.cpp": "alpm_option_set_fetchcb(h, cb, 0);\n"}),
    "legit-db-update-in-sync-refresher": (None, {
        "src/transaction/src/sync_refresher.cpp": "const int r = alpm_db_update(h, dbs, 0);\n"}),
    "h005-compare-versions": ("H-005", {"src/transaction/src/x.cpp": "int compareVersions(const char*, const char*);\n"}),
    "h005-vercmp-in-domain": ("H-005", {"src/domain/src/x.cpp": "int vercmp(a, b);\n"}),
    "legit-prepare-upgrade-method": (None, {"apps/helper/dbus/x.xml": '<method name="PrepareUpgrade"/>\n'}),
    # aur-build-workflow: the helper says "local package", never the source of the file (H-006, S-008).
    "h006-aur-word-in-helper-comment": ("H-006", {"apps/helper/LocalPlan.cpp": "// stages the aur build output\n"}),
    "legit-h006-local-package-wording": (None, {
        "apps/helper/LocalPlan.cpp": "// stages the local package file from its descriptor\n"}),
    # aur-build-workflow C-001: libalpm stays in src/backends and the composition roots, not in the build code.
    "c001-alpm-in-build-runner": ("C-001", {"src/build_runner/src/leak.cpp": "alpm_db_get_pkg(db, name);\n"}),
    "h006-refresh-method": ("H-006", {"apps/helper/dbus/x.xml": '<method name="RefreshDatabases"/>\n'}),
    "h006-sync-method": ("H-006", {"apps/helper/dbus/x.xml": '<method name="SyncDatabases"/>\n'}),
    "h006-rescan-method": ("H-006", {"apps/helper/dbus/x.xml": '<method name="RescanDatabases"/>\n'}),
    "h006-answer-method": ("H-006", {"apps/helper/dbus/x.xml": '<method name="AnswerQuestion"/>\n'}),
    "h006-packagekit": ("H-006", {"apps/helper/CMakeLists.txt": "find_package(PackageKit)\n"}),
    "h013-promotion-outside-driver": ("H-013", {
        "src/transaction/src/alpm_transaction_engine.cpp": "SyncPromotion promotion(live, scratch);\n"}),
    "h013-promotion-in-helper": ("H-013", {"apps/helper/HelperService.cpp": "promoteSyncDatabases(a, b);\n"}),
    "legit-promotion-in-driver": (None, {
        "src/transaction/src/promotion.h": "class SyncPromotion {};\n",
        "src/transaction/src/promotion.cpp": "SyncPromotion::SyncPromotion() {}\n",
        "src/transaction/src/upgrade_driver.cpp": "SyncPromotion promotion(live, scratch);\n",
    }),
    "h007-path-argument": ("H-007", {"apps/helper/dbus/x.xml": '<arg name="pacmanConfPath" type="s"/>\n'}),
    "h007-config-from-adaptor": ("H-007", {"apps/helper/HelperAdaptor.cpp": "TransactionConfig config{a, b, c, d};\n"}),
    "h008-seams-in-main": ("H-008", {"apps/helper/main.cpp": "TransactionSeams seams;\n"}),
    "h008-fault-injector-in-config": ("H-008", {"apps/helper/HelperConfig.cpp": "FaultInjector injector;\n"}),
    "h009-siglevel-parser": ("H-009", {"src/transaction/src/x.cpp": 'if (word == "Required") {}\n'}),
    "h011-private-key-block": ("H-011", {"tests/transaction/key.cpp": 'const char* k = "-----BEGIN PGP PRIVATE KEY BLOCK-----";\n'}),
    "h011-keyring-file": ("H-011", {"tests/fixtures/pubring.kbx": "x"}),
    "h011-gnupg-dir": ("H-011", {"tests/fixtures/private-keys-v1.d/key.key": "x"}),
    "h012-https-server-in-helper-tests": ("H-012", {"tests/helper/x_test.cpp": 'conf = "Server = https://mirror.example/x";\n'}),
    "h012-http-server-in-transaction-tests": ("H-012", {"tests/transaction/x_test.cpp": 'conf = "Server = http://127.0.0.1:1/x";\n'}),
    "h010-input-automation-in-helper-tests": ("C-010", {"tests/helper/x_test.cpp": "QTest::mouseClick(&w, Qt::LeftButton);\n"}),
    # system-upgrade: the GUI's helper calls and its absent actions.
    "u001-unknown-helper-method": ("U-001", {
        "apps/packages/app/DBusTransactionService.cpp": 'QDBusMessage m = call(QStringLiteral("RefreshDatabases"));\n'}),
    "legit-four-helper-methods": (None, {
        "apps/packages/app/DBusTransactionService.cpp": 'call(QStringLiteral("PrepareUpgrade"));\ncall(QStringLiteral("Cancel"));\n'}),
    "u002-per-package-upgrade": ("U-002", {"apps/packages/app/TransactionController.h": "Q_INVOKABLE void upgradePackage();\n"}),
    "u002-standalone-refresh-in-qml": ("U-002", {"qml/updates/UpdatesView.qml": "onClicked: controller.refreshDatabases()\n"}),
    "u003-focus-automation": ("U-003", {"tests/transactions/x_test.cpp": "item->forceActiveFocus();\n"}),
    # transaction-history: the log adapter, the History view-model, the sidebar entry and the log writer.
    "legit-history-adapter-clean": (None, {
        "src/backends/src/pacman_log_parser.cpp": "#include \"pacman_log_parser.h\"\n#include <string_view>\n",
        "src/backends/include/holonight_packages_backends/pacman_log_history_source.h": "#include <filesystem>\n",
        "src/domain/include/holonight_packages_domain/history_source.h": "#include <chrono>\n",
        "src/backends/src/alpm_update_checker.cpp": "#include <alpm.h>\n#include <QString>\n",
    }),
    "y001-qt-include-in-history-adapter": ("Y-001", {
        "src/backends/src/pacman_log_history_source.cpp": "#include <QString>\n"}),
    "y001-alpm-include-in-history-adapter": ("Y-001", {"src/backends/src/pacman_log_parser.cpp": "#include <alpm.h>\n"}),
    "y001-qt-include-in-history-port": ("Y-001", {
        "src/domain/include/holonight_packages_domain/history_source.h": "#include <QDateTime>\n"}),
    "legit-history-model-uses-port": (None, {
        "apps/packages/app/HistoryModel.cpp": "#include \"holonight_packages_domain/history_source.h\"\n",
        "apps/packages/app/PackagesApplication.cpp": "#include \"holonight_packages_backends/pacman_log_history_source.h\"\n",
    }),
    "y002-adapter-header-in-view-model": ("Y-002", {
        "apps/packages/app/HistoryModel.cpp": "#include \"holonight_packages_backends/pacman_log_history_source.h\"\n"}),
    "y002-helper-client-in-view-model": ("Y-002", {
        "apps/packages/app/HistoryFilterModel.cpp": "#include \"TransactionController.h\"\n"}),
    "y002-helper-call-in-history-page": ("Y-002", {
        "qml/history/HistoryToolbar.qml": "Item { property var c: TransactionController }\n"}),
    "legit-history-sidebar": (None, {"qml/workspace/Sidebar.qml": SIDEBAR_OK}),
    "y003-history-nav-disabled": ("Y-003", {"qml/workspace/Sidebar.qml": SIDEBAR_OK.replace(
        'onClicked: root.pageRequested("history")', 'enabled: false')}),
    "y003-history-nav-not-last": ("Y-003", {"qml/workspace/Sidebar.qml": SIDEBAR_OK.replace(
        '"sidebarInstalledNav"', '"sidebarPlaceholder"').replace(
        '"sidebarHistoryNav"', '"sidebarInstalledNav"', 1).replace(
        '"sidebarPlaceholder"', '"sidebarHistoryNav"').replace(
        'pageRequested("installed")', 'pageRequested("history")', 1)}),
    "y003-history-nav-missing": ("Y-003", {"qml/workspace/Sidebar.qml": "Item {}\n"}),
    "y005-history-in-dbus-xml": ("Y-005", {
        "apps/packaged/dbus/org.holonight.Packages1.Updates.xml": '<property name="HistoryCount" type="u"/>\n'}),
    "legit-logaction-in-history-tag": (None, {
        "src/transaction/src/history_tag.cpp": 'alpm_logaction(handle, "HOLONIGHT", "%s\\n", text);\n'}),
    "h014-logaction-in-driver": ("H-014", {
        "src/transaction/src/execution_driver.cpp": 'alpm_logaction(handle_, "HOLONIGHT", "x\\n");\n'}),
    "h014-logaction-in-gui": ("H-014", {"apps/packages/app/Leak.cpp": "alpm_logaction(h, p, f);\n"}),
    "c005-trans-in-history-source": ("C-005", {
        "src/backends/src/pacman_log_parser.cpp": "alpm_trans_release(handle);\n"}),
    # deterministic-advisor (DESIGN section 14).
    "legit-advisor-is-plain-cpp": (None, {
        "src/advisor/src/rule_x.cpp": "#include <algorithm>\n#include <string>\nvoid ruleX();\n",
        "src/platform/src/reader.cpp": "#include <filesystem>\n#include <fstream>\n",
    }),
    "a101-qt-in-advisor": ("A-101", {"src/advisor/src/leak.cpp": "#include <QString>\n"}),
    "a101-file-access-in-advisor": ("A-101", {"src/advisor/src/leak.cpp": "#include <fstream>\n"}),
    "a101-clock-in-advisor": ("A-101", {"src/advisor/src/leak.cpp": "auto t = std::chrono::steady_clock::now();\n"}),
    "a102-dbus-in-collector": ("A-102", {"src/platform/src/leak.cpp": "QDBusMessage m;\n"}),
    "a102-helper-in-advisor": ("A-102", {"src/advisor/src/leak.cpp": "// org.holonight.PackageHelper1\n"}),
    "a103-helper-links-advisor": ("A-103", {"apps/helper/CMakeLists.txt": "target_link_libraries(x holonight_packages_advisor)\n"}),
    "a104-text-match-in-driver": ("A-104", {
        "src/transaction/src/execution_driver.cpp": 'logMentions(lines, "command failed to execute correctly");\n'}),
    "a105-vendor-in-rule": ("A-105", {"src/advisor/src/rule_g1.cpp": 'if (name == "nvidia") {}\n'}),
    "a106-list-without-comment": ("A-106", {
        "src/advisor/src/rule_b1.cpp": 'inline constexpr std::array<std::string_view, 2> kMicrocodePackages{"a", "b"};\n'}),
    "a106-list-defined-twice": ("A-106", {
        "src/advisor/src/rule_b1.cpp": "// KNOWN FRAGILITY (deterministic-advisor)\ninline constexpr std::array<int, 1> kMessageBusPackages{1};\n",
        "src/advisor/src/other.cpp": "// KNOWN FRAGILITY (deterministic-advisor)\ninline constexpr std::array<int, 1> kMessageBusPackages{1};\n"}),
    "legit-list-with-comment": (None, {
        "src/advisor/src/rule_b1.cpp": "// KNOWN FRAGILITY (deterministic-advisor SPEC REQ-C-006): the list.\n"
                                       "inline constexpr std::array<int, 1> kMicrocodePackages{1};\n"}),
    "a108-colour-literal-in-card": ("A-108", {"qml/advisor/AdvisorCard.qml": 'Rectangle { color: "#ff0000" }\n'}),
    "a109-host-root-in-collector-test": ("A-109", {"tests/platform/leak_test.cpp": 'roots.proc = "/proc";\n'}),
    "a109-fact-roots-default": ("A-109", {
        "src/platform/include/holonight_packages_platform/fact_roots.h": 'struct FactRoots {\n  std::filesystem::path proc = "/proc";\n};\n'}),
    # arch-news-matching (DESIGN section 11.3).
    "legit-gui-reads-the-news-cache": (None, {
        "apps/packages/app/PackagesApplication.cpp": '#include "holonight_packages_persistence/json_news_cache_store.h"\n',
        "src/application/src/arch_news_input.cpp": "auto input = buildNewsInput(store, now);\n",
        "tests/news/arch_news_fetcher_test.cpp":
            'EXPECT_EQ(resolveFeedUrl(env).url, QUrl(QStringLiteral("https://archlinux.org/feeds/news/")));\n'
            'const auto item = rssItem("a", "https://archlinux.org/news/a/");\n'}),
    "n001-network-in-gui": ("N-001", {"apps/packages/app/Leak.cpp": "#include <QNetworkAccessManager>\n"}),
    "n001-fetcher-linked-by-gui": ("N-001", {
        "apps/packages/CMakeLists.txt": "target_link_libraries(holonight-packages PRIVATE holonight_packages_news_fetcher)\n"}),
    "n001-feed-url-in-qml": ("N-001", {"qml/advisor/AdvisorCard.qml": 'readonly property string u: "https://archlinux.org/feeds/news/"\n'}),
    "n002-file-in-news-rule": ("N-002", {"src/advisor/src/arch_news_rule.cpp": "QFile cache(path);\n"}),
    "n003-news-in-helper": ("N-003", {"apps/helper/HelperService.cpp": '#include "holonight_packages_backends/arch_news_fetcher.h"\n'}),
    "n003-network-in-transaction": ("N-003", {"src/transaction/CMakeLists.txt": "target_link_libraries(t Qt6::Network)\nQNetworkReply\n"}),
    "n004-test-fetches-live-feed": ("N-004", {
        "tests/news/leak_test.cpp": 'ArchNewsOptions options{.url = QUrl(QStringLiteral("https://archlinux.org/feeds/news/"))};\n'}),
    "n004-test-uses-the-default-url": ("N-004", {"tests/packaged/packaged_news_test.cpp": "options.url = QUrl(QString::fromLatin1(kArchNewsUrl));\n"}),
    # external-sources-aur (DESIGN section 11.3).
    "s001-aur-client-in-gui": ("S-001", {"apps/packages/app/Leak.cpp": '#include "holonight_packages_backends/aur_client.h"\nAurClient c;\n'}),
    "s001-aur-linked-by-gui": ("S-001", {
        "apps/packages/CMakeLists.txt": "target_link_libraries(holonight-packages PRIVATE holonight_packages_aur)\n"}),
    "s001-rpc-url-in-qml": ("S-001", {"qml/explore/Leak.qml": 'Item { property string u: "https://aur.archlinux.org/rpc/v5/" }\n'}),
    "s001-hardened-get-in-application": ("S-001", {"src/application/src/leak.cpp": "HardenedHttpGet get;\n"}),
    "legit-gui-links-the-status-store": (None, {
        "apps/packages/CMakeLists.txt": "target_link_libraries(holonight-packages PRIVATE holonight_packages_aur_status_store)\n",
        "apps/packages/app/AurStatusReader.cpp": "// reads aur-status.json\n"}),
    "s002-plugin-loader": ("S-002", {"apps/packaged/SourceRegistry.cpp": "QPluginLoader loader(path);\n"}),
    "s002-dlopen": ("S-002", {"src/backends/src/leak.cpp": 'void* h = dlopen("x.so", RTLD_NOW);\n'}),
    "s003-second-remote-source": ("S-003", {
        "src/backends/src/flatpak_source.cpp": "class FlatpakSource final : public holonight_packages_application::RemotePackageSource {};\n"}),
    "legit-aur-source-and-registry": (None, {
        "src/backends/include/holonight_packages_backends/aur_source.h":
            "class AurSource final : public holonight_packages_application::RemotePackageSource {};\n",
        "apps/packaged/SourceRegistry.h": "std::vector<std::shared_ptr<holonight_packages_application::RemotePackageSource>> s;\n",
        "tests/support/fake_remote_source.h": "class FakeRemoteSource final : public RemotePackageSource {};\n"}),
    "s004-extra-label-in-qml": ("S-004", {"qml/explore/Leak.qml": 'Item { visible: fact.label === "Votes" }\n'}),
    "s004-extra-key-in-service": ("S-004", {"apps/packaged/SourcesService.cpp": 'if (extra.key == "upstream_url") {}\n'}),
    "legit-extra-labels-in-the-builder": (None, {
        "src/backends/src/aur_source.cpp": 'add("votes", "Votes", n);\nadd("upstream_url", "Upstream URL", u);\n'}),
    "s005-test-searches-the-live-aur": ("S-005", {
        "tests/aur/leak_test.cpp": 'const QUrl base(QStringLiteral("https://aur.archlinux.org/rpc/v5/"));\n'}),
    "s005-test-uses-the-default-base": ("S-005", {"tests/packaged/leak_test.cpp": "url = QString::fromLatin1(kAurRpcBase.data());\n"}),
    "legit-aur-url-assertions-and-links": (None, {
        "tests/aur/aur_client_test.cpp":
            'EXPECT_EQ(search.toString(), u"https://aur.archlinux.org/rpc/v5/search/x?by=name-desc");\n',
        "tests/support/fake_sources_client.h": '{.label = "View on AUR", .url = "https://aur.archlinux.org/packages/{name}"},\n'}),
    "s006-repository-install-on-remote-details": ("S-006", {
        "qml/explore/ExploreRemoteDetails.qml": "Controls.Button { onClicked: transactionController.requestInstall(n) }\n"}),
    "s006-install-kind-on-remote-details": ("S-006", {
        "qml/explore/ExploreRemoteDetails.qml": 'PackageDetailContent { actionKind: "install" }\n'}),
    "legit-remote-build-install": (None, {
        "qml/explore/ExploreRemoteDetails.qml":
            'Controls.Button { text: qsTr("Install…"); onClicked: root.buildsController.begin(n, "install") }\n'}),
    "s006-remote-details-with-actions": ("S-006", {
        "qml/explore/ExploreRemoteDetails.qml": "PackageDetailContent { showActions: true }\n"}),
    "legit-remote-installed-marker": (None, {
        "qml/explore/ExploreRemoteRow.qml": 'HnLabel { objectName: "exploreRemoteRowInstalled"; text: qsTr("Installed") }\n',
        "qml/explore/ExploreDetailPanel.qml": 'PackageDetailContent { showActions: true; actionKind: "install" }\n'}),
    "s007-rich-text-in-explore": ("S-007", {"qml/explore/Leak.qml": "Text { textFormat: Text.RichText }\n"}),
    "s007-styled-text-in-updates": ("S-007", {"qml/updates/Leak.qml": "Text { textFormat: Text.StyledText }\n"}),
    "b007-rich-text-in-builds": ("B-007", {"qml/builds/Leak.qml": "TextArea { textFormat: TextEdit.RichText }\n"}),
    "b007-styled-text-in-review": ("B-007", {"qml/builds/ReviewLeak.qml": "Text { textFormat: Text.StyledText }\n"}),
    "legit-plain-text-in-builds": (None, {"qml/builds/Plain.qml": "TextArea { textFormat: TextEdit.PlainText }\n"}),
    "s008-aur-in-helper": ("S-008", {"apps/helper/HelperService.cpp": "AurStatus status;\n"}),
    "s008-network-in-transaction": ("S-008", {"src/transaction/src/leak.cpp": "#include <QNetworkReply>\n"}),
    "s008-external-updates-in-protocol": ("S-008", {
        "src/helper_protocol/include/x.h": "QMap<QString, uint> ExternalUpdates;\n"}),
    # One comparison loop.
    "f007-second-vercmp": ("F-007", {"src/backends/src/other.cpp": "if (alpm_pkg_vercmp(a, b) > 0) {}\n"}),
    "legit-f007-aur-version-compare": (None, {
        "src/backends/src/alpm_version_compare.cpp": "return alpm_pkg_vercmp(l.c_str(), r.c_str());\n"}),
    # aur-build-workflow B-006: package files are loaded only where the signature level is decided on purpose.
    "b006-pkg-load-in-resolver": ("B-006", {
        "src/transaction/src/plan_resolver.cpp": "alpm_pkg_load(handle, file, 1, 0, &pkg);\n"}),
    "b006-pkg-load-in-gui": ("B-006", {"apps/packages/app/Leak.cpp": "alpm_pkg_load(h, f, 1, 0, &p);\n"}),
    "b006-unsigned-level-elsewhere": ("B-006", {
        "src/transaction/src/execution_driver.cpp": "const int level = kLocalPackageSigLevel;\n"}),
    "legit-b006-local-package": (None, {
        "src/transaction/src/local_package.cpp":
            "constexpr int kLocalPackageSigLevel = 0;\nalpm_pkg_load(h, f, 1, kLocalPackageSigLevel, &p);\n"}),
    "legit-b006-built-package-reader": (None, {
        "src/backends/src/alpm_built_package_reader.cpp": "alpm_pkg_load(h, f, 0, 0, &p);\n"}),
    # aur-build-workflow B-001: the GUI side runs no process, git, makepkg or network code.
    "b001-qprocess-in-gui": ("B-001", {"apps/packages/app/BuildsController.cpp": "QProcess process;\n"}),
    "b001-git-program-in-application": ("B-001", {
        "src/application/src/build_flow.cpp": 'const char* program = "/usr/bin/git";\n'}),
    "b001-makepkg-in-qml": ("B-001", {"qml/builds/BuildPage.qml": 'Text { text: "makepkg runs" }\n'}),
    "b001-network-in-gui": ("B-001", {"apps/packages/app/Fetch.cpp": "QNetworkAccessManager manager;\n"}),
    "legit-b001-service-runs-git": (None, {
        "src/build_runner/src/git_runner.cpp": 'const char* program = "/usr/bin/git";\n'}),
    "legit-b001-digit-word": (None, {"apps/packages/app/Format.cpp": "int digits = 0;  // a git-like id is data\n"}),
    # aur-build-workflow B-004: the GUI links none of the build libraries.
    "b004-gui-links-runner": ("B-004", {
        "apps/packages/CMakeLists.txt": "target_link_libraries(holonight-packages PRIVATE holonight_packages_build_runner)\n"}),
    "b004-application-links-store": ("B-004", {
        "src/application/CMakeLists.txt": "target_link_libraries(x PUBLIC holonight_packages_build_store)\n"}),
    "legit-b004-builds-protocol": (None, {
        "apps/packages/CMakeLists.txt": "target_link_libraries(holonight-packages PRIVATE holonight_packages_builds_protocol)\n"}),
    # aur-build-workflow B-005: PrepareLocalPlan stays in the helper, its protocol and the GUI adapter.
    "b005-local-plan-in-controller": ("B-005", {
        "apps/packages/app/TransactionController.cpp": 'call(QStringLiteral("PrepareLocalPlan"));\n'}),
    "b005-local-plan-in-packaged": ("B-005", {"apps/packaged/BuildHost.cpp": 'const char* method = "PrepareLocalPlan";\n'}),
    "legit-b005-comment": (None, {"src/domain/include/holonight_packages_domain/x.h": "// the files of PrepareLocalPlan\n"}),
    "legit-b005-adapter": (None, {
        "apps/packages/app/DBusTransactionService.cpp": 'message = call(QStringLiteral("PrepareLocalPlan"));\n'}),
    # aur-build-workflow U-001 (amended) and T-001 (amended).
    "u001-unknown-helper-method": ("U-001", {
        "apps/packages/app/DBusTransactionService.cpp": 'call(QStringLiteral("InstallFile"));\n'}),
    "legit-u001-local-plan": (None, {
        "apps/packages/app/DBusTransactionService.cpp": 'call(QStringLiteral("PrepareLocalPlan"));\n'}),
    "t001-builds-client-names-helper": ("T-001", {
        "apps/packages/app/DBusBuildsClient.cpp": 'constexpr auto kName = "org.holonight.PackageHelper1";\n'}),
    "t001-builds-client-names-sources": ("T-001", {
        "apps/packages/app/DBusBuildsClient.cpp": '// calls org.holonight.Packages1.Sources\n'}),
    "legit-t001-builds-interface": (None, {
        "apps/packages/app/DBusBuildsClient.cpp": '// org.holonight.Packages1.Builds on "org.holonight.Packages1"\n'}),
    # aur-build-workflow B-002: one production file starts processes.
    "b002-qprocess-in-packaged": ("B-002", {"apps/packaged/BuildHost.cpp": "QProcess process;\n"}),
    "b002-system-in-backends": ("B-002", {"src/backends/src/leak.cpp": 'std::system("git clone x");\n'}),
    "b002-bare-system-in-build": ("B-002", {"src/build/src/leak.cpp": 'system("makepkg");\n'}),
    "b002-fork-in-build-runner": ("B-002", {"src/build_runner/src/git_runner.cpp": "pid_t child = fork();\n"}),
    "legit-b002-process-runner": (None, {
        "src/build_runner/src/qt_process_runner.cpp": "QProcess process;\nprocess.start();\n"}),
    "legit-b002-locale-system": (None, {
        "apps/packages/app/Format.cpp": "auto locale = QLocale::system();\nstatic Options system();\n// reads the system (no defaults)\n"}),
    # aur-build-workflow B-003: no AUR helper or privilege tool as a program name.
    "b003-sudo-in-build-runner": ("B-003", {
        "src/build_runner/src/build_engine.cpp": 'spec.arguments = {"/usr/bin/sudo", "pacman"};\n'}),
    "b003-yay-in-packaged": ("B-003", {"apps/packaged/BuildWiring.cpp": 'const char* helper = "yay";\n'}),
    "legit-b003-comment": (None, {
        "src/build/src/sandbox_command.cpp": "// NoNewPrivileges: sudo cannot gain rights in the unit.\n"}),
    # aur-build-workflow B-008: nothing skips the review gate.
    "b008-skip-review-option": ("B-008", {
        "src/build_runner/src/build_engine.cpp": "if (options_.skipReview) { return start(build); }\n"}),
    "b008-review-variable": ("B-008", {
        "apps/packaged/BuildWiring.cpp": 'qEnvironmentVariableIsSet("HOLONIGHT_NO_REVIEW");\n'}),
    "b008-cli-flag-in-qml": ("B-008", {"qml/builds/BuildReviewPage.qml": 'property string flag: "--skip-review"\n'}),
    # aur-build-workflow B-009: no recipe text in the journal.
    "b009-pkgver-in-journal": ("B-009", {
        "apps/packaged/BuildJournal.cpp": 'qInfo().noquote() << "pkgver" << QString::fromStdString(version);\n'}),
    "b009-sources-in-runner": ("B-009", {
        "src/build_runner/src/build_engine.cpp": 'qWarning() << "source=" << line;\n'}),
    "legit-b009-journal-line": (None, {
        "apps/packaged/BuildJournal.cpp":
            'qInfo().noquote() << "holonight-packaged:" << QString::fromStdString(buildJournalLine(entry));\n'}),
    "legit-b008-review-words": (None, {
        "src/build_runner/src/build_engine.cpp": "// The review idle timer; reviewFiles() keeps the review open.\n"}),
    # aur-bulk-update DESIGN 10.3: B-010 to B-013 and the T-001 and B-008 extensions.
    "b010-batches-name-in-the-controller": ("B-010", {
        "apps/packages/app/BatchController.cpp": 'const QString iface = "org.holonight.Packages1.Batches";\n'}),
    "b010-batches-name-in-the-builds-service": ("B-010", {
        "apps/packaged/BuildsService.cpp": 'call("org.holonight.Packages1.Batches", "Skip");\n'}),
    "legit-b010-wire-constant-and-client": (None, {
        "src/builds_protocol/BatchesProtocol.h":
            'inline constexpr std::string_view kInterfaceName = "org.holonight.Packages1.Batches";\n',
        "apps/packaged/BatchesAdaptor.h": 'Q_CLASSINFO("D-Bus Interface", "org.holonight.Packages1.Batches")\n',
        "apps/packages/app/DBusBatchesClient.cpp": "// the client of org.holonight.Packages1.Batches\n"}),
    "t001-batches-client-names-builds": ("T-001", {
        "apps/packages/app/DBusBatchesClient.cpp": 'const auto other = QStringLiteral("org.holonight.Packages1.Builds");\n'}),
    "b011-batch-flow-approves-a-member-build": ("B-011", {
        "src/application/src/batch_flow.cpp": "builds_.approve(member.build, commit, done);\n"}),
    "b011-batch-flow-installs-a-member-build": ("B-011", {
        "src/application/src/batch_flow.cpp": "builds_.beginInstall(member.build, names, done);\n"}),
    "b011-builds-controller-in-batch-qml": ("B-011", {
        "qml/builds/BatchInstallPage.qml": "Controls.Button { onClicked: buildsController.install() }\n"}),
    "legit-b011-review-and-log-reads": (None, {
        "src/application/src/batch_flow.cpp":
            "builds_.reviewPlan(build, done);\nbuilds_.reviewFiles(build, done);\nbuilds_.attach(build, 0, done);\n",
        "qml/builds/BuildReadyPage.qml": "Controls.Button { onClicked: root.controller.install() }\n"}),
    "b012-size-on-the-checklist": ("B-012", {
        "qml/builds/BatchChecklistPage.qml": 'HnLabel { rawText: qsTr("%1 MiB").arg(total) }\n'}),
    "b012-bytes-in-the-checklist-model": ("B-012", {
        "apps/packages/app/BatchChecklistModel.cpp": "qint64 bytes = 0;\n"}),
    "legit-b012-counts-and-the-4b-binary-size": (None, {
        "qml/builds/BatchChecklistPage.qml": 'HnLabel { rawText: qsTr("%1 packages, %2 package files") }\n',
        "qml/builds/ReviewFileList.qml": 'HnLabel { rawText: qsTr("Binary file, %1 bytes").arg(size) }\n'}),
    "b013-execute-in-the-batch-engine": ("B-013", {
        "src/build_runner/src/batch_engine.cpp": "helper.Execute(plan_id);\n"}),
    "b013-prepare-plan-in-the-batches-service": ("B-013", {
        "apps/packaged/BatchesService.cpp": 'call("PreparePlan", names);\n'}),
    "b013-pacman-in-the-batch-engine": ("B-013", {
        "src/build_runner/src/batch_engine.cpp": 'const char* tool = "pacman";\n'}),
    "b008-skip-review-control-in-the-batch": ("B-008", {
        "qml/builds/BatchReviewPage.qml": 'Controls.Button { text: qsTr("Skip review") }\n'}),
    "b008-skip-all-in-the-batch-review": ("B-008", {
        "qml/builds/BatchReviewPage.qml": "Controls.Button { onClicked: root.controller.skip() }\n"}),
    "legit-skip-this-package-while-building": (None, {
        "qml/builds/BatchProgressPage.qml": 'Controls.Button { text: qsTr("Skip this package") }\n'}),
}


def run(case: str, expected: str | None, overlay: dict[str, str | None]) -> str | None:
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        files = dict(BASELINE)
        files.update(overlay)
        for relative, content in files.items():
            if content is None:
                continue
            path = root / relative
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(content)
        result = subprocess.run([sys.executable, str(CHECKER), "--root", str(root)], capture_output=True, text=True)
    output = result.stdout + result.stderr
    if expected is None:
        return None if result.returncode == 0 else f"{case}: expected a clean run, got:\n{output}"
    if result.returncode == 0:
        return f"{case}: expected {expected} to fire, but the run was clean"
    if not any(line.startswith(expected + " ") for line in result.stdout.splitlines()):
        return f"{case}: expected {expected}, got:\n{output}"
    return None


def git(root: Path, *args: str) -> None:
    subprocess.run(["git", "-c", "user.name=t", "-c", "user.email=t@example.invalid", *args], cwd=root, check=True,
                   capture_output=True)


BASE_CASE_COUNT = 7


def base_cases() -> list[str]:
    """Y-004: with --base, a change in apps/packaged fails; A-107: apps/helper/dbus may only gain lines; S-009: the
    package model and the Installed filter stay unchanged."""
    failures: list[str] = []
    changes = {
        "legit-base-unchanged-frozen-dirs": (None, "apps/packages/app/HistoryModel.cpp"),
        "y004-packaged-changed": ("Y-004", "apps/packaged/UpdateService.cpp"),
        "legit-helper-dbus-gains-lines": (None, "apps/helper/dbus/org.holonight.PackageHelper1.xml"),
        "a107-helper-dbus-line-changed": ("A-107", "apps/helper/dbus/org.holonight.PackageHelper1.xml!"),
        "y004-packaged-new-file": ("Y-004", "apps/packaged/HistoryService.cpp"),
        "s009-package-model-changed": ("S-009", "src/domain/include/holonight_packages_domain/package.h"),
        "s009-installed-filter-changed": ("S-009", "apps/packages/app/InstalledPackagesFilterModel.cpp"),
    }
    for case, (expected, changed) in changes.items():
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            files = dict(BASELINE)
            files.update({
                "apps/packaged/UpdateService.cpp": "int x;\n",
                "apps/helper/dbus/org.holonight.PackageHelper1.xml": "<node/>\n",
                "apps/packages/app/HistoryModel.cpp": "int y;\n",
                "src/domain/include/holonight_packages_domain/package.h": "struct Package {};\n",
                "apps/packages/app/InstalledPackagesFilterModel.cpp": "int z;\n",
            })
            for relative, content in files.items():
                path = root / relative
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(content)
            git(root, "init", "-q")
            git(root, "add", "-A")
            git(root, "commit", "-q", "-m", "base")
            rewrite = changed.endswith("!")
            target = root / changed.rstrip("!")
            if rewrite:
                target.write_text("<node name='changed'/>\n")
            else:
                target.write_text((target.read_text() if target.exists() else "") + "// changed\n")
            result = subprocess.run([sys.executable, str(CHECKER), "--root", str(root), "--base", "HEAD"],
                                    capture_output=True, text=True)
        fired = expected is not None and any(line.startswith(expected + " ") for line in result.stdout.splitlines())
        if expected is None and result.returncode != 0:
            failures.append(f"{case}: expected a clean run, got:\n{result.stdout}{result.stderr}")
        if expected is not None and not fired:
            failures.append(f"{case}: expected {expected}, got:\n{result.stdout}{result.stderr}")
    return failures


def main() -> int:
    failures = [message for case, (expected, overlay) in CASES.items() if (message := run(case, expected, overlay))]
    failures += base_cases()
    for message in failures:
        print(message, file=sys.stderr)
    if failures:
        return 1
    print(f"Layering policy fixtures passed ({len(CASES)} cases, {BASE_CASE_COUNT} base cases)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
