pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import Holonight.Core
import Holonight.Controls
import HolonightPackages

// The result set of the selected remote source (REQ-F-035, REQ-F-036). Header and rows scroll horizontally together,
// the list scrolls vertically on its own, as in ExploreTable.qml.
Controls.ScrollView {
    id: root

    required property ExploreSourcesController controller

    ExploreRemoteColumns { id: columnSizes }

    objectName: "exploreRemoteTable"
    implicitWidth: 0
    implicitHeight: 0
    contentWidth: Math.max(availableWidth, columnSizes.minimumWidth)
    contentHeight: availableHeight
    clip: true
    Controls.ScrollBar.horizontal: Controls.ScrollBar {}
    Controls.ScrollBar.vertical.policy: Controls.ScrollBar.AlwaysOff

    ColumnLayout {
        width: root.contentWidth
        height: root.availableHeight
        spacing: 0

        Item {
            implicitHeight: header.implicitHeight + 16
            Layout.fillWidth: true

            RowLayout {
                id: header

                anchors.fill: parent
                anchors.leftMargin: columnSizes.padding
                anchors.rightMargin: columnSizes.padding
                spacing: columnSizes.spacing

                Item {
                    Layout.minimumWidth: columnSizes.icon
                    Layout.maximumWidth: columnSizes.icon
                    Layout.preferredWidth: columnSizes.icon
                }

                HnLabel {
                    role: HnTypographyRole.Caption
                    rawText: qsTr("Package")
                    color: HoloniightPalette.textMuted
                    Layout.fillWidth: true
                    Layout.minimumWidth: 80
                }

                HnLabel {
                    role: HnTypographyRole.Caption
                    rawText: qsTr("Version")
                    color: HoloniightPalette.textMuted
                    Layout.minimumWidth: columnSizes.version
                    Layout.maximumWidth: columnSizes.version
                    Layout.preferredWidth: columnSizes.version
                }

                HnLabel {
                    role: HnTypographyRole.Caption
                    rawText: qsTr("Source")
                    color: HoloniightPalette.textMuted
                    Layout.minimumWidth: columnSizes.source
                    Layout.maximumWidth: columnSizes.source
                    Layout.preferredWidth: columnSizes.source
                }

                HnLabel {
                    role: HnTypographyRole.Caption
                    rawText: qsTr("Status")
                    color: HoloniightPalette.textMuted
                    horizontalAlignment: Text.AlignRight
                    Layout.minimumWidth: columnSizes.markers
                    Layout.maximumWidth: columnSizes.markers
                    Layout.preferredWidth: columnSizes.markers
                }
            }

            HnSeparator {
                crossAxisAlignment: HnSeparator.Trailing
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
            }
        }

        ListView {
            id: resultList

            objectName: "exploreRemoteList"
            clip: true
            model: root.controller.results
            currentIndex: root.controller.currentRow
            keyNavigationEnabled: false
            Layout.fillWidth: true
            Layout.fillHeight: true
            Controls.ScrollBar.vertical: Controls.ScrollBar {}

            Keys.onDownPressed: {
                if (resultList.count > 0)
                    root.controller.selectRow(Math.min(resultList.count - 1, root.controller.currentRow + 1))
            }
            Keys.onUpPressed: {
                if (resultList.count > 0)
                    root.controller.selectRow(Math.max(0, root.controller.currentRow - 1))
            }

            delegate: ExploreRemoteRow {
                id: delegate

                columns: columnSizes

                required property int index

                width: ListView.view.width
                highlighted: ListView.isCurrentItem

                onClicked: root.controller.selectRow(delegate.index)
            }
        }

        HnLabel {
            objectName: "exploreRemoteCapFooter"
            role: HnTypographyRole.Caption
            rawText: root.controller.results.capText
            color: HoloniightPalette.textMuted
            wrapMode: Text.Wrap
            visible: root.controller.results.capText.length > 0
            Layout.fillWidth: true
            Layout.margins: columnSizes.padding
        }
    }
}
