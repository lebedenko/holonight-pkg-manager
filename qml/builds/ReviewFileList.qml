pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import Holonight.Core
import HolonightPackages

// REQ-F-019, REQ-F-020: the files of the review in the service order (a diff review: the changed files first). A
// Metadata is shown inline for entries without review text. Shared by the build and the batch review (aur-bulk-update
// DESIGN 5.5): the view-model passes its files and current entry, and opens the entry the user picks.
ListView {
    id: root

    required property ReviewFileModel files
    // The entry whose text is shown, and whether the review is a diff since the approved commit.
    property int shownIndex: -1
    property bool diffReview: false

    signal fileRequested(int index, bool diff)

    objectName: "reviewFileList"
    model: root.files
    clip: true
    boundsBehavior: Flickable.StopAtBounds
    Controls.ScrollBar.vertical: Controls.ScrollBar {}

    delegate: Controls.ItemDelegate {
        id: entry

        required property string path
        required property string kind
        required property string detail
        required property string change
        required property string sha256
        required property bool binary
        required property bool changed
        required property int serviceIndex
        required property var size

        readonly property bool diffReview: root.diffReview

        objectName: "reviewFile_" + entry.serviceIndex
        width: ListView.view ? ListView.view.width : implicitWidth
        enabled: !entry.binary
        highlighted: entry.serviceIndex === root.shownIndex

        onClicked: root.fileRequested(entry.serviceIndex, entry.diffReview)

        contentItem: ColumnLayout {
            spacing: 2

            HnLabel {
                objectName: "reviewFilePath"
                role: HnTypographyRole.Code
                rawText: entry.path
                elide: Text.ElideMiddle
                color: HoloniightPalette.textPrimary
                Layout.fillWidth: true
            }

            HnLabel {
                objectName: "reviewFileChange"
                visible: entry.diffReview && entry.changed
                role: HnTypographyRole.Caption
                rawText: entry.change === "added" ? qsTr("added")
                                                  : entry.change === "deleted" ? qsTr("removed") : qsTr("changed")
                color: HoloniightPalette.warning
                Layout.fillWidth: true
            }

            HnLabel {
                objectName: "reviewFileBinary"
                visible: entry.binary
                role: HnTypographyRole.Caption
                rawText: qsTr("Binary file, %1 bytes, SHA-256 %2").arg(entry.size).arg(entry.sha256)
                wrapMode: Text.WrapAnywhere
                color: HoloniightPalette.textMuted
                Layout.fillWidth: true
            }
            HnLabel {
                visible: entry.kind !== "text" && !entry.binary
                role: HnTypographyRole.Caption
                rawText: entry.kind === "symlink" ? qsTr("Symbolic link to %1").arg(entry.detail)
                         : entry.kind === "submodule" ? qsTr("Git submodule %1").arg(entry.detail)
                         : qsTr("File metadata, %1 bytes, SHA-256 %2").arg(entry.size).arg(entry.sha256)
                wrapMode: Text.WrapAnywhere
                color: HoloniightPalette.textMuted
                Layout.fillWidth: true
            }
        }
    }
}
