pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import Holonight.Core
import Holonight.Controls
import HolonightPackages

// external-sources-aur (REQ-F-031, REQ-F-033, REQ-F-038, REQ-F-052): the cached status of a foreign package, from the
// `foreignStatus` role (ForeignStatusPresenter). It reads the cache only; it hands an https link to the desktop
// opener, and (aur-build-workflow REQ-F-052, REQ-F-053) offers Update for an AUR update and Rebuild for a development
// package through the build view-model. Every text is plain.
ColumnLayout {
    id: root

    // The ForeignStatusPresenter::status map; empty hides the section.
    required property var status
    // Opens a link only when it is https; null hides the link buttons.
    property LinkOpener linkOpener: null
    // The package whose status this is, and the build view-model; null hides Update and Rebuild.
    property string packageName: ""
    property BuildsController buildsController: null

    readonly property bool hasStatus: root.status !== undefined && root.status !== null
                                      && (root.status.statusText ?? "").length > 0
    readonly property var links: root.hasStatus ? (root.status.links ?? []) : []
    // "update", "rebuild" or empty; read again whenever the AUR status changes.
    readonly property string buildAction: root.buildsController !== null && root.buildsController.available
                                          && root.buildsController.aurStatusRevision >= 0
                                          ? root.buildsController.actionFor(root.packageName) : ""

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

    Controls.Button {
        objectName: "foreignStatusBuildButton"
        visible: root.buildAction.length > 0
        // One build at a time.
        enabled: root.buildsController !== null && !root.buildsController.open
        text: root.buildAction === "rebuild" ? qsTr("Rebuild") : qsTr("Update")
        onClicked: root.buildsController.begin(root.packageName, root.buildAction)
    }
}
