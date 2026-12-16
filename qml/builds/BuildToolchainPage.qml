pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import Holonight.Core
import HolonightPackages

// REQ-F-024: before the review, the build tools that are missing, and one plan that installs them from the official
// repositories. The names come from the service. Shared by the build and the batch dialog (aur-bulk-update REQ-F-013).
ColumnLayout {
    id: root

    property string title
    property string stateText
    property list<string> names

    signal cancelRequested()
    signal installRequested()

    spacing: 12

    HnLabel {
        objectName: "buildTitle"
        role: HnTypographyRole.Title
        rawText: root.title
        wrapMode: Text.WrapAnywhere
        color: HoloniightPalette.textPrimary
        Layout.fillWidth: true
    }

    HnLabel {
        objectName: "buildStateText"
        role: HnTypographyRole.Body
        rawText: root.stateText
        wrapMode: Text.Wrap
        color: HoloniightPalette.textSecondary
        Layout.fillWidth: true
    }

    ListView {
        objectName: "buildToolchainList"
        model: root.names
        clip: true
        interactive: contentHeight > height
        implicitHeight: Math.min(contentHeight, 200)
        spacing: 4
        Layout.fillWidth: true
        Layout.preferredHeight: implicitHeight
        Layout.minimumHeight: 0

        delegate: HnLabel {
            id: toolName

            required property string modelData

            objectName: "buildToolchainName"
            width: ListView.view ? ListView.view.width : implicitWidth
            role: HnTypographyRole.Code
            rawText: toolName.modelData
            elide: Text.ElideRight
            color: HoloniightPalette.textPrimary
        }
    }

    RowLayout {
        spacing: 8
        Layout.fillWidth: true

        Item {
            Layout.fillWidth: true
        }

        Controls.Button {
            objectName: "buildCloseButton"
            text: qsTr("Cancel")
            onClicked: root.cancelRequested()
        }

        Controls.Button {
            objectName: "buildToolchainInstallButton"
            highlighted: true
            text: qsTr("Install build tools…")
            onClicked: root.installRequested()
        }
    }
}
