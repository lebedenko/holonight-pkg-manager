pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import Holonight.Core
import HolonightPackages
import "../advisor"

// The preview: what will change, the hooks that will run, when the confirmation expires, and Confirm / Cancel.
ColumnLayout {
    id: root

    required property TransactionController controller

    spacing: 12

    HnLabel {
        objectName: "transactionTitle"
        role: HnTypographyRole.Title
        rawText: root.controller.title
        wrapMode: Text.WrapAnywhere
        color: HoloniightPalette.textPrimary
        Layout.fillWidth: true
    }

    AdvisorCard {
        objectName: "advisorPreCard"
        report: root.controller.advisor !== null ? root.controller.advisor.pre : null
        advisor: root.controller.advisor
        Layout.fillWidth: true
        Layout.fillHeight: expanded && hasDetails
        Layout.minimumHeight: minimumHeight
        Layout.maximumHeight: implicitHeight
    }

    HnLabel {
        objectName: "transactionNotice"
        role: HnTypographyRole.Body
        rawText: root.controller.noticeText
        visible: root.controller.noticeText.length > 0
        wrapMode: Text.Wrap
        color: HoloniightPalette.warning
        Layout.fillWidth: true
    }

    ListView {
        id: changes

        objectName: "transactionPreviewList"
        model: root.controller.previewRows
        clip: true
        interactive: contentHeight > height
        implicitHeight: Math.min(contentHeight, 220)
        spacing: 6
        Layout.fillWidth: true
        Layout.preferredHeight: implicitHeight
        Layout.minimumHeight: 0
        Layout.fillHeight: true
        Layout.maximumHeight: implicitHeight

        delegate: TransactionChangeRow {
            width: ListView.view ? ListView.view.width : implicitWidth
        }
    }

    HnLabel {
        objectName: "transactionHooksHeader"
        role: HnTypographyRole.Caption
        rawText: qsTr("Hooks that will run")
        visible: root.controller.hookRows.count > 0
        color: HoloniightPalette.textMuted
    }

    ListView {
        objectName: "transactionHookList"
        model: root.controller.hookRows
        visible: root.controller.hookRows.count > 0
        clip: true
        interactive: contentHeight > height
        implicitHeight: Math.min(contentHeight, 96)
        spacing: 4
        Layout.fillWidth: true
        Layout.preferredHeight: visible ? implicitHeight : 0
        Layout.minimumHeight: 0
        Layout.fillHeight: true
        Layout.maximumHeight: implicitHeight

        delegate: TransactionChangeRow {
            width: ListView.view ? ListView.view.width : implicitWidth
        }
    }

    // install-provider-choice REQ-F-023..025: hidden until GetPlanTotals answered, and when it failed.
    HnLabel {
        objectName: "transactionDownload"
        role: HnTypographyRole.Caption
        rawText: root.controller.totalsDownloadText
        visible: root.controller.totalsDownloadText.length > 0
        color: HoloniightPalette.textSecondary
        Layout.fillWidth: true
    }

    HnLabel {
        objectName: "transactionDiskUsage"
        role: HnTypographyRole.Caption
        rawText: root.controller.totalsDiskText
        visible: root.controller.totalsDiskText.length > 0
        color: HoloniightPalette.textSecondary
        Layout.fillWidth: true
    }

    HnLabel {
        objectName: "transactionExpires"
        role: HnTypographyRole.Caption
        rawText: root.controller.expiresText
        wrapMode: Text.Wrap
        color: HoloniightPalette.textMuted
        Layout.fillWidth: true
    }

    TransactionActionRow {
        controller: root.controller
        Layout.fillWidth: true
    }
}
