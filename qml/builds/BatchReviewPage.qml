pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import Holonight.Core
import HolonightPackages

// aur-bulk-update REQ-F-015..020: the review of one package at a time, "N of M", with the 4b review widgets over its
// recipe at the pinned commit. Approve (only once its text is read), Drop, Back to the previous package with its present
// decision, and Next past a package already decided. There is no control that passes a review by.
ColumnLayout {
    id: root

    required property BatchController controller

    readonly property bool decided: root.controller.reviewState === "approved"
                                    || root.controller.reviewState === "dropped"

    spacing: 12

    RowLayout {
        spacing: 12
        Layout.fillWidth: true

        HnLabel {
            objectName: "batchReviewPackage"
            role: HnTypographyRole.Title
            rawText: root.controller.reviewPackage
            elide: Text.ElideRight
            color: HoloniightPalette.textPrimary
            Layout.fillWidth: true
        }

        HnLabel {
            objectName: "batchReviewCounter"
            role: HnTypographyRole.Body
            rawText: root.controller.counterText
            color: HoloniightPalette.textSecondary
        }
    }

    HnLabel {
        objectName: "batchStateText"
        role: HnTypographyRole.Body
        rawText: root.controller.stateText
        wrapMode: Text.Wrap
        color: HoloniightPalette.textSecondary
        Layout.fillWidth: true
    }

    HnLabel {
        objectName: "batchReviewDecision"
        visible: root.decided
        role: HnTypographyRole.Body
        rawText: root.controller.reviewState === "approved" ? qsTr("You approved this commit.")
                                                            : qsTr("You dropped this package.")
        color: HoloniightPalette.warning
        Layout.fillWidth: true
    }

    HnLabel {
        objectName: "batchCommit"
        role: HnTypographyRole.Caption
        rawText: qsTr("Commit %1").arg(root.controller.commit)
        elide: Text.ElideRight
        color: HoloniightPalette.textMuted
        Layout.fillWidth: true
    }

    RowLayout {
        spacing: 12
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.preferredHeight: 360
        Layout.minimumHeight: 160

        ReviewFileList {
            files: root.controller.reviewFiles
            shownIndex: root.controller.reviewIndex
            diffReview: root.controller.reviewKind === "diff"
            Layout.preferredWidth: 220
            Layout.fillHeight: true

            onFileRequested: (index, diff) => root.controller.showReviewFile(index, diff)
        }

        ReviewTextView {
            text: root.controller.reviewText
            diff: root.controller.reviewDiff
            truncated: root.controller.reviewTextTruncated
            loading: root.controller.reviewTextLoading
            failed: root.controller.reviewTextFailed
            Layout.fillWidth: true
            Layout.fillHeight: true

            onFullTextRequested: root.controller.showFullText()
            onRetryRequested: root.controller.retryReviewText()
        }
    }

    HnLabel {
        objectName: "batchNotice"
        visible: rawText.length > 0
        role: HnTypographyRole.Body
        rawText: root.controller.noticeText
        wrapMode: Text.Wrap
        color: HoloniightPalette.warning
        Layout.fillWidth: true
    }

    RowLayout {
        spacing: 8
        Layout.fillWidth: true

        Controls.Button {
            objectName: "batchCancelButton"
            text: qsTr("Cancel batch")
            onClicked: root.controller.cancel()
        }

        Item {
            Layout.fillWidth: true
        }

        Controls.Button {
            objectName: "batchBackButton"
            enabled: root.controller.canGoBack
            text: qsTr("Back")
            onClicked: root.controller.back()
        }

        Controls.Button {
            objectName: "batchNextButton"
            visible: root.decided
            text: qsTr("Next")
            onClicked: root.controller.next()
        }

        Controls.Button {
            objectName: "batchDropButton"
            text: qsTr("Drop")
            onClicked: root.controller.drop()
        }

        Controls.Button {
            objectName: "batchApproveButton"
            highlighted: true
            enabled: root.controller.canApprove
            text: qsTr("Approve this commit")
            onClicked: root.controller.approve()
        }
    }
}
