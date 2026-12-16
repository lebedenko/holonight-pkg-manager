pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import Holonight.Core
import HolonightPackages

// aur-bulk-update DESIGN 5.5, 8: the members of a batch in some states, under a heading with their count ("Approved",
// "Dropped", "Refused", ...). Hidden while no member is in those states.
ColumnLayout {
    id: root

    required property BatchMemberModel members
    property string title
    // The member states listed, by name ("approved", "dropped", ...).
    property list<string> memberStates
    // The install step checks the built members.
    property bool selectable: false

    readonly property int shownCount: {
        let count = 0
        for (const name of root.memberStates) {
            count += root.members.stateCounts[name] ?? 0
        }
        return count
    }

    visible: root.shownCount > 0
    spacing: 6

    HnLabel {
        objectName: "batchMemberListTitle"
        visible: root.title.length > 0
        role: HnTypographyRole.Body
        font.bold: true
        rawText: qsTr("%1: %2").arg(root.title).arg(root.shownCount)
        color: HoloniightPalette.textPrimary
        Layout.fillWidth: true
    }

    Repeater {
        model: root.members

        BatchMemberRow {
            id: row

            required property int index
            required property string pkgbase
            required property list<string> pkgnames
            required property string memberState
            required property string stateText
            required property string reasonText
            required property string installedVersion
            required property string newVersion
            required property bool checked
            required property bool current
            required property bool flagged

            visible: root.memberStates.indexOf(row.memberState) >= 0
            packageBase: row.pkgbase
            packageNames: row.pkgnames
            fromVersion: row.installedVersion
            toVersion: row.newVersion
            statusText: row.stateText
            reason: row.reasonText
            selectable: root.selectable
            selected: row.checked
            currentMember: row.current
            flaggedMember: row.flagged
            Layout.fillWidth: true

            onSelectionToggled: checked => root.members.setChecked(row.index, checked)
        }
    }
}
