pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import Holonight.Core
import HolonightPackages

// REQ-F-044..046: after an end (installed, failed, cancelled), the packages that were installed only to build and
// that nothing requires. The end stays shown above the offer; nothing is removed before the helper's confirmation.
// Shared by the build and the batch dialog (aur-bulk-update REQ-F-043).
ColumnLayout {
    id: root

    property string title
    property string endedText
    property string stateText
    property list<string> names

    signal keepRequested()
    signal removeRequested()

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
        objectName: "buildEndedText"
        visible: rawText.length > 0
        role: HnTypographyRole.Body
        rawText: root.endedText
        wrapMode: Text.Wrap
        color: HoloniightPalette.warning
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
        objectName: "buildCleanupList"
        model: root.names
        clip: true
        interactive: contentHeight > height
        implicitHeight: Math.min(contentHeight, 200)
        spacing: 4
        Layout.fillWidth: true
        Layout.preferredHeight: implicitHeight
        Layout.minimumHeight: 0

        delegate: HnLabel {
            id: cleanupName

            required property string modelData

            objectName: "buildCleanupName"
            width: ListView.view ? ListView.view.width : implicitWidth
            role: HnTypographyRole.Code
            rawText: cleanupName.modelData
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
            objectName: "buildKeepButton"
            text: qsTr("Keep them")
            onClicked: root.keepRequested()
        }

        Controls.Button {
            objectName: "buildRemoveButton"
            highlighted: true
            text: qsTr("Remove…")
            onClicked: root.removeRequested()
        }
    }
}
