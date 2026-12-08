pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import Holonight.Core
import HolonightPackages

// The busy states before the review (the tool check, the recipe download) and a refusal: its reason as the service
// wrote it, and the dependency list of the plan with the class of each entry (REQ-F-033, REQ-F-061).
ColumnLayout {
    id: root

    required property BuildsController controller

    readonly property bool refused: root.controller.state === "refused"

    function classLabel(klass: string, repository: string): string {
        switch (klass) {
        case "installed": return qsTr("installed")
        case "sync": return repository.length > 0 ? qsTr("from %1").arg(repository) : qsTr("official")
        case "aur_only": return qsTr("only in the AUR")
        case "self": return qsTr("built by this package")
        default: return qsTr("not found")
        }
    }

    spacing: 12

    HnLabel {
        objectName: "buildTitle"
        role: HnTypographyRole.Title
        rawText: root.controller.title
        wrapMode: Text.WrapAnywhere
        color: HoloniightPalette.textPrimary
        Layout.fillWidth: true
    }

    HnLabel {
        objectName: "buildStateText"
        role: HnTypographyRole.Body
        rawText: root.controller.stateText
        wrapMode: Text.Wrap
        color: root.refused ? HoloniightPalette.warning : HoloniightPalette.textSecondary
        Layout.fillWidth: true
    }

    Controls.ProgressBar {
        visible: !root.refused
        indeterminate: true
        Layout.fillWidth: true
    }

    ListView {
        objectName: "buildDependencyList"
        visible: root.refused && count > 0
        model: root.refused ? root.controller.dependencyRows : []
        clip: true
        interactive: contentHeight > height
        implicitHeight: Math.min(contentHeight, 240)
        spacing: 4
        Layout.fillWidth: true
        Layout.preferredHeight: visible ? implicitHeight : 0
        Layout.minimumHeight: 0

        delegate: RowLayout {
            id: dependency

            required property var modelData

            objectName: "buildDependencyRow"
            width: ListView.view ? ListView.view.width : implicitWidth
            spacing: 12

            HnLabel {
                objectName: "buildDependencyText"
                role: HnTypographyRole.Code
                rawText: dependency.modelData.text
                elide: Text.ElideRight
                color: HoloniightPalette.textPrimary
                Layout.fillWidth: true
            }

            HnLabel {
                objectName: "buildDependencyClass"
                role: HnTypographyRole.Caption
                rawText: root.classLabel(dependency.modelData.klass, dependency.modelData.repository)
                color: dependency.modelData.klass === "aur_only" || dependency.modelData.klass === "not_found"
                       ? HoloniightPalette.warning : HoloniightPalette.textMuted
            }
        }
    }

    RowLayout {
        spacing: 8
        Layout.fillWidth: true

        Item {
            Layout.fillWidth: true
        }

        Controls.Button {
            objectName: "buildCancelButton"
            visible: root.controller.state === "planning"
            text: qsTr("Cancel")
            onClicked: root.controller.cancel()
        }

        Controls.Button {
            objectName: "buildCloseButton"
            visible: root.refused
            text: qsTr("Close")
            onClicked: root.controller.close()
        }
    }
}
