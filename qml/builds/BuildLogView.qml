pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import Holonight.Core
import HolonightPackages

// REQ-F-035, REQ-F-038: the bounded build log. After a reattach the count of earlier lines that are no longer kept
// shows above the lines. The view follows new lines only while it is at the end; a reader who scrolled up keeps the
// position. Every line is plain text.
ColumnLayout {
    id: root

    required property BuildLogModel log

    spacing: 4

    HnLabel {
        objectName: "buildLogEarlier"
        visible: root.log.earlierLinesText.length > 0
        role: HnTypographyRole.Caption
        rawText: root.log.earlierLinesText
        color: HoloniightPalette.textMuted
        Layout.fillWidth: true
    }

    ListView {
        id: lines

        // Follow the end until the reader moves away from it.
        property bool follow: true
        property bool positioning: false

        function toEnd() {
            lines.positioning = true
            lines.positionViewAtEnd()
            lines.positioning = false
            lines.follow = true
        }

        objectName: "buildLogView"
        model: root.log
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        reuseItems: true
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.minimumHeight: 0
        Controls.ScrollBar.vertical: Controls.ScrollBar {}

        onContentYChanged: {
            if (!lines.positioning) {
                lines.follow = lines.atYEnd
            }
        }
        onCountChanged: {
            if (lines.follow) {
                Qt.callLater(lines.toEnd)
            }
        }

        delegate: HnLabel {
            id: line

            // The role is "text", which a label already has: read it through the model object.
            required property var model

            width: ListView.view ? ListView.view.width : implicitWidth
            role: HnTypographyRole.Code
            rawText: line.model.text
            wrapMode: Text.WrapAnywhere
            color: HoloniightPalette.textSecondary
        }
    }
}
