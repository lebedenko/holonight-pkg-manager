pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import Holonight.Core
import HolonightPackages

// aur-bulk-update REQ-F-038..042: the built packages, each with its installed and new version and a check, the trust
// notice, and one Install for all checked packages through one helper plan. A rejected preview names the packages
// to uncheck ("Uncheck the named packages" does it at once); the rest can then be installed. An older helper disables
// Install with its text. Discard ends the batch and removes the built files.
ColumnLayout {
    id: root

    required property BatchController controller

    readonly property bool working: root.controller.state !== "built"

    spacing: 12

    HnLabel {
        objectName: "batchTitle"
        role: HnTypographyRole.Title
        rawText: qsTr("Install updated AUR packages")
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
        visible: rawText.length > 0 && rawText !== root.controller.installDisabledReason
        role: HnTypographyRole.Body
        rawText: root.controller.noticeText
        wrapMode: Text.Wrap
        color: HoloniightPalette.warning
        Layout.fillWidth: true
    }

    Controls.ProgressBar {
        visible: root.working
        indeterminate: true
        Layout.fillWidth: true
    }

    Controls.ScrollView {
        id: scroll

        objectName: "batchInstallMembers"
        clip: true
        contentWidth: availableWidth
        contentHeight: lists.implicitHeight
        Controls.ScrollBar.horizontal.policy: Controls.ScrollBar.AlwaysOff
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.preferredHeight: Math.min(lists.implicitHeight, 320)
        Layout.minimumHeight: 0

        ColumnLayout {
            id: lists

            width: scroll.availableWidth
            spacing: 12

            BatchMemberList {
                objectName: "batchInstallBuilt"
                members: root.controller.members
                title: qsTr("Built")
                memberStates: ["built", "installing"]
                selectable: !root.working
                Layout.fillWidth: true
            }

            BatchMemberList {
                objectName: "batchInstallNotBuilt"
                members: root.controller.members
                title: qsTr("Not built")
                memberStates: ["failed", "skipped", "cancelled", "dropped", "refused"]
                Layout.fillWidth: true
            }
        }
    }

    HnLabel {
        objectName: "batchConfirmNotice"
        role: HnTypographyRole.Body
        rawText: root.controller.trustNotice
        wrapMode: Text.Wrap
        color: HoloniightPalette.warning
        Layout.fillWidth: true
    }

    HnLabel {
        objectName: "batchInstallDisabledReason"
        visible: rawText.length > 0
        role: HnTypographyRole.Body
        rawText: root.controller.installDisabledReason
        wrapMode: Text.Wrap
        color: HoloniightPalette.warning
        Layout.fillWidth: true
    }

    RowLayout {
        visible: !root.working
        spacing: 8
        Layout.fillWidth: true

        Controls.Button {
            objectName: "batchDiscardButton"
            text: qsTr("Discard")
            onClicked: root.controller.discard()
        }

        Item {
            Layout.fillWidth: true
        }

        Controls.Button {
            objectName: "batchUncheckFlaggedButton"
            visible: root.controller.hasFlagged
            text: qsTr("Uncheck the named packages")
            onClicked: root.controller.uncheckFlagged()
        }

        Controls.Button {
            objectName: "batchInstallButton"
            highlighted: true
            enabled: root.controller.installEnabled
            text: qsTr("Install…")
            onClicked: root.controller.install()
        }
    }
}
