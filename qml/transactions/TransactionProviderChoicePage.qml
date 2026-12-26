pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import Holonight.Core
import HolonightPackages

// install-provider-choice REQ-F-014: a single install needs one of several alternatives. One group per provider
// question, in the helper's order, with its first candidate checked (the one pacman would take). Continue sends the
// checked candidate of every group; Cancel closes without a helper call.
ColumnLayout {
    id: root

    required property TransactionController controller
    // The checked candidate of each group, in group order: what Continue sends.
    property var chosen: []

    function choose(groupIndex, name) {
        const picks = root.chosen.slice()
        picks[groupIndex] = name
        root.chosen = picks
    }

    spacing: 12

    // The Loader creates the page anew for every round, so the first candidates are checked each time.
    Component.onCompleted: {
        const picks = []
        const groups = root.controller.providerGroups
        for (let index = 0; index < groups.length; ++index) {
            const candidates = groups[index].candidates
            picks.push(candidates.length > 0 ? candidates[0].name : "")
        }
        root.chosen = picks
    }

    HnLabel {
        objectName: "transactionTitle"
        role: HnTypographyRole.Title
        rawText: root.controller.title
        wrapMode: Text.WrapAnywhere
        color: HoloniightPalette.textPrimary
        Layout.fillWidth: true
    }

    HnLabel {
        objectName: "transactionProviderExplanation"
        role: HnTypographyRole.Body
        rawText: qsTr("This package needs one of several alternatives. Pick the one to install.")
        wrapMode: Text.Wrap
        color: HoloniightPalette.textSecondary
        Layout.fillWidth: true
    }

    ListView {
        objectName: "transactionProviderGroups"
        model: root.controller.providerGroups
        clip: true
        interactive: contentHeight > height
        implicitHeight: Math.min(contentHeight, 320)
        spacing: 12
        Layout.fillWidth: true
        Layout.preferredHeight: implicitHeight
        Layout.minimumHeight: 0
        Layout.fillHeight: true
        Layout.maximumHeight: implicitHeight

        delegate: ColumnLayout {
            id: group

            required property var modelData
            required property int index

            width: ListView.view ? ListView.view.width : implicitWidth
            spacing: 4

            Controls.ButtonGroup {
                id: buttons
            }

            HnLabel {
                objectName: "transactionProviderSubject"
                role: HnTypographyRole.Body
                rawText: qsTr("Provider for %1").arg(group.modelData.subject)
                wrapMode: Text.WrapAnywhere
                color: HoloniightPalette.textPrimary
                Layout.fillWidth: true
            }

            Repeater {
                model: group.modelData.candidates

                delegate: ColumnLayout {
                    id: candidate

                    required property var modelData

                    spacing: 0
                    Layout.fillWidth: true

                    Controls.RadioButton {
                        objectName: "transactionProviderOption"
                        text: candidate.modelData.name
                        checked: root.chosen[group.index] === candidate.modelData.name
                        Controls.ButtonGroup.group: buttons
                        Layout.fillWidth: true
                        onClicked: root.choose(group.index, candidate.modelData.name)
                    }

                    // Repository, version and description, when the catalog lists the candidate (REQ-F-015).
                    HnLabel {
                        objectName: "transactionProviderDetail"
                        role: HnTypographyRole.Caption
                        rawText: candidate.modelData.detail
                        visible: candidate.modelData.detail.length > 0
                        wrapMode: Text.Wrap
                        color: HoloniightPalette.textMuted
                        Layout.leftMargin: 28
                        Layout.fillWidth: true
                    }
                }
            }
        }
    }

    TransactionActionRow {
        controller: root.controller
        Layout.fillWidth: true
        onContinueRequested: root.controller.continueProviders(root.chosen)
    }
}
