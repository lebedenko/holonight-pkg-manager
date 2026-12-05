pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import Holonight.Core
import Holonight.Controls
import "../packages"

// One remote record (REQ-F-035, REQ-F-043, REQ-F-052): generic icon, name and description, version, the source badge
// coloured by trust, and the markers of the common fields. Every text is plain (HnLabel rawText). No action buttons.
HnListDelegate {
    id: root

    required property string name
    required property string version
    required property string description
    required property string trust
    required property string sourceLabel
    required property bool outOfDate
    required property bool orphan
    required property bool installed

    required property ExploreRemoteColumns columns

    implicitHeight: 64
    leftPadding: root.columns.padding
    rightPadding: root.columns.padding
    selectionStyle: HnListDelegate.AccentEdge
    Accessible.name: root.name
    Accessible.description: root.description

    contentItem: RowLayout {
        spacing: root.columns.spacing

        // No icon source: every remote record gets the generic initial, never a source-specific icon.
        PackageIcon {
            objectName: "exploreRemoteRowIcon"
            packageName: root.name
            iconSource: ""
            Layout.minimumWidth: root.columns.icon
            Layout.maximumWidth: root.columns.icon
            Layout.preferredWidth: root.columns.icon
            Layout.preferredHeight: root.columns.icon
            Layout.alignment: Qt.AlignVCenter
        }

        ColumnLayout {
            spacing: 2
            Layout.fillWidth: true
            Layout.minimumWidth: 80

            HnLabel {
                id: nameLabel
                objectName: "exploreRemoteRowName"
                role: HnTypographyRole.Body
                rawText: root.name
                color: HoloniightPalette.textPrimary
                elide: Text.ElideRight
                Controls.ToolTip {
                    id: nameHoverTip
                    objectName: "exploreRemoteNameTooltip"
                    text: nameLabel.text
                    visible: nameLabel.truncated && nameHover.hovered
                    delay: 500
                    Binding {
                        target: nameHoverTip.contentItem
                        property: "textFormat"
                        value: Text.PlainText
                    }
                }
                HoverHandler { id: nameHover }
                Layout.fillWidth: true
            }

            HnLabel {
                id: descriptionLabel
                objectName: "exploreRemoteRowDescription"
                role: HnTypographyRole.Caption
                rawText: root.description
                color: HoloniightPalette.textMuted
                elide: Text.ElideRight
                maximumLineCount: 1
                visible: text.length > 0
                Controls.ToolTip {
                    id: descriptionHoverTip
                    objectName: "exploreRemoteDescriptionTooltip"
                    text: descriptionLabel.text
                    visible: descriptionLabel.truncated && descriptionHover.hovered
                    delay: 500
                    Binding {
                        target: descriptionHoverTip.contentItem
                        property: "textFormat"
                        value: Text.PlainText
                    }
                }
                HoverHandler { id: descriptionHover }
                Layout.fillWidth: true
            }
        }

        HnLabel {
            id: versionLabel
            objectName: "exploreRemoteRowVersion"
            role: HnTypographyRole.Body
            rawText: root.version
            color: HoloniightPalette.textSecondary
            elide: Text.ElideMiddle
            Controls.ToolTip {
                id: versionHoverTip
                objectName: "exploreRemoteVersionTooltip"
                text: versionLabel.text
                visible: versionLabel.truncated && versionHover.hovered
                delay: 500
                Binding {
                    target: versionHoverTip.contentItem
                    property: "textFormat"
                    value: Text.PlainText
                }
            }
            HoverHandler { id: versionHover }
            Layout.minimumWidth: root.columns.version
            Layout.maximumWidth: root.columns.version
            Layout.preferredWidth: root.columns.version
            Layout.alignment: Qt.AlignVCenter
        }

        Item {
            Layout.minimumWidth: root.columns.source
            Layout.maximumWidth: root.columns.source
            Layout.preferredWidth: root.columns.source
            Layout.preferredHeight: sourceBadge.implicitHeight
            Layout.alignment: Qt.AlignVCenter

            PackageOriginBadge {
                id: sourceBadge

                objectName: "exploreRemoteRowSource"
                text: root.sourceLabel
                trust: root.trust
                maximumWidth: parent.width
            }
        }

        Flow {
            spacing: 4
            Layout.minimumWidth: root.columns.markers
            Layout.maximumWidth: root.columns.markers
            Layout.preferredWidth: root.columns.markers
            Layout.alignment: Qt.AlignVCenter
            layoutDirection: Qt.RightToLeft

            HnStatusIndicator {
                objectName: "exploreRemoteRowInstalled"
                visible: root.installed
                status: HnStatusIndicator.Success
                text: qsTr("Installed")
            }

            HnStatusIndicator {
                objectName: "exploreRemoteRowOrphan"
                visible: root.orphan
                status: HnStatusIndicator.Warning
                text: qsTr("Orphan")
            }

            HnStatusIndicator {
                objectName: "exploreRemoteRowOutOfDate"
                visible: root.outOfDate
                status: HnStatusIndicator.Warning
                text: qsTr("Out of date")
            }
        }
    }
}
