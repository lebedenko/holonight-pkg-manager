pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import Holonight.Core
import HolonightPackages

// REQ-F-019..021: the recipe at the pinned commit. Nothing is built before "Approve"; Cancel approves nothing.
ColumnLayout {
    id: root

    required property BuildsController controller

    spacing: 12

    HnLabel {
        objectName: "buildTitle"
        role: HnTypographyRole.Title
        rawText: root.controller.title
        wrapMode: Text.WrapAnywhere
        color: HoloniightPalette.textPrimary
        Layout.fillWidth: true
    }

    HnLabel {
        objectName: "buildStateText"
        role: HnTypographyRole.Body
        rawText: root.controller.stateText
        wrapMode: Text.Wrap
        color: HoloniightPalette.textSecondary
        Layout.fillWidth: true
    }

    HnLabel {
        objectName: "buildCommit"
        role: HnTypographyRole.Caption
        rawText: qsTr("Commit %1").arg(root.controller.commit)
        elide: Text.ElideRight
        color: HoloniightPalette.textMuted
        Layout.fillWidth: true
    }

    HnLabel {
        objectName: "buildMissingDependencies"
        visible: root.controller.missingDependencies.length > 0
        role: HnTypographyRole.Caption
        rawText: qsTr("After the approval, these packages are installed from the official repositories: %1")
                 .arg(root.controller.missingDependencies.join(", "))
        wrapMode: Text.Wrap
        color: HoloniightPalette.textSecondary
        Layout.fillWidth: true
    }

    RowLayout {
        spacing: 12
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.preferredHeight: 380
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
        objectName: "buildResultText"
        visible: root.controller.resultText.length > 0
        role: HnTypographyRole.Body
        rawText: root.controller.resultText
        wrapMode: Text.Wrap
        color: HoloniightPalette.warning
        Layout.fillWidth: true
    }

    RowLayout {
        spacing: 8
        Layout.fillWidth: true

        Item {
            Layout.fillWidth: true
        }

        Controls.Button {
            objectName: "buildCancelButton"
            text: qsTr("Cancel")
            onClicked: root.controller.cancel()
        }

        Controls.Button {
            objectName: "buildApproveButton"
            highlighted: true
            enabled: root.controller.canApprove
            text: qsTr("Approve this commit and build")
            onClicked: root.controller.approve()
        }
    }
}
