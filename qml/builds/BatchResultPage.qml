pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import Holonight.Core
import HolonightPackages

// aur-bulk-update REQ-F-042, REQ-F-043, DESIGN 8: the end of a batch: why it ended, the installed packages, and the
// others with the service's reasons. Below them, the packages installed only to build, with one remove plan that the
// helper confirms (the shared 4b cleanup offer); nothing is removed before that confirmation.
ColumnLayout {
    id: root

    required property BatchController controller

    readonly property bool cleanup: root.controller.state === "cleanup"

    spacing: 12

    Controls.ScrollView {
        id: scroll

        objectName: "batchResult"
        clip: true
        contentWidth: availableWidth
        contentHeight: body.implicitHeight
        Controls.ScrollBar.horizontal.policy: Controls.ScrollBar.AlwaysOff
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.preferredHeight: Math.min(body.implicitHeight, 480)
        Layout.minimumHeight: 0

        ColumnLayout {
            id: body

            width: scroll.availableWidth
            spacing: 12

            HnLabel {
                objectName: "batchTitle"
                role: HnTypographyRole.Title
                rawText: qsTr("Update AUR packages")
                color: HoloniightPalette.textPrimary
                Layout.fillWidth: true
            }

            HnLabel {
                objectName: "batchEndedText"
                role: HnTypographyRole.Body
                rawText: root.controller.endedText
                wrapMode: Text.Wrap
                color: HoloniightPalette.textPrimary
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

            BatchMemberList {
                objectName: "batchResultInstalled"
                members: root.controller.members
                title: qsTr("Installed")
                memberStates: ["installed"]
                Layout.fillWidth: true
            }

            BatchMemberList {
                objectName: "batchResultNotInstalled"
                members: root.controller.members
                title: qsTr("Not installed")
                memberStates: ["built", "failed", "skipped", "cancelled", "dropped", "refused", "approved", "pending", "queued",
                    "checking", "building", "installing"]
                Layout.fillWidth: true
            }

            BuildCleanupPage {
                objectName: "batchCleanup"
                visible: root.cleanup
                title: qsTr("Build dependencies")
                stateText: root.controller.stateText
                names: root.controller.cleanupNames
                Layout.fillWidth: true

                onKeepRequested: root.controller.dismissCleanup()
                onRemoveRequested: root.controller.removeBuildOnly()
            }
        }
    }

    RowLayout {
        visible: !root.cleanup
        spacing: 8
        Layout.fillWidth: true

        Item {
            Layout.fillWidth: true
        }

        Controls.Button {
            objectName: "batchCloseButton"
            highlighted: true
            text: qsTr("Close")
            onClicked: root.controller.close()
        }
    }
}
