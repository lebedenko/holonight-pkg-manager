pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import Holonight.Core
import HolonightPackages

// One task, such as a .pacnew file to merge, with the card's only action: copying its path.
RowLayout {
    id: root

    required property string text
    required property string copyText
    property AdvisorController advisor: null

    spacing: 8

    HnLabel {
        objectName: "advisorTaskText"
        role: HnTypographyRole.Body
        rawText: root.text
        wrapMode: Text.WrapAnywhere
        color: HoloniightPalette.textPrimary
        Layout.fillWidth: true
        Layout.minimumWidth: 0
    }

    Controls.Button {
        objectName: "advisorCopyButton"
        visible: root.advisor !== null
        text: qsTr("Copy path")
        onClicked: root.advisor.copyText(root.copyText)
    }
}
