pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import Holonight.Core
import Holonight.Controls
import HolonightPackages

// The result area of a remote source when it shows no rows (REQ-F-041): exactly one of idle, too short, loading,
// error with retry, rate-limited and no matches is visible, each with its own text from the controller.
Item {
    id: root

    required property ExploreSourcesController controller

    readonly property int viewState: root.controller.state

    HnLoadingState {
        objectName: "exploreRemoteLoading"
        anchors.centerIn: parent
        width: Math.max(0, Math.min(parent.width - 48, 360))
        visible: root.viewState === ExploreSourcesController.Loading
        titleText: visible ? root.controller.stateText : ""
    }

    HnEmptyState {
        objectName: "exploreRemoteIdle"
        anchors.centerIn: parent
        width: Math.max(0, Math.min(parent.width - 48, 420))
        visible: root.viewState === ExploreSourcesController.Idle
        titleText: visible ? root.controller.stateText : ""
    }

    HnEmptyState {
        objectName: "exploreRemoteTooShort"
        anchors.centerIn: parent
        width: Math.max(0, Math.min(parent.width - 48, 420))
        visible: root.viewState === ExploreSourcesController.TooShort
        titleText: visible ? root.controller.stateText : ""
    }

    HnEmptyState {
        objectName: "exploreRemoteNoMatches"
        anchors.centerIn: parent
        width: Math.max(0, Math.min(parent.width - 48, 420))
        visible: root.viewState === ExploreSourcesController.NoMatches
        titleText: visible ? root.controller.stateText : ""
    }

    HnEmptyState {
        objectName: "exploreRemoteRateLimited"
        anchors.centerIn: parent
        width: Math.max(0, Math.min(parent.width - 48, 420))
        visible: root.viewState === ExploreSourcesController.RateLimited
        titleText: visible ? root.controller.stateText : ""
    }

    ColumnLayout {
        id: errorState

        objectName: "exploreRemoteError"
        anchors.centerIn: parent
        width: Math.max(0, Math.min(parent.width - 48, 420))
        visible: root.viewState === ExploreSourcesController.Error
        spacing: 12

        HnEmptyState {
            objectName: "exploreRemoteErrorState"
            titleText: errorState.visible ? root.controller.stateText : ""
            descriptionText: errorState.visible ? root.controller.errorMessage : ""
            Layout.fillWidth: true
        }

        Controls.Button {
            objectName: "exploreRemoteRetryButton"
            text: qsTr("Retry")
            Layout.alignment: Qt.AlignHCenter

            onClicked: root.controller.retry()
        }
    }
}
