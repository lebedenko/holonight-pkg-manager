pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import Holonight.Core
import Holonight.Controls
import HolonightPackages

// external-sources-aur (REQ-F-012, REQ-F-017): one informational group per external source with updates: its label
// and count, the note of its descriptor, an optional stale line and the listed updates. These updates are not part of
// "Update system…". An item whose source can install offers Update, one package at a time, through the build
// view-model (aur-build-workflow REQ-F-052); without it nothing here starts a change.
Controls.ScrollView {
    id: root

    required property ExternalUpdatesModel model
    // Optional: the build view-model; null hides the Update buttons.
    property BuildsController buildsController: null

    objectName: "externalUpdateGroups"
    implicitHeight: Math.min(groups.implicitHeight, 220)
    contentWidth: availableWidth
    clip: true
    Controls.ScrollBar.horizontal.policy: Controls.ScrollBar.AlwaysOff
    Controls.ScrollBar.vertical: Controls.ScrollBar {}

    ColumnLayout {
        id: groups

        width: root.availableWidth
        spacing: 8

        Repeater {
            model: root.model

            HnSurfaceFrame {
                id: group

                required property string sourceId
                required property string label
                required property int count
                required property string note
                required property bool stale
                required property string staleText
                required property var items

                objectName: "externalUpdateGroup_" + group.sourceId
                surfaceRole: HnSurfaceRole.Panel
                implicitHeight: content.implicitHeight + 24
                Layout.fillWidth: true

                ColumnLayout {
                    id: content

                    anchors.fill: parent
                    anchors.margins: 12
                    spacing: 6

                    HnLabel {
                        objectName: "externalUpdateGroupTitle"
                        role: HnTypographyRole.Body
                        font.bold: true
                        rawText: qsTr("%1 updates: %2").arg(group.label).arg(group.count)
                        color: HoloniightPalette.textPrimary
                        Layout.fillWidth: true
                    }

                    HnLabel {
                        objectName: "externalUpdateGroupNote"
                        role: HnTypographyRole.Caption
                        rawText: group.note
                        visible: text.length > 0
                        color: HoloniightPalette.textSecondary
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }

                    HnLabel {
                        objectName: "externalUpdateGroupStale"
                        role: HnTypographyRole.Caption
                        rawText: group.staleText
                        visible: group.stale
                        color: HoloniightPalette.warning
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }

                    Repeater {
                        model: group.items

                        RowLayout {
                            id: updateItem

                            required property var modelData

                            spacing: 8
                            Layout.fillWidth: true

                            HnLabel {
                                objectName: "externalUpdateItem"
                                role: HnTypographyRole.Body
                                rawText: qsTr("%1  %2 → %3").arg(updateItem.modelData.name)
                                             .arg(updateItem.modelData.installedVersion).arg(updateItem.modelData.newVersion)
                                color: HoloniightPalette.textSecondary
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                            }

                            // Created only with a build view-model: without one the group has no button at all.
                            Loader {
                                active: root.buildsController !== null && root.buildsController.available
                                        && updateItem.modelData.action === "update"
                                visible: active

                                sourceComponent: Controls.Button {
                                    objectName: "externalUpdateBuildButton_" + updateItem.modelData.name
                                    // One build at a time.
                                    enabled: !root.buildsController.open
                                    text: qsTr("Update")
                                    onClicked: root.buildsController.begin(updateItem.modelData.name, "update")
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
