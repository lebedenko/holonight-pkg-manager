pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import Holonight.Core
import HolonightPackages
import "../builds"
import "../explore"
import "../history"
import "../packages"
import "../transactions"
import "../updates"

Rectangle {
    id: root

    required property InstalledPackagesModel installedPackagesModel
    required property UpdatesModel updatesModel
    required property ExploreModel exploreModel
    // Optional: pending-update count published by holonight-packaged. Null, or available === false, hides the badge.
    property UpdateStatusPresentation updateStatusClient: null
    // Optional: the online-check view-model. Null hides the Check now control.
    property UpdateCheckModel updateCheckModel: null
    // Optional: the install/remove view-model. Null leaves the Install and Remove controls disabled and shows no dialog.
    property TransactionController transactionController: null
    // Optional: the History page model (transaction-history). Null leaves the History page empty.
    property HistoryModel historyModel: null
    // Optional (external-sources-aur): remote sources of Explore, informational external updates, and the opener of
    // record links. Null leaves each page as it was.
    property ExploreSourcesController exploreSources: null
    property ExternalUpdatesModel externalUpdates: null
    property LinkOpener linkOpener: null
    // Optional (aur-build-workflow): the AUR build view-model. Null shows no build action, dialog or indicator.
    property BuildsController buildsController: null
    // aur-bulk-update: the batch update of AUR packages; inert while null.
    property BatchController batchController: null

    // Installed stays the landing page until the Updates page gains an advisor and update actions.
    property string currentPage: "installed"
    readonly property var pageIndex: ({ installed: 0, updates: 1, explore: 2, history: 3 })

    width: 1360
    height: 890
    color: HoloniightPalette.background

    Component.onCompleted: HoloniightPalette.reload()

    RowLayout {
        anchors.fill: parent
        spacing: 0

        Sidebar {
            checkHistoryText: root.updateCheckModel ? root.updateCheckModel.checkHistoryText : qsTr("Not checked yet")
            currentPage: root.currentPage
            updatesBadgeText: root.updateStatusClient ? root.updateStatusClient.badgeText : ""
            Layout.preferredWidth: 196
            Layout.fillHeight: true
            Layout.margins: 12

            onPageRequested: page => root.currentPage = page
        }

        StackLayout {
            objectName: "workspacePages"
            currentIndex: root.pageIndex[root.currentPage] ?? 0
            Layout.fillWidth: true
            Layout.fillHeight: true

            InstalledPackagesView {
                objectName: "installedPage"
                installedPackagesModel: root.installedPackagesModel
                transactionController: root.transactionController
                linkOpener: root.linkOpener
                buildsController: root.buildsController
            }

            UpdatesView {
                objectName: "updatesPage"
                active: root.currentPage === "updates"
                updatesModel: root.updatesModel
                updateCheckModel: root.updateCheckModel
                transactionController: root.transactionController
                externalUpdates: root.externalUpdates
                buildsController: root.buildsController
                batchController: root.batchController
            }

            ExploreView {
                objectName: "explorePage"
                selected: root.currentPage === "explore"
                exploreModel: root.exploreModel
                transactionController: root.transactionController
                sourcesController: root.exploreSources
                buildsController: root.buildsController
            }

            HistoryView {
                objectName: "historyPage"
                historyModel: root.historyModel
                active: root.currentPage === "history"
            }
        }
    }

    // Inert while transactionController is null.
    TransactionDialog {
        controller: root.transactionController
    }

    // Inert while buildsController is null.
    BuildDialog {
        id: buildDialog

        controller: root.buildsController
    }

    // Inert while batchController is null (aur-bulk-update).
    BatchDialog {
        id: batchDialog

        controller: root.batchController
    }

    // A hidden build or the newest retained log (REQ-F-038), and a hidden batch that runs or waits (aur-bulk-update).
    Column {
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: 16
        spacing: 8

        Loader {
            objectName: "batchIndicatorLoader"
            active: root.batchController !== null && root.batchController.active && batchDialog.hidden

            sourceComponent: BuildIndicator {
                objectName: "batchIndicator"
                label: qsTr("AUR updates: %1").arg(root.batchController.stateText)
                onShowRequested: batchDialog.show()
            }
        }

        Loader {
            objectName: "buildIndicatorLoader"
            active: root.buildsController !== null
                    && (root.buildsController.open ? buildDialog.hidden : root.buildsController.retainedLog)

            sourceComponent: BuildIndicator {
                label: root.buildsController.open
                       ? qsTr("Build: %1 — %2").arg(root.buildsController.packageName).arg(root.buildsController.stateText)
                       : qsTr("Build log: %1").arg(root.buildsController.retainedPackage)
                onShowRequested: {
                    if (!root.buildsController.open) {
                        root.buildsController.openRetained()
                    }
                    buildDialog.show()
                }
            }
        }
    }
}
