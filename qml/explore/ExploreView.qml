pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import Holonight.Core
import Holonight.Controls
import HolonightPackages
import "../updates"

// Read-only search over configured sync repositories. Root is a plain Item; all state lives in the ExploreModel, so
// destroying and recreating this page loses nothing.
Item {
    id: root

    required property ExploreModel exploreModel
    // Optional TransactionController, passed down to the detail panel's Install control.
    property TransactionController transactionController: null
    // Optional (external-sources-aur): the remote sources. Null leaves the page exactly as before; set, the source
    // selector is shown and a selected remote source replaces the local results (REQ-F-034, REQ-F-042).
    property ExploreSourcesController sourcesController: null
    // Optional (aur-build-workflow): Install of a remote record through a build; null hides it.
    property BuildsController buildsController: null

    property bool selected: true
    property bool componentReady: false

    readonly property bool remoteSelected: root.sourcesController !== null && !root.sourcesController.localSelected
    readonly property bool localShown: !root.remoteSelected

    // The search text is shared by every source; the controller applies its own rules to it (REQ-F-025, REQ-F-026).
    function forwardQuery(): void {
        if (root.sourcesController !== null)
            root.sourcesController.setQuery(root.exploreModel.searchText)
    }
    // Opening the page makes the sources available (REQ-F-053); the client activates the service at most once.
    function activateSources(): void {
        if (root.componentReady && root.selected && root.visible && root.sourcesController !== null)
            root.sourcesController.activate()
    }

    Component.onCompleted: {
        root.componentReady = true
        root.forwardQuery()
        root.activateSources()
    }
    onSourcesControllerChanged: {
        root.forwardQuery()
        root.activateSources()
    }
    onSelectedChanged: root.activateSources()
    onVisibleChanged: root.activateSources()

    Connections {
        target: root.exploreModel

        function onSearchTextChanged(): void {
            root.forwardQuery()
        }
    }

    readonly property bool hasIndex: root.exploreModel.state === ExploreModel.Hint
                                     || root.exploreModel.state === ExploreModel.NoMatches
                                     || root.exploreModel.state === ExploreModel.Results
    readonly property string reloadBannerText: root.exploreModel.dataAsOf.getTime() > 0
        ? qsTr("Reload failed: %1. Showing data from %2.")
            .arg(root.exploreModel.reloadErrorMessage)
            .arg(root.exploreModel.dataAsOf.toLocaleString(Qt.locale(), Locale.ShortFormat))
        : qsTr("Reload failed: %1.").arg(root.exploreModel.reloadErrorMessage)

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 16
        spacing: 12

        ExploreHeadline {
            objectName: "exploreHeadline"
            visible: root.localShown
            exploreModel: root.exploreModel
            Layout.fillWidth: true
        }

        Loader {
            active: root.sourcesController !== null
            visible: active
            Layout.fillWidth: true

            sourceComponent: ExploreSourceSelector {
                objectName: "exploreSourceSelectorBar"
                controller: root.sourcesController
            }
        }

        UpdatesInlineNotice {
            objectName: "exploreReloadBanner"
            visible: root.localShown && root.exploreModel.reloadErrorMessage.length > 0
            status: HnStatusIndicator.Error
            text: root.reloadBannerText
            Layout.fillWidth: true
        }

        UpdatesInlineNotice {
            objectName: "exploreStaleHint"
            visible: root.localShown && root.hasIndex && root.exploreModel.databasesStale
            status: HnStatusIndicator.Warning
            text: root.exploreModel.staleHintText
            Layout.fillWidth: true
        }

        Controls.ProgressBar {
            objectName: "exploreProgressBar"
            indeterminate: true
            visible: root.localShown ? root.exploreModel.loading
                                     : root.sourcesController.state === ExploreSourcesController.Loading
            Layout.fillWidth: true
        }

        // The source's own trust notice, outside the scrolled list so it stays visible (REQ-F-039).
        UpdatesInlineNotice {
            objectName: "exploreTrustNotice"
            visible: root.remoteSelected && root.sourcesController.trustNotice.length > 0
            status: HnStatusIndicator.Warning
            text: root.remoteSelected ? root.sourcesController.trustNotice : ""
            Layout.fillWidth: true
        }

        HnSearchField {
            objectName: "exploreSearchField"
            enabled: root.remoteSelected || root.exploreModel.searchEnabled
            placeholderText: root.remoteSelected ? qsTr("Search %1").arg(root.sourcesController.currentLabel)
                : (root.exploreModel.searchEnabled ? qsTr("Search configured repositories")
                                                   : qsTr("Loading package index…"))
            text: root.exploreModel.searchText
            Layout.fillWidth: true

            onTextChanged: root.exploreModel.searchText = text
        }

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            GridLayout {
                id: resultsLayout

                anchors.fill: parent
                visible: root.localShown && root.exploreModel.state === ExploreModel.Results
                columns: width >= 1092 ? 2 : 1
                columnSpacing: 12
                rowSpacing: 12

                ExploreTable {
                    exploreModel: root.exploreModel
                    Layout.minimumHeight: 160
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                }

                ExploreDetailPanel {
                    objectName: "exploreDetailPanel"
                    exploreModel: root.exploreModel
                    transactionController: root.transactionController
                    Layout.minimumHeight: 200
                    Layout.preferredWidth: 300
                    Layout.fillWidth: resultsLayout.columns === 1
                    Layout.fillHeight: true
                }
            }

            HnLoadingState {
                objectName: "loadingState"
                anchors.centerIn: parent
                width: Math.max(0, Math.min(parent.width - 48, 360))
                visible: root.localShown && root.exploreModel.state === ExploreModel.Loading
                titleText: qsTr("Loading package index…")
            }

            HnEmptyState {
                objectName: "noDatabasesState"
                anchors.centerIn: parent
                width: Math.max(0, Math.min(parent.width - 48, 420))
                visible: root.localShown && root.exploreModel.state === ExploreModel.NoDatabases
                titleText: qsTr("No package databases found.")
                descriptionText: qsTr("Arch package management requires at least one repository to be configured in pacman.conf.")
            }

            HnEmptyState {
                objectName: "errorState"
                anchors.centerIn: parent
                width: Math.max(0, Math.min(parent.width - 48, 420))
                visible: root.localShown && root.exploreModel.state === ExploreModel.Error
                titleText: qsTr("Couldn't load packages")
                descriptionText: root.exploreModel.errorMessage
            }

            HnEmptyState {
                objectName: "hintState"
                anchors.centerIn: parent
                width: Math.max(0, Math.min(parent.width - 48, 420))
                visible: root.localShown && root.exploreModel.state === ExploreModel.Hint
                titleText: qsTr("Enter a search term to find packages")
                descriptionText: root.exploreModel.repositoryScopeNote
            }

            HnEmptyState {
                objectName: "noMatchesState"
                anchors.centerIn: parent
                width: Math.max(0, Math.min(parent.width - 48, 420))
                visible: root.localShown && root.exploreModel.state === ExploreModel.NoMatches
                titleText: root.exploreModel.noMatchesText
            }

            GridLayout {
                id: remoteLayout

                objectName: "exploreRemoteResults"
                anchors.fill: parent
                visible: root.remoteSelected && root.sourcesController.state === ExploreSourcesController.Results
                columns: width >= 1092 ? 2 : 1
                columnSpacing: 12
                rowSpacing: 12

                Loader {
                    active: root.sourcesController !== null
                    Layout.minimumHeight: 160
                    Layout.fillWidth: true
                    Layout.fillHeight: true

                    sourceComponent: ExploreRemoteTable {
                        controller: root.sourcesController
                    }
                }

                Loader {
                    active: root.sourcesController !== null
                    Layout.minimumHeight: 200
                    Layout.preferredWidth: 300
                    Layout.fillWidth: remoteLayout.columns === 1
                    Layout.fillHeight: true

                    sourceComponent: ExploreRemoteDetails {
                        objectName: "exploreRemoteDetails"
                        controller: root.sourcesController
                        buildsController: root.buildsController
                    }
                }
            }

            Loader {
                anchors.fill: parent
                active: root.sourcesController !== null
                visible: root.remoteSelected && root.sourcesController.state !== ExploreSourcesController.Results

                sourceComponent: ExploreRemoteStates {
                    controller: root.sourcesController
                }
            }
        }
    }
}
