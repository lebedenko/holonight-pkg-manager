pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import Holonight.Core
import Holonight.Controls
import HolonightPackages

// external-sources-aur (REQ-F-031, REQ-F-034): one segment per entry of the source list, in model order, so a new
// source appears with no QML change. An unavailable source is a disabled segment whose tooltip is its reason; the
// reasons are also shown as a line below, because a disabled control gets no hover on every platform.
ColumnLayout {
    id: root

    required property ExploreSourcesController controller

    spacing: 4

    Flow {
        objectName: "exploreSourceSelector"
        spacing: 8
        Layout.fillWidth: true

        Repeater {
            model: root.controller.sources

            // HnListDelegate rather than the internal HnSelectableDelegate (see PackageTableRow.qml). The hover
            // handler sits on the wrapper because a disabled delegate receives no hover.
            Item {
                id: segment

                required property string sourceId
                required property string label
                required property bool available
                required property string unavailableReason
                readonly property string toolTipText: segment.available ? "" : segment.unavailableReason

                objectName: "exploreSourceSegment_" + segment.sourceId
                implicitWidth: chip.implicitWidth
                implicitHeight: chip.implicitHeight
                Controls.ToolTip.text: segment.toolTipText
                Controls.ToolTip.visible: segment.toolTipText.length > 0 && segmentHover.hovered
                Controls.ToolTip.delay: 500
                HoverHandler { id: segmentHover }

                HnListDelegate {
                    id: chip

                    objectName: "exploreSourceChip_" + segment.sourceId
                    anchors.fill: parent
                    implicitWidth: implicitContentWidth + leftPadding + rightPadding
                    selectionStyle: HnListDelegate.Fill
                    title: segment.label
                    enabled: segment.available
                    checked: root.controller.currentSource === segment.sourceId
                    Accessible.description: segment.toolTipText

                    contentItem: HnLabel {
                        role: HnTypographyRole.Body
                        rawText: segment.label
                        color: !chip.enabled ? HoloniightPalette.textMuted
                            : (chip.checked ? HoloniightPalette.textPrimary : HoloniightPalette.textSecondary)
                    }

                    onClicked: root.controller.select(segment.sourceId)
                }
            }
        }
    }

    Repeater {
        model: root.controller.sources

        HnLabel {
            id: reasonLabel

            required property string sourceId
            required property bool available
            required property string unavailableReason

            objectName: "exploreSourceReason_" + reasonLabel.sourceId
            visible: !reasonLabel.available && reasonLabel.unavailableReason.length > 0
            role: HnTypographyRole.Caption
            rawText: reasonLabel.unavailableReason
            color: HoloniightPalette.textMuted
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }
    }
}
