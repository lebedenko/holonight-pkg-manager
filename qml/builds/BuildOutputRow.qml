pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import Holonight.Core
import HolonightPackages

// One built package: its selection, name, version and architecture, and whether it is installed or a debug package
// (REQ-F-041, REQ-F-042). The names and versions come from the service and are plain text.
RowLayout {
    id: root

    required property BuildOutputModel outputs
    required property int index
    required property string name
    required property string version
    required property string arch
    required property bool debug
    required property bool installed
    required property bool selected
    // The selection can change (the ready page); the confirmation shows the chosen rows only.
    property bool selectable: true

    objectName: "buildOutput_" + root.name
    spacing: 8

    Controls.CheckBox {
        objectName: "buildOutputSelect"
        visible: root.selectable
        checked: root.selected
        onToggled: root.outputs.setSelected(root.index, checked)
    }

    HnLabel {
        objectName: "buildOutputName"
        role: HnTypographyRole.Code
        rawText: root.name
        elide: Text.ElideRight
        color: HoloniightPalette.textPrimary
        Layout.fillWidth: true
    }

    HnLabel {
        objectName: "buildOutputVersion"
        role: HnTypographyRole.Code
        rawText: root.version + " " + root.arch
        color: HoloniightPalette.textSecondary
    }

    HnLabel {
        objectName: "buildOutputTag"
        visible: root.installed || root.debug
        role: HnTypographyRole.Caption
        rawText: root.debug ? qsTr("debug symbols") : qsTr("installed")
        color: HoloniightPalette.textMuted
    }
}
