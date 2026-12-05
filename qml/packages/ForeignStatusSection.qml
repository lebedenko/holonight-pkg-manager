pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import Holonight.Core
import Holonight.Controls
import HolonightPackages

// external-sources-aur (REQ-F-031, REQ-F-033, REQ-F-038, REQ-F-052): the cached status of a foreign package, from the
// `foreignStatus` role (ForeignStatusPresenter). It reads the cache only; the only action is handing an https link to
// the desktop opener. Every text is plain.
ColumnLayout {
    id: root

    // The ForeignStatusPresenter::status map; empty hides the section.
    required property var status
    // Opens a link only when it is https; null hides the link buttons.
    property LinkOpener linkOpener: null

    readonly property bool hasStatus: root.status !== undefined && root.status !== null
                                      && (root.status.statusText ?? "").length > 0
    readonly property var links: root.hasStatus ? (root.status.links ?? []) : []

    visible: root.hasStatus
    spacing: 6

    HnLabel {
        role: HnTypographyRole.Caption
        rawText: qsTr("Source status")
        color: HoloniightPalette.textMuted
        Layout.fillWidth: true
    }

    RowLayout {
        spacing: 8
        Layout.fillWidth: true

        HnLabel {
            objectName: "foreignStatusText"
            role: HnTypographyRole.Body
            rawText: root.hasStatus ? root.status.statusText : ""
            color: HoloniightPalette.textPrimary
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }

        HnStatusIndicator {
            objectName: "foreignStatusStale"
            visible: root.hasStatus && root.status.stale === true
            status: HnStatusIndicator.Warning
            text: qsTr("Stale")
        }
    }

    HnLabel {
        objectName: "foreignStatusMaintainer"
        role: HnTypographyRole.Body
        rawText: root.hasStatus ? (root.status.maintainerText ?? "") : ""
        visible: text.length > 0
        color: HoloniightPalette.textSecondary
        wrapMode: Text.Wrap
        Layout.fillWidth: true
    }

    HnLabel {
        objectName: "foreignStatusOutOfDate"
        role: HnTypographyRole.Body
        rawText: root.hasStatus ? (root.status.outOfDateText ?? "") : ""
        visible: text.length > 0
        color: HoloniightPalette.warning
        wrapMode: Text.Wrap
        Layout.fillWidth: true
    }

    HnLabel {
        objectName: "foreignStatusLastChecked"
        role: HnTypographyRole.Caption
        rawText: root.hasStatus ? (root.status.lastCheckedText ?? "") : ""
        visible: text.length > 0
        color: HoloniightPalette.textMuted
        wrapMode: Text.Wrap
        Layout.fillWidth: true
    }

    Flow {
        spacing: 8
        visible: root.linkOpener !== null && root.links.length > 0
        Layout.fillWidth: true

        Repeater {
            model: root.links

            Controls.Button {
                id: linkButton

                required property var modelData
                required property int index

                objectName: "foreignStatusLink_" + linkButton.index
                text: linkButton.modelData.label
                Controls.ToolTip.text: linkButton.modelData.url
                Controls.ToolTip.visible: hovered
                Controls.ToolTip.delay: 500

                onClicked: root.linkOpener.openIfHttps(linkButton.modelData.url)
            }
        }
    }
}
