pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import Holonight.Core

Rectangle {
    id: root

    required property string text
    property bool emphasized: true
    property color foreground: root.accentColor
    property real maximumWidth: implicitWidth
    property string toolTipText: text
    // external-sources-aur (REQ-F-035): the trust level of the source; "community" draws in the warning colour.
    property string trust: "distribution"

    readonly property color accentColor: !root.emphasized ? HoloniightPalette.textSecondary
        : (root.trust === "community" ? HoloniightPalette.warning : HoloniightPalette.accentCyan)

    implicitWidth: label.implicitWidth + 12
    implicitHeight: label.implicitHeight + 6
    width: Math.min(implicitWidth, maximumWidth)
    Accessible.role: Accessible.StaticText
    Accessible.name: root.text
    Controls.ToolTip.text: root.toolTipText
    Controls.ToolTip.visible: hover.hovered
    Controls.ToolTip.delay: 500
    HoverHandler { id: hover }

    radius: height / 2
    color: "transparent"
    border.color: root.foreground
    border.width: HnMetrics.borderWidth

    HnLabel {
        id: label

        anchors.centerIn: parent
        width: Math.max(0, root.width - 12)
        elide: Text.ElideRight
        role: HnTypographyRole.Caption
        rawText: root.text
        color: root.foreground
    }
}
