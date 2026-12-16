pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import Holonight.Core

// aur-bulk-update DESIGN 5.5: one package of a batch: its pkgbase and, for a split package, the names it updates; the
// versions; an optional check; its state and the reason the service gave. Names, versions and reasons come from the
// service and are plain text. Counts only: no size (REQ-F-004).
RowLayout {
    id: root

    property string packageBase
    property list<string> packageNames
    property string fromVersion
    property string toVersion
    property string statusText
    property string reason
    // The check of the checklist or of the install step.
    property bool selectable: false
    property bool selected: false
    // The member that builds now, and a member that a rejected install preview named.
    property bool currentMember: false
    property bool flaggedMember: false

    signal selectionToggled(bool checked)

    objectName: "batchMember_" + root.packageBase
    spacing: 8

    Controls.CheckBox {
        objectName: "batchMemberSelect"
        visible: root.selectable
        checked: root.selected
        Layout.alignment: Qt.AlignTop
        onToggled: root.selectionToggled(checked)
    }

    ColumnLayout {
        spacing: 2
        Layout.fillWidth: true

        HnLabel {
            objectName: "batchMemberName"
            role: HnTypographyRole.Body
            font.bold: root.currentMember
            rawText: root.packageBase
            elide: Text.ElideRight
            color: root.enabled ? HoloniightPalette.textPrimary : HoloniightPalette.textMuted
            Layout.fillWidth: true
        }

        HnLabel {
            objectName: "batchMemberPackages"
            visible: root.packageNames.length > 1
                     || (root.packageNames.length === 1 && root.packageNames[0] !== root.packageBase)
            role: HnTypographyRole.Caption
            rawText: root.packageNames.join(", ")
            wrapMode: Text.Wrap
            color: HoloniightPalette.textSecondary
            Layout.fillWidth: true
        }

        HnLabel {
            objectName: "batchMemberReason"
            visible: root.reason.length > 0
            role: HnTypographyRole.Caption
            rawText: root.reason
            wrapMode: Text.Wrap
            color: root.flaggedMember ? HoloniightPalette.warning : HoloniightPalette.textMuted
            Layout.fillWidth: true
        }
    }

    HnLabel {
        objectName: "batchMemberVersions"
        visible: root.toVersion.length > 0
        role: HnTypographyRole.Code
        rawText: root.fromVersion + " → " + root.toVersion
        color: HoloniightPalette.textSecondary
        Layout.alignment: Qt.AlignTop
    }

    HnLabel {
        objectName: "batchMemberState"
        visible: root.statusText.length > 0
        role: HnTypographyRole.Caption
        rawText: root.statusText
        color: root.flaggedMember ? HoloniightPalette.warning : HoloniightPalette.textMuted
        Layout.alignment: Qt.AlignTop
    }
}
