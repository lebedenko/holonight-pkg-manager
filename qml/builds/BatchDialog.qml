pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import HolonightPackages

// aur-bulk-update DESIGN 5.5: the one batch popup, like BuildDialog. Its page follows the controller's state. While the
// batch builds or installs, Escape or Hide only hides it (the workspace indicator shows it again); before the builds,
// closing ends the batch and approves nothing; after an end it closes the result. Every AUR string on the pages is
// plain text, and the pages show counts, never a size (REQ-F-004).
Controls.Popup {
    id: root

    // Null leaves the dialog inert.
    property BatchController controller: null
    // Hidden by the user while the batch goes on; a state that needs an answer shows the dialog again.
    property bool hidden: false

    readonly property string batchState: root.controller !== null ? root.controller.state : "idle"
    readonly property bool wanted: root.controller !== null && root.controller.open && !root.hidden
    readonly property list<string> progressStates: ["installingDependencies", "building", "staging", "installing"]
    readonly property list<string> endingStates: ["toolchainOffer", "notice", "preparing", "reviewing", "summary"]

    function show() {
        root.hidden = false
    }

    objectName: "batchDialog"
    modal: true
    focus: true
    parent: Controls.Overlay.overlay
    anchors.centerIn: Controls.Overlay.overlay
    width: Math.min(720, root.parent ? root.parent.width - 48 : 720)
    height: Math.min(implicitHeight, root.parent ? Math.max(0, root.parent.height - 48) : implicitHeight)
    padding: 20
    closePolicy: Controls.Popup.CloseOnEscape

    onWantedChanged: {
        if (root.wanted && !root.opened) {
            root.open()
        } else if (!root.wanted && root.opened) {
            root.close()
        }
    }

    // A state that waits for the user brings a hidden dialog back.
    onBatchStateChanged: {
        if (root.progressStates.indexOf(root.batchState) < 0) {
            root.hidden = false
        }
    }

    Component.onCompleted: {
        if (root.wanted) {
            root.open()
        }
    }

    onClosed: {
        if (root.controller === null || !root.controller.open || !root.wanted) {
            return
        }
        if (root.endingStates.indexOf(root.batchState) >= 0 || !root.controller.active) {
            root.controller.close()  // before the builds the batch ends; after an end the result closes
        } else {
            root.hidden = true
        }
    }

    contentItem: Loader {
        objectName: "batchPages"
        sourceComponent: {
            switch (root.batchState) {
            case "loadingCandidates":
            case "checklist":
            case "beginning": return checklistPage
            case "toolchainOffer": return toolchainPage
            case "notice": return noticePage
            case "preparing": return preparingPage
            case "reviewing": return reviewPage
            case "summary": return summaryPage
            case "installingDependencies":
            case "building": return progressPage
            case "built":
            case "staging":
            case "installing": return installPage
            case "ended":
            case "cleanup":
            case "unknown": return resultPage
            default: return null
            }
        }
    }

    Component {
        id: checklistPage

        BatchChecklistPage {
            controller: root.controller
        }
    }

    Component {
        id: toolchainPage

        BuildToolchainPage {
            title: qsTr("Update AUR packages")
            stateText: root.controller.stateText
            names: root.controller.toolchainMissing
            onCancelRequested: root.controller.declineToolchain()
            onInstallRequested: root.controller.installToolchain()
        }
    }

    Component {
        id: noticePage

        BuildNoticePage {
            title: qsTr("Update AUR packages")
            notice: root.controller.trustNotice
            onCancelRequested: root.controller.close()
            onContinueRequested: root.controller.continueAfterNotice()
        }
    }

    Component {
        id: preparingPage

        BatchPreparingPage {
            controller: root.controller
        }
    }

    Component {
        id: reviewPage

        BatchReviewPage {
            controller: root.controller
        }
    }

    Component {
        id: summaryPage

        BatchSummaryPage {
            controller: root.controller
        }
    }

    Component {
        id: progressPage

        BatchProgressPage {
            controller: root.controller
            onHideRequested: root.hidden = true
        }
    }

    Component {
        id: installPage

        BatchInstallPage {
            controller: root.controller
        }
    }

    Component {
        id: resultPage

        BatchResultPage {
            controller: root.controller
        }
    }
}
