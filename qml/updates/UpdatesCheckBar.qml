pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import Holonight.Core
import Holonight.Controls
import HolonightPackages

// Page title row with the online-check controls, and the quiet status line under it. Failures are shown inline in the
// control row: no popup, dialog or notification. Everything is hidden when updateCheckModel is null or reports that
// the backend cannot check online.
ColumnLayout {
    id: root

    property UpdateCheckModel updateCheckModel: null
    property string titleText: ""
    // Extra controls placed at the end of the title row (the Reload button).
    default property alias trailingControls: trailing.data
    property alias reportAction: toolbar.reportAction
    readonly property alias reportActionParent: toolbar
    readonly property alias reportInSecondRow: toolbar.wrapReport

    readonly property bool checkAvailable: root.updateCheckModel !== null && root.updateCheckModel.available

    spacing: 2

    GridLayout {
        id: toolbar

        property Item reportAction: null
        readonly property bool wrapReport: reportAction !== null && reportAction.visible
                                           && controlsWidth > width
        readonly property real controlsWidth: {
            const controls = [heading, failure, busy, check, trailing, reportAction]
            let total = -columnSpacing
            for (const control of controls) {
                if (control !== null && control.visible) {
                    total += (control === busy ? 64 : control === failure
                              ? Math.min(control.implicitWidth, 520) : control.implicitWidth) + columnSpacing
                }
            }
            return total
        }

        columns: 6
        columnSpacing: 12
        rowSpacing: 2
        Layout.fillWidth: true

        HnLabel {
            id: heading

            Layout.row: 0
            Layout.column: 0
            role: HnTypographyRole.Heading
            font.bold: true
            rawText: root.titleText
            color: HoloniightPalette.textPrimary
            Layout.fillWidth: true
        }

        HnLabel {
            id: failure

            objectName: "updatesCheckFailure"
            Layout.row: 0
            Layout.column: 1
            role: HnTypographyRole.Caption
            rawText: root.checkAvailable ? root.updateCheckModel.failureText : ""
            visible: root.checkAvailable && root.updateCheckModel.failureText.length > 0
            elide: Text.ElideRight
            color: HoloniightPalette.error
            Layout.minimumWidth: 0
            Layout.maximumWidth: 520
            Layout.fillWidth: false
            Accessible.role: Accessible.AlertMessage
            Accessible.name: rawText
        }

        Controls.ProgressBar {
            id: busy

            objectName: "updatesCheckBusy"
            Layout.row: 0
            Layout.column: 2
            indeterminate: true
            visible: root.checkAvailable && root.updateCheckModel.checking
            Layout.preferredWidth: 64
        }

        Controls.Button {
            id: check

            objectName: "updatesCheckNowButton"
            Layout.row: 0
            Layout.column: 3
            text: root.checkAvailable && root.updateCheckModel.checking ? qsTr("Checking…") : qsTr("Check now")
            visible: root.checkAvailable
            enabled: root.checkAvailable && root.updateCheckModel.checkNowEnabled

            onClicked: root.updateCheckModel.checkNow()
        }

        RowLayout {
            id: trailing

            Layout.row: 0
            Layout.column: 4

            spacing: 12
        }
    }

    HnLabel {
        objectName: "updatesCheckHistory"
        role: HnTypographyRole.Caption
        rawText: root.updateCheckModel ? root.updateCheckModel.checkHistoryText : ""
        visible: root.updateCheckModel !== null
        color: HoloniightPalette.textMuted
        Layout.fillWidth: true
    }

    HnLabel {
        objectName: "updatesDataSource"
        role: HnTypographyRole.Caption
        rawText: root.updateCheckModel ? root.updateCheckModel.sourceText : ""
        visible: root.updateCheckModel !== null
        color: HoloniightPalette.textMuted
        Layout.fillWidth: true
    }

    HnLabel {
        objectName: "updatesCheckStatusLine"
        role: HnTypographyRole.Caption
        rawText: root.checkAvailable ? root.updateCheckModel.statusLineText : ""
        visible: root.checkAvailable && root.updateCheckModel.snapshotAgeText.length > 0
        color: HoloniightPalette.textMuted
        Layout.fillWidth: true
    }
}
