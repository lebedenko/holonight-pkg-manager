pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import Holonight.Core
import HolonightPackages

// The only transaction popup (REQ-F-031): one modal card whose page changes with the controller. CloseOnPressOutside
// is deliberately absent so a stray click cannot discard a preview, and Escape works only while the state is closable.
Controls.Popup {
    id: root

    // Null leaves the dialog inert (no transaction view-model was provided).
    property TransactionController controller: null

    objectName: "transactionDialog"
    modal: true
    focus: true
    parent: Controls.Overlay.overlay
    anchors.centerIn: Controls.Overlay.overlay
    // An upgrade preview lists many packages, so its dialog is wider (system-upgrade REQ-F-083).
    readonly property int preferredWidth: root.controller !== null && root.controller.isUpgrade ? 640 : 520
    width: Math.min(root.preferredWidth, root.parent ? root.parent.width - 48 : root.preferredWidth)
    height: Math.min(implicitHeight, root.parent ? Math.max(0, root.parent.height - 48) : implicitHeight)
    padding: 20
    closePolicy: root.controller === null || root.controller.closable ? Controls.Popup.CloseOnEscape : Controls.Popup.NoAutoClose

    Connections {
        target: root.controller

        function onChanged() {
            const wanted = root.controller !== null && root.controller.dialogOpen
            if (wanted && !root.opened) {
                root.open()
            } else if (!wanted && root.opened) {
                root.close()
            }
        }
    }

    Component.onCompleted: {
        if (root.controller !== null && root.controller.dialogOpen) {
            root.open()
        }
    }

    // Escape or any other user dismissal while the controller still shows a dialog.
    onClosed: {
        if (root.controller !== null && root.controller.dialogOpen) {
            root.controller.dismiss()
        }
    }

    contentItem: Loader {
        id: pages

        objectName: "transactionPages"
        sourceComponent: {
            if (root.controller === null) {
                return null
            }
            switch (root.controller.page) {
            case TransactionController.Preparing: return preparingPage    // preparing
            case TransactionController.Confirm: return confirmPage      // confirmation
            case TransactionController.Progress: return progressPage     // progress
            case TransactionController.Result: return resultPage       // result
            case TransactionController.Choice: return choicePage       // provider choice
            default: return null
            }
        }
    }

    Component {
        id: preparingPage

        ColumnLayout {
            spacing: 12

            HnLabel {
                objectName: "transactionTitle"
                role: HnTypographyRole.Title
                rawText: root.controller.title
                wrapMode: Text.WrapAnywhere
                color: HoloniightPalette.textPrimary
                Layout.fillWidth: true
            }

            HnLabel {
                objectName: "transactionMessage"
                role: HnTypographyRole.Body
                rawText: root.controller.message
                color: HoloniightPalette.textSecondary
                Layout.fillWidth: true
            }

            Controls.ProgressBar {
                indeterminate: true
                Layout.fillWidth: true
            }

            // An upgrade's database sync can be cancelled; it has changed nothing (system-upgrade REQ-F-080).
            RowLayout {
                visible: root.controller.isUpgrade
                Layout.fillWidth: true

                Item {
                    Layout.fillWidth: true
                }

                Controls.Button {
                    objectName: "transactionPrepareCancelButton"
                    enabled: root.controller.cancelEnabled
                    text: root.controller.cancelLabel
                    onClicked: root.controller.cancelRun()
                }
            }
        }
    }

    Component {
        id: confirmPage

        Loader {
            sourceComponent: root.controller.isUpgrade ? upgradePreview : installPreview
        }
    }

    Component {
        id: installPreview

        TransactionConfirmPage {
            controller: root.controller
        }
    }

    Component {
        id: upgradePreview

        UpgradePreviewPage {
            controller: root.controller
        }
    }

    Component {
        id: progressPage

        TransactionProgressPage {
            controller: root.controller
        }
    }

    Component {
        id: choicePage

        TransactionProviderChoicePage {
            controller: root.controller
        }
    }

    Component {
        id: resultPage

        TransactionResultPage {
            controller: root.controller
        }
    }
}
