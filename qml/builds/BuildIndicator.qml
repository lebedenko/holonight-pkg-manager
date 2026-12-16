pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls

// REQ-F-038: a small button while a build is active or waiting and its dialog is hidden; it shows the dialog again.
// aur-bulk-update (DESIGN 5.5): the workspace also shows one for a running or waiting batch, with its own text.
Controls.Button {
    id: root

    required property string label

    signal showRequested()

    objectName: "buildIndicator"
    text: root.label
    Controls.ToolTip.text: root.text
    Controls.ToolTip.visible: hovered
    Controls.ToolTip.delay: 500

    onClicked: root.showRequested()
}
