import QtQuick
import QtQuick.Layouts
import Holonight.Core
import HolonightPackages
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
            }

            UpdatesView {
                objectName: "updatesPage"
                active: root.currentPage === "updates"
                updatesModel: root.updatesModel
                updateCheckModel: root.updateCheckModel
                transactionController: root.transactionController
                externalUpdates: root.externalUpdates
            }

            ExploreView {
                objectName: "explorePage"
                selected: root.currentPage === "explore"
                exploreModel: root.exploreModel
                transactionController: root.transactionController
                sourcesController: root.exploreSources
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
}
