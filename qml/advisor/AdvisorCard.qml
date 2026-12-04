pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import Holonight.Core
import Holonight.Controls
import HolonightPackages

// The advisor's report (deterministic-advisor REQ-F-049..054). Collapsed: the level, the headline, one reason and
// "+N more". Expanded: the findings grouped by level, then the tasks with a copy action, then the coverage notes in
// muted text. Besides copying, it offers only "Open article" on an Arch News finding (arch-news-matching G-2): the
// advisor only reports, and Apply never reads it.
Rectangle {
    id: root

    required property AdvisorReportView report
    // For the copy action only.
    property AdvisorController advisor: null
    property bool expanded: false

    readonly property real minimumHeight: summary.implicitHeight + 16

    readonly property bool ready: root.report !== null && root.report.state === AdvisorReportView.Ready
    readonly property bool hasDetails: root.ready
                                       && (root.report.findingCount > 0 || root.report.taskCount > 0
                                           || root.report.partial)

    function statusOf(kind: string): int {
        switch (kind) {
        case "notice":
            return HnStatusIndicator.Info
        case "warning":
            return HnStatusIndicator.Warning
        case "error":
            return HnStatusIndicator.Error
        default:
            return HnStatusIndicator.Neutral
        }
    }

    objectName: "advisorCard"
    visible: root.report !== null && root.report.cardVisible
    implicitHeight: column.implicitHeight + 16
    radius: 8
    color: HoloniightPalette.surfaceElevated
    border.color: root.ready && root.report.statusKind === "error" ? HoloniightPalette.borderUrgent
                                                                   : HoloniightPalette.borderPassive
    border.width: HnMetrics.borderWidth
    Accessible.role: Accessible.Grouping
    Accessible.name: root.report !== null ? root.report.headline : ""

    ColumnLayout {
        id: column

        anchors.fill: parent
        anchors.margins: 8
        spacing: 6

        RowLayout {
            id: summary

            spacing: 8
            Layout.fillWidth: true

            HnStatusIndicator {
                objectName: "advisorStatus"
                status: root.ready ? root.statusOf(root.report.statusKind) : HnStatusIndicator.Neutral
                Layout.alignment: Qt.AlignTop
            }

            ColumnLayout {
                spacing: 2
                Layout.fillWidth: true
                Layout.minimumWidth: 0

                HnLabel {
                    objectName: "advisorHeadline"
                    role: HnTypographyRole.Heading
                    rawText: root.report !== null ? root.report.headline : ""
                    wrapMode: Text.Wrap
                    color: HoloniightPalette.textPrimary
                    Layout.fillWidth: true
                }

                HnLabel {
                    objectName: "advisorReason"
                    role: HnTypographyRole.Body
                    rawText: root.report !== null ? root.report.reasonLine : ""
                    visible: (root.report !== null && root.report.postReport || !root.expanded) && rawText.length > 0
                    wrapMode: Text.Wrap
                    color: HoloniightPalette.textSecondary
                    Layout.fillWidth: true
                }

                HnLabel {
                    objectName: "advisorMore"
                    role: HnTypographyRole.Caption
                    rawText: root.report !== null ? qsTr("+%1 more").arg(root.report.moreCount) : ""
                    visible: !root.expanded && root.report !== null && root.report.moreCount > 0
                    color: HoloniightPalette.textMuted
                }
            }

            Controls.Button {
                objectName: "advisorExpandButton"
                visible: root.hasDetails
                text: root.expanded ? qsTr("Hide details")
                                    : root.report !== null && root.report.postReport ? qsTr("Detection details") : qsTr("Details")
                onClicked: root.expanded = !root.expanded
                Layout.alignment: Qt.AlignTop
            }
        }

        Repeater {
            model: root.ready ? root.report.actionRows : []

            delegate: RowLayout {
                id: actionRow

                required property var modelData

                Layout.fillWidth: true

                HnLabel {
                    objectName: "advisorActionText"
                    role: actionRow.modelData.heading ? HnTypographyRole.Heading : HnTypographyRole.Body
                    rawText: actionRow.modelData.text
                    wrapMode: Text.WrapAnywhere
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                }

                Controls.Button {
                    objectName: actionRow.modelData.command.length > 0 ? "advisorCopyCommandButton" : ""
                    visible: actionRow.modelData.command.length > 0 && root.advisor !== null
                    text: qsTr("Copy command")
                    onClicked: root.advisor.copyText(actionRow.modelData.command)
                }
            }
        }

        ListView {
            id: details

            objectName: "advisorDetailsList"
            visible: root.expanded && root.hasDetails
            model: visible ? root.report.detailRows : []
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            implicitHeight: Math.min(contentHeight, 240)
            spacing: 4
            reuseItems: true
            activeFocusOnTab: visible
            keyNavigationEnabled: true
            highlightRangeMode: ListView.ApplyRange
            preferredHighlightBegin: 0
            preferredHighlightEnd: height
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 0
            Layout.maximumHeight: implicitHeight

            Keys.onPressed: event => {
                if (event.key === Qt.Key_Home) {
                    details.positionViewAtBeginning()
                    event.accepted = true
                } else if (event.key === Qt.Key_End) {
                    details.positionViewAtEnd()
                    event.accepted = true
                } else if (event.key === Qt.Key_PageUp) {
                    details.contentY = Math.max(details.originY, details.contentY - details.height)
                    event.accepted = true
                } else if (event.key === Qt.Key_PageDown) {
                    const bottom = details.originY + Math.max(0, details.contentHeight - details.height)
                    details.contentY = Math.min(bottom, details.contentY + details.height)
                    event.accepted = true
                }
            }

            Controls.ScrollBar.vertical: Controls.ScrollBar {
                id: detailsBar
            }

            delegate: Loader {
                id: row

                required property var modelData

                width: Math.max(0, details.width - detailsBar.implicitWidth)
                sourceComponent: {
                    switch (row.modelData.kind) {
                    case "finding": return findingRow
                    case "evidence": return evidenceRow
                    case "task": return taskRow
                    default: return labelRow
                    }
                }

                Component {
                    id: findingRow

                    ColumnLayout {
                        spacing: 2

                        HnLabel {
                            objectName: "advisorFindingTitle"
                            rawText: row.modelData.text
                            wrapMode: Text.Wrap
                            color: HoloniightPalette.textPrimary
                            Layout.fillWidth: true
                        }

                        HnLabel {
                            objectName: "advisorFindingExplanation"
                            role: HnTypographyRole.Caption
                            rawText: row.modelData.explanation
                            visible: rawText.length > 0
                            wrapMode: Text.Wrap
                            color: HoloniightPalette.textSecondary
                            Layout.fillWidth: true
                        }

                        // arch-news-matching REQ-F-035..037: an Arch News finding's date and article link. The
                        // link only opens the article in the browser; it never touches the transaction.
                        RowLayout {
                            id: newsRow

                            readonly property string published: row.modelData.published ?? ""
                            readonly property string link: row.modelData.link ?? ""

                            visible: newsRow.published.length > 0
                            spacing: 8
                            Layout.fillWidth: true

                            HnLabel {
                                objectName: "advisorNewsDate"
                                role: HnTypographyRole.Caption
                                rawText: qsTr("Published %1").arg(newsRow.published)
                                color: HoloniightPalette.textMuted
                                Layout.fillWidth: true
                            }

                            Controls.Button {
                                objectName: "advisorNewsLink"
                                visible: newsRow.link.length > 0 && root.advisor !== null
                                text: qsTr("Open article")
                                onClicked: root.advisor.openNewsLink(newsRow.link)
                            }
                        }
                    }
                }

                Component {
                    id: evidenceRow

                    RowLayout {
                        spacing: 6

                        HnLabel {
                            objectName: "advisorEvidenceLabel"
                            role: HnTypographyRole.Caption
                            rawText: qsTr("%1:").arg(row.modelData.label)
                            color: HoloniightPalette.textMuted
                        }

                        HnLabel {
                            objectName: "advisorEvidenceValue"
                            role: HnTypographyRole.Caption
                            rawText: row.modelData.text
                            wrapMode: Text.WrapAnywhere
                            color: HoloniightPalette.textPrimary
                            Layout.fillWidth: true
                        }
                    }
                }

                Component {
                    id: taskRow

                    AdvisorTaskRow {
                        text: row.modelData.text
                        copyText: row.modelData.copyText
                        advisor: root.advisor
                    }
                }

                Component {
                    id: labelRow

                    HnLabel {
                        readonly property bool group: row.modelData.kind === "group"

                        objectName: group ? "advisorLevelGroup" : "advisorCoverageNote"
                        role: HnTypographyRole.Caption
                        rawText: row.modelData.text
                        wrapMode: Text.Wrap
                        color: group ? HoloniightPalette.textSecondary : HoloniightPalette.textMuted
                    }
                }
            }
        }
    }
}
