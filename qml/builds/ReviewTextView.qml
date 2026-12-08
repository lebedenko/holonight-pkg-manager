pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import Holonight.Core
import HolonightPackages

// The text of the chosen review entry: its diff in a diff review, or its full text on demand (REQ-F-020). Always
// plain text: markup and links in a recipe are shown literally and never activated (REQ-F-061).
ColumnLayout {
    id: root

    required property BuildsController controller

    spacing: 6

    RowLayout {
        spacing: 8
        Layout.fillWidth: true

        HnLabel {
            objectName: "reviewTextMode"
            role: HnTypographyRole.Caption
            rawText: root.controller.reviewDiff ? qsTr("Changes since the approved commit") : qsTr("Full text")
            color: HoloniightPalette.textMuted
            Layout.fillWidth: true
        }

        Controls.Button {
            objectName: "reviewFullTextButton"
            visible: root.controller.reviewDiff
            text: qsTr("Show full file")
            onClicked: root.controller.showFullText()
        }
    }

    HnLabel {
        objectName: "reviewTextTruncated"
        visible: root.controller.reviewTextTruncated
        role: HnTypographyRole.Caption
        rawText: qsTr("Only the beginning of this file is shown.")
        wrapMode: Text.Wrap
        color: HoloniightPalette.warning
        Layout.fillWidth: true
    }

    Controls.Label {
        visible: root.controller.reviewTextLoading
        text: qsTr("Loading review text…")
    }

    Controls.Button {
        visible: root.controller.reviewTextFailed
        text: qsTr("Could not load review text. Retry")
        onClicked: root.controller.retryReviewText()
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
            text: root.controller.reviewText
        }
    }
}
