pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import Holonight.Core
import HolonightPackages

// aur-bulk-update REQ-F-023, DESIGN 8: after the last decision, the approved, the dropped and the refused packages with
// their reasons. Continue builds the approved ones; Back returns to the review.
ColumnLayout {
    id: root

    required property BatchController controller

    spacing: 12

    HnLabel {
        objectName: "batchTitle"
        role: HnTypographyRole.Title
        rawText: qsTr("Update AUR packages")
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

    Controls.ScrollView {
        id: scroll

        objectName: "batchSummary"
        clip: true
        contentWidth: availableWidth
        contentHeight: lists.implicitHeight
        Controls.ScrollBar.horizontal.policy: Controls.ScrollBar.AlwaysOff
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.preferredHeight: Math.min(lists.implicitHeight, 360)
        Layout.minimumHeight: 0

        ColumnLayout {
            id: lists

            width: scroll.availableWidth
            spacing: 12

            BatchMemberList {
                objectName: "batchSummaryApproved"
                members: root.controller.members
                title: qsTr("Approved")
                memberStates: ["approved"]
                Layout.fillWidth: true
            }

            BatchMemberList {
                objectName: "batchSummaryDropped"
                members: root.controller.members
                title: qsTr("Dropped")
                memberStates: ["dropped", "skipped"]
                Layout.fillWidth: true
            }

            BatchMemberList {
                objectName: "batchSummaryRefused"
                members: root.controller.members
                title: qsTr("Refused")
                memberStates: ["refused"]
                Layout.fillWidth: true
            }
        }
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

    RowLayout {
        spacing: 8
        Layout.fillWidth: true

        Controls.Button {
            objectName: "batchCancelButton"
            text: qsTr("Cancel batch")
            onClicked: root.controller.cancel()
        }

        Item {
            Layout.fillWidth: true
        }

        Controls.Button {
            objectName: "batchBackButton"
            text: qsTr("Back")
            onClicked: root.controller.back()
        }

        Controls.Button {
            objectName: "batchContinueButton"
            highlighted: true
            text: qsTr("Continue")
            onClicked: root.controller.continueAfterSummary()
        }
    }
}
