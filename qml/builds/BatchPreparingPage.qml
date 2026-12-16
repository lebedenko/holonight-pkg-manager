pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import Holonight.Core
import HolonightPackages

// aur-bulk-update REQ-F-008..012: the pre-checks of every package before the first review. Each row shows its state
// and, for a refused package, the service's reason. Cancel ends the batch; nothing was approved.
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

    Controls.ProgressBar {
        indeterminate: true
        Layout.fillWidth: true
    }

    Controls.ScrollView {
        id: scroll

        objectName: "batchPreparingMembers"
        clip: true
        contentWidth: availableWidth
        Controls.ScrollBar.horizontal.policy: Controls.ScrollBar.AlwaysOff
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.preferredHeight: Math.min(members.implicitHeight, 320)
        Layout.minimumHeight: 0

        BatchMemberList {
            id: members

            width: scroll.availableWidth
            members: root.controller.members
            memberStates: ["queued", "checking", "refused", "pending", "approved", "dropped"]
        }
    }

    RowLayout {
        spacing: 8
        Layout.fillWidth: true

        Item {
            Layout.fillWidth: true
        }

        Controls.Button {
            objectName: "batchCancelButton"
            text: qsTr("Cancel")
            onClicked: root.controller.cancel()
        }
    }
}
