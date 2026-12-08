pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import Holonight.Core
import HolonightPackages

// The built packages (REQ-F-041, REQ-F-042): on Ready the selection, preselected by the service, with Install… and
// Discard; on ConfirmingInstall the chosen files with their versions and the trust notice, then the helper's own
// confirmation. Back makes no helper call (REQ-F-054). An older helper disables Install with its text (REQ-F-067);
// a denied or busy install keeps the package for another try (REQ-F-057, REQ-F-058).
ColumnLayout {
    id: root

    required property BuildsController controller

    readonly property bool confirming: root.controller.state === "confirmingInstall"
    readonly property bool working: root.controller.state === "staging" || root.controller.state === "installing"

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
        visible: rawText.length > 0 && rawText !== root.controller.installDisabledReason
        role: HnTypographyRole.Body
        rawText: root.controller.noticeText
        wrapMode: Text.Wrap
        color: HoloniightPalette.warning
        Layout.fillWidth: true
    }

    HnLabel {
        objectName: "buildResultText"
        visible: rawText.length > 0
        role: HnTypographyRole.Caption
        rawText: root.controller.resultText
        wrapMode: Text.Wrap
        color: HoloniightPalette.textMuted
        Layout.fillWidth: true
    }

    Controls.ProgressBar {
        visible: root.working
        indeterminate: true
        Layout.fillWidth: true
    }

    ListView {
        objectName: "buildOutputList"
        model: root.controller.outputs
        clip: true
        interactive: contentHeight > height
        implicitHeight: Math.min(contentHeight, 260)
        spacing: 4
        Layout.fillWidth: true
        Layout.preferredHeight: implicitHeight
        Layout.minimumHeight: 0
        Controls.ScrollBar.vertical: Controls.ScrollBar {}

        delegate: BuildOutputRow {
            id: row

            outputs: root.controller.outputs
            selectable: !root.confirming && !root.working
            visible: !root.confirming || row.selected
            height: visible ? implicitHeight : 0
            width: ListView.view ? ListView.view.width : implicitWidth
        }
    }

    HnLabel {
        objectName: "buildConfirmNotice"
        visible: root.confirming
        role: HnTypographyRole.Body
        rawText: root.controller.trustNotice
        wrapMode: Text.Wrap
        color: HoloniightPalette.warning
        Layout.fillWidth: true
    }

    HnLabel {
        objectName: "buildInstallDisabledReason"
        visible: rawText.length > 0
        role: HnTypographyRole.Body
        rawText: root.controller.installDisabledReason
        wrapMode: Text.Wrap
        color: HoloniightPalette.warning
        Layout.fillWidth: true
    }

    BuildLogView {
        visible: root.controller.log.count > 0
        log: root.controller.log
        Layout.fillWidth: true
        Layout.preferredHeight: 160
    }

    RowLayout {
        visible: !root.working
        spacing: 8
        Layout.fillWidth: true

        Item {
            Layout.fillWidth: true
        }

        Controls.Button {
            objectName: "buildDiscardButton"
            visible: !root.confirming
            text: qsTr("Discard")
            onClicked: root.controller.discard()
        }

        Controls.Button {
            objectName: "buildChooseInstallButton"
            visible: !root.confirming
            highlighted: true
            enabled: root.controller.installEnabled && root.controller.outputs.selectedCount > 0
            text: qsTr("Install…")
            onClicked: root.controller.chooseInstall()
        }

        Controls.Button {
            objectName: "buildBackButton"
            visible: root.confirming
            text: qsTr("Back")
            onClicked: root.controller.cancelSelection()
        }

        Controls.Button {
            objectName: "buildInstallButton"
            visible: root.confirming
            highlighted: true
            enabled: root.controller.installEnabled && root.controller.outputs.selectedCount > 0
            text: qsTr("Install")
            onClicked: root.controller.install()
        }
    }
}
