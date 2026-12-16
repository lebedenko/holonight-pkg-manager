pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import HolonightPackages

// aur-build-workflow DESIGN 5.8: the one build popup, like TransactionDialog. Its page follows the controller's state.
// Escape or Hide only hides it while a build runs (BuildIndicator shows it again); outside a run, closing ends the
// offer, refusal or result. Every AUR string on the pages is plain text (REQ-F-061).
Controls.Popup {
    id: root

    // Null leaves the dialog inert.
    property BuildsController controller: null
    // Hidden by the user while the build goes on; a state that needs an answer shows the dialog again.
    property bool hidden: false

    readonly property string buildState: root.controller !== null ? root.controller.state : "idle"
    readonly property bool wanted: root.controller !== null && root.controller.open && !root.hidden
    readonly property bool hideOnly: root.controller !== null
                                     && (root.controller.active || root.buildState === "checkingToolchain")

    function show() {
        root.hidden = false
    }

    objectName: "buildDialog"
    modal: true
    focus: true
    parent: Controls.Overlay.overlay
    anchors.centerIn: Controls.Overlay.overlay
    width: Math.min(680, root.parent ? root.parent.width - 48 : 680)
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
    onBuildStateChanged: {
        const progress = ["planning", "approved", "installingDependencies", "building", "staging", "installing"]
        if (progress.indexOf(root.buildState) < 0) {
            root.hidden = false
        }
    }

    Component.onCompleted: {
        if (root.wanted) {
            root.open()
        }
    }

    onClosed: {
        if (root.controller === null || !root.controller.open) {
            return
        }
        if (root.buildState === "reviewing" && root.wanted) {
            root.hidden = true
            root.controller.cancel()
        } else if (root.hideOnly) {
            if (root.buildState === "confirmingInstall") {
                root.controller.cancelSelection()
            }
            root.hidden = true
        } else {
            root.controller.close()
        }
    }

    contentItem: Loader {
        objectName: "buildPages"
        sourceComponent: {
            switch (root.buildState) {
            case "toolchainOffer": return toolchainPage
            case "notice": return noticePage
            case "checkingToolchain":
            case "planning":
            case "refused": return planningPage
            case "reviewing": return reviewPage
            case "approved":
            case "installingDependencies":
            case "building": return progressPage
            case "ready":
            case "confirmingInstall":
            case "staging":
            case "installing": return readyPage
            case "cleanup": return cleanupPage
            case "installed":
            case "failed":
            case "cancelled":
            case "unknown": return resultPage
            default: return null
            }
        }
    }

    Component {
        id: toolchainPage

        BuildToolchainPage {
            title: root.controller.title
            stateText: root.controller.stateText
            names: root.controller.toolchainMissing
            onCancelRequested: root.controller.close()
            onInstallRequested: root.controller.installToolchain()
        }
    }

    Component {
        id: noticePage

        BuildNoticePage {
            title: root.controller.title
            notice: root.controller.trustNotice
            onCancelRequested: root.controller.close()
            onContinueRequested: root.controller.continueAfterNotice()
        }
    }

    Component {
        id: planningPage

        BuildPlanningPage {
            controller: root.controller
        }
    }

    Component {
        id: reviewPage

        BuildReviewPage {
            controller: root.controller
        }
    }

    Component {
        id: progressPage

        BuildProgressPage {
            controller: root.controller
            onHideRequested: root.hidden = true
        }
    }

    Component {
        id: readyPage

        BuildReadyPage {
            controller: root.controller
        }
    }

    Component {
        id: cleanupPage

        BuildCleanupPage {
            title: root.controller.title
            endedText: root.controller.endedText
            stateText: root.controller.stateText
            names: root.controller.cleanupNames
            onKeepRequested: root.controller.dismissCleanup()
            onRemoveRequested: root.controller.removeBuildOnly()
        }
    }

    Component {
        id: resultPage

        BuildResultPage {
            controller: root.controller
        }
    }
}
