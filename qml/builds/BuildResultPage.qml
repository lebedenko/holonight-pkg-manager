pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import Holonight.Core
import HolonightPackages

// The end of a build: installed, failed with the service's reason, cancelled, or unknown (REQ-NF-002). The texts come
// from the controller; a reason is the service's text, shown as plain text.
ColumnLayout {
    id: root

    required property BuildsController controller

    spacing: 12

    Controls.ScrollView {
        id: scroll

        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.minimumHeight: 0
        Layout.preferredHeight: body.implicitHeight
        contentWidth: availableWidth
        contentHeight: body.implicitHeight
        Controls.ScrollBar.horizontal.policy: Controls.ScrollBar.AlwaysOff
        clip: true

        ColumnLayout {
            id: body

            width: scroll.availableWidth
            spacing: 12

            HnLabel {
                objectName: "buildTitle"
                role: HnTypographyRole.Title
                rawText: root.controller.title
                wrapMode: Text.WrapAnywhere
                color: HoloniightPalette.textPrimary
                Layout.fillWidth: true
            }

            HnLabel {
                objectName: "buildStateText"
                role: HnTypographyRole.Body
                rawText: root.controller.stateText
                wrapMode: Text.Wrap
                color: root.controller.state === "installed" ? HoloniightPalette.textPrimary : HoloniightPalette.warning
                Layout.fillWidth: true
            }

            HnLabel {
                objectName: "buildNotice"
                visible: root.controller.noticeText.length > 0
                role: HnTypographyRole.Body
                rawText: root.controller.noticeText
                wrapMode: Text.Wrap
                color: HoloniightPalette.warning
                Layout.fillWidth: true
            }
        }
    }

    BuildLogView {
        visible: root.controller.log.count > 0
        log: root.controller.log
        Layout.fillWidth: true
        Layout.preferredHeight: 160
    }

    RowLayout {
        spacing: 8
        Layout.fillWidth: true

        Item {
            Layout.fillWidth: true
        }

        Controls.Button {
            objectName: "buildCloseButton"
            highlighted: true
            text: qsTr("Close")
            onClicked: root.controller.close()
        }
    }
}
