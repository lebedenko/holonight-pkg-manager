pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import Holonight.Core
import Holonight.Controls
import HolonightPackages
import "../packages"

// Details of the selected remote record (REQ-F-037, REQ-F-038, REQ-F-040, REQ-F-052): the common fields, the facts
// list of the source's extras, one button per link, and either the source's install note or, when the source can
// install and builds are available, Install through the build view-model (aur-build-workflow REQ-F-052). Every text
// is plain and comes from the controller.
PackageDetailFrame {
    id: root

    required property ExploreSourcesController controller
    // Optional: the build view-model; null leaves only the install note.
    property BuildsController buildsController: null

    hasSelection: root.controller.currentRow >= 0
    detailContent: detailContentComponent
    readonly property var emptyRecord: ({
        name: "", version: "", description: "", trust: "community", sourceLabel: "", installed: false, links: [],
    })
    readonly property var currentRecord: root.hasSelection ? root.controller.currentRecord : root.emptyRecord
    readonly property var metadataRows: [
        { label: qsTr("Version"), value: root.currentRecord.version ?? "" }
    ].filter(row => row.value.length > 0)

    Component {
        id: detailContentComponent

        PackageDetailContent {
            name: root.currentRecord.name ?? ""
            iconSource: ""
            sourceLabel: "remote"
            repository: ""
            originLabel: root.currentRecord.sourceLabel ?? ""
            trust: root.currentRecord.trust ?? "community"
            metadataRows: root.metadataRows
            description: root.currentRecord.description ?? ""
            showActions: false
            showInstalledIndicator: root.currentRecord.installed === true
            extraSections: Component {
                ColumnLayout {
                    spacing: 12

                    HnLabel {
                        objectName: "exploreRemoteDetailsLoading"
                        visible: root.controller.detailsLoading
                        role: HnTypographyRole.Caption
                        rawText: qsTr("Loading details…")
                        color: HoloniightPalette.textMuted
                        Layout.fillWidth: true
                    }

                    Repeater {
                        model: root.controller.facts

                        RowLayout {
                            id: fact

                            required property var modelData

                            objectName: "exploreRemoteFact_" + fact.modelData.key
                            spacing: 12
                            Layout.fillWidth: true

                            HnLabel {
                                role: HnTypographyRole.Caption
                                rawText: fact.modelData.label
                                color: HoloniightPalette.textMuted
                                Layout.preferredWidth: 140
                                Layout.alignment: Qt.AlignTop
                            }

                            HnLabel {
                                objectName: "exploreRemoteFactValue"
                                role: HnTypographyRole.Body
                                rawText: fact.modelData.value
                                color: HoloniightPalette.textPrimary
                                wrapMode: Text.WrapAnywhere
                                Layout.fillWidth: true
                            }
                        }
                    }

                    Flow {
                        spacing: 8
                        visible: (root.currentRecord.links ?? []).length > 0
                        Layout.fillWidth: true

                        Repeater {
                            model: root.currentRecord.links ?? []

                            Controls.Button {
                                id: linkButton

                                required property var modelData
                                required property int index

                                objectName: "exploreRemoteLink_" + linkButton.index
                                text: linkButton.modelData.label
                                Controls.ToolTip.text: linkButton.modelData.url
                                Controls.ToolTip.visible: hovered
                                Controls.ToolTip.delay: 500

                                onClicked: root.controller.openLink(linkButton.modelData.url)
                            }
                        }
                    }

                    Controls.Button {
                        objectName: "exploreRemoteBuildButton"
                        visible: root.controller.canInstall && root.buildsController !== null
                                 && root.buildsController.available && root.currentRecord.installed !== true
                        // One build at a time.
                        enabled: root.buildsController !== null && !root.buildsController.open
                        text: qsTr("Install…")
                        onClicked: root.buildsController.begin(root.currentRecord.name, "install")
                    }

                    HnLabel {
                        objectName: "exploreRemoteInstallNote"
                        visible: root.controller.installNote.length > 0
                        role: HnTypographyRole.Body
                        rawText: root.controller.installNote
                        color: HoloniightPalette.textSecondary
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                }
            }
        }
    }
}
