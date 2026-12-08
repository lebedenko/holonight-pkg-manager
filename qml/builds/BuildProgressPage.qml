pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import Holonight.Core
import HolonightPackages

// The approved build: the dependency plan, then the sandboxed build with its log (REQ-F-035) and Cancel
// (REQ-F-045). Hide leaves the build running; the workspace indicator shows it again.
ColumnLayout {
    id: root

    required property BuildsController controller

    signal hideRequested()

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
        color: HoloniightPalette.textSecondary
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

    Controls.ProgressBar {
        indeterminate: true
        Layout.fillWidth: true
    }

    BuildLogView {
        log: root.controller.log
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.preferredHeight: 360
        Layout.minimumHeight: 120
    }

    RowLayout {
        spacing: 8
        Layout.fillWidth: true

        Item {
            Layout.fillWidth: true
        }

        Controls.Button {
            objectName: "buildHideButton"
            text: qsTr("Hide")
            onClicked: root.hideRequested()
        }

        Controls.Button {
            objectName: "buildCancelButton"
            enabled: root.controller.state !== "installingDependencies"
            text: qsTr("Cancel build")
            onClicked: root.controller.cancel()
        }
    }
}
