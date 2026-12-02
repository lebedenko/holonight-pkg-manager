pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import HolonightPackages

// The last update report, reopened from the Updates page until the application ends (REQ-F-048).
Controls.Popup {
    id: root

    required property AdvisorController advisor  // may be null: the card stays hidden

    objectName: "advisorReportDialog"
    modal: true
    focus: true
    parent: Controls.Overlay.overlay
    height: Math.min(implicitHeight, parent ? Math.max(0, parent.height - 48) : implicitHeight)
    padding: 16
    width: Math.min(parent ? parent.width - 64 : 560, 640)
    anchors.centerIn: Controls.Overlay.overlay

    contentItem: ColumnLayout {
        spacing: 12

        AdvisorCard {
            objectName: "advisorLastCard"
            report: root.advisor !== null ? root.advisor.last : null
            advisor: root.advisor
            expanded: true
            Layout.fillWidth: true
            Layout.fillHeight: expanded && hasDetails
            Layout.minimumHeight: minimumHeight
            Layout.maximumHeight: implicitHeight
        }

        Controls.Button {
            objectName: "advisorReportCloseButton"
            text: qsTr("Close")
            onClicked: root.close()
            Layout.alignment: Qt.AlignRight
        }
    }
}
