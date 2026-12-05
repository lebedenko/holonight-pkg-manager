pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import Holonight.Core
import Holonight.Controls
import HolonightPackages

// external-sources-aur (REQ-F-012, REQ-F-017): one informational group per external source with updates: its label
// and count, the note of its descriptor, an optional stale line and the listed updates. There is no button: these
// updates are not part of "Update system…" and nothing here starts a change.
Controls.ScrollView {
    id: root

    required property ExternalUpdatesModel model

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

                        HnLabel {
                            id: item

                            required property var modelData

                            objectName: "externalUpdateItem"
                            role: HnTypographyRole.Body
                            rawText: qsTr("%1  %2 → %3").arg(item.modelData.name).arg(item.modelData.installedVersion)
                                         .arg(item.modelData.newVersion)
                            color: HoloniightPalette.textSecondary
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }
                    }
                }
            }
        }
    }
}
