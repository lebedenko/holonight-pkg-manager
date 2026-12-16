pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import Holonight.Core
import HolonightPackages

// REQ-F-022: the trust notice before the review. The text is the AUR source descriptor's (ListSources), never QML's.
// Shared by the build and the batch dialog (aur-bulk-update REQ-F-023).
ColumnLayout {
    id: root

    property string title
    property string notice

    signal cancelRequested()
    signal continueRequested()

    spacing: 12

    HnLabel {
        objectName: "buildTitle"
        role: HnTypographyRole.Title
        rawText: root.title
        wrapMode: Text.WrapAnywhere
        color: HoloniightPalette.textPrimary
        Layout.fillWidth: true
    }

    Controls.ScrollView {
        id: scroll

        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.minimumHeight: 0
        Layout.preferredHeight: notice.implicitHeight
        contentWidth: availableWidth
        Controls.ScrollBar.horizontal.policy: Controls.ScrollBar.AlwaysOff
        clip: true

        HnLabel {
            id: notice

            objectName: "buildTrustNotice"
            width: scroll.availableWidth
            role: HnTypographyRole.Body
            rawText: root.notice
            wrapMode: Text.Wrap
            color: HoloniightPalette.warning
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
            objectName: "buildContinueButton"
            highlighted: true
            text: qsTr("Continue to the review")
            onClicked: root.continueRequested()
        }
    }
}
