pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import HolonightPackages

// REQ-F-038: a small button while a build is active or waiting and its dialog is hidden; it shows the dialog again.
Controls.Button {
    id: root

    required property BuildsController controller

    signal showRequested()

    objectName: "buildIndicator"
    text: root.controller.open ? qsTr("Build: %1 — %2").arg(root.controller.packageName).arg(root.controller.stateText)
                               : qsTr("Build log: %1").arg(root.controller.retainedPackage)
    Controls.ToolTip.text: root.text
    Controls.ToolTip.visible: hovered
    Controls.ToolTip.delay: 500

    onClicked: root.showRequested()
}
