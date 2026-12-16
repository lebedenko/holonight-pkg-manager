pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import Holonight.Core
import HolonightPackages

// aur-bulk-update REQ-F-025..036: plan (a) with the packages that need each dependency, then the unattended builds, one
// after another: every package with its state and reason, the log of the one that builds now, "Skip this package" and
// "Cancel batch" (with the page's own confirmation, no helper call). Hide leaves the batch running.
ColumnLayout {
    id: root

    required property BatchController controller

    readonly property bool building: root.controller.state === "building"

    signal hideRequested()

    spacing: 12

    HnLabel {
        objectName: "batchTitle"
        role: HnTypographyRole.Title
        rawText: root.building && root.controller.currentPackage.length > 0
                 ? qsTr("Building %1").arg(root.controller.currentPackage) : qsTr("Update AUR packages")
        elide: Text.ElideRight
        color: HoloniightPalette.textPrimary
        Layout.fillWidth: true
    }

    HnLabel {
        objectName: "batchStateText"
        role: HnTypographyRole.Body
        rawText: root.controller.stateText
        wrapMode: Text.Wrap
        color: HoloniightPalette.textSecondary
        Layout.fillWidth: true
    }

    HnLabel {
        objectName: "batchNotice"
        visible: rawText.length > 0
        role: HnTypographyRole.Body
        rawText: root.controller.noticeText
        wrapMode: Text.Wrap
        color: HoloniightPalette.warning
        Layout.fillWidth: true
    }

    Controls.ProgressBar {
        indeterminate: true
        Layout.fillWidth: true
    }

    // Plan (a): each missing official package and the packages of the batch that need it (REQ-F-025).
    Repeater {
        model: root.building ? [] : root.controller.missingRows

        HnLabel {
            id: missing

            required property var modelData

            objectName: "batchMissingDependency"
            role: HnTypographyRole.Code
            rawText: qsTr("%1: needed by %2").arg(missing.modelData.name).arg(missing.modelData.members.join(", "))
            wrapMode: Text.Wrap
            color: HoloniightPalette.textSecondary
            Layout.fillWidth: true
        }
    }

    Controls.ScrollView {
        id: scroll

        objectName: "batchProgressMembers"
        clip: true
        contentWidth: availableWidth
        Controls.ScrollBar.horizontal.policy: Controls.ScrollBar.AlwaysOff
        Layout.fillWidth: true
        Layout.preferredHeight: Math.min(members.implicitHeight, 180)
        Layout.minimumHeight: 0

        BatchMemberList {
            id: members

            width: scroll.availableWidth
            members: root.controller.members
            memberStates: ["approved", "building", "built", "failed", "skipped", "cancelled", "dropped", "refused"]
        }
    }

    BuildLogView {
        visible: root.building
        log: root.controller.log
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.preferredHeight: 260
        Layout.minimumHeight: 100
    }

    // Cancel batch asks once, inside the page.
    RowLayout {
        objectName: "batchCancelConfirmation"
        visible: root.controller.cancelPending
        spacing: 8
        Layout.fillWidth: true

        HnLabel {
            role: HnTypographyRole.Body
            rawText: qsTr("Cancel the batch? The packages built so far stay ready to install.")
            wrapMode: Text.Wrap
            color: HoloniightPalette.warning
            Layout.fillWidth: true
        }

        Controls.Button {
            objectName: "batchKeepBuildingButton"
            text: qsTr("Keep building")
            onClicked: root.controller.keepBuilding()
        }

        Controls.Button {
            objectName: "batchConfirmCancelButton"
            highlighted: true
            text: qsTr("Cancel batch")
            onClicked: root.controller.confirmCancel()
        }
    }

    RowLayout {
        visible: !root.controller.cancelPending
        spacing: 8
        Layout.fillWidth: true

        Item {
            Layout.fillWidth: true
        }

        Controls.Button {
            objectName: "batchHideButton"
            text: qsTr("Hide")
            onClicked: root.hideRequested()
        }

        Controls.Button {
            objectName: "batchSkipButton"
            enabled: root.building && root.controller.currentPackage.length > 0
            text: qsTr("Skip this package")
            onClicked: root.controller.skip()
        }

        Controls.Button {
            objectName: "batchCancelBatchButton"
            enabled: root.building
            text: qsTr("Cancel batch")
            onClicked: root.controller.requestCancel()
        }
    }
}
