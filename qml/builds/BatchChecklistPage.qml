pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import Holonight.Core
import HolonightPackages

// aur-bulk-update REQ-F-002..006, REQ-F-045: one row per installed AUR package with an update, every one checked; a
// row whose built package waits for installation is disabled with its reason. The page counts the checked packages
// and the package files they rebuild, never a size, and Start is disabled for none or above the limit.
ColumnLayout {
    id: root

    required property BatchController controller

    readonly property BatchChecklistModel checklist: root.controller.checklist
    readonly property bool loading: root.controller.state !== "checklist"

    spacing: 12

    HnLabel {
        objectName: "batchTitle"
        role: HnTypographyRole.Title
        rawText: qsTr("Update AUR packages")
        color: HoloniightPalette.textPrimary
        Layout.fillWidth: true
    }

    HnLabel {
        objectName: "batchStateText"
        role: HnTypographyRole.Body
        rawText: root.controller.stateText
        wrapMode: Text.Wrap
        color: HoloniightPalette.textSecondary
        Layout.fillWidth: true
    }

    HnLabel {
        objectName: "batchNotice"
        visible: rawText.length > 0
        role: HnTypographyRole.Body
        rawText: root.controller.noticeText
        wrapMode: Text.Wrap
        color: HoloniightPalette.warning
        Layout.fillWidth: true
    }

    Controls.ProgressBar {
        visible: root.loading
        indeterminate: true
        Layout.fillWidth: true
    }

    ListView {
        objectName: "batchChecklist"
        model: root.checklist
        clip: true
        interactive: contentHeight > height
        implicitHeight: Math.min(contentHeight, 320)
        spacing: 6
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.preferredHeight: implicitHeight
        Layout.minimumHeight: 0
        Controls.ScrollBar.vertical: Controls.ScrollBar {}

        delegate: BatchMemberRow {
            id: row

            required property int index
            required property string pkgbase
            required property list<string> pkgnames
            required property string installedVersion
            required property string aurVersion
            required property bool checked
            required property bool eligible
            required property string reasonText

            width: ListView.view ? ListView.view.width : implicitWidth
            enabled: row.eligible && !root.loading
            packageBase: row.pkgbase
            packageNames: row.pkgnames
            fromVersion: row.installedVersion
            toVersion: row.aurVersion
            reason: row.reasonText
            selectable: true
            selected: row.checked

            onSelectionToggled: checked => root.checklist.setChecked(row.index, checked)
        }
    }

    HnLabel {
        objectName: "batchChecklistCount"
        role: HnTypographyRole.Caption
        rawText: qsTr("%1 packages, %2 package files").arg(root.checklist.checkedCount).arg(root.checklist.fileCount)
        color: HoloniightPalette.textSecondary
        Layout.fillWidth: true
    }

    HnLabel {
        objectName: "batchLimitText"
        visible: rawText.length > 0
        role: HnTypographyRole.Body
        rawText: root.controller.limitText
        wrapMode: Text.Wrap
        color: HoloniightPalette.warning
        Layout.fillWidth: true
    }

    RowLayout {
        spacing: 8
        Layout.fillWidth: true

        Item {
            Layout.fillWidth: true
        }

        Controls.Button {
            objectName: "batchCloseButton"
            text: qsTr("Cancel")
            onClicked: root.controller.close()
        }

        Controls.Button {
            objectName: "batchStartButton"
            highlighted: true
            enabled: root.controller.startEnabled
            text: qsTr("Start")
            onClicked: root.controller.start()
        }
    }
}
