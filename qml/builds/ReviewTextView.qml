pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import Holonight.Core
import HolonightPackages

// The text of the chosen review entry: its diff in a diff review, or its full text on demand (REQ-F-020). Always
// plain text: markup and links in a recipe are shown literally and never activated (REQ-F-061). Shared by the build and
// the batch review: the view-model passes the text and its state, and answers the two requests.
ColumnLayout {
    id: root

    property string text
    property bool diff: false
    property bool truncated: false
    property bool loading: false
    property bool failed: false

    signal fullTextRequested()
    signal retryRequested()

    spacing: 6

    RowLayout {
        spacing: 8
        Layout.fillWidth: true

        HnLabel {
            objectName: "reviewTextMode"
            role: HnTypographyRole.Caption
            rawText: root.diff ? qsTr("Changes since the approved commit") : qsTr("Full text")
            color: HoloniightPalette.textMuted
            Layout.fillWidth: true
        }

        Controls.Button {
            objectName: "reviewFullTextButton"
            visible: root.diff
            text: qsTr("Show full file")
            onClicked: root.fullTextRequested()
        }
    }

    HnLabel {
        objectName: "reviewTextTruncated"
        visible: root.truncated
        role: HnTypographyRole.Caption
        rawText: qsTr("Only the beginning of this file is shown.")
        wrapMode: Text.Wrap
        color: HoloniightPalette.warning
        Layout.fillWidth: true
    }

    Controls.Label {
        visible: root.loading
        text: qsTr("Loading review text…")
    }

    Controls.Button {
        visible: root.failed
        text: qsTr("Could not load review text. Retry")
        onClicked: root.retryRequested()
    }

    Controls.ScrollView {
        id: scroll

        objectName: "reviewTextScroll"
        clip: true
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.minimumHeight: 0

        Controls.TextArea {
            objectName: "reviewText"
            readOnly: true
            selectByMouse: true
            textFormat: TextEdit.PlainText
            wrapMode: TextEdit.NoWrap
            font.family: HolonightTheme.monospaceFont
            font.pointSize: HolonightTheme.monospaceFontSize
            text: root.text
        }
    }
}
